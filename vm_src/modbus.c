// modbus.c - see modbus.h
#include "vm.h"
#include "hal.h"
#include "modbus.h"
#include "bootstrap.h"
#include "config.h"
#include "mac.h"

#include <string.h>

// Powers of two
#define TERM_OUT            128
#define TERM_IN             64

#define TERM_GONE_MS        2000                // no requests for so long: nobody reads

static VM_LOCAL uint8_t  out[TERM_OUT];
static VM_LOCAL uint8_t  in[TERM_IN];
static VM_LOCAL uint32_t last_ms;                        // of the last request
static VM_LOCAL uint8_t  out_pos, out_count;
static VM_LOCAL uint8_t  in_pos, in_count;
static VM_LOCAL uint8_t  sent;                           // the oldest bytes of out, not confirmed
static VM_LOCAL uint8_t  taken;                          // keys of the last request
static VM_LOCAL uint8_t  number;                         // of the last request
static VM_LOCAL uint8_t  waiting;
static VM_LOCAL uint8_t  master;                         // somebody reads the text
static VM_LOCAL uint8_t  reset;
static VM_LOCAL uint8_t  redraw;
static VM_LOCAL uint8_t  human;                          // the master has sent MB_TERM_REDRAW
static VM_LOCAL uint8_t  muted;                          // for MB_NODE_FIND
static VM_LOCAL uint8_t  asked;                          // the number of MB_KEY_ASK is not used yet
static VM_LOCAL uint8_t  opened;                         // by the key
static VM_LOCAL uint32_t open_ms;                        // the last request that needs it

#define REG_FREE            0
#define REG_WAITS           1                   // for the VM
#define REG_RUNS            2
#define REG_LATE            3                   // runs, nobody waits for the answer
#define REG_DONE            4

static VM_LOCAL mb_reg_t reg;
static VM_LOCAL uint8_t  reg_state, reg_code;
static VM_LOCAL const uint8_t *file_pdu;
static VM_LOCAL uint8_t  file_size;

int mb_error(uint8_t *pdu, uint8_t code) {

    pdu[0] |= MB_ERROR;
    pdu[1] = code;

    return 2;
}

int mb_locked(void) {

    if (opened && hal_ms() - open_ms > MB_OPEN_MS) opened = 0;

    return hal_board_key() && !hal_jumper() && !opened;
}

static int service_state(void) {
    int locked = mb_locked();

    if (!hal_board_key()) return MB_SERVICE_NONE;
    if (hal_jumper()) return MB_SERVICE_JUMPER;

    return locked ? MB_SERVICE : MB_SERVICE_OPEN;
}

// For the requests that need the key
static int is_refused(void) {

    if (mb_locked()) return 1;
    open_ms = hal_ms();

    return 0;
}

static int put_key(uint8_t c) {

    if (boot_active()) return 1;                // nobody reads the keys
    if (c == MB_TERM_BREAK) {                   // the keys before it are lost
        in_count = 0;
        waiting = 0;                            // not idle until the VM has seen it
        vm_break_request();
        return 1;
    }
    if (c == MB_TERM_REDRAW) {
        redraw = 1;
        human = 1;
        return 1;
    }
    if (in_count == TERM_IN) return 0;
    in[(in_pos + in_count) % TERM_IN] = c;
    in_count++;

    return 1;
}

static int terminal(uint8_t *pdu, int len) {
    int i, keys = len - MB_TERM_REQUEST;

    if (keys < 0 || pdu[1] != len - 2 || (pdu[2] == 0 && keys)) return mb_error(pdu, MB_BAD_VALUE);
    master = 1;
    last_ms = hal_ms();

    if (pdu[2] == 0) {
        taken = 0;                              // a new client
        human = 0;
        sent = out_count;
    } else if (pdu[2] != number) {
        out_pos = (uint8_t)((out_pos + sent) % TERM_OUT);
        out_count = (uint8_t)(out_count - sent);
        sent = out_count;
        for (taken = 0; taken < keys && put_key(pdu[MB_TERM_REQUEST + taken]); taken++);
    }
    number = pdu[2];

    pdu[1] = (uint8_t)(MB_TERM_ANSWER - 2 + sent);
    pdu[3] = taken;
    pdu[4] = (waiting || boot_active()) && in_count == 0 && sent == out_count ? MB_TERM_IDLE : 0;
    for (i = 0; i < sent; i++) pdu[MB_TERM_ANSWER + i] = out[(out_pos + i) % TERM_OUT];

    return MB_TERM_ANSWER + sent;
}

