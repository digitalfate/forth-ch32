// files.c - files of the filesystem: FILES, CAT, DELETE and writing of a new one
#include <stdio.h>
#include <string.h>

#include "global.h"
#include "vm.h"
#include "stacks.h"
#include "vm_error.h"
#include "vm_messages.h"
#include "fs_boot.h"
#include "fs_format.h"
#include "init_file.h"
#include "sectors.h"
#include "source.h"
#include "units.h"
#include "files.h"
#include "modbus.h"
#include "hal.h"
#include "words.h"
#include "tasks.h"

#define FILE_NONE       0
#define FILE_LOCAL      1                       // WRITE or FILE-NEW
#define FILE_REMOTE     2                       // the master sends it
#define FILE_RECEIVED   3                       // the last request may come again

#define LINE_ROOM       64                      // of FILES

// A unit and a name of a file: blink:words.bin
#define REMOTE_NAME_MAX (MAX_WORD_NAME_LEN + 1 + MAX_FILENAME_LEN)

static VM_LOCAL fs_entry_t   file;                       // being written
static VM_LOCAL uint32_t     file_len;
static VM_LOCAL uint8_t      file_state;

// Splits the unit off
static void file_ref(const char **name, uint16_t *uic) {

    if (!*name) vm_error(ERR_FILE_EXPECTED);
    if (!unit_ref(name, uic)) *uic = unit_current();
}

static void check_own(uint16_t uic, const char *name) {
    char buf[UIC_TEXT_LEN];

    if (uic == UIC_SYSTEM || (uic == UIC_SYSTEM1 && strcmp(name, INIT_FILE_NAME) != 0))
        vm_error(ERR_FILE_SYSTEM, uic_text(uic, buf), name);
    if (strlen(name) >= MAX_FILENAME_LEN) vm_error(ERR_FILE_NAME_LONG, name, (int)MAX_FILENAME_LEN - 1);
}

// The same for a file that is going to be changed
static void own_file(const char **name, uint16_t *uic) {
    const char *full = *name;

    file_ref(name, uic);
    if (*name == full && !unit_chosen()) vm_error(ERR_UNIT_FIRST, full);
    check_own(*uic, *name);
}

// Deletes the file with all its copies, except the entry at 'keep'
static int delete_copies(uint16_t uic, const char *name, uint32_t keep) {
    fs_entry_t e;
    uint32_t addr, pos = 0;
    int count = 0;

    while ((addr = dir_next(&pos, uic, name, &e)) != NO_ADDR) {
        if (addr == keep) continue;
        dir_delete(addr);
        count++;
    }
    return count;
}

static void check_protected(uint16_t uic, const char *name) {
    uint32_t addr = dir_find(uic, name, NULL);
    int8_t flags;

    if (addr == NO_ADDR) return;
    flash_rd(addr + 30, &flags, 1);
    if (IS_ENTRY_PROTECTED(flags)) vm_error(ERR_FILE_PROTECTED, name);
}

///////////////////////////////////////////////////////////////////////////////
// Console words

// Without the erased tail
static uint32_t file_size(const fs_entry_t *e) {
    uint8_t buf[16];
    uint32_t page, at, pages = 0;
    int i;

    while (fs_resolve_page(e, pages) != 0) pages += PAGES_PER_SECTOR;
    while (pages > 0) {
        page = fs_resolve_page(e, --pages);
        for (at = PAGE_SIZE; at > 0; ) {
            at -= sizeof(buf);
            flash_rd(page * PAGE_SIZE + at, buf, sizeof(buf));
            for (i = sizeof(buf) - 1; i >= 0; i--)
                if (buf[i] != 0xFF) return pages * PAGE_SIZE + at + (uint32_t)i + 1;
        }
    }
    return 0;
}

