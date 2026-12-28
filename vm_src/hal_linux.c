// hal_linux.c - the platform for the host: the flash is an image file, the console is a terminal
// or a Modbus TCP master, see net_linux.c
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "vm.h"
#include "fs_boot.h"
#include "vm_messages.h"
#include "hal.h"
#include "net_linux.h"
#include "bootstrap.h"
#include "tasks.h"

#define EXIT_POWER_LOSS     3
#define EXIT_TASK_HANGS     4
#define TEST_MEM_BASE       0x40000000U         // a few cells instead of the registers

static struct termios orig_termios;
static const char *imagename = "flash.bin";
static char **arguments;                        // of main(), for a restart
static long power_loss_at;                      // -k
static int jumper;                              // -j
static pthread_mutex_t flash_lock = PTHREAD_MUTEX_INITIALIZER;  // hal_reset() waits for it

///////////////////////////////////////////////////////////////////////////////
// Flash

int flash_read_data(uint32_t addr, uint8_t *buf, size_t len) {
    static int fd = -1;                         // stays open: clean.fs reads a lot
    ssize_t bytes_read;

    if (!buf || addr > fs_flash_size() || len > fs_flash_size() - addr) return -1;

    if (fd < 0) fd = open(imagename, O_RDONLY);
    if (fd < 0) return -1;
    bytes_read = pread(fd, buf, len, (off_t)addr);
    if (bytes_read < 0) return -1;

    // If the file ends prematurely, pad the remaining requested memory with 0
    if ((size_t)bytes_read < len)
        memset(buf + bytes_read, 0, len - bytes_read);

    return 0;
}

// Option -k n: "power loss" in the middle of the n-th change of the flash, for tests
static int power_lost(void) {

    return power_loss_at && --power_loss_at == 0;
}

static void power_off(FILE *f) {

    fclose(f);
    if (boot_active()) _exit(EXIT_POWER_LOSS);  // the thread of net_linux.c, see hal_reset()
    printf(MSG_POWER_LOSS);
    exit(EXIT_POWER_LOSS);
}

// Model of W25Q Page Program
int flash_program(uint32_t addr, const uint8_t *data, size_t len) {
    uint8_t old[PAGE_SIZE];
    size_t i;
    FILE *f;
    int res = -1, lost = power_lost();

    if (lost) len /= 2;
    if (!data || len > PAGE_SIZE || addr > fs_flash_size() || len > fs_flash_size() - addr) return -1;

    pthread_mutex_lock(&flash_lock);
    f = fopen(imagename, "r+b");
    if (!f) {
        pthread_mutex_unlock(&flash_lock);
        return -1;
    }

    if (fseek(f, addr, SEEK_SET) == 0 && fread(old, 1, len, f) == len) {
        for (i = 0; i < len; i++) old[i] &= data[i];
        if (fseek(f, addr, SEEK_SET) == 0 && fwrite(old, 1, len, f) == len) res = 0;
    }
    if (lost) power_off(f);
    if (fclose(f) != 0) res = -1;
    pthread_mutex_unlock(&flash_lock);

    return res;
}

// Model of W25Q Sector Erase
int flash_erase_sector(uint32_t addr) {
    uint8_t blank[PAGE_SIZE];
    uint32_t i, pages = PAGES_PER_SECTOR;
    FILE *f;
    int res = -1, lost = power_lost();

    if (lost) pages /= 2;
    if (addr % SECTOR_SIZE != 0 || addr >= fs_flash_size()) return -1;

    pthread_mutex_lock(&flash_lock);
    f = fopen(imagename, "r+b");
    if (!f) {
        pthread_mutex_unlock(&flash_lock);
        return -1;
    }

    memset(blank, 0xFF, sizeof(blank));
    if (fseek(f, addr, SEEK_SET) == 0) {
        for (i = 0; i < pages && fwrite(blank, 1, sizeof(blank), f) == sizeof(blank); i++);
        if (i == pages) res = 0;
    }
    if (lost) power_off(f);
    if (fclose(f) != 0) res = -1;
    pthread_mutex_unlock(&flash_lock);

    return res;
}

uint32_t hal_flash_size(void) {
    struct stat st;

    if (stat(imagename, &st) != 0 || st.st_size > UINT32_MAX) return 0;

    return (uint32_t)st.st_size;
}

///////////////////////////////////////////////////////////////////////////////
// Memory of the chip

volatile void *hal_mem(uint32_t addr, int write) {
    static uint32_t cells[16];

    (void)write;
    if (addr - TEST_MEM_BASE >= sizeof(cells)) return NULL;

    return (uint8_t *)cells + (addr - TEST_MEM_BASE);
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

///////////////////////////////////////////////////////////////////////////////
// Console

int hal_key_ready(void) {
    struct pollfd pfd = { .fd = STDIN_FILENO, .events = POLLIN };

    if (net_active()) return net_key_ready();

    return poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN);
}

int hal_key(int timeout_ms) {
    struct pollfd pfd = { .fd = STDIN_FILENO, .events = POLLIN };
    int ready;
    uint8_t ch;

    if (net_active()) return net_key(timeout_ms);
    ready = poll(&pfd, 1, timeout_ms);
    if (ready == 0) return HAL_NO_KEY;
    if (ready < 0) return errno == EINTR ? HAL_NO_KEY : HAL_END;    // Ctrl-C
    if (read(STDIN_FILENO, &ch, 1) != 1) return HAL_END;

    return ch;
}

