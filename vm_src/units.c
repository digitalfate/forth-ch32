// units.c - current unit of the REPL and lookup of words in units.
// A token is valid only inside its unit, except the words of page 0. A word of another
// unit is found by name at run time: [10,1]name EXECUTE
#include <stdio.h>
#include <string.h>

#include "global.h"
#include "vm.h"
#include "vm_error.h"
#include "vm_messages.h"
#include "fs_boot.h"
#include "fs_format.h"
#include "fsw.h"
#include "compiler.h"
#include "init_file.h"
#include "sectors.h"
#include "source.h"
#include "units.h"
#include "load.h"

#define FIND_EXACT      0
#define FIND_VISIBLE    1                       // or a word of page 0
#define FIND_ANY        2                       // or a word of any unit
#define FIND_COMMAND    3                       // or a command

#define COMMANDS_GROUP  1                       // [1,*]

static VM_LOCAL uint16_t unit = UIC_UNASSIGNED;
static VM_LOCAL uint8_t  chosen;
static VM_LOCAL uint16_t found;                          // idx of the last word of dict_scan()

uint16_t unit_current(void) {

    return unit;
}

void unit_set(uint16_t uic) {

    unit = uic;
}

int unit_chosen(void) {

    return chosen;
}

///////////////////////////////////////////////////////////////////////////////
// Names of units

// The names are in INIT.SYS and take no RAM. -1 = no such name
static NOINLINE int32_t synonym_find(const char *name, size_t len) {
    source_t s;

    if (!source_open(&s, UIC_SYSTEM1, INIT_FILE_NAME)) return -1;

    return init_synonym(source_char, &s, name, (uint32_t)len);
}

static uint16_t synonym(const char *name, size_t len) {
    char text[MAX_WORD_NAME_LEN + 1];
    int32_t uic = synonym_find(name, len);

    if (uic < 0) {
        if (len > MAX_WORD_NAME_LEN) len = MAX_WORD_NAME_LEN;
        memcpy(text, name, len);
        text[len] = '\0';
        vm_error(ERR_NO_SYNONYM, text);
    }
    return (uint16_t)uic;
}

int unit_ref(const char **w, uint16_t *uic) {
    const char *p = *w;
    const char *colon = strchr(p, ':');
    int32_t u;

    if (strcmp(p, "[']") == 0) return 0;
    if (p[0] != '[') {                          // blink:main
        if (!colon || colon == p || !colon[1]) return 0;
        *uic = synonym(p, (size_t)(colon - p));
        *w = colon + 1;
        return 1;
    }
    if (!strchr(p, ']')) return 0;
    p++;
    u = uic_parse(&p, ']');
    if (u < 0 || !*p) vm_error(ERR_BAD_UNIT_REF, *w);
    *uic = (uint16_t)u;
    *w = p;
    return 1;
}

///////////////////////////////////////////////////////////////////////////////
// Words

// A command is a word of [1,*] with the name of its file: clean in clean.fs
static int is_command(const fs_word_entry_t *e, const char *name, size_t len) {

    return (e->src_uic >> 8) == COMMANDS_GROUP && len < sizeof(e->src_file)
        && strncmp(e->src_file, name, len) == 0 && e->src_file[len] == '.';
}

// One pass over the dictionary, the last match wins. The word of the unit goes first
static int dict_scan(uint16_t uic, const char *name, int mode, fs_word_entry_t *e) {
    size_t len = strlen(name);
    int32_t own = -1, other = -1;
    uint32_t idx;

    if (len == 0 || len > MAX_WORD_NAME_LEN) return 0;
    if (uic == unit) create_commit_if(name);    // the word may wait for its data yet

    for (idx = 0; idx < 0x8000U && fs_dict_get(idx, e) == 0; idx++) {
        if (IS_WORD_FREE(e->flags)) break;      // the end of the dictionary
        if (!IS_WORD_ACTIVE(e->flags) || IS_WORD_SMUDGED(e->flags)) continue;
        if (e->name_len != len || memcmp(e->name, name, len) != 0) continue;
        if (load_is_old(idx, e)) continue;      // LOAD is replacing it now

        if (e->src_uic == uic) own = (int32_t)idx;
        else if (mode == FIND_ANY || (mode == FIND_VISIBLE && e->token_id < 0x20)
            || (mode == FIND_COMMAND && is_command(e, name, len))) other = (int32_t)idx;
    }
    if (own < 0) own = other;
    found = (uint16_t)own;
    return own >= 0 && fs_dict_get((uint32_t)own, e) == 0;
}

