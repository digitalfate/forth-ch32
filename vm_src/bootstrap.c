// bootstrap.c - see bootstrap.h. The requests do all the work, their buffer is the only one.
// The master erases the superblock first and sends its magic number last, so after a break
// in the middle the device is here again.
#include <stdio.h>

#include "vm.h"
#include "hal.h"
#include "fs_boot.h"
#include "modbus.h"
#include "bootstrap.h"
#include "vm_messages.h"

#define BOOT_OFF            0
#define BOOT_WAITS          1                   // for MB_IMAGE_START
#define BOOT_LOADS          2

#define IDLE_MS             10
#define PART_SIZE           32                  // of the flash on the stack

#define FLASH_MIN           0x0200000UL         // 2 MB, W25Q16
#define FLASH_MAX           0x1000000UL         // 16 MB, W25Q128: addresses of 3 bytes

#define ANSWER_MS           100                 // the last answer must go out before a restart

static VM_LOCAL volatile uint8_t boot_state;

int boot_active(void) {

    return boot_state != BOOT_OFF;
}

void boot_run(void) {

    boot_state = BOOT_WAITS;
    printf(MSG_BOOTSTRAP);
    hal_flush();
    while (boot_state != BOOT_OFF) hal_idle(IDLE_MS);
    if (hal_tasks_off()) {                      // the new image has no failures yet
        hal_idle(ANSWER_MS);
        hal_reset(0);
    }
}

static void put_number(uint8_t *p, uint32_t n) {

    p[0] = (uint8_t)(n >> 24);
    p[1] = (uint8_t)(n >> 16);
    p[2] = (uint8_t)(n >> 8);
    p[3] = (uint8_t)n;
}

static uint32_t get_number(const uint8_t *p) {

    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

// data NULL: all the bytes must be 0xFF
static int flash_has(uint32_t addr, const uint8_t *data, uint32_t len) {
    uint8_t part[PART_SIZE];
    uint32_t i, n;

    while (len) {
        n = len < PART_SIZE ? len : PART_SIZE;
        if (flash_read_data(addr, part, n) != 0) return 0;
        for (i = 0; i < n; i++)
            if (part[i] != (data ? data[i] : 0xFF)) return 0;
        if (data) data += n;
        addr += n;
        len -= n;
    }
    return 1;
}

// A blank sector is not erased once more
static uint8_t erase(uint32_t addr) {

    if (addr % SECTOR_SIZE || addr >= fs_flash_size()) return MB_BAD_VALUE;
    if (flash_has(addr, NULL, SECTOR_SIZE)) return 0;
    if (flash_erase_sector(addr) != 0 || !flash_has(addr, NULL, SECTOR_SIZE)) return MB_FAILED;

    return 0;
}

static uint8_t start(uint32_t size) {
    uint32_t flash = hal_flash_size();

    if (size == 0 || size % SECTOR_SIZE) return MB_BAD_VALUE;
    if (flash < FLASH_MIN || flash > FLASH_MAX || (flash & (flash - 1))) return MB_BAD_FLASH;
    if (size > flash) return MB_BAD_ADDRESS;
    fs_boot_set_flash_size(flash);
    boot_state = BOOT_LOADS;

    return 0;
}

// The same data once more do no harm
static uint8_t program(uint32_t addr, const uint8_t *data, uint32_t len) {

    if (len == 0 || addr % PAGE_SIZE + len > PAGE_SIZE || addr >= fs_flash_size()) return MB_BAD_VALUE;
    if (flash_program(addr, data, len) != 0 || !flash_has(addr, data, len)) return MB_FAILED;

    return 0;
}

static uint8_t work(const uint8_t *pdu, int len) {
    uint32_t number;

    if (len == MB_IMAGE_ANSWER && pdu[1] == MB_IMAGE_END && boot_state == BOOT_LOADS) {
        boot_state = BOOT_OFF;
        return 0;
    }
    if (len < MB_IMAGE_DATA) return MB_BAD_VALUE;
    number = get_number(pdu + MB_IMAGE_ANSWER);
    if (pdu[1] == MB_IMAGE_START && len == MB_IMAGE_DATA) return start(number);
    if (boot_state != BOOT_LOADS) return MB_BAD_VALUE;
    if (pdu[1] == MB_IMAGE_ERASE && len == MB_IMAGE_DATA) return erase(number);
    if (pdu[1] == MB_IMAGE_WRITE)
        return program(number, pdu + MB_IMAGE_DATA, (uint32_t)(len - MB_IMAGE_DATA));

    return MB_BAD_VALUE;
}

int boot_request(uint8_t *pdu, int len) {
    uint8_t code;

    if (!boot_active()) return mb_error(pdu, MB_BAD_FUNCTION);
    code = work(pdu, len);
    if (code) return mb_error(pdu, code);
    if (pdu[1] != MB_IMAGE_START) return MB_IMAGE_ANSWER;
    put_number(pdu + MB_IMAGE_ANSWER, fs_flash_size());

    return MB_IMAGE_DATA;
}
