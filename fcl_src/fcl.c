// fcl - client for the VM behind Modbus TCP, ./vm -l port or a gateway to RS485, and for a
// board on a serial port, Modbus RTU
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "mac.h"
#include "modbus.h"
#include "global.h"
#include "fit.h"
#include "fcl_messages.h"

#define DEFAULT_HOST        "127.0.0.1"
#define DEFAULT_PORT        "1502"

#define SERIAL_BAUD         115200

#define ANSWER_MS           1000
#define TRIES               3
#define WAIT_MIN_MS         5                   // between requests when nothing happens
#define WAIT_MAX_MS         50

#define FREE_MS             3000                // the console must become free
#define BUSY_MS             100                 // before the same request again
#define WORK_MS             60000               // and the work done

#define PKG_NAME            "app.pkg"           // on the device, a unit has only one
#define PKG_MARK            "PKG2"              // see ffs_src/package.c
#define PKG_LENGTH_POS      4
#define PKG_MAX             (56 * 1024)         // a file of the device
#define ERROR_MARK          "VM Error: "

#define IMG_PART            128                 // of a page, in one request

#define KEY_CTRL_D          0x04
#define KEY_QUIT            0x1D                // Ctrl-]

#define MBAP_SIZE           7
#define MBAP_LENGTH         4
#define MBAP_ADDRESS        6

// Modbus RTU: address, PDU, CRC16
#define RTU_SIZE            (1 + MB_PDU_MAX + 2)
#define RTU_HEAD            3                   // enough to know the length of an answer
#define RTU_QUIET_MS        20                  // a pause after a broken answer

// Search of the boards. A board ends a frame after 3 + 38500 / baud ticks of 1 ms
#define SCAN_MS             40                  // for the answer, an USB adapter keeps it for 16
#define SCAN_PAUSE_MS       (5 + 38500 / (int)baudrate)
#define SCAN_TRIES          5
#define NODE_MS             300                 // for a board that may be absent
#define NODE_TRIES          3
#define ID_TEXT             (MB_ID_SIZE * 2 + 1)

// Keys in one request: the device takes no more, and its buffer for a frame is small
#define KEYS_MAX            64

// The key as people write it, xxxx-xxxx-xxxx-xxxx-xxxx: a number of 20 digits, base 36
#define KEY_TEXT            24
#define KEY_GROUP           5                   // with the dash
#define KEY_BASE            36
#define KEY_LETTERS         "23456789abcdefghjkmnpqrstuvwxyz"   // no 0 o 1 l i, people read them wrong
#define KEY_ENV             "FCL_KEY"           // instead of -k
#define KEY_WORDS           (MB_KEY_SIZE / 4)
#define KEY_TRIES           3

#define ANSWER_CLOSED       (-1)

static int            sock = -1;                // or the serial port
static int            serial;                   // Modbus RTU, not TCP
static uint8_t        address = 1;
static long           baudrate = SERIAL_BAUD;
static int            answer_ms = ANSWER_MS;
static int            heard;                    // something has come after the last request
static struct termios orig_termios;
static int            has_key;                  // -k
static uint32_t       board_key[KEY_WORDS];
static int            opened;                   // by the key

static void close_board(void);

__attribute__((noreturn)) static void fail(const char *what, const char *why) {

    fflush(stdout);
    fprintf(stderr, ERR_FORMAT, what, why);
    close_board();
    exit(EXIT_FAILURE);
}

///////////////////////////////////////////////////////////////////////////////
// Connection

typedef struct {
    long    baud;
    speed_t speed;
} speed_name_t;

static const speed_name_t speeds[] = {
    { 9600, B9600 }, { 19200, B19200 }, { 38400, B38400 }, { 57600, B57600 },
    { 115200, B115200 }, { 230400, B230400 }
};
#define SPEEDS      ((int)(sizeof(speeds) / sizeof(speeds[0])))

