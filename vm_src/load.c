// load.c - replacing the words of source files (LOAD) and deleting a word (FORGET).
//
// LOAD first adds a hidden entry to the dictionary for every file: a marker. The new words
// go after the markers, the old ones stay before them and are invisible during LOAD.
// At the end the first marker gets the bit LOAD_DONE, then the old words are deleted.
// After an error or a power loss before this bit the new words are deleted instead.
#include <stdio.h>
#include <string.h>

#include "global.h"
#include "vm.h"
#include "vm_error.h"
#include "vm_messages.h"
#include "bytecode.h"
#include "fs_boot.h"
#include "fs_format.h"
#include "fsw.h"
#include "compiler.h"
#include "sectors.h"
#include "tasks.h"
#include "units.h"
#include "load.h"
#include "words.h"

#define TOKENS_AT_ONCE  32

static VM_LOCAL int32_t  first = -1;                     // index of the first marker, -1 = no LOAD
static VM_LOCAL uint32_t marker;                         // index of the next marker to load
static VM_LOCAL uint16_t uic;
static VM_LOCAL char     file_name[MAX_FILENAME_LEN + 1];

int load_active(void) {

    return first >= 0;
}

uint16_t load_uic(void) {

    return uic;
}

const char *load_name(void) {

    return file_name;
}

void load_reset(void) {

    first = -1;
    file_name[0] = '\0';
}

// Moves *idx to the next marker, 0 = there are no more
static int marker_next(uint32_t *idx, fs_word_entry_t *e) {

    for (; *idx < 0x8000U && fs_dict_get(*idx, e) == 0; (*idx)++) {
        if (IS_WORD_FREE(e->flags)) return 0;
        if (!IS_WORD_DELETED(e->flags)) return IS_WORD_SMUDGED(e->flags);
    }
    return 0;
}

int load_is_old(uint32_t idx, const fs_word_entry_t *e) {
    fs_word_entry_t m;
    uint32_t i = (uint32_t)first;

    if (first < 0 || idx >= i || e->src_uic != uic) return 0;
    if (!(e->token_id & 0x8000U)) return 0;
    for (; marker_next(&i, &m); i++) {
        if (!m.src_file[0]) return 1;           // the whole unit
        if (strncmp(m.src_file, e->src_file, MAX_FILENAME_LEN) == 0) return 1;
    }
    return 0;
}

///////////////////////////////////////////////////////////////////////////////
// Who calls these words?

// Length of the instruction at addr, code = its first 4 bytes, left = bytes of the word
static int op_len(uint32_t addr, const uint8_t code[4], int left) {
    uint8_t c;
    int len;

    if (code[0] != BC_DOT_QUOTE) return bc_op_len(code, 0, left);
    for (len = 1; len < left; len++) {          // the text ends with 0
        flash_rd(addr + (uint32_t)len, &c, 1);
        if (c == 0) break;
    }
    return len + 1;
}

// Returns the first of the tokens called by the word, 0 = none
static uint16_t word_calls(const fs_word_entry_t *e, const uint16_t *tokens, int count) {
    uint8_t code[4];
    uint16_t token, page = (e->token_id & 0x7FFF) >> SLOTIDXWIDTH;
    uint32_t bits, addr;
    int slot = e->token_id & (SLOTSPERPAGE - 1);
    int pc = slot * BYTESPERSLOT;
    int end, at, i;

    flash_rd(BITMAP_POS(page), code, sizeof(code));
    bits = bytesToUint32(code);
    for (slot++; slot < SLOTSPERPAGE && ((bits >> slot) & 1U); slot++);
    end = slot * BYTESPERSLOT;                  // the next word or the end of the page

    for (; pc < end; pc += op_len(addr, code, end - pc)) {
        addr = FLASH_POS(page) + (uint32_t)pc;
        flash_rd(addr, code, sizeof(code));
        if (code[0] == 0xFF) break;
        at = (code[0] == BC_DODOES) ? 1 : 0;
        if (at == 0 && code[0] < 0x80) continue;
        if (pc + at + 1 >= end) break;
        token = (uint16_t)((code[at] << 8) | code[at + 1]);
        for (i = 0; i < count; i++)
            if (tokens[i] == token) return token;
        if (at) break;                          // data goes after it
    }
    return 0;
}

// Returns the number of words outside of the list that call words of the list
static int print_callers(const uint16_t *tokens, int count) {
    fs_word_entry_t e, called;
    uint32_t idx;
    uint16_t token;
    int i, found = 0;

    for (idx = 0; idx < 0x8000U && fs_dict_get(idx, &e) == 0; idx++) {
        if (IS_WORD_FREE(e.flags)) break;
        if (!IS_WORD_ACTIVE(e.flags) || IS_WORD_SMUDGED(e.flags)) continue;
        if (!(e.token_id & 0x8000U) || load_is_old(idx, &e)) continue;
        for (i = 0; i < count && tokens[i] != e.token_id; i++);
        if (i < count || (token = word_calls(&e, tokens, count)) == 0) continue;

        fs_dict_find(token, NULL, 0, &called);
        printf("\n  ");
        print_name(e.name, e.name_len, 0);
        printf(MSG_CALLER, e.src_file[0] ? e.src_file : MSG_CONSOLE);
        print_name(called.name, called.name_len, 0);
        found++;
    }
    return found;
}

void load_check(void) {
    fs_word_entry_t e;
    uint16_t tokens[TOKENS_AT_ONCE];
    uint32_t idx;
    int count = 0, found = 0;

    for (idx = 0; idx < (uint32_t)first && fs_dict_get(idx, &e) == 0; idx++) {
        if (!IS_WORD_ACTIVE(e.flags) || !load_is_old(idx, &e)) continue;
        if (count == TOKENS_AT_ONCE) {
            found += print_callers(tokens, count);
            count = 0;
        }
        tokens[count++] = e.token_id;
    }
    if (count) found += print_callers(tokens, count);
    if (found) vm_error(ERR_LOAD_CALLERS);
}