// Units that have no registers: [0,0], [0,1], [*,*]
static int is_closed(uint16_t number) {

    return number <= 1 || number == 0xFFFF;
}

static int ask_vm(uint8_t *pdu, uint16_t value) {
    uint16_t number = (uint16_t)(pdu[1] << 8 | pdu[2]);

    if (is_closed(number) || boot_active()) return mb_error(pdu, MB_BAD_ADDRESS);
    if (reg_state != REG_FREE) return mb_error(pdu, MB_BUSY);
    reg.number = number;
    reg.value = value;
    reg.write = pdu[0] == MB_WRITE;
    reg.file = 0;
    reg_state = REG_WAITS;

    return 0;
}

// These work even while a word hangs
static uint16_t system_register(uint8_t n) {

    switch (n) {
        case MB_REG_VERSION:        return (uint16_t)(VM_VERSION >> 16);
        case MB_REG_VERSION + 1:    return (uint16_t)VM_VERSION;
        case MB_REG_IMAGE:          return (uint16_t)(fs_boot_version() >> 16);
        case MB_REG_IMAGE + 1:      return (uint16_t)fs_boot_version();
        case MB_REG_START:          return hal_start_reason();
        case MB_REG_FAILURES:       return hal_failures();
        case MB_REG_TASKS_OFF:      return (uint16_t)hal_tasks_off();
        case MB_REG_STACK:          return hal_stack_free();
        default:                    return (uint16_t)service_state();
    }
}

static int read_register(uint8_t *pdu, int len) {
    uint16_t value;

    if (len != MB_WRITE_SIZE || pdu[3] != 0 || pdu[4] != 1) return mb_error(pdu, MB_BAD_VALUE);
    if (pdu[1] == 0 && pdu[2] <= MB_REG_SERVICE) {
        value = system_register(pdu[2]);
        pdu[1] = 2;
        pdu[2] = (uint8_t)(value >> 8);
        pdu[3] = (uint8_t)value;
        return MB_READ_ANSWER;
    }

    return ask_vm(pdu, 0);
}

static int write_register(uint8_t *pdu, int len) {
    int value;

    if (len != MB_WRITE_SIZE) return mb_error(pdu, MB_BAD_VALUE);
    value = pdu[3] << 8 | pdu[4];
    if ((pdu[1] << 8 | pdu[2]) != MB_REG_RESET) return ask_vm(pdu, (uint16_t)value);
    if (value == MB_BOOT_KEY && is_refused()) return mb_error(pdu, MB_LOCKED);
    if (value == MB_RESET_KEY) reset = 1;
    else if (value == MB_BOOT_KEY && hal_has_boot()) reset = MB_RESET_BOOT;
    else return mb_error(pdu, MB_BAD_VALUE);

    return len;
}

static int ask_file(uint8_t *pdu, int len) {

    if (boot_active()) return mb_error(pdu, MB_BAD_FUNCTION);
    if (len < MB_FILE_DATA || len > MB_FILE_PDU) return mb_error(pdu, MB_BAD_VALUE);
    if (reg_state != REG_FREE) return mb_error(pdu, MB_BUSY);
    reg.file = 1;
    file_pdu = pdu;
    file_size = (uint8_t)len;
    reg_state = REG_WAITS;

    return 0;
}

///////////////////////////////////////////////////////////////////////////////
// In service, see MB_KEY

// Every number is the code of the one before it and of the time, so nobody can foresee it
static int key_ask(uint8_t *pdu) {
    const uint32_t *key = hal_board_key();
    volatile uint32_t *number = hal_seed();
    uint32_t v[4];

    pdu[2] = (uint8_t)service_state();
    memset(pdu + MB_KEY_NUMBER, 0, MB_KEY_PART);
    if (key) {
        v[0] = number[0];
        v[1] = number[1];
        v[2] = hal_noise();
        v[3] = MB_KEY_NEXT;
        mac(key, v);
        number[0] = v[0];
        number[1] = v[1];
        memcpy(pdu + MB_KEY_NUMBER, v, MB_KEY_PART);
        asked = 1;
    }
    return MB_KEY_NUMBER + MB_KEY_PART;
}

