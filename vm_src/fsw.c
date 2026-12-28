// fsw.c - writer of words: token storage and DICT.SYS. Deleted ones are cleaned by lib/clean.fs
#include <string.h>

#include "global.h"
#include "vm.h"
#include "vm_error.h"
#include "fs_boot.h"
#include "fs_format.h"
#include "bytecode.h"
#include "fsw.h"
#include "sectors.h"
#include "vm_messages.h"

#define MAX_DICT_WORDS		0x8000U
#define ENTRIES_PER_SEC		(SECTOR_SIZE / WORD_ENTRY_SIZE)		// 64 words per sector

static VM_LOCAL uint16_t	tok_page = 1;		// free slots are looked for from this page
static VM_LOCAL uint8_t  tok_series;             // places are taken one after another
static VM_LOCAL uint8_t  tok_min;                // then slots of tok_page before this one are taken
static VM_LOCAL uint32_t	dict_hint;			// first dictionary index that may be free

///////////////////////////////////////////////////////////////////////////////
// DICT.SYS

static void put16(uint32_t addr, uint16_t v) {
    uint8_t b[2] = { (uint8_t)(v >> 8), (uint8_t)v };

    flash_prog(addr, b, 2);
}

// sectors_need(2) must be called before: the second one is for a pointer table
static NOINLINE void dict_add_sector(uint32_t rel_sector) {
    uint8_t raw[2];
    uint32_t addr = dir_find(UIC_DICT, DICT_FILENAME, NULL);
    uint32_t off;
    uint16_t sec, ind, last;

    if (addr == NO_ADDR) vm_error(ERR_NO_DICT);
    fs_dict_refresh();                          // an error below must not leave the old entry
    flash_rd(addr + 2 + (MAX_FILE_SECTORS - 1) * 2, raw, 2);
    last = (uint16_t)bytesToUint16(raw);
    sec = sector_alloc();

    if (IS_INDIRECT_SECTOR(last)) {
        ind = GET_PHYSICAL_SECTOR(last);
        off = rel_sector - (MAX_FILE_SECTORS - 1);	// < 2047 for 0x8000 words

        put16((uint32_t)ind * SECTOR_SIZE + off * 2, sec);
    } else if (rel_sector < MAX_FILE_SECTORS - 1) {
        put16(addr + 2 + rel_sector * 2, sec);
    } else if (rel_sector == MAX_FILE_SECTORS - 1) {
        // The last slot is always indirect. The table is written first.
        ind = sector_alloc();

        put16((uint32_t)ind * SECTOR_SIZE, sec);
        put16(addr + 2 + rel_sector * 2, ind | INDIRECT_SECTOR_FLAG);
    } else {
        vm_error(ERR_DICT_EXTEND);              // very old image: this slot has a direct number
    }
    fs_dict_refresh();
}

static uint32_t dict_entry_addr(uint32_t idx) {
    uint32_t page = fs_dict_page(idx / WORDS_PER_PAGE);

    return page ? page * PAGE_SIZE + (idx % WORDS_PER_PAGE) * WORD_ENTRY_SIZE : NO_ADDR;
}

// Index of a free entry, DICT.SYS grows if there is none
static NOINLINE uint32_t dict_free_entry(void) {
    uint32_t idx, addr;
    uint8_t flags;

    for (idx = dict_hint; idx < MAX_DICT_WORDS; idx++) {
        addr = dict_entry_addr(idx);
        if (addr == NO_ADDR) {
            sectors_need(2);
            dict_add_sector(idx / ENTRIES_PER_SEC);
            addr = dict_entry_addr(idx);
            if (addr == NO_ADDR) vm_error(ERR_DICT_EXTEND);
        }
        if (flash_erased(addr, WORD_ENTRY_SIZE)) break;

        flash_rd(addr + 6, &flags, 1);
        if (flags & WFLAG_BIT_ALLOCATED) {		// torn write: retire the slot
            flags &= (uint8_t)~(WFLAG_BIT_ALLOCATED | WFLAG_BIT_DELETED);
            flash_prog(addr + 6, &flags, 1);
        }
    }
    if (idx >= MAX_DICT_WORDS) vm_error(ERR_DICT_FULL);
    return idx;
}

static void dict_write_raw(uint32_t addr, uint8_t raw[WORD_ENTRY_SIZE]) {
    uint8_t flags = raw[6];

    raw[6] = 0xFF;                              // flags go last
    flash_prog(addr, raw, WORD_ENTRY_SIZE);
    flash_prog(addr + 6, &flags, 1);
}

static NOINLINE void dict_write_entry(uint32_t addr, const fs_word_entry_t *entry) {
    uint8_t raw[WORD_ENTRY_SIZE];

    pack_word_entry(entry, raw);
    dict_write_raw(addr, raw);
}

uint32_t fsw_dict_append(const fs_word_entry_t *entry) {
    uint32_t idx = dict_free_entry();

    dict_write_entry(dict_entry_addr(idx), entry);
    dict_hint = idx + 1;
    return idx;
}