int hal_human(void) {

    return net_active() && net_human();
}

int hal_redraw(void) {

    return net_active() && net_redraw();
}

void hal_write(const char *s, size_t len) {

    fwrite(s, 1, len, stdout);
}

void hal_flush(void) {

    fflush(stdout);
}

int hal_room(int n) {

    return !net_active() || net_room(n);
}

void hal_error(const char *fmt, va_list args) {
    va_list copy;

    if (net_active()) {                         // stderr is the log of the daemon
        va_copy(copy, args);
        printf("\nVM Error: ");
        vprintf(fmt, copy);
        printf("\n");
        va_end(copy);
    }
    fflush(stdout);
    fprintf(stderr, "\nVM Error: ");
    vfprintf(stderr, fmt, args);
    fprintf(stderr, "\n");
}

int hal_reg_take(mb_reg_t *r) {

    return net_active() && net_reg_take(r);
}

void hal_reg_done(uint8_t code, uint16_t value) {

    net_reg_done(code, value);
}

///////////////////////////////////////////////////////////////////////////////
// Time and control

uint32_t hal_ms(void) {
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);

    return (uint32_t)((uint64_t)ts.tv_sec * 1000U + (uint64_t)ts.tv_nsec / 1000000U);
}

static void reset_terminal_mode(void) {

    tcsetattr(STDIN_FILENO, TCSANOW, &orig_termios);
}

static void crash_handler(int sig) {

    reset_terminal_mode();
    raise(sig);                                 // Re-raise the signal to ourselves
}

static void set_terminal_raw_mode(void) {
    struct termios t;
    struct sigaction sa = {0};

    tcgetattr(STDIN_FILENO, &orig_termios);
    atexit(reset_terminal_mode);

    sa.sa_flags = SA_RESETHAND;
    sa.sa_handler = crash_handler;
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
    sigaction(SIGINT,  &sa, NULL);

    t = orig_termios;
    t.c_lflag &= ~(ICANON | ECHO);
    t.c_cc[VMIN]  = 0;                          // read() does not wait, poll() does
    t.c_cc[VTIME] = 2;
    tcsetattr(STDIN_FILENO, TCSANOW, &t);
}

void hal_start(void) {

    if (!net_active()) set_terminal_raw_mode();
}

static void break_handler(int sig) {

    (void)sig;
    vm_break_request();
}

void hal_catch_break(void) {
    struct sigaction sa = {0};

    if (net_active()) return;                   // Ctrl-C of the master, not of the daemon
    sa.sa_handler = break_handler;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
}

void hal_halt(void) {

    exit(EXIT_FAILURE);
}

// The chip restarts by itself, here somebody else must do it: a service, a script
void hal_alive(void) {

    if (!task_hangs()) return;
    printf(MSG_TASK_HANGS);
    exit(EXIT_TASK_HANGS);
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

// Comes from the thread of net_linux.c, so without exit(): it would wait for this thread
void hal_reset(int boot) {

    pthread_mutex_lock(&flash_lock);
    if (boot) {
        net_restart(arguments);
        _exit(EXIT_FAILURE);
    }
    _exit(EXIT_SUCCESS);
}

int hal_has_boot(void) {

    return net_active() && access(imagename, R_OK | W_OK) == 0;
}

int hal_jumper(void) {

    return jumper;
}

int hal_boot_asked(void) {

    return net_restarted();
}

void hal_idle(int ms) {

    poll(NULL, 0, ms);
}

///////////////////////////////////////////////////////////////////////////////

int main(int argc, char *argv[]) {
    const char *startup_word = NULL;
    const char *where = NULL;
    const char *uuid = NULL;
    long address = 1;
    int opt, interactive = 0;

    arguments = argv;
    while ((opt = getopt(argc, argv, "hije:f:k:l:a:u:")) != -1) {
        switch (opt) {
            case 'h':
                printf(MSG_HELP, argv[0]);
                return EXIT_SUCCESS;
            case 'i':
                interactive = 1;
                break;
            case 'j':
                jumper = 1;
                break;
            case 'e':
                startup_word = optarg;
                break;
            case 'f':
                imagename = optarg;
                break;
            case 'k':
                power_loss_at = strtol(optarg, NULL, 10);
                break;
            case 'l':
                where = optarg;
                break;
            case 'a':
                address = strtol(optarg, NULL, 10);
                if (address < 1 || address > MB_ADDRESS_MAX) {
                    fprintf(stderr, ERR_NET_ADDRESS, optarg, MB_ADDRESS_MAX);
                    return EXIT_FAILURE;
                }
                break;
            case 'u':
                uuid = optarg;
                break;
            default:
                fprintf(stderr, MSG_USAGE, argv[0]);
                return EXIT_FAILURE;
        }
    }
    if (where && net_start(where, (int)address, uuid) != 0) return EXIT_FAILURE;
    vm_start(interactive ? NULL : startup_word, !interactive);

    return EXIT_SUCCESS;
}
