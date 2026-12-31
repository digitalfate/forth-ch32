// words.c - WORDS, SEE and HELP of the REPL
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "global.h"
#include "vm.h"
#include "vm_error.h"
#include "vm_messages.h"
#include "fs_boot.h"
#include "fsw.h"
#include "repl.h"
#include "words.h"
#include "units.h"
#include "source.h"
#include "sectors.h"
#include "config.h"

#define LINE_WIDTH		72

// The text is a file of the image, see lib/help.txt: 4.8 KB less in the chip
#define HELP_UIC            0x0105U             // [1,5]
#define HELP_FILE           "help.txt"

static VM_LOCAL int column;

void print_name(const char *s, int len, int width) {
    int i;

    for (i = 0; i < len && s[i]; i++) putchar(s[i]);
    for (; i < width; i++) putchar(' ');
}

static void put_name(const char *s) {
    int len = (int)strlen(s), width = len + 1;

    if (column + width > LINE_WIDTH) {
        printf("\n  ");
        column = 2;
    }
    print_name(s, len, 0);
    putchar(' ');
    column += width;
}

// Name of a word in a list with commas. first: a new line with the prefix
static void put_word(const char *prefix, const fs_word_entry_t *e, int first) {
    int width = e->name_len + 1;                // with the comma after it

    if (first) {
        printf("\n%s", prefix);
        column = (int)strlen(prefix);
    } else if (column + 1 + width > LINE_WIDTH) {
        printf(",\n  ");
        column = 2;
    } else {
        printf(", ");
        column++;
    }
    print_name(e->name, e->name_len, 0);
    column += width;
}

// Above any unit
#define UNIT_VISIBLE        0x10000U            // words that need no prefix
#define UNIT_NONE           0x10001U

// The dictionary is read once for every unit: slow, but it takes no RAM
void list_words(void) {
    fs_word_entry_t e;
    uint32_t idx, unit = UNIT_VISIBLE, next, word_unit, count = 0;
    char buf[UIC_TEXT_LEN];
    int first;

    do {
        next = UNIT_NONE;
        first = 1;
        for (idx = 0; idx < 0x8000U && fs_dict_get(idx, &e) == 0; idx++) {
            if (IS_WORD_FREE(e.flags)) break;   // the end of the dictionary
            if ((e.flags & 0x81) != 0x80 || IS_WORD_SMUDGED(e.flags)) continue;
            word_unit = e.src_uic;
            if (word_unit == unit_current() || e.token_id < 0x20) word_unit = UNIT_VISIBLE;
            if (word_unit == unit) {
                put_word(unit == UNIT_VISIBLE ? "" : uic_text((uint16_t)unit, buf), &e, first);
                first = 0;
                count++;
            } else if (word_unit != UNIT_VISIBLE && word_unit < next
                       && (unit == UNIT_VISIBLE || word_unit > unit)) {
                next = word_unit;               // the lowest unit after this one
            }
        }
        unit = next;
    } while (unit != UNIT_NONE);
    printf(MSG_WORDS_TOTAL, (unsigned)count);
}

// Next line of the help for this VM: '=' for a title, ' ' for a word, 0 at the end of the file.
// name: the first word of the line, *text: where the line begins without its two signs
static int help_line(source_t *s, uint32_t *pos, char *name, uint32_t *text) {
    int c, kind, wanted, n;

    while ((c = source_char(s, *pos)) >= 0) {
        wanted = c == ' ' || c == (COMPILER ? 'c' : 'n') || (PINS && c == 'p');
        kind = source_char(s, *pos + 1) == '=' ? '=' : ' ';
        *text = *pos + 2;
        for (n = 0; n < MAX_WORD_NAME_LEN && (c = source_char(s, *text + n)) > ' '; n++) name[n] = (char)c;
        name[n] = '\0';
        while ((c = source_char(s, *pos)) >= 0 && c != '\n') (*pos)++;
        (*pos)++;
        if (wanted && n > 0) return kind;
    }
    return 0;
}

static void help_print(source_t *s, uint32_t pos) {
    int c;

    putchar('\n');
    while ((c = source_char(s, pos++)) >= ' ') putchar(c);
}

// Shows the line about the word if show is not 0. Returns 0 if there is no such line, -1 without
// the file. NOINLINE: its buffer must not stay on the stack
static NOINLINE int help_word(const char *name, int show) {
    source_t s;
    char found[MAX_WORD_NAME_LEN + 1];
    uint32_t text, pos = 0;
    int kind;

    if (!source_open(&s, HELP_UIC, HELP_FILE)) return -1;
    while ((kind = help_line(&s, &pos, found, &text)) != 0) {
        if (kind != ' ' || !name_eq_nocase(name, found)) continue;
        if (show) help_print(&s, text);
        return 1;
    }
    return 0;
}