static void open_serial(char *where) {
    struct termios t;
    char *colon = strrchr(where, ':'), *end;
    long baud = SERIAL_BAUD;
    int i;

    if (colon) {
        baud = strtol(colon + 1, &end, 10);
        if (end == colon + 1 || *end) baud = 0;
    }
    for (i = 0; i < SPEEDS && speeds[i].baud != baud; i++);
    if (i == SPEEDS) fail(where, ERR_SPEED);
    if (colon) *colon = '\0';
    sock = open(where, O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (sock < 0 || tcgetattr(sock, &t) != 0) fail(where, strerror(errno));
    cfmakeraw(&t);
    t.c_cflag &= ~(tcflag_t)(CSTOPB | CRTSCTS);
    t.c_cflag |= CLOCAL | CREAD;
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    cfsetispeed(&t, speeds[i].speed);
    cfsetospeed(&t, speeds[i].speed);
    if (tcsetattr(sock, TCSANOW, &t) != 0) fail(where, strerror(errno));
    if (colon) *colon = ':';                    // image connects twice
    serial = 1;
    baudrate = baud;
}

static void open_connection(char *where) {
    struct addrinfo hints = {0}, *list, *ai;
    char *colon = strrchr(where, ':');
    const char *port = DEFAULT_PORT;
    int res, on = 1;

    if (where[0] == '/') {
        open_serial(where);
        return;
    }
    sock = -1;
    if (colon) {
        *colon = '\0';
        port = colon + 1;
    }
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    res = getaddrinfo(where, port, &hints, &list);
    if (res != 0) fail(where, gai_strerror(res));
    for (ai = list; ai && sock < 0; ai = ai->ai_next) {
        sock = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (sock >= 0 && connect(sock, ai->ai_addr, ai->ai_addrlen) != 0) {
            res = errno;
            close(sock);
            sock = -1;
        }
    }
    freeaddrinfo(list);
    if (colon) *colon = ':';                    // image connects twice
    if (sock < 0) fail(ERR_NO_CONNECTION, strerror(res));
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
}

static int64_t now_ms(void) {
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);

    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// Returns 1, 0 when the time is over, ANSWER_CLOSED
static int receive(uint8_t *buf, int len, int64_t end) {
    struct pollfd pfd = { .fd = sock, .events = POLLIN };
    int64_t left;
    ssize_t n;
    int res;

    while (len > 0) {
        left = end - now_ms();
        res = poll(&pfd, 1, left > 0 ? (int)left : 0);
        if (res < 0 && errno == EINTR) continue;
        if (res <= 0) return 0;
        n = read(sock, buf, (size_t)len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return ANSWER_CLOSED;
        buf += n;
        len -= (int)n;
    }
    return 1;
}

///////////////////////////////////////////////////////////////////////////////
// Modbus TCP

// One answer with this transaction number, the late ones are skipped. Returns the length
// of the PDU, 0 when the time is over, ANSWER_CLOSED
static int read_answer(uint16_t id, uint8_t *pdu) {
    int64_t end = now_ms() + answer_ms;
    uint8_t head[MBAP_SIZE];
    int len, res;

    for (;;) {
        res = receive(head, sizeof(head), end);
        if (res <= 0) return res;
        len = (head[MBAP_LENGTH] << 8 | head[MBAP_LENGTH + 1]) - 1;
        if (head[2] || head[3] || len < 1 || len > MB_PDU_MAX) fail("answer", ERR_NOT_MODBUS);
        res = receive(pdu, len, now_ms() + ANSWER_MS);
        if (res == 0) fail("answer", ERR_ANSWER_CUT);
        if (res < 0) return res;
        if ((head[0] << 8 | head[1]) == id) return len;
    }
}

// Returns the length of the PDU, 0 when the time is over, ANSWER_CLOSED
static int tcp_try(const uint8_t *pdu, int len, uint8_t *res) {
    static uint16_t id;
    uint8_t frame[MBAP_SIZE + MB_PDU_MAX] = {0};

    id++;
    frame[0] = (uint8_t)(id >> 8);
    frame[1] = (uint8_t)id;
    frame[MBAP_LENGTH] = (uint8_t)((len + 1) >> 8);
    frame[MBAP_LENGTH + 1] = (uint8_t)(len + 1);
    frame[MBAP_ADDRESS] = address;
    memcpy(frame + MBAP_SIZE, pdu, (size_t)len);
    len += MBAP_SIZE;
    if (send(sock, frame, (size_t)len, MSG_NOSIGNAL) != len) return ANSWER_CLOSED;

    return read_answer(id, res);
}

///////////////////////////////////////////////////////////////////////////////
// Modbus RTU

static uint16_t crc16(const uint8_t *p, int len) {
    uint16_t crc = 0xFFFF;
    int i;

    while (len--) {
        crc ^= *p++;
        for (i = 0; i < 8; i++) crc = (uint16_t)(crc & 1 ? crc >> 1 ^ 0xA001 : crc >> 1);
    }
    return crc;
}

// The length of an answer is known from its first bytes, there is no need to wait for a pause
static int answer_size(const uint8_t *pdu) {

    if (pdu[0] & MB_ERROR) return 2;
    if (pdu[0] == MB_TERMINAL || pdu[0] == MB_READ) return pdu[1] + 2;
    if (pdu[0] == MB_WRITE) return MB_WRITE_SIZE;
    if (pdu[0] == MB_FILE) return MB_FILE_ANSWER;
    if (pdu[0] == MB_KEY) return pdu[1] == MB_KEY_ASK ? MB_KEY_NUMBER + MB_KEY_PART : MB_KEY_ANSWER;
    if (pdu[0] == MB_NODE) return pdu[1] == MB_NODE_WHO ? MB_NODE_SIZE : MB_NODE_ANSWER;
    if (pdu[0] == MB_IMAGE) return pdu[1] == MB_IMAGE_START ? MB_IMAGE_DATA : MB_IMAGE_ANSWER;

    return 0;
}

static int rtu_send(const uint8_t *pdu, int len) {
    uint8_t frame[RTU_SIZE];
    uint16_t crc;

    frame[0] = address;
    memcpy(frame + 1, pdu, (size_t)len);
    len++;
    crc = crc16(frame, len);
    frame[len++] = (uint8_t)crc;
    frame[len++] = (uint8_t)(crc >> 8);
    tcflush(sock, TCIFLUSH);
    if (write(sock, frame, (size_t)len) != len) return ANSWER_CLOSED;
    tcdrain(sock);

    return 1;
}

static void wait_silence(void) {
    uint8_t c;

    while (receive(&c, 1, now_ms() + RTU_QUIET_MS) > 0);
}

// As tcp_try(). A broken answer is the same as no answer
static int rtu_try(const uint8_t *pdu, int len, uint8_t *res) {
    uint8_t frame[RTU_SIZE];
    int64_t end;
    int n, size;

    heard = 0;
    n = rtu_send(pdu, len);
    if (n < 0) return n;
    end = now_ms() + answer_ms;
    n = receive(frame, 1, end);
    if (n <= 0) return n;
    heard = 1;
    n = receive(frame + 1, RTU_HEAD - 1, end);
    if (n <= 0) return n;
    size = answer_size(frame + 1);
    if (frame[0] == address && size > 0 && size <= MB_PDU_MAX) {
        n = receive(frame + RTU_HEAD, 1 + size + 2 - RTU_HEAD, end);
        if (n < 0) return n;
        if (n > 0 && crc16(frame, 1 + size + 2) == 0) {
            memcpy(res, frame + 1, (size_t)size);
            return size;
        }
    }
    wait_silence();
    return 0;
}

///////////////////////////////////////////////////////////////////////////////

static const char *error_text(uint8_t function, uint8_t code) {

    if (function == MB_IMAGE && code == MB_BAD_ADDRESS) return ERR_FLASH_SMALL;
    if (function == MB_IMAGE && code == MB_BAD_FLASH) return ERR_FLASH_SIZE;
    if (function == MB_IMAGE && code == MB_FAILED) return ERR_FLASH_DATA;
    switch (code) {
        case MB_BAD_FUNCTION: return ERR_FUNCTION;
        case MB_BAD_ADDRESS:  return ERR_REGISTER;
        case MB_BAD_VALUE:    return ERR_REQUEST;
        case MB_FAILED:       return ERR_REGISTER_WORD;
        case MB_BUSY:         return ERR_BUSY;
        case MB_NO_DEVICE:    return ERR_NO_DEVICE;
        case MB_LOCKED:       return ERR_LOCKED;
        case MB_BAD_KEY:      return ERR_BAD_KEY;
        default:              return ERR_REFUSED;
    }
}

static void open_board(void);

// Sends a request and waits for its answer, it may be an error of the device.
// Returns the length of the answer or ANSWER_CLOSED
static int ask(const uint8_t *pdu, int len, uint8_t *res) {
    char text[16];
    int64_t start = now_ms();
    int i, n, absent = 0, locked = 0;

    snprintf(text, sizeof(text), MSG_ADDRESS, address);
    for (i = 0; i < TRIES; i++) {
        n = serial ? rtu_try(pdu, len, res) : tcp_try(pdu, len, res);
        if (n < 0) return n;
        absent = n == 2 && res[0] == (pdu[0] | MB_ERROR) && res[1] == MB_NO_DEVICE;
        if (n == 0 || absent) continue;         // a gateway says so of a lost answer too
        if (n > 1 && res[0] == (pdu[0] | MB_ERROR) && res[1] == MB_BUSY && now_ms() - start < FREE_MS) {
            poll(NULL, 0, BUSY_MS);
            i = -1;
            continue;
        }
        if (n == 2 && res[0] == (pdu[0] | MB_ERROR) && res[1] == MB_LOCKED && pdu[0] != MB_KEY && has_key && !locked) {
            locked = 1;
            open_board();
            i = -1;
            continue;
        }
        if ((res[0] & ~MB_ERROR) != pdu[0] || n < 2) fail(text, ERR_ANSWER);
        return n;
    }
    fail(text, absent ? ERR_NO_DEVICE : ERR_NO_ANSWER);
}

// The same, an error of the device ends the program
static int request(const uint8_t *pdu, int len, uint8_t *res) {
    char text[16];
    int n = ask(pdu, len, res);

    if (n > 0 && (res[0] & MB_ERROR)) {
        snprintf(text, sizeof(text), MSG_ADDRESS, address);
        fail(text, error_text(pdu[0], res[1]));
    }
    return n;
}

///////////////////////////////////////////////////////////////////////////////
// A board in service, see MB_KEY in vm_src/modbus.h

static void parse_key(const char *text) {
    uint64_t n;
    int i, k, c;

    memset(board_key, 0, sizeof(board_key));
    if (strlen(text) != KEY_TEXT) fail("key", ERR_KEY);
    for (i = 0; i < KEY_TEXT; i++) {
        c = text[i];
        if (i % KEY_GROUP == KEY_GROUP - 1) {
            if (c != '-') fail("key", ERR_KEY);
            continue;
        }
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c >= '0' && c <= '9') n = (uint64_t)(c - '0');
        else if (c >= 'a' && c <= 'z') n = (uint64_t)(c - 'a' + 10);
        else fail("key", ERR_KEY);
        for (k = 0; k < KEY_WORDS; k++) {
            n += (uint64_t)board_key[k] * KEY_BASE;
            board_key[k] = (uint32_t)n;
            n >>= 32;
        }
    }
    has_key = 1;
}

static void make_key(char *text) {
    static const char letters[] = KEY_LETTERS;
    const int count = (int)sizeof(letters) - 1;
    uint8_t c;
    int i = 0;

    while (i < KEY_TEXT) {
        if (i % KEY_GROUP == KEY_GROUP - 1) {
            text[i++] = '-';
            continue;
        }
        if (getrandom(&c, 1, 0) != 1) fail("key", strerror(errno));
        if (c < 256 / count * count) text[i++] = letters[c % count];    // all are equally likely
    }
    text[i] = '\0';
}

// Returns the error of the device or 0
static int key_step(uint8_t what, const void *data, int len, uint8_t *res) {
    uint8_t req[MB_KEY_ANSWER + MB_KEY_SIZE] = { MB_KEY, what };
    int n;

    if (len) memcpy(req + MB_KEY_ANSWER, data, (size_t)len);
    n = ask(req, MB_KEY_ANSWER + len, res);
    if (n == ANSWER_CLOSED) fail("key", ERR_CLOSED);
    if (res[0] & MB_ERROR) return res[1];
    if (res[1] != what || n != (what == MB_KEY_ASK ? MB_KEY_NUMBER + MB_KEY_PART : MB_KEY_ANSWER))
        fail("key", ERR_ANSWER);

    return 0;
}

// The key itself does not go over the line. A lost answer needs a new number, so several tries
static void open_board(void) {
    uint8_t res[MB_PDU_MAX];
    uint32_t v[KEY_WORDS];
    int i, error = 0;

    for (i = 0; i < KEY_TRIES; i++) {
        error = key_step(MB_KEY_ASK, NULL, 0, res);
        if (error) break;
        memset(v, 0, sizeof(v));
        memcpy(v, res + MB_KEY_NUMBER, MB_KEY_PART);
        v[KEY_WORDS - 1] = MB_KEY_CODE;
        mac(board_key, v);
        error = key_step(MB_KEY_OPEN, v, MB_KEY_PART, res);
        if (error != MB_BAD_KEY) break;
    }
    if (error) fail("key", error_text(MB_KEY, (uint8_t)error));
    opened = 1;
}

// Nobody waits for it long: without it the board closes itself
static void close_board(void) {
    static const uint8_t req[] = { MB_KEY, MB_KEY_CLOSE };
    uint8_t res[MB_PDU_MAX];

    if (!opened) return;
    opened = 0;                                 // it may fail, and fail() comes here
    answer_ms = NODE_MS;
    if (serial) rtu_try(req, sizeof(req), res);
    else tcp_try(req, sizeof(req), res);
    answer_ms = ANSWER_MS;
}

// Returns MB_SERVICE_..., -1: an old VM
static int service_state(void) {
    uint8_t res[MB_PDU_MAX];

    return key_step(MB_KEY_ASK, NULL, 0, res) ? -1 : res[2];
}

static void service_on(void) {
    char text[KEY_TEXT + 1];
    uint8_t res[MB_PDU_MAX];
    int error, state = service_state();

    if (state < 0) fail("service", ERR_OLD_VM);
    if (state == MB_SERVICE || state == MB_SERVICE_OPEN) fail("service", ERR_IN_SERVICE);
    make_key(text);
    parse_key(text);
    printf(MSG_KEY, text);                      // first: after a broken connection it may be there
    fflush(stdout);
    error = key_step(MB_KEY_ON, board_key, MB_KEY_SIZE, res);
    if (error == MB_FAILED) fail("service", ERR_FLASH_DATA);
    if (error && error != MB_LOCKED) fail("service", error_text(MB_KEY, (uint8_t)error));
    open_board();                               // the key is there, even if an answer was lost
    printf(MSG_SERVICE_ON, address);
}

static void service_off(void) {
    uint8_t res[MB_PDU_MAX];
    int error;

    if (service_state() < 0) fail("service", ERR_OLD_VM);
    error = key_step(MB_KEY_OFF, NULL, 0, res);
    if (error == MB_LOCKED) fail("service", ERR_JUMPER);
    if (error) fail("service", error == MB_FAILED ? ERR_FLASH_DATA : error_text(MB_KEY, (uint8_t)error));
    printf(MSG_SERVICE_OFF, address);
}

///////////////////////////////////////////////////////////////////////////////
// scan and address, see MB_NODE in vm_src/modbus.h

static char *id_text(const uint8_t *id) {
    static char text[ID_TEXT];
    int i;

    for (i = 0; i < MB_ID_SIZE; i++) sprintf(text + i * 2, "%02x", id[i]);

    return text;
}

static void parse_id(const char *text, uint8_t *id) {
    unsigned n;
    int i;

    if (strlen(text) != ID_TEXT - 1 || strspn(text, "0123456789abcdefABCDEF") != ID_TEXT - 1)
        fail(text, ERR_UUID);
    for (i = 0; i < MB_ID_SIZE; i++) {
        sscanf(text + i * 2, "%2x", &n);
        id[i] = (uint8_t)n;
    }
}

// One request without id, or with it and one more byte if last >= 0. Returns the length of the
// answer, 0: there is none
static int ask_node(uint8_t to, uint8_t what, const uint8_t *id, int last, uint8_t *res) {
    uint8_t req[MB_NODE_SIZE + 1] = { MB_NODE, what };
    uint8_t old = address;
    int n, len = MB_NODE_ID;

    if (id) {
        memcpy(req + len, id, MB_ID_SIZE);
        len += MB_ID_SIZE;
    }
    if (last >= 0) req[len++] = (uint8_t)last;
    if (serial) poll(NULL, 0, SCAN_PAUSE_MS);   // for the boards that hear the answers of others
    address = to;
    answer_ms = NODE_MS;
    n = serial ? rtu_try(req, len, res) : tcp_try(req, len, res);
    answer_ms = ANSWER_MS;
    address = old;
    if (n < 0) fail("address", ERR_CLOSED);
    if (n == 2 && res[1] == MB_NO_DEVICE) return 0;

    return n;
}

// Is there a board whose UUID begins with these bits? One byte is enough, even a broken one
static int is_anybody(const uint8_t *id, int bits) {
    uint8_t req[MB_NODE_SIZE + 1] = { MB_NODE, MB_NODE_FIND }, res[MB_PDU_MAX], c;
    int n;

    memcpy(req + MB_NODE_ID, id, MB_ID_SIZE);
    req[MB_NODE_SIZE] = (uint8_t)bits;
    if (!serial) return ask_node(MB_ANY, MB_NODE_FIND, id, bits, res) > 0;
    address = MB_ANY;
    if (rtu_send(req, sizeof(req)) < 0) fail("scan", ERR_CLOSED);
    n = receive(&c, 1, now_ms() + SCAN_MS + SCAN_PAUSE_MS);
    if (n < 0) fail("scan", ERR_CLOSED);
    if (n) wait_silence();

    return n;
}

// After an error the way ends nowhere, then nobody answers to MUTE and it begins again
static void find_first(uint8_t *id) {
    int i;

    memset(id, 0, MB_ID_SIZE);
    for (i = 0; i < MB_ID_SIZE * 8; i++)
        if (!is_anybody(id, i + 1)) id[i / 8] |= (uint8_t)(0x80 >> i % 8);
}

static void wake_all(void) {
    uint8_t req[MB_NODE_ID] = { MB_NODE, MB_NODE_WAKE }, res[MB_PDU_MAX];
    int i;

    address = MB_ANY;
    for (i = 0; i < NODE_TRIES; i++) {          // it has no answer
        if (!serial) {                          // the gateway makes the pauses
            ask_node(MB_ANY, MB_NODE_WAKE, NULL, -1, res);
            continue;
        }
        poll(NULL, 0, SCAN_MS + SCAN_PAUSE_MS);
        if (rtu_send(req, sizeof(req)) < 0) fail("scan", ERR_CLOSED);
    }
    poll(NULL, 0, SCAN_MS + SCAN_PAUSE_MS);
}

static void scan(void) {
    static int used[256];
    uint8_t id[MB_ID_SIZE] = {0}, res[MB_PDU_MAX];
    int i, silent = 0, bad = 0, count = 0;

    wake_all();
    while (silent < NODE_TRIES) {
        if (!is_anybody(id, 0)) {
            silent++;
            continue;
        }
        silent = 0;
        find_first(id);
        if (ask_node(MB_ANY, MB_NODE_MUTE, id, -1, res) != MB_NODE_ANSWER) {
            if (++bad == SCAN_TRIES) {
                wake_all();
                fail("scan", ERR_SCAN_NOISE);
            }
            continue;
        }
        bad = 0;
        count++;
        used[res[2]]++;
        printf(MSG_BOARD, id_text(id), res[2]);
        fflush(stdout);
        poll(NULL, 0, SCAN_PAUSE_MS);
    }
    wake_all();
    printf(MSG_BOARDS, count);
    for (i = 0; i < 256; i++)
        if (used[i] > 1) printf(MSG_SAME_ADDRESS, used[i], i);
}

// text: the UUID or NULL, then it is the board with the address -a
static void set_address(const char *text, uint8_t new_address) {
    static const uint8_t who[MB_NODE_ID] = { MB_NODE, MB_NODE_WHO };
    uint8_t id[MB_ID_SIZE], res[MB_PDU_MAX];
    int i, n = 0;

    if (text) {
        parse_id(text, id);
    } else {
        if (request(who, sizeof(who), res) != MB_NODE_SIZE) fail("address", ERR_ANSWER);
        memcpy(id, res + MB_NODE_ID, MB_ID_SIZE);
        if (has_key && service_state() == MB_SERVICE) open_board();
    }
    for (i = 0; i < NODE_TRIES && n == 0; i++) {
        n = ask_node(new_address, MB_NODE_WHO, NULL, -1, res);
        if (n == 0 && heard) fail("address", ERR_ADDRESS_USED);     // two of them at once
    }
    if (n && (n != MB_NODE_SIZE || memcmp(res + MB_NODE_ID, id, MB_ID_SIZE) != 0))
        fail("address", ERR_ADDRESS_USED);
    // Not to the old address: if the answer is lost, the board does not hear it any more
    for (i = 0, n = 0; i < NODE_TRIES && n == 0; i++)
        n = ask_node(MB_ANY, MB_NODE_ADDRESS, id, new_address, res);
    if (n == 0) fail(id_text(id), ERR_NO_ANSWER);
    if ((res[0] & MB_ERROR) && res[1] == MB_LOCKED && text && has_key) fail(text, ERR_LOCKED_ID);
    if (res[0] & MB_ERROR) fail(id_text(id), res[1] == MB_FAILED ? ERR_FLASH_DATA : error_text(MB_NODE, res[1]));
    if (n != MB_NODE_ANSWER || res[2] != new_address) fail(id_text(id), ERR_ANSWER);
    if (!text) address = new_address;           // for close_board()
    printf(MSG_BOARD, id_text(id), new_address);
}

static uint8_t parse_address(const char *text) {
    char *end;
    long n = strtol(text, &end, 10);

    if (end == text || *end || n < 1 || n > MB_ADDRESS_MAX) fail(text, ERR_ADDRESS);

    return (uint8_t)n;
}

///////////////////////////////////////////////////////////////////////////////
// The console of the device

typedef struct {
    const uint8_t *text;
    int            len;
    int            taken;                       // keys
    int            idle;                        // the device waits for a key
} answer_t;

// One request, it sends as many keys as possible. Returns 0 if the connection is closed
static int console(const void *keys, size_t count, answer_t *a) {
    static uint8_t res[MB_PDU_MAX], number;
    uint8_t req[MB_PDU_MAX];
    int n = 0, len;

    if (number) n = count < KEYS_MAX ? (int)count : KEYS_MAX;
    req[0] = MB_TERMINAL;                       // number 0 has no keys
    req[1] = (uint8_t)(MB_TERM_REQUEST - 2 + n);
    req[2] = number;
    memcpy(req + MB_TERM_REQUEST, keys, (size_t)n);
    len = request(req, MB_TERM_REQUEST + n, res);
    if (len == ANSWER_CLOSED) return 0;
    if (len < MB_TERM_ANSWER || res[2] != number || res[3] > n) fail("console", ERR_ANSWER);
    number = number == 255 ? 1 : (uint8_t)(number + 1);

    a->text = res + MB_TERM_ANSWER;
    a->len = len - MB_TERM_ANSWER;
    a->taken = res[3];
    a->idle = res[4] & MB_TERM_IDLE;

    return 1;
}

static int longer(int wait_ms) {

    if (wait_ms == 0) return WAIT_MIN_MS;

    return wait_ms * 2 < WAIT_MAX_MS ? wait_ms * 2 : WAIT_MAX_MS;
}

///////////////////////////////////////////////////////////////////////////////
// term

static void restore_terminal(void) {

    tcsetattr(STDIN_FILENO, TCSANOW, &orig_termios);
}

static void on_signal(int sig) {

    restore_terminal();
    signal(sig, SIG_DFL);
    raise(sig);
}

// Ctrl-C is a key for the device
static void raw_terminal(void) {
    struct termios t;

    tcgetattr(STDIN_FILENO, &orig_termios);
    atexit(restore_terminal);
    signal(SIGTERM, on_signal);
    signal(SIGHUP, on_signal);
    t = orig_termios;
    t.c_iflag &= ~(tcflag_t)(IXON | ICRNL);
    t.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ISIG | IEXTEN);
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &t);
}

