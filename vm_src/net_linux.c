// net_linux.c - Modbus TCP for the VM of the host. A thread takes the requests, as the
// interrupts do on the chip, so the console works while a word runs.
#define _GNU_SOURCE                             // fopencookie()
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "vm.h"
#include "hal.h"
#include "modbus.h"
#include "net_linux.h"
#include "vm_messages.h"

#define MAX_CLIENTS         4
#define CHECK_MS            50                  // is the master still there?
#define SEND_MS             1000                // a client that does not read is dropped
#define IDLE_MS             10000               // its place is for a new one, if there is no other
#define REG_MS              500                 // the VM must answer in this time
#define RESTART_ENV         "FORTH_VM_SOCKET"   // listener for the program after net_restart()
#define KEY_ENV             "FORTH_VM_KEY"      // of a board in service

// Header of Modbus TCP: transaction 2, protocol 2, length 2, address 1. The length counts
// the bytes after itself
#define MBAP_SIZE           7
#define MBAP_LENGTH         4
#define MBAP_ADDRESS        6
#define FRAME_MAX           (MBAP_SIZE + MB_PDU_MAX)

typedef struct {
    int     fd;                                 // -1: free
    int     len;
    uint32_t last_ms;                           // of the last data
    uint8_t buf[FRAME_MAX];
} client_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;    // for everything of modbus.c
static pthread_cond_t  changed;                 // a request, or an answer of the VM
static int             got_break;
static int             listener = -1;
static uint8_t         device = 1;              // Modbus address
static uint8_t         own_id[MB_ID_SIZE];
static int             restarted;
static int             service;
static uint32_t        board_key[MB_KEY_SIZE / 4];
static client_t        clients[MAX_CLIENTS];

// The lock is taken, others may have it while this function waits
static void wait_change(int ms) {
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    ts.tv_sec += ms / 1000;
    ts.tv_nsec += (long)(ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_nsec -= 1000000000L;
        ts.tv_sec++;
    }
    pthread_cond_timedwait(&changed, &lock, &ts);
}

///////////////////////////////////////////////////////////////////////////////
// The thread of the server

