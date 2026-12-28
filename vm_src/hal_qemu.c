// hal_qemu.c - the platform for tests of the 32-bit code: qemu-riscv32, see check_rv32.sh.
// There is no C library for rv32 Linux here, only picolibc, so system calls are made by hand.
// Not for the chip. No Ctrl-C and no terminal modes: the input is a file.
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vm.h"
#include "fs_boot.h"
#include "vm_messages.h"
#include "hal.h"

#define EXIT_POWER_LOSS     3
#define TEST_MEM_BASE       0x40000000U         // a few cells instead of the registers
#define C_STACK_SIZE        16384               // the chip has less, option -s shows how much is used
#define C_STACK_FILL        0xA5

// Numbers of system calls for rv32
#define SYS_OPENAT          56
#define SYS_READ            63
#define SYS_WRITE           64
#define SYS_PREAD           67
#define SYS_PWRITE          68
#define SYS_EXIT_GROUP      94
#define SYS_CLOCK_GETTIME   403
#define SYS_PPOLL           414

#define Q_AT_FDCWD          (-100)
#define Q_RDONLY            0
#define Q_WRONLY            1
#define Q_RDWR              2
#define Q_CREAT             0100
#define Q_APPEND            02000
#define Q_POLLIN            1
#define Q_CLOCK_MONOTONIC   1

typedef struct {
    int64_t sec;
    int64_t nsec;
} q_time_t;

typedef struct {
    int fd;
    short events;
    short revents;
} q_pollfd_t;

uint8_t c_stack[C_STACK_SIZE] __attribute__((aligned(16)));
uint8_t tls_block[256] __attribute__((aligned(16)));    // errno of the C library

static const char *imagename = "flash.bin";
static const char *stack_file;                  // -s
static long power_loss_at;                      // -k
static long bad_read_at;                        // -r
static char out_buf[256];
static size_t out_len;

// Fills the C stack, so that its use can be seen, and calls qemu_main(argc, argv)
__asm__(
    ".section .text._start,\"ax\",@progbits\n"
    ".globl _start\n"
    "_start:\n"
    "    la   tp, tls_block\n"
    "    lw   a0, 0(sp)\n"
    "    addi a1, sp, 4\n"
    "    la   t0, c_stack\n"
    "    li   t1, 16384\n"
    "    add  sp, t0, t1\n"
    "    li   t2, 0xA5A5A5A5\n"
    "1:  sw   t2, 0(t0)\n"
    "    addi t0, t0, 4\n"
    "    bltu t0, sp, 1b\n"
    "    call qemu_main\n"
    "2:  j    2b\n"
    ".previous\n");

_Static_assert(C_STACK_SIZE == 16384, "the same number is in _start");

///////////////////////////////////////////////////////////////////////////////
// System calls

// The number goes to a7, but rv32e has no such register: the instruction is written as a number.
// qemu with an rv32e CPU takes it from t0
static long sys_call(long n, long a, long b, long c, long d, long e) {
    register long r0 __asm__("a0") = a;
    register long r1 __asm__("a1") = b;
    register long r2 __asm__("a2") = c;
    register long r3 __asm__("a3") = d;
    register long r4 __asm__("a4") = e;
    register long num __asm__("t0") = n;

    __asm__ volatile(
        ".4byte 0x00028893\n"                   // mv a7, t0
        "ecall\n"
        : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(num) : "memory");

    return r0;
}

static void write_all(int fd, const char *s, size_t len) {
    long n;

    while (len) {
        n = sys_call(SYS_WRITE, fd, (long)s, (long)len, 0, 0);
        if (n <= 0) return;
        s += n;
        len -= (size_t)n;
    }
}

static void out_flush(void) {

    write_all(1, out_buf, out_len);
    out_len = 0;
}

static int out_put(char ch, FILE *f) {

    (void)f;
    out_buf[out_len++] = ch;
    if (out_len == sizeof(out_buf)) out_flush();

    return (unsigned char)ch;
}

static FILE out_file = FDEV_SETUP_STREAM(out_put, NULL, NULL, _FDEV_SETUP_WRITE);
FILE *const stdout = &out_file;

// How much of the C stack was used: one number, a new line of the file of -s
static void stack_report(void) {
    char line[16];
    size_t i = 0, len;
    long fd;

    if (!stack_file) return;
    while (i < sizeof(c_stack) && c_stack[i] == C_STACK_FILL) i++;
    len = (size_t)snprintf(line, sizeof(line), "%u\n", (unsigned)(sizeof(c_stack) - i));
    fd = sys_call(SYS_OPENAT, Q_AT_FDCWD, (long)stack_file, Q_WRONLY | Q_CREAT | Q_APPEND, 0644, 0);
    if (fd >= 0) write_all((int)fd, line, len);
}