#define BUSY_SIGN_MS    400                     // a shorter word shows no sign
#define BUSY_TURN_MS    200

static uint8_t keys[4096];                      // not taken by the device yet
static int     key_count;

// Returns 0 when there will be no more keys
static int read_keys(void) {
    uint8_t buf[256];
    size_t room = sizeof(keys) - (size_t)key_count;
    ssize_t i, n = read(STDIN_FILENO, buf, room < sizeof(buf) ? room : sizeof(buf));

    if (n < 0 && errno == EINTR) return 1;
    if (n <= 0) return 0;
    for (i = 0; i < n; i++) {
        if (buf[i] == KEY_CTRL_D || buf[i] == KEY_QUIT) return 0;
        if (buf[i] == MB_TERM_BREAK) key_count = 0;             // it must be the first
        keys[key_count++] = buf[i];
    }
    return 1;
}

// A word works and prints nothing: a turning sign says that it is not dead. It goes away
// before the next text
static void show_busy(int busy) {
    static const char sign[] = { '|', '/', '-', '\\' };
    static int64_t start;
    static int shown = -1;
    int64_t ms;
    int next;

    if (!busy) {
        if (shown >= 0) fputs("\b \b", stdout);
        shown = -1;
        start = 0;
        return;
    }
    if (start == 0) start = now_ms();
    ms = now_ms() - start;
    if (ms < BUSY_SIGN_MS) return;
    next = (int)(ms / BUSY_TURN_MS % (int)sizeof(sign));
    if (next == shown) return;
    if (shown >= 0) putchar('\b');
    putchar(sign[next]);
    shown = next;
}

