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

typedef struct {
    const char *name;
    const char *stack;							// NULL: title of a group
    const char *text;
} help_t;

static const help_t help_table[] = {
    { "Stack", NULL, NULL },
    { "DUP",		"( x -- x x )",				"copy the top" },
    { "DROP",		"( x -- )",					"remove the top" },
    { "SWAP",		"( a b -- b a )",			"exchange two items" },
    { "OVER",		"( a b -- a b a )",			"copy the second item" },
    { "ROT",		"( a b c -- b c a )",		"move the third item to the top" },
    { "2DUP",		"( a b -- a b a b )",		"copy two items" },
    { ">R",			"( x -- )",					"move to the return side, only in : ;" },
    { "R>",			"( -- x )",					"take back what >R moved, only in : ;" },
    { "R@",			"( -- x )",					"copy what >R moved, only in : ;" },

    { "Arithmetic", NULL, NULL },
    { "+",			"( a b -- a+b )",			"add" },
    { "-",			"( a b -- a-b )",			"subtract" },
    { "*",			"( a b -- a*b )",			"multiply" },
    { "/",			"( a b -- quot )",			"signed division" },
    { "MOD",		"( a b -- rem )",			"signed remainder" },
    { "/MOD",		"( a b -- rem quot )",		"remainder and quotient" },
    { "2*",			"( x -- x*2 )",				"shift left by 1" },
    { "2/",			"( x -- x/2 )",				"arithmetic shift right by 1" },

    { "Bits", NULL, NULL },
    { "AND",		"( a b -- c )",				"bitwise and" },
    { "OR",			"( a b -- c )",				"bitwise or" },
    { "XOR",		"( a b -- c )",				"bitwise exclusive or" },
    { "INVERT",		"( a -- b )",				"invert all bits" },
    { "LSHIFT",		"( x n -- y )",				"shift left by n" },
    { "RSHIFT",		"( x n -- y )",				"unsigned shift right by n" },

    { "Comparison: -1 is true, 0 is false", NULL, NULL },
    { "=",			"( a b -- f )",				"equal" },
    { "<",			"( a b -- f )",				"a < b, signed" },
    { ">",			"( a b -- f )",				"a > b, signed" },
    { "U<",			"( a b -- f )",				"a < b, unsigned" },
    { "0=",			"( x -- f )",				"x is 0" },
    { "0>",			"( x -- f )",				"x is above 0, signed" },

    { "Memory", NULL, NULL },
    { "@",			"( addr -- x )",			"read a 32-bit cell" },
    { "!",			"( x addr -- )",			"write a 32-bit cell" },
    { "C@",			"( addr -- c )",			"read a byte" },
    { "C!",			"( c addr -- )",			"write a byte" },
    { "HERE",		"( -- addr )",				"the first free byte of RAM" },
    { "ALLOT",		"( n -- )",					"take n bytes at HERE, -n ALLOT gives them back" },
    { "UNUSED",		"( -- n )",					"how many bytes of RAM are free" },
    { "RAM-FILL",   "( -- )",                   "fill the free RAM to see later what was used, see lib/ram.fs" },

    { "Input and output", NULL, NULL },
    { ".",			"( x -- )",					"print a number" },
    { ".\"",		"( -- )",					"print the text up to the closing quote" },
    { "S\"",		"( -- addr len )",			"text up to the closing quote, only in : ;" },
    { "EMIT",		"( c -- )",					"print a character" },
    { "KEY",		"( -- c )",					"wait for a key up to 200 ms, 0 = none" },
    { "KEY?",		"( -- f )",					"is a key pressed" },
    { "WS2812",     "( addr len -- )",          "send RAM to a chain of leds, bytes G R B for each" },
    { "SWIO!",      "( x reg -- )",             "write a debug register of a CH32V003 at PD3, see examples/swio.fs" },
    { "SWIO@",      "( reg -- x )",             "read a debug register of a CH32V003, -1 = no chip" },
    { "I2C",        "( addr out in chip -- n )", "send out bytes from addr, read in bytes to it, 0 = ok" },
#if PINS
    { "PIN-MODE",   "( mode pin -- )",          "0 input, 1 with pull-up, 2 with pull-down, 3 output, 4 open drain" },
    { "PIN!",       "( x pin -- )",             "0 = low, any other number = high" },
    { "PIN@",       "( pin -- f )",             "is the pin high" },
#endif

#if COMPILER
    { "Control flow, only in : ;", NULL, NULL },
    { "IF",			"( f -- )",					"IF ... THEN or IF ... ELSE ... THEN" },
    { "ELSE",		"( -- )",					"IF ... ELSE ... THEN" },
    { "THEN",		"( -- )",					"the end of IF" },
    { "BEGIN",		"( -- )",					"BEGIN ... UNTIL or BEGIN ... WHILE ... REPEAT" },
    { "UNTIL",		"( f -- )",					"back to BEGIN while f is 0" },
    { "WHILE",		"( f -- )",					"leave the loop if f is 0" },
    { "REPEAT",		"( -- )",					"back to BEGIN" },
    { "DO",			"( limit start -- )",		"DO ... LOOP or DO ... +LOOP" },
    { "LOOP",		"( -- )",					"next step, up to limit - 1" },
    { "+LOOP",		"( n -- )",					"step by n, n may be negative" },
    { "I",			"( -- n )",					"index of the loop" },
    { "J",			"( -- n )",					"index of the outer loop" },
    { "LEAVE",		"( -- )",					"leave the loop now" },
    { "UNLOOP",		"( -- )",					"drop the loop, needed before EXIT inside DO" },
    { "EXIT",		"( -- )",					"return from the word" },

    { "New words", NULL, NULL },
    { ":",			"( -- )",					": name ... ; makes a new word" },
    { ";",			"( -- )",					"the end of a new word" },
    { "CONSTANT",	"( x -- )",					"x CONSTANT name" },
    { "CREATE",		"( -- )",					"CREATE name, then data: 1 , 2 , 3 ," },
    { ",",			"( x -- )",					"add a cell to the CREATEd word" },
    { "DOES>",		"( -- addr )",				": kind CREATE , DOES> @ ; what its words do" },
#else
    { "Other", NULL, NULL },
#endif
    { "EXECUTE",	"( xt -- )",				"run the word with this token" },
    { "ABORT",      "( -- )",                   "an error: stops the line, the task or install.sys" },
    { "'",          "( -- xt )",                "' name gives the token of a word, then EXECUTE" },
#if COMPILER
    { "[']",        "( -- xt )",                "the same inside : ;" },
#endif

    { "Units", NULL, NULL },
    { "NEW_UNIT",   "( -- )",                   "NEW_UNIT [10,1] starts a new unit, new words go there" },
    { "UNIT",       "( -- )",                   "UNIT [10,1] opens a unit, [*,*] - words without a unit" },
    { "[g,u]name",  "( -- xt )",                "token of a word of another unit, then EXECUTE" },

    { "blink:name", "( -- xt )",                "the same, blink = [g,u] is a line of INIT.SYS" },

    { "Files", NULL, NULL },
    { "FILES",      "( -- )",                   "list the files: unit, name, bytes" },
    { "CAT",        "( -- )",                   "CAT a.fs shows a file, also CAT [10,1]a.fs" },
    { "WRITE",      "( -- )",                   "WRITE a.fs - next lines go to the file, a line with . ends it" },
    { "DELETE",     "( -- )",                   "DELETE a.fs deletes a file, its words stay" },
#if COMPILER
    { "LOAD",       "( -- )",                   "LOAD a.fs b.fs compiles files, their old words are replaced" },
#endif
    { "FORGET",     "( -- )",                   "FORGET name deletes a word if nobody calls it" },

    { "Sectors with words, see lib/clean.fs", NULL, NULL },
    { "REWRITE",    "( sector -- addr )",       "start a new content of the sector, write it to addr" },
    { "PROGRAM",    "( from to len -- )",       "write bytes there, from RAM or flash" },
    { "REWRITE-END", "( -- )",                  "replace the old content, safe against a power loss" },
    { "REWRITE-WORDS", "( -- )",                "the same, but an error if a live word would be lost" },

    { "Words from the host, see lib/install.fs", NULL, NULL },
    { "PKG-BEGIN",  "( uic -- )",               "the next words replace all words of this unit" },
    { "PKG-TOKEN",  "( slots -- token )",       "take a place of 8-byte slots for a word" },
    { "PKG-WORD",   "( entry code len -- )",    "write a word, both parts are in RAM" },
    { "PKG-END",    "( -- )",                   "delete the old words, safe against a power loss" },
    { "DELETE-FILES", "( uic -- n )",           "delete all files of the unit, see lib/remove.fs" },

    { "Packages, see lib/install.fs", NULL, NULL },
    { "VM-VERSION", "( -- n )",                 "version of the VM: 8 bits major, 8 minor, 16 patch" },
    { "CHECKSUM",   "( n addr len -- n )",      "checksum of RAM or flash: n * 33 XOR byte for every byte" },
    { "FILE-NEW",   "( name len uic -- )",      "start a new file of the unit, the name is in RAM" },
    { "FILE-ADD",   "( addr len -- )",          "write bytes to it, from RAM or flash" },
    { "FILE-END",   "( -- )",                   "the new file replaces the old one" },
    { "FILE-DELETE", "( name len uic -- )",     "delete a file, there may be no such file" },
    { "SCRIPT",     "( uic -- )",               "after this line run install.sys of the unit, then [1,2]finish" },

    { "Tasks", NULL, NULL },
    { "TASKS",      "( -- )",                   "tasks from INIT.SYS and their state" },
    { "MY",         "( -- addr )",              "RAM of the task, in the REPL - of the current unit" },
    { "MS@",        "( -- u )",                 "milliseconds: MS@ ... MS@ SWAP - is the time passed" },

    { "Console", NULL, NULL },
    { "WORDS",		"( -- )",					"list your words, then by units: [10,1]name, name" },
    { "SEE",		"( -- )",					"SEE name shows the source of your word" },
    { "HELP",		"( -- )",					"HELP or HELP name" },
    { "DEBUG",		"( -- )",					"DEBUG ON or DEBUG OFF: stack checks" },
    { ".s",			"( -- )",					"show the data stack" },
    { "bye",		"( -- )",					"exit. A device restarts, it asks first: reboot? y/n" },
    { "\\",			"( -- )",					"comment up to the end of the line" },
    { "(",			"( -- )",					"comment up to )" },
};