static int send_all(int fd, const uint8_t *data, int len) {
    ssize_t n;

    while (len > 0) {
        n = send(fd, data, (size_t)len, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return 0;
        data += n;
        len -= (int)n;
    }
    return 1;
}

// The VM gives the answer. All the others wait too, as on a real RS485
static int wait_register(uint8_t *pdu) {
    uint32_t start = hal_ms(), passed;
    int len;

    pthread_cond_broadcast(&changed);
    while ((len = mb_answer(pdu)) == 0) {
        passed = hal_ms() - start;
        if (passed >= REG_MS) return mb_late(pdu);
        wait_change(REG_MS - (int)passed);
    }
    return len;
}

// All complete frames of the buffer. Returns 0 to close the connection
static int answer(client_t *c) {
    uint8_t frame[FRAME_MAX];
    int size, len, sent, reset = 0;

    while (c->len >= MBAP_SIZE) {
        size = MBAP_LENGTH + 2 + (c->buf[MBAP_LENGTH] << 8 | c->buf[MBAP_LENGTH + 1]);
        if (c->buf[2] || c->buf[3] || size <= MBAP_SIZE || size > FRAME_MAX) return 0;
        if (c->len < size) break;
        memcpy(frame, c->buf, (size_t)size);
        c->len -= size;
        memmove(c->buf, c->buf + size, (size_t)c->len);

        // A gateway to RS485 gives the same error when nobody answers. MB_PULSE has no frame,
        // here it is the begin of the request, see tests/rtu_bridge.py
        if (frame[MBAP_ADDRESS] == MB_ANY) {
            pthread_mutex_lock(&lock);
            len = mb_any(frame + MBAP_SIZE, size - MBAP_SIZE);
            pthread_mutex_unlock(&lock);
            if (len == MB_PULSE) len = 2;
            else if (len == 0) len = mb_error(frame + MBAP_SIZE, MB_NO_DEVICE);
        } else if (frame[MBAP_ADDRESS] != device) {
            len = mb_error(frame + MBAP_SIZE, MB_NO_DEVICE);
        } else {
            pthread_mutex_lock(&lock);
            len = mb_request(frame + MBAP_SIZE, size - MBAP_SIZE);
            if (len == 0) len = wait_register(frame + MBAP_SIZE);
            if (vm_break) got_break = 1;
            reset = mb_reset();
            pthread_cond_broadcast(&changed);
            pthread_mutex_unlock(&lock);
        }
        frame[MBAP_LENGTH] = (uint8_t)((len + 1) >> 8);
        frame[MBAP_LENGTH + 1] = (uint8_t)(len + 1);
        sent = send_all(c->fd, frame, MBAP_SIZE + len);
        if (reset) hal_reset(reset == MB_RESET_BOOT);
        if (!sent) return 0;
    }
    return 1;
}

static void accept_client(void) {
    struct timeval limit = { SEND_MS / 1000, SEND_MS % 1000 * 1000 };
    int i, k, on = 1, fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
    uint32_t now = hal_ms();

    if (fd < 0) return;
    for (i = 0; i < MAX_CLIENTS && clients[i].fd >= 0; i++);
    if (i == MAX_CLIENTS) {                     // instead of the one that is silent longest
        for (i = 0, k = 1; k < MAX_CLIENTS; k++)
            if (now - clients[k].last_ms > now - clients[i].last_ms) i = k;
        if (now - clients[i].last_ms < IDLE_MS) {
            close(fd);
            return;
        }
        close(clients[i].fd);
    }
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
    clients[i].last_ms = now;
    clients[i].fd = fd;
    clients[i].len = 0;
}

static void *server(void *arg) {
    struct pollfd pfd[MAX_CLIENTS + 1];
    client_t *c;
    ssize_t n;
    int i;

    (void)arg;
    for (;;) {
        for (i = 0; i < MAX_CLIENTS; i++) {
            pfd[i].fd = clients[i].fd;          // poll() skips -1
            pfd[i].events = POLLIN;
            pfd[i].revents = 0;
        }
        pfd[MAX_CLIENTS].fd = listener;
        pfd[MAX_CLIENTS].events = POLLIN;
        pfd[MAX_CLIENTS].revents = 0;
        if (poll(pfd, MAX_CLIENTS + 1, -1) < 0) continue;

        for (i = 0; i < MAX_CLIENTS; i++) {
            if (!pfd[i].revents) continue;
            c = &clients[i];
            n = recv(c->fd, c->buf + c->len, sizeof(c->buf) - (size_t)c->len, 0);
            if (n < 0 && errno == EINTR) continue;
            if (n > 0) c->len += (int)n;
            c->last_ms = hal_ms();
            if (n <= 0 || !answer(c)) {
                close(c->fd);
                c->fd = -1;
            }
        }
        if (pfd[MAX_CLIENTS].revents) accept_client();
    }
    return NULL;
}

///////////////////////////////////////////////////////////////////////////////
// The side of the VM

int net_key_ready(void) {
    int n;

    pthread_mutex_lock(&lock);
    n = term_keys();
    pthread_mutex_unlock(&lock);

    return n > 0;
}

int net_key(int timeout_ms) {
    uint32_t start = hal_ms(), passed = 0;
    int c;

    pthread_mutex_lock(&lock);
    while ((c = term_get()) < 0 && !got_break && !mb_waits()) {
        if (timeout_ms != HAL_FOREVER) {
            passed = hal_ms() - start;
            if (passed >= (uint32_t)timeout_ms) break;
        }
        term_wait(1);
        wait_change(timeout_ms == HAL_FOREVER ? 1000 : timeout_ms - (int)passed);
        term_wait(0);
    }
    got_break = 0;
    pthread_mutex_unlock(&lock);

    return c < 0 ? HAL_NO_KEY : c;
}

int net_human(void) {
    int res;

    pthread_mutex_lock(&lock);
    res = term_human();
    pthread_mutex_unlock(&lock);

    return res;
}

int net_room(int n) {
    int res;

    fflush(stdout);
    pthread_mutex_lock(&lock);
    res = term_room(n);
    pthread_mutex_unlock(&lock);

    return res;
}

int net_redraw(void) {
    int res;

    pthread_mutex_lock(&lock);
    res = term_redraw();
    pthread_mutex_unlock(&lock);

    return res;
}

int net_reg_take(mb_reg_t *r) {
    int res;

    pthread_mutex_lock(&lock);
    res = mb_take(r);
    pthread_mutex_unlock(&lock);

    return res;
}

void net_reg_done(uint8_t code, uint16_t value) {

    pthread_mutex_lock(&lock);
    mb_done(code, value);
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&lock);
}

// stdout comes here
static ssize_t net_write(void *cookie, const char *buf, size_t len) {
    size_t i;

    (void)cookie;
    pthread_mutex_lock(&lock);
    for (i = 0; i < len; i++)
        while (!term_put((uint8_t)buf[i])) wait_change(CHECK_MS);
    pthread_mutex_unlock(&lock);

    return (ssize_t)len;
}

// The master must see the last words before the process ends
static void net_finish(void) {

    fflush(stdout);
    pthread_mutex_lock(&lock);
    while (term_unread()) wait_change(CHECK_MS);
    pthread_mutex_unlock(&lock);
}

///////////////////////////////////////////////////////////////////////////////