// With a terminal it ends at once, with a file when the device has done everything
static void term(void) {
    struct pollfd pfd = { .fd = STDIN_FILENO, .events = POLLIN };
    answer_t a;
    int tty = isatty(STDIN_FILENO);
    int more = 1, wait_ms = 0, fresh = tty;

    if (tty) {
        fprintf(stderr, MSG_LEAVE);
        raw_terminal();
    }
    for (;;) {
        if (more && key_count < (int)sizeof(keys)) {
            if (poll(&pfd, 1, wait_ms) > 0) {
                more = read_keys();
                wait_ms = 0;
            }
        } else if (wait_ms) {
            poll(NULL, 0, wait_ms);
        }
        if (!more && tty) break;

        if (!console(keys, (size_t)key_count, &a)) {
            fflush(stdout);
            if (tty) fprintf(stderr, MSG_CLOSED);
            // BYE may be the last line of a file, but not in the middle
            else if (key_count || (more && poll(&pfd, 1, 0) > 0 && read_keys() && key_count))
                fail("term", ERR_CLOSED);
            break;
        }
        key_count -= a.taken;
        memmove(keys, keys + a.taken, (size_t)key_count);
        // The prompt went to the client before this one. It also says that a human is here
        if (fresh && key_count < (int)sizeof(keys)) {
            memmove(keys + 1, keys, (size_t)key_count);
            keys[0] = MB_TERM_REDRAW;
            key_count++;
        }
        fresh = 0;
        if (tty) show_busy(a.len == 0 && a.taken == 0 && !a.idle);
        fwrite(a.text, 1, (size_t)a.len, stdout);
        fflush(stdout);
        wait_ms = a.taken || a.len ? 0 : longer(wait_ms);

        // After the last text there must be one more request, it confirms the text
        if (!more && key_count == 0 && a.len == 0 && a.idle) break;
    }
    if (tty) {
        show_busy(0);
        putchar('\n');
    }
}