///////////////////////////////////////////////////////////////////////////////
// LOAD

// name "" = all words of the unit
static void add_marker(uint16_t unit, const char *name) {
    fs_word_entry_t e;
    uint32_t idx;

    memset(&e, 0, sizeof(e));
    e.token_id = 0xFFFF;                        // it is not a word
    e.storage_ref = 0xFFFF;
    e.src_uic = unit;
    e.flags = WFLAGS_LOAD_MARKER;
    e.name_len = 4;
    memcpy(e.name, "LOAD", 4);
    strcpy(e.src_file, name);
    idx = fsw_dict_append(&e);
    if (first >= 0) return;
    first = (int32_t)idx;
    marker = idx;
    uic = unit;
}

static int file_exists(const char *name) {

    return dir_find(unit_current(), name, NULL) != NO_ADDR;
}

void load_add(const char *name) {

    if (strlen(name) >= MAX_FILENAME_LEN)
        vm_error(ERR_FILE_NAME_LONG, name, (int)MAX_FILENAME_LEN - 1);
    if (!file_exists(name)) vm_error(ERR_NO_FILE, name);
    add_marker(unit_current(), name);
}

void load_unit(uint16_t unit) {

    add_marker(unit, "");
}

int load_next(source_t *s) {
    fs_word_entry_t e;

    if (!marker_next(&marker, &e)) return 0;
    marker++;
    strcpy(file_name, e.src_file);
    if (!source_open(s, uic, file_name)) vm_error(ERR_NO_FILE, file_name);
    return 1;
}

// Deletes the old words (before the markers) or the new ones, returns their number
static uint32_t drop_words(int old) {
    fs_word_entry_t e;
    uint32_t count = 0;
    uint32_t idx = old ? 0 : (uint32_t)first;

    for (; idx < 0x8000U && fs_dict_get(idx, &e) == 0; idx++) {
        if (IS_WORD_FREE(e.flags) || (old && idx >= (uint32_t)first)) break;
        if (!IS_WORD_ACTIVE(e.flags) || IS_WORD_SMUDGED(e.flags)) continue;
        if (old && !load_is_old(idx, &e)) continue;
        fsw_dict_clear(idx, WFLAG_BIT_DELETED);
        count++;
    }
    return count;
}

// The first marker goes last: it says what to do after a power loss
static void drop_markers(void) {
    fs_word_entry_t e;
    uint32_t idx, last;

    do {
        last = (uint32_t)first;
        for (idx = last; marker_next(&idx, &e); idx++) last = idx;
        fsw_dict_clear(last, WFLAG_BIT_DELETED);
    } while (last != (uint32_t)first);
}

void load_end(int ok) {
    fs_word_entry_t e;
    uint32_t idx, added = 0, removed;

    if (first < 0) return;
    if (ok) {
        for (idx = (uint32_t)first; idx < 0x8000U && fs_dict_get(idx, &e) == 0; idx++) {
            if (IS_WORD_FREE(e.flags)) break;
            if (IS_WORD_ACTIVE(e.flags) && !IS_WORD_SMUDGED(e.flags)) added++;
        }
        fsw_dict_clear((uint32_t)first, WFLAG_BIT_LOAD_DONE);
    }
    removed = drop_words(ok);
    drop_markers();
    load_reset();
    if (ok) printf(MSG_LOADED, (unsigned)added, (unsigned)removed);
}

void load_recover(void) {
    fs_word_entry_t e;
    uint32_t idx;
    int done, found = 0;

    load_reset();
    for (idx = 0; idx < 0x8000U && fs_dict_get(idx, &e) == 0; idx++) {
        if (IS_WORD_FREE(e.flags)) return;
        if (IS_WORD_ACTIVE(e.flags) && IS_WORD_SMUDGED(e.flags)) {
            found = 1;
            break;
        }
    }
    if (!found) return;

    first = (int32_t)idx;
    uic = e.src_uic;
    done = FLAG_TEST(e.flags, WFLAG_BIT_LOAD_DONE);
    drop_words(done);
    drop_markers();
    load_reset();
    if (!done) printf(MSG_LOAD_RECOVERED);
}

// The marker in flash says what to do. An error here must not start it again
void load_abort(void) {
    static VM_LOCAL uint8_t busy;

    if (first >= 0 && !busy) {
        busy = 1;
        fsw_forget();
        load_recover();
    }
    busy = 0;
    load_reset();
}

///////////////////////////////////////////////////////////////////////////////
// FORGET

void forget_word(const char *name) {
    fs_word_entry_t e;
    uint32_t idx;
    uint16_t token;

    if (!name) vm_error(ERR_NAME_EXPECTED);
    if (!unit_chosen()) vm_error(ERR_UNIT_FIRST, name);
    create_commit();
    if (!word_find(unit_current(), name, &e)) word_unknown(name);
    token = e.token_id;
    if (!(token & 0x8000U)) vm_error(ERR_FORGET_SYSTEM, name);
    if (task_uses(token)) vm_error(ERR_FORGET_TASK, name);
    if (print_callers(&token, 1)) vm_error(ERR_FORGET_CALLERS, name);

    for (idx = 0; idx < 0x8000U && fs_dict_get(idx, &e) == 0; idx++) {
        if (IS_WORD_FREE(e.flags)) break;
        if (IS_WORD_ACTIVE(e.flags) && e.token_id == token) fsw_dict_clear(idx, WFLAG_BIT_DELETED);
    }
}