static int parse_where(const char *where, struct sockaddr_in *sa) {
    const char *colon = strrchr(where, ':');
    const char *port = colon ? colon + 1 : where;
    char ip[INET_ADDRSTRLEN] = "127.0.0.1";
    char *end;
    long n;

    if (colon) {
        if ((size_t)(colon - where) >= sizeof(ip)) return 0;
        memcpy(ip, where, (size_t)(colon - where));
        ip[colon - where] = '\0';
    }
    n = strtol(port, &end, 10);
    if (end == port || *end || n < 0 || n > 65535) return 0;
    memset(sa, 0, sizeof(*sa));
    sa->sin_family = AF_INET;
    sa->sin_port = htons((uint16_t)n);

    return inet_pton(AF_INET, ip, &sa->sin_addr) == 1;
}

static int parse_uuid(const char *text) {
    int i, n;

    if (strlen(text) != MB_ID_SIZE * 2 || strspn(text, "0123456789abcdefABCDEF") != MB_ID_SIZE * 2)
        return 0;
    for (i = 0; i < MB_ID_SIZE; i++) {
        n = 0;
        sscanf(text + i * 2, "%2x", (unsigned *)&n);
        own_id[i] = (uint8_t)n;
    }
    return 1;
}

uint8_t hal_uuid(int i) {

    return own_id[i];
}

uint8_t hal_address(void) {

    return device;
}

int hal_set_address(uint8_t address) {

    device = address;

    return 0;
}

const uint32_t *hal_board_key(void) {

    return service ? board_key : NULL;
}

int hal_set_board_key(const uint32_t *key) {

    service = key != NULL;
    if (key) memcpy(board_key, key, sizeof(board_key));

    return 0;
}

volatile uint32_t *hal_seed(void) {
    static uint32_t seed[2];

    if (seed[0] == 0 && getrandom(seed, sizeof(seed), 0) != sizeof(seed)) exit(EXIT_FAILURE);

    return seed;
}

uint32_t hal_noise(void) {

    return hal_ms();
}

int net_active(void) {

    return listener >= 0;
}

int net_restarted(void) {

    return restarted;
}

void net_restart(char **argv) {
    char text[16], key[MB_KEY_SIZE * 2 + 1];

    snprintf(text, sizeof(text), "%d", listener);
    snprintf(key, sizeof(key), "%08x%08x%08x%08x", board_key[0], board_key[1], board_key[2], board_key[3]);
    if (service && setenv(KEY_ENV, key, 1) != 0) return;
    if (setenv(RESTART_ENV, text, 1) == 0) execv("/proc/self/exe", argv);
}

// The socket of the program before net_restart(), -1: there was none
static int old_socket(void) {
    const char *text = getenv(RESTART_ENV);
    int fd = text ? atoi(text) : -1;

    text = getenv(KEY_ENV);
    if (text) service = sscanf(text, "%8x%8x%8x%8x", board_key, board_key + 1, board_key + 2, board_key + 3) == 4;
    unsetenv(KEY_ENV);
    unsetenv(RESTART_ENV);
    restarted = fd >= 0;

    return fd;
}

int net_start(const char *where, int address, const char *uuid) {
    cookie_io_functions_t io = { .write = net_write };
    struct sockaddr_in sa;
    socklen_t len = sizeof(sa);
    pthread_condattr_t attr;
    pthread_t thread;
    char ip[INET_ADDRSTRLEN];
    FILE *f;
    int i, fd, on = 1;

    if (!parse_where(where, &sa)) {
        fprintf(stderr, ERR_NET_WHERE, where);
        return -1;
    }
    if (uuid && !parse_uuid(uuid)) {
        fprintf(stderr, ERR_NET_UUID, uuid);
        return -1;
    }
    fd = old_socket();
    if (fd < 0) fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        fprintf(stderr, ERR_NET_START, where, strerror(errno));
        return -1;
    }
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    if ((!restarted && (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(fd, MAX_CLIENTS) != 0))
        || getsockname(fd, (struct sockaddr *)&sa, &len) != 0) {
        fprintf(stderr, ERR_NET_START, where, strerror(errno));
        close(fd);
        return -1;
    }

    for (i = 0; i < MAX_CLIENTS; i++) clients[i].fd = -1;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&changed, &attr);
    f = fopencookie(NULL, "w", io);
    if (!f) {
        fprintf(stderr, ERR_NET_START, where, strerror(errno));
        close(fd);
        return -1;
    }
    setvbuf(f, NULL, _IOLBF, BUFSIZ);
    device = (uint8_t)address;
    listener = fd;
    i = pthread_create(&thread, NULL, server, NULL);
    if (i != 0) {
        fprintf(stderr, ERR_NET_START, where, strerror(i));
        return -1;
    }
    pthread_detach(thread);
    stdout = f;
    atexit(net_finish);
    inet_ntop(AF_INET, &sa.sin_addr, ip, sizeof(ip));
    fprintf(stderr, MSG_NET_START, ip, ntohs(sa.sin_port), address);

    return 0;
}