///////////////////////////////////////////////////////////////////////////////
// load and remove: they type commands and read the answers

static char   reply[4096];                      // the end of what the device has said
static size_t reply_len;

static void add_reply(const uint8_t *text, size_t len) {
    size_t keep = sizeof(reply) / 4;

    if (reply_len + len >= sizeof(reply)) {
        memmove(reply, reply + reply_len - keep, keep);
        reply_len = keep;
    }
    memcpy(reply + reply_len, text, len);
    reply_len += len;
    reply[reply_len] = '\0';
}

// Types the text and waits until the device wants the next key. After an error it stops
static void type_text(const char *s, size_t len, int limit_ms) {
    int64_t start = now_ms();
    int wait_ms = 0;
    answer_t a;

    reply_len = 0;
    reply[0] = '\0';
    do {
        if (wait_ms) poll(NULL, 0, wait_ms);
        if (!console(s, len, &a)) fail("console", ERR_CLOSED);
        s += a.taken;
        len -= (size_t)a.taken;
        add_reply(a.text, (size_t)a.len);
        if (strstr(reply, ERROR_MARK)) len = 0;
        if (a.taken) start = now_ms();
        if (now_ms() - start > limit_ms)
            fail(ERR_CONSOLE_BUSY, ERR_CONSOLE_WORD);
        wait_ms = a.taken || a.len ? 0 : longer(wait_ms);
    } while (len || a.taken || a.len || !a.idle);
}