static void __attribute__((noreturn)) quit(int code) {

    out_flush();
    stack_report();
    for (;;) sys_call(SYS_EXIT_GROUP, code, 0, 0, 0, 0);
}

///////////////////////////////////////////////////////////////////////////////
// Flash

static int image_fd(void) {
    static long fd = -1;

    if (fd < 0) fd = sys_call(SYS_OPENAT, Q_AT_FDCWD, (long)imagename, Q_RDWR, 0, 0);
    if (fd < 0) fd = sys_call(SYS_OPENAT, Q_AT_FDCWD, (long)imagename, Q_RDONLY, 0, 0);

    return (int)fd;
}

int flash_read_data(uint32_t addr, uint8_t *buf, size_t len) {
    long n;
    int fd;

    if (!buf || addr > fs_flash_size() || len > fs_flash_size() - addr) return -1;

    if (len == PAGE_SIZE && bad_read_at && --bad_read_at == 0) return -1;
    fd = image_fd();
    if (fd < 0) return -1;
    n = sys_call(SYS_PREAD, fd, (long)buf, (long)len, (long)addr, 0);
    if (n < 0) return -1;
    if ((size_t)n < len) memset(buf + n, 0, len - (size_t)n);

    return 0;
}

static int image_write(uint32_t addr, const uint8_t *data, size_t len) {
    int fd = image_fd();

    if (fd < 0) return -1;

    return sys_call(SYS_PWRITE, fd, (long)data, (long)len, (long)addr, 0) == (long)len ? 0 : -1;
}

// Option -k n: "power loss" in the middle of the n-th change of the flash, as in hal_linux.c
static int power_lost(void) {

    return power_loss_at && --power_loss_at == 0;
}

static void power_off(void) {

    printf(MSG_POWER_LOSS);
    quit(EXIT_POWER_LOSS);
}

int flash_program(uint32_t addr, const uint8_t *data, size_t len) {
    static uint8_t old[PAGE_SIZE];              // not on the stack: the chip does not need it
    size_t i;
    int res, lost = power_lost();

    if (lost) len /= 2;
    if (!data || len > PAGE_SIZE || addr > fs_flash_size() || len > fs_flash_size() - addr) return -1;

    res = flash_read_data(addr, old, len);
    if (res == 0) {
        for (i = 0; i < len; i++) old[i] &= data[i];
        res = image_write(addr, old, len);
    }
    if (lost) power_off();

    return res;
}

int flash_erase_sector(uint32_t addr) {
    static uint8_t blank[PAGE_SIZE];
    uint32_t i, pages = PAGES_PER_SECTOR;
    int res = 0, lost = power_lost();

    if (lost) pages /= 2;
    if (addr % SECTOR_SIZE != 0 || addr >= fs_flash_size()) return -1;

    memset(blank, 0xFF, sizeof(blank));
    for (i = 0; i < pages && res == 0; i++)
        res = image_write(addr + i * PAGE_SIZE, blank, sizeof(blank));
    if (lost) power_off();

    return res;
}

///////////////////////////////////////////////////////////////////////////////
// Memory of the chip

volatile void *hal_mem(uint32_t addr, int write) {
    static uint32_t cells[16];

    (void)write;
    if (addr - TEST_MEM_BASE >= sizeof(cells)) return NULL;

    return (uint8_t *)cells + (addr - TEST_MEM_BASE);
}

///////////////////////////////////////////////////////////////////////////////
// Console

static long wait_input(int timeout_ms, short *revents) {
    q_pollfd_t p;
    q_time_t t;
    long res;

    p.fd = 0;
    p.events = Q_POLLIN;
    p.revents = 0;
    t.sec = timeout_ms / 1000;
    t.nsec = (int64_t)(timeout_ms % 1000) * 1000000;
    res = sys_call(SYS_PPOLL, (long)&p, 1, timeout_ms < 0 ? 0 : (long)&t, 0, 8);
    *revents = p.revents;

    return res;
}

int hal_key_ready(void) {
    short revents;

    return wait_input(0, &revents) > 0 && (revents & Q_POLLIN);
}