static NOINLINE void help_list(void) {
    source_t s;
    char name[MAX_WORD_NAME_LEN + 1];
    uint32_t text, pos = 0;
    int kind;

    if (!source_open(&s, HELP_UIC, HELP_FILE)) {
        printf(MSG_NO_HELP);
        return;
    }
    while ((kind = help_line(&s, &pos, name, &text)) != 0) {
        if (kind == ' ') {
            put_name(name);
            continue;
        }
        putchar('\n');
        help_print(&s, text);
        printf("\n  ");
        column = 2;
    }
    printf(MSG_HELP_HINT);
}

static const char *internal_name(const char *name) {
    int i;

    for (i = 0x20; i < 0x80; i++)
        if (prim_name((uint8_t)i) && name_eq_nocase(name, prim_name((uint8_t)i))) return prim_name((uint8_t)i);
    return NULL;
}

void help(const char *name) {
    fs_word_entry_t e;
    const char *bare = name;
    int found;

    if (!name) {
        help_list();
        return;
    }
    if (word_lookup(&bare, &e)) {               // it is also found first
        printf(MSG_HELP_USER, name, name);
        return;
    }
    found = help_word(name, 1);
    if (found > 0) return;
    if (found < 0) {
        printf(MSG_NO_HELP);
        return;
    }
    if (!internal_name(name)) word_unknown(name);
    printf(MSG_HELP_INTERNAL, internal_name(name));
}

///////////////////////////////////////////////////////////////////////////////
// SEE: the source is a text file in the filesystem, it ends with 0xFF

// Moves *pos after the next character end. A backslash in a string hides the quote
static void src_skip(source_t *s, uint32_t *pos, int end) {
    int c;

    while ((c = source_char(s, *pos)) >= 0) {
        (*pos)++;
        if (c == end) return;
        if (c == '\\' && end == '"') (*pos)++;
    }
}

// Next word of the source without comments and strings, 0 at the end of the file.
// tok has room for MAX_WORD_NAME_LEN + 2 characters, a longer word is cut
static int src_word(source_t *s, uint32_t *pos, char *tok, uint32_t *start) {
    int c, n;

    for (;;) {
        while ((c = source_char(s, *pos)) >= 0 && c <= ' ') (*pos)++;
        if (c < 0) return 0;
        *start = *pos;
        for (n = 0; c > ' '; c = source_char(s, *pos)) {
            if (n <= MAX_WORD_NAME_LEN) tok[n++] = (char)c;
            (*pos)++;
        }
        tok[n] = '\0';

        if (tok[0] == '\\' || tok[0] == '(') {
            *pos = *start + 1;
            src_skip(s, pos, tok[0] == '(' ? ')' : '\n');
        } else if (strcmp(tok, ".\"") == 0 || name_eq_nocase(tok, "S\"")) {
            src_skip(s, pos, '"');
        } else {
            return 1;
        }
    }
}

// Finds the definition: ": name ... ;" or the line where name is first met
// outside of : ; (CREATE name, CONSTANT name, or a defining word of the user)
static int src_find(source_t *s, const char *name, uint32_t *from, uint32_t *to) {
    char tok[MAX_WORD_NAME_LEN + 2];
    uint32_t start, pos = 0;
    int c;

    while (src_word(s, &pos, tok, &start)) {
        if (strcmp(tok, ":") == 0) {
            *from = start;
            if (!src_word(s, &pos, tok, &start)) return 0;
            c = (strcmp(tok, name) == 0);
            while (strcmp(tok, ";") != 0)
                if (!src_word(s, &pos, tok, &start)) return 0;
            *to = pos;
            if (c) return 1;
            continue;
        }
        if (strcmp(tok, name) != 0) continue;
        while (start > 0 && source_char(s, start - 1) != '\n') start--;
        while ((c = source_char(s, pos)) >= 0 && c != '\n') pos++;
        *from = start;
        *to = pos;
        return 1;
    }
    return 0;
}

// NOINLINE: the buffer of the file must not be on the stack during the search of the word
static NOINLINE void see_source(const fs_word_entry_t *e, const char *name) {
    source_t s;
    uint32_t from, to;
    int c;

    if (!e->src_file[0]
        || !source_open(&s, e->src_uic, e->src_file)
        || !src_find(&s, name, &from, &to)) {
        printf(MSG_NO_SOURCE);
        return;
    }
    putchar('\n');
    for (; from < to; from++) {
        c = source_char(&s, from);
        if (c != '\r') putchar(c);
    }
}

void see_word(const char *name) {
    fs_word_entry_t e;
    const char *bare = name;

    if (word_lookup(&bare, &e)) {
        see_source(&e, bare);
        return;
    }
    if (help_word(name, 0) <= 0 && !internal_name(name)) word_unknown(name);
    printf(MSG_NO_SOURCE);
}