static int key_open(uint8_t *pdu) {
    const uint32_t *key = hal_board_key();
    uint32_t v[4] = { 0, 0, 0, MB_KEY_CODE };

    if (!key || !asked) return mb_error(pdu, MB_BAD_KEY);
    asked = 0;
    v[0] = hal_seed()[0];
    v[1] = hal_seed()[1];
    mac(key, v);
    if (memcmp(pdu + MB_KEY_ANSWER, v, MB_KEY_PART) != 0) return mb_error(pdu, MB_BAD_KEY);
    opened = 1;
    open_ms = hal_ms();

    return MB_KEY_ANSWER;
}

static int key_change(uint8_t *pdu, const uint32_t *key) {

    if (hal_board_key() && !hal_jumper()) return mb_error(pdu, MB_LOCKED);
    opened = 0;
    asked = 0;
    if (hal_set_board_key(key) != 0) return mb_error(pdu, MB_FAILED);

    return MB_KEY_ANSWER;
}

static int key_request(uint8_t *pdu, int len) {
    uint32_t key[MB_KEY_SIZE / 4];

    if (len == MB_KEY_ANSWER + MB_KEY_PART && pdu[1] == MB_KEY_OPEN) return key_open(pdu);
    if (len == MB_KEY_ANSWER + MB_KEY_SIZE && pdu[1] == MB_KEY_ON) {
        memcpy(key, pdu + MB_KEY_ANSWER, MB_KEY_SIZE);
        return key_change(pdu, key);
    }
    if (len != MB_KEY_ANSWER) return mb_error(pdu, MB_BAD_VALUE);
    if (pdu[1] == MB_KEY_ASK) return key_ask(pdu);
    if (pdu[1] == MB_KEY_OFF) return key_change(pdu, NULL);
    if (pdu[1] != MB_KEY_CLOSE) return mb_error(pdu, MB_BAD_VALUE);
    opened = 0;

    return MB_KEY_ANSWER;
}

///////////////////////////////////////////////////////////////////////////////
// Search and addresses

static int has_prefix(const uint8_t *id, int bits) {
    int i;

    if (bits > MB_ID_SIZE * 8) return 0;
    for (i = 0; i < bits; i++)
        if ((id[i / 8] ^ hal_uuid(i / 8)) & (0x80 >> i % 8)) return 0;

    return 1;
}

// 0: it is for another board
static int node(uint8_t *pdu, int len) {

    if (len < MB_NODE_SIZE || !has_prefix(pdu + MB_NODE_ID, MB_ID_SIZE * 8)) return 0;
    if (pdu[1] == MB_NODE_MUTE && len == MB_NODE_SIZE) {
        muted = 1;
        pdu[2] = hal_address();
        return MB_NODE_ANSWER;
    }
    if (pdu[1] != MB_NODE_ADDRESS || len != MB_NODE_SIZE + 1) return 0;
    pdu[2] = pdu[MB_NODE_SIZE];
    if (pdu[2] < 1 || pdu[2] > MB_ADDRESS_MAX) return mb_error(pdu, MB_BAD_VALUE);
    if (is_refused()) return mb_error(pdu, MB_LOCKED);
    if (hal_set_address(pdu[2]) != 0) return mb_error(pdu, MB_FAILED);

    return MB_NODE_ANSWER;
}

static int ask_node(uint8_t *pdu, int len) {
    int i;

    if (len == 2 && pdu[1] == MB_NODE_WHO) {
        for (i = 0; i < MB_ID_SIZE; i++) pdu[MB_NODE_ID + i] = hal_uuid(i);
        return MB_NODE_SIZE;
    }
    len = node(pdu, len);

    return len ? len : mb_error(pdu, MB_BAD_VALUE);
}