void files_list(void) {
    fs_entry_t e;
    uint32_t i, entries = get_dir_sectors() * (SECTOR_SIZE / DIR_ENTRY_SIZE);
    char buf[UIC_TEXT_LEN];

    for (i = 0; i < entries; i++) {
        flash_rd(get_fs_base() + i * DIR_ENTRY_SIZE, &e, DIR_ENTRY_SIZE);
        if ((e.flags & 0x81) != 0x80) continue;
        unpack_fs_entry((const uint8_t *)&e, &e);   // in the same place
        tasks_print(LINE_ROOM);
        printf("\n  ");
        print_name(uic_text(e.dir_id, buf), UIC_TEXT_LEN, 10);
        print_name(e.name, e.name_len, 31);
        printf(MSG_FILE_SIZE, (unsigned)file_size(&e));
        putchar(IS_ENTRY_SYSTEM(e.flags) ? 'S' : '-');      // the same letters as in ffs
        putchar(IS_ENTRY_BINARY(e.flags) ? 'B' : 'T');
        putchar(IS_ENTRY_PROTECTED(e.flags) ? 'P' : '-');
        putchar(IS_ENTRY_FORTH(e.flags) ? 'F' : '-');
    }
    tasks_print(LINE_ROOM);
    printf(MSG_FILES_FREE, (unsigned)(sectors_free() * (SECTOR_SIZE / 1024)));
}

void file_cat(const char *name) {
    source_t s;
    uint32_t pos;
    uint16_t uic;
    int c;

    file_ref(&name, &uic);
    if (!source_open(&s, uic, name)) vm_error(ERR_NO_FILE, name);
    if (IS_ENTRY_BINARY(s.file.flags)) vm_error(ERR_FILE_BINARY, name);
    putchar('\n');
    for (pos = 0; (c = source_char(&s, pos)) >= 0; pos++) {
        if (pos % SOURCE_BYTES == 0) tasks_print(SOURCE_BYTES * 2);     // the end of a line is two characters
        if (c != '\r') putchar(c);
    }
    tasks_print(LINE_ROOM);                     // " ok" and the prompt
}

void file_delete(const char *name) {
    uint16_t uic;

    own_file(&name, &uic);
    check_protected(uic, name);
    if (delete_copies(uic, name, NO_ADDR) == 0) vm_error(ERR_NO_FILE, name);
}

// DELETE-FILES ( uic -- n ): all files of the unit except the protected ones, for lib/remove.fs
void prim_delete_files(void) {
    uint32_t uic = POP_SP();
    uint32_t i, addr, count = 0;
    uint32_t entries = get_dir_sectors() * (SECTOR_SIZE / DIR_ENTRY_SIZE);
    uint8_t raw[32];
    char buf[UIC_TEXT_LEN];

    if (uic >= UIC_UNASSIGNED || uic == UIC_SYSTEM || uic == UIC_SYSTEM1)
        vm_error(ERR_UNIT_RESERVED, uic_text((uint16_t)uic, buf));
    for (i = 0; i < entries; i++) {
        addr = get_fs_base() + i * DIR_ENTRY_SIZE;
        flash_rd(addr, raw, sizeof(raw));
        if ((raw[30] & 0x81) != 0x80 || IS_ENTRY_PROTECTED(raw[30])) continue;
        if (bytesToUint16(raw) != uic) continue;
        dir_delete(addr);
        count++;
    }
    PUSH_SP(count);
}

///////////////////////////////////////////////////////////////////////////////
// New file. The text goes to flash at once, there is no buffer in RAM

void file_new(uint16_t uic, const char *name) {

    check_own(uic, name);
    check_protected(uic, name);
    memset(&file, 0xFF, sizeof(file));
    file.dir_id = uic;
    file.flags = FLAGS_FILE_NORMAL;
    file.name_len = (uint8_t)strlen(name);
    if (is_forth_name(name, file.name_len)) ENTRY_SET_FORTH(file.flags);
    memcpy(file.name, name, file.name_len);
    file_len = 0;
    sectors_hold(&file);
    file_state = FILE_LOCAL;
}

void file_begin(const char *name) {
    uint16_t uic;

    own_file(&name, &uic);
    file_new(uic, name);
}

