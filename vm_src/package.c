// package.c - primitives for lib/install.fs: files and words compiled by the host come to a unit.
// It works like LOAD: a marker in the dictionary, the new words, then the old ones are
// deleted. After an error or a power loss the new words are deleted instead.
#include <stdint.h>
#include <string.h>

#include "global.h"
#include "vm.h"
#include "vm_error.h"
#include "vm_messages.h"
#include "stacks.h"
#include "compiler.h"
#include "fsw.h"
#include "load.h"
#include "tasks.h"
#include "files.h"
#include "sectors.h"
#include "repl.h"
#include "config.h"

#define FLASH_PART      32U                     // on the stack

// Address of len bytes in the RAM of the VM
static uint8_t *ram_block(uint32_t addr, uint32_t len) {

    if (len > RAMSIZE) vm_error(ERR_MEMORY, (unsigned)addr);    // addr + len must not wrap
    (void)RAM_ADDR(addr + len - 1);
    return (uint8_t *)RAM_ADDR(addr);
}

static void check_begun(void) {

    if (!load_active()) vm_error(ERR_NO_PACKAGE);
}

// PKG-BEGIN ( uic -- ): the next words replace everything in this unit
void prim_pkg_begin(void) {
    uint32_t uic = POP_SP();
    char buf[UIC_TEXT_LEN];

    if (load_active()) vm_error(ERR_NOT_IN_FILE, "PKG-BEGIN");
    if (uic >= UIC_UNASSIGNED || uic == UIC_SYSTEM || uic == UIC_SYSTEM1)
        vm_error(ERR_UNIT_RESERVED, uic_text((uint16_t)uic, buf));
    create_commit();
    fsw_series();
    load_unit((uint16_t)uic);
}

// PKG-TOKEN ( slots -- token ): place for one word. All places are taken first, then the
// calls of any word are known
void prim_pkg_token(void) {
    uint32_t slots = POP_SP();

    check_begun();
    if (slots == 0 || slots > SLOTSPERPAGE) vm_error(ERR_PKG_WORD);
    PUSH_SP((uint32_t)fsw_reserve((uint8_t)slots));
}

// PKG-WORD ( entry code len -- ): both in RAM. The entry is as in DICT.SYS, the token,
// the name and the source file must be there
void prim_pkg_word(void) {
    uint32_t len = POP_SP();
    uint32_t code = POP_SP();
    uint8_t *raw = ram_block(POP_SP(), WORD_ENTRY_SIZE);
    uint32_t token = ((uint32_t)raw[0] << 8) | raw[1];
    uint32_t page = (token & 0x7FFF) >> SLOTIDXWIDTH;
    uint16_t uic;

    check_begun();
    if (!(token & 0x8000) || page == 0 || page >= END_TOK_PAGES || len == 0 || len > PAGE_SIZE
        || (token & (SLOTSPERPAGE - 1)) * BYTESPERSLOT + len > PAGE_SIZE
        || raw[7] == 0 || raw[7] > MAX_WORD_NAME_LEN) vm_error(ERR_PKG_WORD);
    uic = load_uic();
    raw[2] = raw[0];
    raw[3] = raw[1];
    raw[4] = (uint8_t)(uic >> 8);
    raw[5] = (uint8_t)uic;
    raw[6] = (uint8_t)WFLAGS_WORD_NORMAL;
    fsw_put_word(raw, ram_block(code, len), len);
}

// PKG-END ( -- ): the new words are complete
void prim_pkg_end(void) {
    uint16_t uic;

    check_begun();
    uic = load_uic();
    load_end(1);
    fsw_forget();
    vm_flash_changed();
    tasks_renew(uic);
}

///////////////////////////////////////////////////////////////////////////////
// Files and checks

// VM-VERSION ( -- n ): of the VM, see config.h
void prim_version(void) {

    PUSH_SP(VM_VERSION);
}

// Next part of a block of RAM or of flash, buf is for the flash. Returns its length
static uint32_t block_part(uint32_t addr, uint32_t len, uint8_t *buf, const uint8_t **part) {

    if (addr < FLASH_WIN_BASE || addr >= FLASH_WIN_END) {
        *part = ram_block(addr, len);
        return len;
    }
    if (len > FLASH_PART) len = FLASH_PART;
    flash_rd(addr - FLASH_WIN_BASE, buf, len);
    *part = buf;
    return len;
}

// CHECKSUM ( n addr len -- n ): checksum of packages, n * 33 XOR byte for every byte
void prim_sum(void) {
    uint32_t len = POP_SP();
    uint32_t addr = POP_SP();
    uint32_t sum = POP_SP();
    uint32_t n;
    uint8_t buf[FLASH_PART];
    const uint8_t *p;

    while (len) {
        n = block_part(addr, len, buf, &p);
        addr += n;
        len -= n;
        while (n--) sum = (sum * 33U) ^ *p++;
    }
    PUSH_SP(sum);
}

// ( name len uic -- ), the name is in RAM
static uint16_t pop_file(char name[MAX_FILENAME_LEN]) {
    uint32_t uic = POP_SP();
    uint32_t len = POP_SP();
    uint32_t addr = POP_SP();
    char buf[UIC_TEXT_LEN];

    if (uic >= UIC_UNASSIGNED) vm_error(ERR_UNIT_RESERVED, uic_text((uint16_t)uic, buf));
    if (len == 0 || len >= MAX_FILENAME_LEN) vm_error(ERR_FILE_EXPECTED);
    memcpy(name, ram_block(addr, len), len);
    name[len] = '\0';
    return (uint16_t)uic;
}

// FILE-NEW ( name len uic -- ): the next bytes go to this file of the unit
void prim_file_new(void) {
    char name[MAX_FILENAME_LEN];
    uint16_t uic = pop_file(name);

    file_new(uic, name);
}

// FILE-ADD ( addr len -- ): from RAM or from flash
void prim_file_add(void) {
    uint32_t len = POP_SP();
    uint32_t addr = POP_SP();
    uint32_t n;
    uint8_t buf[FLASH_PART];
    const uint8_t *p;

    if (!file_is_open()) vm_error(ERR_NO_FILE_NEW);
    while (len) {
        n = block_part(addr, len, buf, &p);
        file_put((const char *)p, n);
        addr += n;
        len -= n;
    }
}

// FILE-END ( -- ): the new file replaces the old one
void prim_file_end(void) {

    if (!file_is_open()) vm_error(ERR_NO_FILE_NEW);
    file_end();
}

// FILE-DELETE ( name len uic -- ): there may be no such file
void prim_file_delete(void) {
    char name[MAX_FILENAME_LEN];
    uint16_t uic = pop_file(name);

    file_remove(uic, name);
}

// ABORT ( -- ): an error, it stops a task or install.sys. The word has printed the reason
void prim_abort(void) {

    vm_error(ERR_ABORT);
}

// SCRIPT ( uic -- ): after this line the lines of install.sys of the unit work as typed ones
void prim_script(void) {

    repl_script((uint16_t)POP_SP());
}