// Ctrl-C drops a line that somebody has not finished
static void free_console(void) {
    static const char key = MB_TERM_BREAK;

    type_text("", 0, FREE_MS);
    type_text(&key, 1, FREE_MS);
}

static void check_reply(const char *what) {
    char *error = strstr(reply, ERROR_MARK);

    if (!error) return;
    error += sizeof(ERROR_MARK) - 1;
    error[strcspn(error, "\n")] = '\0';
    fail(what, error);
}

// Types a command. Its output goes to stdout if there is this text in it, else it is an error.
// The lines of install.sys are in the output too, so it goes on up to the last ok
static void run_command(const char *what, const char *line, const char *good) {
    char *text, *end, *next;

    type_text(line, strlen(line), WORK_MS);
    text = strstr(reply, "execute ");
    text = text ? text + 8 : reply;
    if (!strstr(text, good)) {
        end = strstr(text, ERROR_MARK);         // what the words have said before the error
        while (end > text && strchr("\n ", end[-1])) end--;
        while (end > text && strchr("\n ", *text)) text++;
        if (end > text) printf("%.*s\n", (int)(end - text), text);
        check_reply(what);
    }
    for (end = NULL, next = text; (next = strstr(next, " ok\n")) != NULL; next++) end = next;
    if (end) *end = '\0';
    for (end = text + strlen(text); end > text && end[-1] == ' '; end--) end[-1] = '\0';
    if (!strstr(text, good)) fail(what, text);
    printf("%s: %s\n", what, text);
}

static int parse_unit(const char *s, int *group, int *user) {
    int n = 0;

    if (sscanf(s, *s == '[' ? "[%3d,%3d]%n" : "%3d,%3d%n", group, user, &n) < 2) return 0;

    return n > 0 && !s[n] && *group >= 0 && *group <= 255 && *user >= 0 && *user <= 255;
}

static void show_progress(uint32_t done, uint32_t size) {
    static int last = -1;
    int percent = (int)((uint64_t)done * 100 / size);

    if (percent == last || !isatty(STDERR_FILENO)) return;
    last = percent;
    fprintf(stderr, "\r%d%%%s", percent, done == size ? "\r    \r" : "");
}

// The device checks everything, here only what cannot be a package at all
static uint32_t read_package(const char *name, uint8_t *data, size_t size) {
    FILE *f = fopen(name, "rb");
    size_t n;

    if (!f) fail(name, strerror(errno));
    n = fread(data, 1, size, f);
    fclose(f);
    if (n > PKG_MAX) fail(name, ERR_PKG_LONG);
    if (n < PKG_LENGTH_POS + 4 || memcmp(data, PKG_MARK, sizeof(PKG_MARK) - 1) != 0)
        fail(name, ERR_NOT_PKG);
    if (fit_get(data + PKG_LENGTH_POS) != n) fail(name, ERR_PKG_DAMAGED);

    return (uint32_t)n;
}

static void file_step(const char *name, uint8_t what, uint32_t number, const void *data, size_t len) {
    uint8_t req[MB_FILE_PDU] = { MB_FILE, what };
    uint8_t res[MB_PDU_MAX];
    int n;

    fit_put(req + 2, number);
    if (len) memcpy(req + MB_FILE_DATA, data, len);
    n = ask(req, MB_FILE_DATA + (int)len, res);
    if (n == ANSWER_CLOSED) fail(name, ERR_CLOSED);
    if (n == 2 && res[0] == (MB_FILE | MB_ERROR)) {
        if (res[1] == MB_FAILED) {              // the reason is in the console
            type_text("", 0, FREE_MS);
            check_reply(name);
        }
        fail(name, res[1] == MB_FAILED || res[1] == MB_BAD_VALUE ? ERR_NOT_WRITTEN
            : error_text(MB_FILE, res[1]));
    }
    if (n != MB_FILE_ANSWER || res[1] != what) fail(name, ERR_ANSWER);
}

static void send_file(const char *name, const uint8_t *data, uint32_t size) {
    uint32_t at, n;

    file_step(name, MB_FILE_START, 0, name, strlen(name));
    for (at = 0; at < size; at += n) {
        n = size - at < MB_FILE_PART ? size - at : MB_FILE_PART;
        file_step(name, MB_FILE_WRITE, at, data + at, n);
        show_progress(at + n, size);
    }
    file_step(name, MB_FILE_END, size, NULL, 0);
}

static void load(const char *name, int group, int user, int force) {
    static uint8_t data[PKG_MAX + 1];
    char line[64], unit[16];
    uint32_t size = read_package(name, data, sizeof(data));

    snprintf(unit, sizeof(unit), "[%d,%d]", group, user);
    snprintf(line, sizeof(line), "%s" PKG_NAME, unit);
    free_console();
    send_file(line, data, size);
    snprintf(line, sizeof(line), "%d %d [1,2]%s execute\n", group, user, force ? "force" : "install");
    run_command(unit, line, "is installed");
}