void file_put(const char *s, uint32_t len) {
    uint32_t idx, off, n;

    for (n = 0; n < len; n++)
        if (!IS_TEXT_BYTE((uint8_t)s[n])) ENTRY_SET_BINARY(file.flags);
    while (len) {
        idx = file_len / SECTOR_SIZE;
        off = file_len % SECTOR_SIZE;
        if (idx >= MAX_FILE_SECTORS) vm_error(ERR_FILE_TOO_BIG);
        if (off == 0) {
            sectors_need(1);
            file.sectors[idx] = sector_alloc();
        }
        n = SECTOR_SIZE - off;
        if (n > len) n = len;
        flash_prog((uint32_t)file.sectors[idx] * SECTOR_SIZE + off, s, n);
        file_len += n;
        s += n;
        len -= n;
    }
}

void file_end(void) {
    char name[MAX_FILENAME_LEN + 1];
    uint32_t addr;

    memcpy(name, file.name, file.name_len);
    name[file.name_len] = '\0';
    addr = dir_add(&file);
    sectors_hold(NULL);
    file_state = FILE_NONE;
    delete_copies(file.dir_id, name, addr);
    vm_flash_changed();
}

int file_is_open(void) {

    return file_state == FILE_LOCAL;
}

void file_remove(uint16_t uic, const char *name) {

    check_own(uic, name);
    check_protected(uic, name);
    delete_copies(uic, name, NO_ADDR);
}

static void file_drop(void) {

    sectors_hold(NULL);
    file_state = FILE_NONE;
}

// An error of a word does not touch the file that the master sends
void file_abort(void) {

    if (file_state == FILE_LOCAL) file_drop();
}

///////////////////////////////////////////////////////////////////////////////
// Files from the master, see MB_FILE in modbus.h

// Every step has its own buffer, as small as it can be: writing of the flash is deep in the stack
static NOINLINE uint8_t step_start(void) {
    uint8_t pdu[MB_FILE_DATA + REMOTE_NAME_MAX + 1];
    int len = mb_file(pdu, sizeof(pdu) - 1);

    if (file_state == FILE_LOCAL) return MB_BUSY;
    if (len == MB_FILE_DATA || len >= (int)sizeof(pdu)) return MB_BAD_VALUE;
    pdu[len] = '\0';
    file_begin((const char *)pdu + MB_FILE_DATA);
    file_state = FILE_REMOTE;
    return 0;
}

static NOINLINE uint8_t step_write(uint32_t number) {
    uint8_t pdu[MB_FILE_PDU];
    uint32_t len = (uint32_t)(mb_file(pdu, sizeof(pdu)) - MB_FILE_DATA);

    if (file_state != FILE_REMOTE) return MB_FAILED;
    if (len == 0) return MB_BAD_VALUE;
    if (number + len == file_len) return 0;     // the answer was lost
    if (number != file_len) return MB_BAD_VALUE;
    file_put((const char *)pdu + MB_FILE_DATA, len);
    return 0;
}

static NOINLINE uint8_t step_end(uint32_t number) {

    if (file_state == FILE_RECEIVED && number == file_len) return 0;
    if (file_state != FILE_REMOTE) return MB_FAILED;
    if (number != file_len) return MB_BAD_VALUE;
    file_end();
    file_state = FILE_RECEIVED;
    return 0;
}

static uint8_t file_step(void) {
    uint8_t head[MB_FILE_DATA];

    mb_file(head, sizeof(head));
    if (head[1] == MB_FILE_START) return step_start();
    if (head[1] == MB_FILE_WRITE) return step_write(bytesToUint32(head + 2));
    if (head[1] == MB_FILE_END) return step_end(bytesToUint32(head + 2));

    return file_state == FILE_REMOTE ? MB_BAD_VALUE : MB_FAILED;
}

NOINLINE int file_request(void) {
    jmp_buf env;
    jmp_buf *outer = vm_abort;
    uint8_t code;

    if (setjmp(env)) {                          // the message is in the console
        vm_abort = outer;
        file_drop();
        hal_reg_done(MB_FAILED, 0);
        return 1;
    }
    vm_abort = &env;
    code = file_step();
    vm_abort = outer;
    hal_reg_done(code, 0);
    return 0;
}