#define HELP_COUNT		(sizeof(help_table) / sizeof(help_table[0]))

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

static int is_built_in(const char *name) {
    size_t i;

    for (i = 0; i < HELP_COUNT; i++)
        if (help_table[i].stack && name_eq_nocase(name, help_table[i].name)) return 1;
    for (i = 0x20; i < 0x80; i++)
        if (prim_name((uint8_t)i) && name_eq_nocase(name, prim_name((uint8_t)i))) return 1;
    return 0;
}

void help(const char *name) {
    fs_word_entry_t e;
    const char *bare = name;
    size_t i;

    if (!name) {
        for (i = 0; i < HELP_COUNT; i++) {
            if (help_table[i].stack) {
                put_name(help_table[i].name);
            } else {
                printf("\n\n%s\n  ", help_table[i].name);
                column = 2;
            }
        }
        printf(MSG_HELP_HINT);
        return;
    }
    if (word_lookup(&bare, &e)) {				// it is also found first
        printf(MSG_HELP_USER, name, name);
        return;
    }
    for (i = 0; i < HELP_COUNT; i++) {
        if (!help_table[i].stack || !name_eq_nocase(name, help_table[i].name)) continue;
        printf(MSG_HELP_WORD, help_table[i].name, help_table[i].stack, help_table[i].text);
        return;
    }
    for (i = 0x20; i < 0x80; i++) {
        if (!prim_name((uint8_t)i) || !name_eq_nocase(name, prim_name((uint8_t)i))) continue;
        printf(MSG_HELP_INTERNAL, prim_name((uint8_t)i));
        return;
    }
    word_unknown(name);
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
    if (!is_built_in(name)) word_unknown(name);
    printf(MSG_NO_SOURCE);
}