static void remove_unit(int group, int user) {
    char line[64], unit[16];

    snprintf(unit, sizeof(unit), "[%d,%d]", group, user);
    free_console();
    snprintf(line, sizeof(line), "%d %d [1,3]remove execute\n", group, user);
    run_command(unit, line, "file(s) deleted");
}

///////////////////////////////////////////////////////////////////////////////
// Registers

static int read_register(const char *what, int group, int user) {
    uint8_t req[MB_WRITE_SIZE] = { MB_READ, (uint8_t)group, (uint8_t)user, 0, 1 };
    uint8_t res[MB_PDU_MAX];
    int n = request(req, sizeof(req), res);

    if (n == ANSWER_CLOSED) fail(what, ERR_CLOSED);
    if (n != MB_READ_ANSWER || res[1] != 2) fail(what, ERR_ANSWER);

    return res[2] << 8 | res[3];
}

static int show_one(const char *what, int reg) {
    int first = read_register("version", 0, reg);
    int patch = read_register("version", 0, reg + 1);

    if (first == 0xFFFF) printf(MSG_NO_VERSION, what);
    else printf(MSG_VERSION, what, first >> 8, first & 0xFF, patch);

    return first << 16 | patch;
}

// Why the device has started, see HAL_START_ in vm_src/hal.h. The host does not know
static void show_start(int vm) {
    static const char * const reasons[] = {
        START_REASONS
    };
    int reason = read_register("version", 0, MB_REG_START);
    int failures, left;

    if (reason == 0 || reason > (int)(sizeof(reasons) / sizeof(reasons[0]))) return;
    failures = read_register("version", 0, MB_REG_FAILURES);
    printf(MSG_START, reasons[reason - 1], failures);
    if (read_register("version", 0, MB_REG_TASKS_OFF))
        printf(MSG_TASKS_OFF);
    if (vm < 0x00010005) return;
    left = read_register("version", 0, MB_REG_STACK);
    if (left) printf(MSG_STACK, left);
    else printf(MSG_STACK_UNKNOWN);
}

static void show_version(void) {
    int vm = show_one("vm", MB_REG_VERSION), service = 0;

    show_one("image", MB_REG_IMAGE);
    if (vm >= 0x00010002) show_start(vm);       // the older ones do not have these registers
    if (vm >= 0x00010008) service = read_register("version", 0, MB_REG_SERVICE);
    if (service == MB_SERVICE) printf(MSG_SERVICE);
    if (service == MB_SERVICE_JUMPER) printf(MSG_SERVICE_JUMPER);
    if (service == MB_SERVICE_OPEN) printf(MSG_SERVICE_OPEN);
}

static void write_register(const char *what, int group, int user, int value) {
    uint8_t req[MB_WRITE_SIZE] = {
        MB_WRITE, (uint8_t)group, (uint8_t)user, (uint8_t)(value >> 8), (uint8_t)value
    };
    uint8_t res[MB_PDU_MAX];
    int n = request(req, sizeof(req), res);

    if (n == ANSWER_CLOSED) fail(what, ERR_CLOSED);
    if (n != (int)sizeof(req) || memcmp(req, res, sizeof(req)) != 0) fail(what, ERR_ANSWER);
}

static int parse_value(const char *s) {
    char *end;
    long n = strtol(s, &end, 0);

    if (end == s || *end || n < -32768 || n > 65535) fail(s, ERR_VALUE);

    return (int)n;
}

///////////////////////////////////////////////////////////////////////////////
// image

// Returns the size of the flash for MB_IMAGE_START, else 0
static uint32_t image_step(uint8_t what, uint32_t number, const uint8_t *data, int len) {
    uint8_t req[MB_PDU_MAX] = { MB_IMAGE, what };
    uint8_t res[MB_PDU_MAX];
    int n, size = what == MB_IMAGE_START ? MB_IMAGE_DATA : MB_IMAGE_ANSWER;

    fit_put(req + MB_IMAGE_ANSWER, number);
    if (len) memcpy(req + MB_IMAGE_DATA, data, (size_t)len);
    n = request(req, MB_IMAGE_DATA + len, res);
    if (n == ANSWER_CLOSED) fail("image", ERR_CLOSED_REPEAT);
    if (n != size || res[1] != what) fail("image", ERR_ANSWER);

    return what == MB_IMAGE_START ? fit_get(res + MB_IMAGE_ANSWER) : 0;
}

// The device starts after its answer. If the answer is lost, the VM works already and does not know
// MB_IMAGE: then the image is complete, its magic number has been confirmed before
static void end_image(void) {
    static const uint8_t req[] = { MB_IMAGE, MB_IMAGE_END };
    uint8_t res[MB_PDU_MAX];
    char text[16];
    int n = ask(req, sizeof(req), res);

    if (n == ANSWER_CLOSED) fail("image", ERR_CLOSED_REPEAT);
    if (res[0] == (MB_IMAGE | MB_ERROR) && res[1] != MB_BAD_FUNCTION) {
        snprintf(text, sizeof(text), MSG_ADDRESS, address);
        fail(text, error_text(MB_IMAGE, res[1]));
    }
}

// A VM that works restarts into its bootstrap. Returns the size of the flash
static uint32_t start_bootstrap(char *where, uint32_t size) {
    uint8_t req[MB_IMAGE_DATA] = { MB_IMAGE, MB_IMAGE_START };
    uint8_t res[MB_PDU_MAX];
    int64_t end;
    int n;

    fit_put(req + MB_IMAGE_ANSWER, size);
    n = ask(req, sizeof(req), res);
    if (n > 0 && res[0] == (MB_IMAGE | MB_ERROR) && res[1] == MB_BAD_FUNCTION) {
        write_register("image", MB_REG_RESET >> 8, MB_REG_RESET & 0xFF, MB_BOOT_KEY);
        close(sock);
        open_connection(where);
        end = now_ms() + FREE_MS;
        do {
            poll(NULL, 0, BUSY_MS);
            n = ask(req, sizeof(req), res);
        } while (n > 0 && res[0] == (MB_IMAGE | MB_ERROR) && res[1] == MB_BAD_FUNCTION && now_ms() < end);
    }
    if (n == ANSWER_CLOSED) fail("image", ERR_CLOSED_REPEAT);

    return image_step(MB_IMAGE_START, size, NULL, 0);   // once more, it does no harm and shows the error
}