int word_find(uint16_t uic, const char *name, fs_word_entry_t *e) {

    return dict_scan(uic, name, FIND_EXACT, e);
}

// At idx there may be another word now
int word_again(uint16_t *idx, uint16_t uic, const char *name, fs_word_entry_t *e) {
    size_t len = strlen(name);

    if (uic == unit) create_commit_if(name);
    if (*idx < 0x8000U && fs_dict_get(*idx, e) == 0 && IS_WORD_ACTIVE(e->flags) && !IS_WORD_SMUDGED(e->flags)
        && e->src_uic == uic && e->name_len == len && memcmp(e->name, name, len) == 0 && !load_is_old(*idx, e)) return 1;
    *idx = NO_INDEX;
    if (!dict_scan(uic, name, FIND_EXACT, e)) return 0;
    *idx = found;

    return 1;
}

int word_visible(const char *name, fs_word_entry_t *e) {

    return dict_scan(unit, name, FIND_VISIBLE, e);
}

int word_any(const char *name, fs_word_entry_t *e) {

    return dict_scan(unit, name, FIND_ANY, e);
}

int word_command(const char *name, fs_word_entry_t *e) {

    return dict_scan(unit, name, FIND_COMMAND, e);
}

int word_lookup(const char **w, fs_word_entry_t *e) {
    uint16_t uic;

    return unit_ref(w, &uic) ? word_find(uic, *w, e) : word_visible(*w, e);
}

void word_unknown(const char *w) {
    fs_word_entry_t e;
    char buf[UIC_TEXT_LEN];

    if (word_any(w, &e)) vm_error(ERR_OTHER_UNIT, w, uic_text(e.src_uic, buf), w);
    vm_error(ERR_UNKNOWN_WORD, w);
}

///////////////////////////////////////////////////////////////////////////////
// UNIT and NEW_UNIT

// A unit exists while it has words or files
static int unit_exists(uint16_t uic) {
    fs_word_entry_t e;
    uint8_t raw[32];
    uint32_t i, entries = get_dir_sectors() * (SECTOR_SIZE / DIR_ENTRY_SIZE);

    for (i = 0; i < 0x8000U && fs_dict_get(i, &e) == 0; i++) {
        if (IS_WORD_FREE(e.flags)) break;
        if (IS_WORD_ACTIVE(e.flags) && e.src_uic == uic) return 1;
    }
    for (i = 0; i < entries; i++) {
        if (flash_read_data(get_fs_base() + i * DIR_ENTRY_SIZE, raw, sizeof(raw)) != 0)
            vm_error(ERR_FLASH_READ, (unsigned)(get_fs_base() + i * DIR_ENTRY_SIZE));
        if ((raw[30] & 0x81) == 0x80 && bytesToUint16(raw) == uic) return 1;
    }
    return 0;
}

void unit_switch(const char *arg, int is_new) {
    const char *p = arg;
    char end = '\0';
    char buf[UIC_TEXT_LEN];
    int32_t uic;

    if (!arg) {
        if (is_new) vm_error(ERR_UNIT_EXPECTED);
        printf(MSG_UNIT_CURRENT, uic_text(unit, buf), chosen ? "" : MSG_UNIT_READ_ONLY);
        return;
    }
    if (*p == '[') {
        end = ']';
        p++;
    }
    if (end || *p == '*' || (*p >= '0' && *p <= '9')) {
        uic = uic_parse(&p, end);
        if (uic < 0 || (end && *p)) vm_error(ERR_BAD_UNIT, arg);
    } else {
        uic = synonym(arg, strlen(arg));
    }

    create_commit();                            // the last word belongs to the old unit
    if (uic == UIC_SYSTEM || uic == UIC_SYSTEM1 || (is_new && uic == UIC_UNASSIGNED))
        vm_error(ERR_UNIT_RESERVED, uic_text((uint16_t)uic, buf));
    if (is_new) {
        if (uic == unit || unit_exists((uint16_t)uic))
            vm_error(ERR_UNIT_EXISTS, uic_text((uint16_t)uic, buf), arg);
    } else if (uic != UIC_UNASSIGNED && uic != unit && !unit_exists((uint16_t)uic)) {
        vm_error(ERR_NO_UNIT, uic_text((uint16_t)uic, buf), arg);
    }
    unit = (uint16_t)uic;
    chosen = 1;
}