int hal_key(int timeout_ms) {
    short revents;
    long ready = wait_input(timeout_ms, &revents);
    uint8_t ch;

    if (ready == 0) return HAL_NO_KEY;
    if (ready < 0) return HAL_END;
    if (sys_call(SYS_READ, 0, (long)&ch, 1, 0, 0) != 1) return HAL_END;

    return ch;
}

void hal_reset(int boot) {

    (void)boot;
    quit(EXIT_SUCCESS);
}

int hal_human(void) {

    return 0;
}

int hal_redraw(void) {

    return 0;
}

void hal_write(const char *s, size_t len) {

    while (len--) putchar((unsigned char)*s++);
}

void hal_flush(void) {

    out_flush();
}

int hal_room(int n) {

    (void)n;

    return 1;
}

void hal_error(const char *fmt, va_list args) {

    printf("\nVM Error: ");                     // not to stderr: hal_printf.c is tested here
    vprintf(fmt, args);
    printf("\n");
    out_flush();
}

///////////////////////////////////////////////////////////////////////////////
// Time and control

// No Modbus here, so no bootstrap
uint32_t hal_flash_size(void) {

    return fs_flash_size();
}

int hal_has_boot(void) {

    return 0;
}

int hal_boot_asked(void) {

    return 0;
}

void hal_idle(int ms) {

    (void)ms;
}

int hal_reg_take(mb_reg_t *r) {

    (void)r;
    return 0;
}

void hal_reg_done(uint8_t code, uint16_t value) {

    (void)code;
    (void)value;
}

// There are no leds
void hal_leds(const uint8_t *data, size_t len) {

    (void)data;
    (void)len;
}

// There is no other chip
void hal_swio_write(uint8_t reg, uint32_t value) {

    (void)reg;
    (void)value;
}

uint32_t hal_swio_read(uint8_t reg) {

    (void)reg;

    return 0xFFFFFFFFUL;
}

// There are no chips
int hal_i2c(uint8_t chip, uint8_t *data, size_t out, size_t in) {

    (void)chip;
    (void)data;
    (void)out;
    (void)in;

    return I2C_NO_ANSWER;
}

uint32_t hal_ms(void) {
    q_time_t t;

    sys_call(SYS_CLOCK_GETTIME, Q_CLOCK_MONOTONIC, (long)&t, 0, 0, 0);

    return (uint32_t)t.sec * 1000U + (uint32_t)t.nsec / 1000000U;
}

void hal_start(void) {
}

void hal_catch_break(void) {
}

void hal_halt(void) {

    quit(EXIT_FAILURE);
}

uint8_t hal_uuid(int i) {

    (void)i;

    return 0;
}

uint8_t hal_address(void) {

    return 1;
}

int hal_set_address(uint8_t address) {

    (void)address;

    return -1;
}

const uint32_t *hal_board_key(void) {

    return NULL;
}

int hal_set_board_key(const uint32_t *key) {

    (void)key;

    return -1;
}

volatile uint32_t *hal_seed(void) {
    static uint32_t seed[2];

    return seed;
}

uint32_t hal_noise(void) {

    return hal_ms();
}

int hal_jumper(void) {

    return 0;
}

void hal_alive(void) {
}

uint16_t hal_start_reason(void) {

    return HAL_START_UNKNOWN;
}

uint16_t hal_stack_free(void) {

    return 0;
}

uint16_t hal_failures(void) {

    return 0;
}

int hal_tasks_off(void) {

    return 0;
}

///////////////////////////////////////////////////////////////////////////////

// -i, -e word, -f image, -k n as in hal_linux.c, -s file: the use of the C stack,
// -r n: the n-th reading of a whole page fails
void __attribute__((used)) qemu_main(int argc, char *argv[]) {
    const char *startup_word = NULL;
    int i, interactive = 0;
    char opt;

    for (i = 1; i < argc; i++) {
        opt = argv[i][0] == '-' ? argv[i][1] : 0;
        if (opt == 'i') {
            interactive = 1;
            continue;
        }
        if (opt == 0 || i + 1 == argc) {
            printf("wrong option %s\n", argv[i]);
            quit(EXIT_FAILURE);
        }
        i++;
        if (opt == 'e') startup_word = argv[i];
        if (opt == 'f') imagename = argv[i];
        if (opt == 'k') power_loss_at = strtol(argv[i], NULL, 10);
        if (opt == 'r') bad_read_at = strtol(argv[i], NULL, 10);
        if (opt == 's') stack_file = argv[i];
    }
    vm_start(interactive ? NULL : startup_word, !interactive);
    quit(EXIT_SUCCESS);
}