static uint8_t *read_image(const char *name, uint32_t *size) {
    static uint8_t data[IMG_MAX + 1];
    FILE *f = fopen(name, "rb");
    size_t n;

    if (!f) fail(name, strerror(errno));
    n = fread(data, 1, sizeof(data), f);
    fclose(f);
    if (n < IMG_SECTOR || fit_get(data + IMG_MAGIC_POS) != IMG_MAGIC) fail(name, ERR_NOT_IMAGE);
    if (!VERSION_FITS(fit_get(data + IMG_VERSION_POS), FLASH_VERSION))
        fail(name, ERR_IMAGE_VERSION);
    *size = fit_get(data + IMG_SIZE_POS);
    if (n != *size || n % IMG_SECTOR) fail(name, ERR_IMAGE_SIZE);

    return data;
}

static void write_part(const uint8_t *data, uint32_t addr, int len) {

    if (!fit_is_blank(data + addr, len)) image_step(MB_IMAGE_WRITE, addr, data + addr, len);
}

// The magic number goes last: without it the device stays in the bootstrap
static void send_image(const char *name, char *where, uint8_t *data, uint32_t size) {
    const char *error;
    uint32_t addr;
    int pages = 0;

    addr = start_bootstrap(where, size);
    if (addr < size || addr > IMG_MAX) fail("image", ERR_ANSWER);
    error = fit_image(data, size, addr);
    if (error) {
        end_image();                            // nothing is changed, the old image goes on
        fail(name, error);
    }
    size = addr;
    for (addr = 0; addr < size; addr += IMG_PAGE)
        if (!fit_is_blank(data + addr, IMG_PAGE)) pages++;
    for (addr = 0; addr < size; addr += IMG_SECTOR) {
        image_step(MB_IMAGE_ERASE, addr, NULL, 0);
        show_progress(addr, size);
    }
    for (addr = IMG_SECTOR; addr < size; addr += IMG_PART) write_part(data, addr, IMG_PART);

    fit_put(data + IMG_MAGIC_POS, 0xFFFFFFFFU);
    for (addr = 0; addr < IMG_SECTOR; addr += IMG_PART) write_part(data, addr, IMG_PART);
    fit_put(data + IMG_MAGIC_POS, IMG_MAGIC);
    write_part(data, IMG_MAGIC_POS, 4);
    end_image();
    show_progress(size, size);
    printf(MSG_IMAGE_DONE, name, pages,
        (unsigned)(size / (1024 * 1024)), (unsigned)fit_get(data + IMG_DIR_POS));
}

///////////////////////////////////////////////////////////////////////////////
// bye

static void bye(void) {

    write_register("bye", MB_REG_RESET >> 8, MB_REG_RESET & 0xFF, MB_RESET_KEY);
}

///////////////////////////////////////////////////////////////////////////////

typedef struct {
    const char *name;
    int         count;                          // of arguments with the name
    int         unit;                           // which of them is the unit, 0 = none
} command_t;

static const command_t commands[] = {
    { "term", 1, 0 }, { "bye", 1, 0 }, { "version", 1, 0 }, { "load", 3, 2 }, { "remove", 2, 1 },
    { "get", 2, 1 }, { "set", 3, 1 }, { "image", 2, 0 },
    { "scan", 1, 0 }, { "address", 2, 0 }, { "address", 3, 0 }, { "service", 2, 0 }
};
#define COMMANDS    ((int)(sizeof(commands) / sizeof(commands[0])))

int main(int argc, char *argv[]) {
    static char default_where[] = DEFAULT_HOST ":" DEFAULT_PORT;
    char *where = default_where;
    char **args;
    int opt, i, count, force = 0, value = 0, group = 0, user = 0;
    const char *command;
    uint8_t *data = NULL;
    uint32_t size = 0;

    while ((opt = getopt(argc, argv, "+hc:a:k:")) != -1) {
        switch (opt) {
            case 'h':
                printf(MSG_HELP, argv[0]);
                return EXIT_SUCCESS;
            case 'c':
                where = optarg;
                break;
            case 'a':
                address = parse_address(optarg);
                break;
            case 'k':
                parse_key(optarg);
                break;
            default:
                fprintf(stderr, MSG_USAGE, argv[0]);
                return EXIT_FAILURE;
        }
    }
    if (!has_key && getenv(KEY_ENV)) parse_key(getenv(KEY_ENV));
    count = argc - optind;
    args = argv + optind;
    command = count ? args[0] : "";
    if (count > 1 && strcmp(command, "load") == 0 && strcmp(args[1], "-F") == 0) {
        force = 1;
        count--;
        args++;
    }
    for (i = 0; i < COMMANDS && (count != commands[i].count || strcmp(command, commands[i].name) != 0); i++);
    if (i == COMMANDS) {
        fprintf(stderr, MSG_USAGE, argv[0]);
        return EXIT_FAILURE;
    }
    if (commands[i].unit && !parse_unit(args[commands[i].unit], &group, &user))
        fail(args[commands[i].unit], ERR_UNIT);
    if (strcmp(command, "set") == 0) value = parse_value(args[2]);
    if (strcmp(command, "address") == 0) value = parse_address(args[count - 1]);
    if (strcmp(command, "service") == 0 && strcmp(args[1], "on") != 0 && strcmp(args[1], "off") != 0)
        fail(args[1], ERR_ON_OFF);
    if (strcmp(command, "image") == 0) data = read_image(args[1], &size);

    open_connection(where);
    if (strcmp(command, "load") == 0) load(args[1], group, user, force);
    else if (strcmp(command, "remove") == 0) remove_unit(group, user);
    else if (strcmp(command, "get") == 0) printf("%d\n", read_register("get", group, user));
    else if (strcmp(command, "set") == 0) write_register("set", group, user, value);
    else if (strcmp(command, "image") == 0) send_image(args[1], where, data, size);
    else if (strcmp(command, "version") == 0) show_version();
    else if (strcmp(command, "scan") == 0) scan();
    else if (strcmp(command, "address") == 0) set_address(count == 3 ? args[1] : NULL, (uint8_t)value);
    else if (strcmp(command, "service") == 0) strcmp(args[1], "on") == 0 ? service_on() : service_off();
    else if (strcmp(command, "bye") == 0) bye();
    else term();
    if (strcmp(command, "bye") != 0) close_board();
    close(sock);

    return EXIT_SUCCESS;
}