void fsw_dict_clear(uint32_t idx, uint8_t bits) {
    uint32_t addr = dict_entry_addr(idx);
    uint8_t flags;

    if (addr == NO_ADDR) vm_error(ERR_NO_DICT);
    flash_rd(addr + 6, &flags, 1);
    flags &= (uint8_t)~bits;
    flash_prog(addr + 6, &flags, 1);
}

///////////////////////////////////////////////////////////////////////////////
// Token storage

static uint32_t page_bits(uint16_t page) {
    uint8_t b[4];

    flash_rd(BITMAP_POS(page), b, 4);
    return bytesToUint32(b);
}

// First slot of a gap for the word, not before min. -1 = no room in this page.
// A gap is the erased end of the space between two entry points
static int gap_find(uint16_t page, uint8_t slots, int min) {
    uint8_t data[BYTESPERSLOT];
    uint32_t bits = page_bits(page);
    int from, next, start, i;

    for (from = 0; from < (int)SLOTS_PER_PAGE; from = next) {
        for (next = from + 1; next < (int)SLOTS_PER_PAGE && ((bits >> next) & 1U); next++);
        for (start = next; start > from; start--) {
            flash_rd(FLASH_POS(page) + (uint32_t)(start - 1) * BYTESPERSLOT, data, sizeof(data));
            for (i = BYTESPERSLOT - 1; i >= 0 && data[i] == 0xFF; i--);
            if (i < 0) continue;
            // A word ends with EXIT, 0 or (JUMP) and a token. Only the token may have 0xFF
            // at the end, then it goes on in the next slot
            if (i == BYTESPERSLOT - 1 && data[i] >= 0x80 && data[i - 1] == BC_JUMP) start++;
            break;
        }
        if (start == from && !((bits >> from) & 1U)) start++;   // reserved but never programmed
        if (start < min) start = min;
        if (next - start >= slots) return start;
    }
    return -1;
}

NOINLINE uint16_t fsw_reserve(uint8_t slots) {
    uint8_t b[4];
    uint32_t bits;
    uint16_t page;
    int slot = -1, pass;

    // A place without code looks like a gap, so a series never goes back
    for (pass = tok_series; pass < 2 && slot < 0; pass++) {
        for (page = tok_page; page < END_TOK_PAGES; page++) {
            slot = gap_find(page, slots, page == tok_page ? tok_min : 0);
            if (slot >= 0) break;
        }
        tok_page = (slot < 0) ? 1 : page;
    }
    if (slot < 0) vm_error(ERR_TOKENS_FULL);
    if (tok_series) tok_min = (uint8_t)(slot + slots);

    bits = page_bits(tok_page) & ~(1UL << slot);		// 0 = entry point
    b[0] = bits >> 24; b[1] = bits >> 16; b[2] = bits >> 8; b[3] = bits;
    flash_prog(BITMAP_POS(tok_page), b, 4);

    return (uint16_t)MAKE_TOK_REF(tok_page, slot);
}

///////////////////////////////////////////////////////////////////////////////

void fsw_forget(void) {

    tok_page = 1;
    tok_series = 0;
    tok_min = 0;
    dict_hint = 0;
}

void fsw_series(void) {

    fsw_forget();
    tok_series = 1;
}

static uint32_t code_pos(uint16_t token) {

    return FLASH_POS((token & 0x7FFF) >> SLOTIDXWIDTH) + (token & (SLOTSPERPAGE - 1)) * BYTESPERSLOT;
}

void fsw_put_word(uint8_t *raw, const uint8_t *code, uint32_t code_len) {
    uint32_t idx;

    flash_prog(code_pos((uint16_t)((raw[0] << 8) | raw[1])), code, code_len);
    idx = dict_free_entry();
    dict_write_raw(dict_entry_addr(idx), raw);
    dict_hint = idx + 1;
}

// Forget RAM state; finish what a power loss has interrupted
void fsw_init(void) {

    fsw_forget();
    sectors_recover();
    fs_dict_refresh();
}

// Order matters for power loss: entry bit, code, then the dictionary entry
uint16_t fsw_add_word(uint16_t uic, const char *name, uint8_t len, const char *src,
                      const uint8_t *code, uint16_t code_len) {
    fs_word_entry_t entry;
    uint16_t token;

    token = fsw_reserve((uint8_t)((code_len + BYTESPERSLOT - 1) / BYTESPERSLOT));
    flash_prog(code_pos(token), code, code_len);

    memset(&entry, 0, sizeof(entry));
    entry.token_id		= token;
    entry.storage_ref	= token;
    entry.src_uic		= uic;
    entry.flags			= WFLAGS_WORD_NORMAL;
    entry.name_len		= len;
    memcpy(entry.name, name, len);
    strncpy(entry.src_file, src, MAX_FILENAME_LEN - 1);
    fsw_dict_append(&entry);

    return token;
}