int mb_any(uint8_t *pdu, int len) {

    if (len < 2 || pdu[0] != MB_NODE) return 0;
    if (pdu[1] == MB_NODE_WAKE) muted = 0;
    if (pdu[1] == MB_NODE_FIND && len == MB_NODE_SIZE + 1)
        return !muted && has_prefix(pdu + MB_NODE_ID, pdu[MB_NODE_SIZE]) ? MB_PULSE : 0;

    return node(pdu, len);
}

///////////////////////////////////////////////////////////////////////////////

int mb_reset(void) {

    return reset;
}

int mb_request(uint8_t *pdu, int len) {

    if (len < 1) return mb_error(pdu, MB_BAD_FUNCTION);
    if ((pdu[0] == MB_TERMINAL || pdu[0] == MB_IMAGE || pdu[0] == MB_FILE) && is_refused())
        return mb_error(pdu, MB_LOCKED);
    if (pdu[0] == MB_TERMINAL) return terminal(pdu, len);
    if (pdu[0] == MB_READ) return read_register(pdu, len);
    if (pdu[0] == MB_WRITE) return write_register(pdu, len);
    if (pdu[0] == MB_IMAGE) return boot_request(pdu, len);
    if (pdu[0] == MB_FILE) return ask_file(pdu, len);
    if (pdu[0] == MB_NODE) return ask_node(pdu, len);
    if (pdu[0] == MB_KEY) return key_request(pdu, len);

    return mb_error(pdu, MB_BAD_FUNCTION);
}

///////////////////////////////////////////////////////////////////////////////
// The answer of a register

int mb_answer(uint8_t *pdu) {

    if (reg_state != REG_DONE) return 0;
    reg_state = REG_FREE;
    if (reg_code) return mb_error(pdu, reg_code);
    if (pdu[0] == MB_WRITE) return MB_WRITE_SIZE;   // the same as the request
    if (pdu[0] == MB_FILE) return MB_FILE_ANSWER;
    pdu[1] = 2;
    pdu[2] = (uint8_t)(reg.value >> 8);
    pdu[3] = (uint8_t)reg.value;

    return MB_READ_ANSWER;
}

int mb_late(uint8_t *pdu) {

    reg_state = reg_state == REG_RUNS ? REG_LATE : REG_FREE;

    return mb_error(pdu, MB_BUSY);
}

///////////////////////////////////////////////////////////////////////////////
// The side of the VM

int mb_waits(void) {

    return reg_state == REG_WAITS || redraw;
}

int mb_take(mb_reg_t *r) {

    if (reg_state != REG_WAITS) return 0;
    *r = reg;
    reg_state = REG_RUNS;

    return 1;
}

int mb_file(uint8_t *pdu, int size) {

    memcpy(pdu, file_pdu, (size_t)(file_size < size ? file_size : size));

    return file_size;
}

void mb_done(uint8_t code, uint16_t value) {

    reg.value = value;
    reg_code = code;
    reg_state = reg_state == REG_RUNS ? REG_DONE : REG_FREE;
}

static int master_reads(void) {

    if (master && hal_ms() - last_ms > TERM_GONE_MS) master = 0;

    return master;
}

// Without a master the oldest text is lost, so the words do not stop
int term_put(uint8_t c) {

    if (out_count == TERM_OUT) {
        if (master_reads()) return 0;
        out_pos = (uint8_t)((out_pos + 1) % TERM_OUT);
        out_count--;
        if (sent) sent--;
    }
    out[(out_pos + out_count) % TERM_OUT] = c;
    out_count++;

    return 1;
}

int term_get(void) {
    uint8_t c;

    if (in_count == 0) return -1;
    c = in[in_pos];
    in_pos = (uint8_t)((in_pos + 1) % TERM_IN);
    in_count--;

    return c;
}

int term_keys(void) {

    return in_count;
}

int term_unread(void) {

    return master_reads() ? out_count : 0;
}

int term_room(int n) {

    return TERM_OUT - out_count >= n || !master_reads();
}

void term_wait(int on) {

    waiting = (uint8_t)on;
}

int term_human(void) {

    return human && master_reads();
}

int term_redraw(void) {
    int res = redraw;

    redraw = 0;

    return res;
}
