// repl.c - interactive outer interpreter (interpret and compile states)
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "vm.h"
#include "stacks.h"
#include "vm_error.h"
#include "vm_messages.h"
#include "fs_boot.h"
#include "bytecode.h"
#include "repl.h"
#include "compiler.h"
#include "words.h"
#include "units.h"
#include "tasks.h"
#include "sectors.h"
#include "files.h"
#include "load.h"
#include "source.h"
#include "hal.h"

#define LINE_MAX_LEN	256
#define CONFIRM_MS      1000            // the console is looked at again while it waits for y/n

static VM_LOCAL char *input_cursor;			// rest of the line being interpreted
static VM_LOCAL union {
    char        line[LINE_MAX_LEN];             // also for LOAD and WRITE
    init_work_t init;                           // only at the start, before the first line
} shared;
#define line_buf        shared.line
static VM_LOCAL uint8_t writing;                         // the lines go to a file
static VM_LOCAL uint8_t in_comment;                      // ( ... ) goes on in the next line of a file
static VM_LOCAL uint16_t script_uic = UIC_UNASSIGNED;    // install.sys of this unit works
static VM_LOCAL uint16_t script_back;                    // the unit of the REPL before it
static VM_LOCAL uint32_t script_pos;
static VM_LOCAL uint32_t line_hp;			// HP at the start of the line, restored after an error

typedef struct {
    const char	*name;
    uint8_t		id;
} prim_name_t;

static const prim_name_t prim_names[] = {
#define PRIM(id, name, func)	{ name, id },
#define ALIAS(id, name, func)	{ name, id },
#include "prims_def.h"
};

// Control words make sense only inside a definition
static const char * const control_words[] = {
    "IF", "ELSE", "THEN", "BEGIN", "UNTIL", "WHILE", "REPEAT", "DO", "LOOP",
    "+LOOP", "LEAVE", "[']"
};

#if COMPILER

// Words of the REPL itself: they work only from the input line
static const char * const repl_words[] = {
    ".s", "bye", "WORDS", "SEE", "HELP", "DEBUG", "UNIT", "NEW_UNIT",
    "TASKS", "FILES", "CAT", "WRITE", "DELETE", "LOAD", "FORGET", "'"
};

// Those of them that a file being loaded cannot use
static const char * const console_words[] = {
    "bye", "UNIT", "NEW_UNIT", "WRITE", "DELETE", "LOAD", "FORGET"
};

#else

// They need the compiler
static const char * const compiler_words[] = {
    ":", ";", "CONSTANT", "CREATE", ",", "DOES>", "LOAD"
};

#endif

#if COMPILER
static int has_inline_operand(uint8_t id) {
    return (id >= BC_LIT && id <= BC_S_QUOTE) || (id >= BC_DO && id <= BC_BRANCH)
        || id == BC_FIND || id == BC_TICK;
}
#endif

int name_eq_nocase(const char *a, const char *b) {
    while (*a && *b)
        if (toupper((unsigned char)*a++) != toupper((unsigned char)*b++)) return 0;
    return *a == *b;
}

static int hex_digit(int c) {
    if (isdigit(c)) return c - '0';
    c = toupper(c);
    return (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
}

// Same number syntax as ffc: -?[0-9]+ or 0x[0-9a-f]+
static int parse_number(const char *s, uint32_t *out) {
    const char *p = s;
    uint32_t base = 10, value = 0;
    int digit, big = 0;

    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        base = 16;
        p += 2;
    } else if (*p == '-') p++;

    if (!*p) return 0;
    for (; *p; p++) {
        digit = hex_digit((unsigned char)*p);
        if (digit < 0 || digit >= (int)base) return 0;
        if (value > (0xFFFFFFFFU - (uint32_t)digit) / base) big = 1;
        value = value * base + (uint32_t)digit;
    }
    if (*s == '-') {
        if (value > 0x80000000U) big = 1;
        value = 0 - value;
    }
    if (big) vm_error(ERR_NUMBER_BIG);
    *out = value;
    return 1;
}

static void print_stack(void) {
    size_t i, depth = SP_DEPTH();

    printf("<%u> ", (unsigned)depth);
    for (i = 0; i < depth; i++) printf("%d ", (int32_t)SP_BASE[i]);
}

static int find_prim(const char *w) {
    size_t i;

    for (i = 0; i < sizeof(prim_names) / sizeof(prim_names[0]); i++)
        if (name_eq_nocase(w, prim_names[i].name)) return prim_names[i].id;
    return -1;
}

const char *prim_name(uint8_t id) {
    size_t i;

    for (i = 0; i < sizeof(prim_names) / sizeof(prim_names[0]); i++)
        if (prim_names[i].id == id) return prim_names[i].name;
    return NULL;
}

static char *next_word(char **cursor);

// uic NULL: a word of this unit or of page 0. The entry is not kept on the stack
// while the word works or is compiled
static NOINLINE int find_token(const uint16_t *uic, const char *w, uint16_t *token) {
    fs_word_entry_t word;

    if (!(uic ? word_find(*uic, w, &word) : word_visible(w, &word))) return 0;
    *token = word.token_id;
    return 1;
}

static NOINLINE int find_command(const char *w, uint16_t *token) {
    fs_word_entry_t word;

    if (!word_command(w, &word)) return 0;
    *token = word.token_id;
    return 1;
}

// ' and [']: token of the next word. Only a word of this unit, of page 0 or a primitive
static uint16_t tick_token(void) {
    const char *w = next_word(&input_cursor);
    const char *name = w;
    uint16_t uic, token;
    int id;

    if (!w) vm_error(ERR_NAME_EXPECTED);
    id = find_prim(w);
    if (id < 0 && unit_ref(&name, &uic)) vm_error(ERR_TICK_UNIT, w);
    if (find_token(NULL, w, &token)) return token;
    if (id < 0) word_unknown(w);
    if (bc_compile_only((uint8_t)id)) vm_error(ERR_COMPILE_ONLY, w);
    return (uint16_t)id;
}

#if COMPILER

// Compile state. Order as in ffc: number, control word, [10,1]name, word of this unit
// or of page 0, primitive
static void compile_word(const char *w) {
    const char *name = w;
    uint32_t num;
    uint16_t uic, token;
    int id = find_prim(w);

    if (parse_number(w, &num))	{ compile_literal(num); return; }
    if (compile_keyword(w))		return;
    if (strcmp(w, "[']") == 0) {
        compile_tick(tick_token());
        return;
    }
    if (strcmp(w, "'") == 0) vm_error(ERR_TICK_IN_DEF);
    if (id < 0 && unit_ref(&name, &uic)) {
        compile_find(uic, name);
        return;
    }
    if (find_token(NULL, w, &token)) {
        compile_token(token);
        return;
    }
    if (id < 0 || has_inline_operand((uint8_t)id)) word_unknown(w);
    compile_token((uint16_t)id);
}

#endif

// The data stack is checked once more here: with DEBUG OFF nobody else does it
static void run_token(uint16_t token) {

    vm_exec_token(token);
    if ((size_t)SP < (size_t)SP_BASE) vm_error(ERR_STACK_UNDERFLOW, "SP");
    if ((size_t)SP > (size_t)RP) vm_error(ERR_STACK_OVERFLOW, "SP");
}

// DEBUG [ON | OFF]
static void set_debug(void) {
    char *w = next_word(&input_cursor);

    if (w) {
        if (name_eq_nocase(w, "ON")) stack_checks = 1;
        else if (name_eq_nocase(w, "OFF")) stack_checks = 0;
        else vm_error(ERR_DEBUG_ARG);
    }
    printf(MSG_DEBUG_STATE, stack_checks ? "ON" : "OFF");
}

static void see(void) {
    char *w = next_word(&input_cursor);

    if (!w) vm_error(ERR_NAME_EXPECTED);
    create_commit();                            // here the stack is not deep yet
    see_word(w);
}

static int read_line(char *buf, int size);

// The rest of the line is lost: its buffer is used for other lines
static void line_finish(void) {

    line_buf[0] = '\0';
    input_cursor = line_buf;
}

// Next line of a file, 0 = no more
static int file_line(source_t *s, uint32_t *pos) {
    int c, n = 0;

    if (source_char(s, *pos) < 0) return 0;
    while ((c = source_char(s, *pos)) >= 0) {
        (*pos)++;
        if (c == '\n') break;
        if (n == LINE_MAX_LEN - 1) vm_error(ERR_LOAD_LONG_LINE);
        if (c != '\r') line_buf[n++] = (char)c;
    }
    line_buf[n] = '\0';
    return 1;
}

#if COMPILER

static int interpret_line(char *line);

static void load_files(uint16_t *line_no) {
    source_t s;
    uint32_t pos;

    while (load_next(&s)) {
        pos = 0;
        *line_no = 0;
        in_comment = 0;
        for ((*line_no)++; file_line(&s, &pos); (*line_no)++) {
            if (vm_break) {
                vm_break = 0;
                vm_error(ERR_INTERRUPTED);
            }
            interpret_line(line_buf);
        }
        (*line_no)--;                           // the last line
        if (compiling()) vm_error(ERR_LOAD_OPEN);
        if (in_comment) vm_error(ERR_LOAD_COMMENT);
        create_commit();
    }
    *line_no = 0;
}

// LOAD a.fs b.fs: all or nothing
static void load(void) {
    static VM_LOCAL uint16_t line_no;                    // survives longjmp
    jmp_buf env;
    jmp_buf *outer = vm_abort;
    char *w;

    create_commit();
    if (!unit_chosen()) vm_error(ERR_UNIT_FIRST, "LOAD");
    w = next_word(&input_cursor);
    if (!w || w[0] == '\\') vm_error(ERR_FILE_EXPECTED);
    line_no = 0;
    if (setjmp(env)) {
        vm_abort = outer;
        hal_flush();
        if (line_no) printf(MSG_LOAD_FAILED, load_name(), line_no);
        load_end(0);
        longjmp(*outer, 1);
    }
    vm_abort = &env;
    for (; w && w[0] != '\\'; w = next_word(&input_cursor)) load_add(w);
    load_check();
    load_files(&line_no);
    vm_abort = outer;
    load_end(1);
    line_finish();
    tasks_restart(unit_current());
}

#endif

// WRITE a.fs
static void write_file(void) {
    char *w = next_word(&input_cursor);
    char *rest = w ? next_word(&input_cursor) : NULL;
    int n;

    if (!w || w[0] == '\\') vm_error(ERR_FILE_EXPECTED);
    if (rest && rest[0] != '\\') vm_error(ERR_LAST_IN_LINE, "WRITE");
    if (script_uic != UIC_UNASSIGNED) vm_error(ERR_NOT_IN_FILE, "WRITE");
    file_begin(w);
    printf(MSG_WRITE_HINT);
    hal_flush();
    writing = 1;
    while ((n = read_line(line_buf, sizeof(line_buf))) >= 0 && strcmp(line_buf, ".") != 0) {
        putchar('\n');
        line_buf[n] = '\n';
        file_put(line_buf, (uint32_t)n + 1);
    }
    writing = 0;
    if (n < 0) vm_error(ERR_INTERRUPTED);
    file_end();
    line_finish();
}

// Returns 0 on BYE, 1 otherwise
static int interpret_word(const char *w) {
    const char *name = w;
    uint32_t num;
    uint16_t uic, token;
    size_t i;
    int id = find_prim(w);

    if (parse_number(w, &num)) {
        PUSH_SP(num);
        return 1;
    }

    for (i = 0; i < sizeof(control_words) / sizeof(control_words[0]); i++)
        if (name_eq_nocase(w, control_words[i])) vm_error(ERR_COMPILE_ONLY, w);

    if (strcmp(w, "'") == 0) {
        token = tick_token();
        PUSH_SP((uint32_t)token);
        return 1;
    }

    // 1) [10,1]name: only the token, EXECUTE runs it
    if (id < 0 && unit_ref(&name, &uic)) {
        if (!find_token(&uic, name, &token)) vm_error(ERR_UNKNOWN_WORD, w);
        PUSH_SP((uint32_t)token);
        return 1;
    }

    // 2) words of the current unit, then of page 0 (case-sensitive)
    if (find_token(NULL, w, &token)) {
        run_token(token);
        return 1;
    }

    // 3) primitives (case-insensitive)
    if (id >= 0) {
        if (bc_compile_only((uint8_t)id)) vm_error(ERR_COMPILE_ONLY, w);
        run_token((uint16_t)id);
        return 1;
    }

    // 4) words of the REPL itself
#if COMPILER
    if (load_active())
        for (i = 0; i < sizeof(console_words) / sizeof(console_words[0]); i++)
            if (name_eq_nocase(w, console_words[i])) vm_error(ERR_NOT_IN_FILE, w);
    if (name_eq_nocase(w, "LOAD"))  { load(); return 1; }
#else
    for (i = 0; i < sizeof(compiler_words) / sizeof(compiler_words[0]); i++)
        if (name_eq_nocase(w, compiler_words[i])) vm_error(ERR_NO_COMPILER, w);
#endif
    if (name_eq_nocase(w, ".s"))  { print_stack(); return 1; }
    if (name_eq_nocase(w, "bye")) return 0;
    if (name_eq_nocase(w, "WORDS")) { create_commit(); list_words(); return 1; }
    if (name_eq_nocase(w, "SEE"))   { see(); return 1; }
    if (name_eq_nocase(w, "HELP"))  { help(next_word(&input_cursor)); return 1; }
    if (name_eq_nocase(w, "DEBUG")) { set_debug(); return 1; }
    if (name_eq_nocase(w, "TASKS")) { tasks_list(); return 1; }
    if (name_eq_nocase(w, "FILES")) { files_list(); return 1; }
    if (name_eq_nocase(w, "CAT"))   { file_cat(next_word(&input_cursor)); return 1; }
    if (name_eq_nocase(w, "WRITE")) { write_file(); return 1; }
    if (name_eq_nocase(w, "DELETE")) { file_delete(next_word(&input_cursor)); return 1; }
    if (name_eq_nocase(w, "FORGET")) { forget_word(next_word(&input_cursor)); return 1; }
    if (name_eq_nocase(w, "UNIT"))  { unit_switch(next_word(&input_cursor), 0); return 1; }
    if (name_eq_nocase(w, "NEW_UNIT")) { unit_switch(next_word(&input_cursor), 1); return 1; }

    // 5) clean is the same as [1,1]clean EXECUTE. Only for typed lines, not for files
    if (!load_active() && find_command(w, &token)) {
        run_token(token);
        return 1;
    }

    word_unknown(w);
    return 1;
}

// Decodes a string up to the closing quote in place, with the escapes of ffc.
// Returns its length and moves *cursor past the quote.
static int parse_string(char **cursor) {
    char *in = *cursor, *out = *cursor, *start = *cursor;
    char c;
    int hi, lo;

    while (*in && *in != '"') {
        c = *in++;

        if (c == '\\') {
            c = *in++;
            switch (c) {
                case 'n': c = '\n'; break;
                case 'r': c = '\r'; break;
                case 't': c = '\t'; break;
                case 'e': c = '\x1B'; break;
                case '"': case '\\': break;
                case 'x':
                    hi = hex_digit((unsigned char)in[0]);
                    lo = hi < 0 ? -1 : hex_digit((unsigned char)in[1]);
                    if (lo < 0) vm_error(ERR_BAD_HEX_ESCAPE);
                    if (hi + lo == 0) vm_error(ERR_ZERO_ESCAPE);    // it would end the string
                    c = (char)(hi * 16 + lo);
                    in += 2;
                    break;
                default: vm_error(ERR_BAD_ESCAPE);
            }
        }
        *out++ = c;
    }
    if (*in != '"') vm_error(ERR_NO_QUOTE);
    *cursor = in + 1;
    return (int)(out - start);
}

// Cuts the next space-delimited word out of *cursor, NULL at end of line
static char *next_word(char **cursor) {
    char *p = *cursor, *start;

    while (*p == ' ' || *p == '\t') p++;
    if (!*p) return NULL;
    start = p;
    while (*p && *p != ' ' && *p != '\t') p++;
    if (*p) *p++ = '\0';
    *cursor = p;
    return start;
}

#if COMPILER

// Same rules for : and CREATE
static void check_name(const char *nm) {
    fs_word_entry_t old;
    uint32_t num;
    size_t i;

    if (!nm) vm_error(ERR_NAME_EXPECTED);
    if (!unit_chosen()) vm_error(ERR_UNIT_FIRST, nm);
    if (strlen(nm) > MAX_WORD_NAME_LEN) vm_error(ERR_NAME_TOO_LONG, nm, MAX_WORD_NAME_LEN);
    if (parse_number(nm, &num) || strpbrk(nm, "()\\:") || strcmp(nm, ";") == 0
        || name_eq_nocase(nm, ".\"") || name_eq_nocase(nm, "S\"")
        || (nm[0] == '[' && strchr(nm, ']')))        // looks like [10,1]name
        vm_error(ERR_NAME_INVALID, nm);
    for (i = 0; i < sizeof(control_words) / sizeof(control_words[0]); i++)
        if (name_eq_nocase(nm, control_words[i])) vm_error(ERR_NAME_RESERVED, nm);
    for (i = 0; i < sizeof(repl_words) / sizeof(repl_words[0]); i++)
        if (name_eq_nocase(nm, repl_words[i])) vm_error(ERR_NAME_RESERVED, nm);

    // No duplicates inside the unit. A pending CREATEd word with this name counts too
    if (find_prim(nm) >= 0) vm_error(ERR_NAME_PRIMITIVE, nm);
    if (word_find(unit_current(), nm, &old)) vm_error(ERR_NAME_EXISTS, nm);
}

char *repl_next_name(void) {
    char *nm;

    if (!input_cursor) vm_error(ERR_CREATE_NOT_REPL);
    nm = next_word(&input_cursor);
    check_name(nm);
    return nm;
}

#endif

static int interpret_line(char *line) {
    char *w, *end, *str;
    int print, n;

    input_cursor = line;
    if (in_comment) {
        end = strchr(line, ')');
        if (!end) return 1;
        in_comment = 0;
        input_cursor = end + 1;
    }

    while ((w = next_word(&input_cursor)) != NULL) {
        if (w[0] == '\\') break;						// line comment
        if (w[0] == '(') {								// ( stack comment )
            if (strchr(w, ')')) continue;
            end = strchr(input_cursor, ')');
            if (!end) {
                in_comment = (uint8_t)load_active();
                break;
            }
            input_cursor = end + 1;
            continue;
        }
        if (strcmp(w, ".\"") == 0 || (compiling() && name_eq_nocase(w, "S\""))) {
            print = (w[0] == '.');
            str = input_cursor;

            n = parse_string(&input_cursor);
            if (compiling()) compile_string(print, str, n);
            else hal_write(str, (size_t)n);
            continue;
        }
#if COMPILER
        if (strcmp(w, ":") == 0) {
            w = next_word(&input_cursor);

            if (compiling()) vm_error(ERR_NESTED_COLON);
            check_name(w);
            compile_begin(w);
            continue;
        }
        if (strcmp(w, ";") == 0) {
            if (!compiling()) vm_error(ERR_SEMI_NO_COLON);
            compile_end();
            continue;
        }
        if (compiling()) { compile_word(w); continue; }
#endif
        if (!interpret_word(w)) return 0;
        hal_flush();
    }
    return 1;
}

static void print_prompt(void) {
    char buf[UIC_TEXT_LEN];

    if (writing) return;
    if (unit_current() != UIC_UNASSIGNED) printf("%s", uic_text(unit_current(), buf));
    printf("> ");
    hal_flush();
}

// Tasks and registers work while the REPL waits for a character.
// Minimal line editor: the terminal is raw (no echo), same as a bare UART.
// Returns length, or -1 on end of input.
static int read_line(char *buf, int size) {
    static VM_LOCAL int last_cr = 0;
    int key, stopped, redraw = 0, n = 0;
    uint8_t ch;

    for (;;) {
        if (vm_break) {									// Ctrl-C drops the typed line
            vm_break = 0;
            if (writing) vm_error(ERR_INTERRUPTED);
            n = 0;
            compile_abort();							// and the unfinished definition
            printf("^C\n");
            hal_flush();
        }
        stopped = tasks_run();
        if (tasks_register()) stopped = 1;
        if (hal_redraw()) redraw = 1;
        if (redraw) {                           // over the old one, if it is still there
            putchar('\r');
            stopped = 1;
            redraw = 0;
        }
        if (stopped) {                          // or a message broke the line
            print_prompt();
            hal_write(buf, (size_t)n);
            hal_flush();
        }
        key = hal_key(tasks_active() ? 1 : HAL_FOREVER);
        if (key == HAL_NO_KEY) continue;
        if (key < 0) return -1;
        ch = (uint8_t)key;

        if (ch == '\n' && last_cr) { last_cr = 0; continue; }
        last_cr = (ch == '\r');

        if (ch == '\r' || ch == '\n') break;
        if (ch == 0x04 && n == 0) return -1;			// Ctrl-D
        if (ch == 0x08 || ch == 0x7F) {
            if (n > 0) { n--; printf("\b \b"); hal_flush(); }
            continue;
        }
        if (ch == 0x0C) {                       // Ctrl-L on a plain serial line
            redraw = 1;
            continue;
        }
        if (ch == '\t') ch = ' ';
        // Another keyboard layout: ? for a letter of UTF-8, its other bytes are dropped below
        if (ch >= 0xC0) ch = '?';
        if (ch >= 32 && ch < 127 && n < size - 1) {
            buf[n++] = (char)ch;
            putchar(ch);
            hal_flush();
        }
    }
    buf[n] = '\0';
    return n;
}

// BYE ends the work of the whole device, but somebody may want only to leave the console.
// Any key except y is no, a lost connection too
static int confirm_reboot(void) {
    int key;

    printf(MSG_REBOOT);
    hal_flush();
    do {
        tasks_run();                            // they do not wait for the answer
        tasks_register();
        key = hal_key(tasks_active() ? 1 : CONFIRM_MS);
    } while (key == HAL_NO_KEY && !vm_break && hal_human() && !hal_redraw());
    vm_break = 0;
    if (key == 'y' || key == 'Y') return 1;
    printf(MSG_NO_REBOOT);

    return 0;
}

///////////////////////////////////////////////////////////////////////////////
// install.sys: its lines work as typed ones, but there is no keyboard between them

void repl_script(uint16_t uic) {

    if (script_uic != UIC_UNASSIGNED) vm_error(ERR_NOT_IN_FILE, "SCRIPT");
    create_commit();
    script_back = unit_current();
    script_uic = uic;
    script_pos = 0;
    unit_set(uic);
}

static void script_stop(void) {

    if (script_uic == UIC_UNASSIGNED) return;
    script_uic = UIC_UNASSIGNED;
    unit_set(script_back);
}

// The last line is not in the file
static NOINLINE void script_line(void) {
    uint16_t uic = script_uic;
    source_t s;

    if (vm_break) {
        vm_break = 0;
        vm_error(ERR_INTERRUPTED);
    }
    if (!source_open(&s, uic, SCRIPT_NAME) || !file_line(&s, &script_pos)) {
        script_stop();
        PUSH_SP(uic);
        strcpy(line_buf, SCRIPT_END);
        return;
    }
    print_prompt();
    hal_write(line_buf, strlen(line_buf));
}

void repl_run(int with_tasks) {
    static VM_LOCAL jmp_buf env;

    hal_catch_break();
    vm_reset();
    compile_abort();
    printf(MSG_GREETING);
    if (with_tasks) tasks_start(&shared.init);
    line_hp = HP;

    // vm_error() lands here
    if (setjmp(env)) {
        input_cursor = NULL;
        HP = line_hp;									// give back what the failed line took
        vm_reset();
        compile_abort();
        vm_flash_changed();
        sectors_abort();
        load_abort();
        file_abort();
        writing = 0;
        in_comment = 0;
        script_stop();
    }
    vm_abort = &env;

    for (;;) {
        if (script_uic != UIC_UNASSIGNED) {
            script_line();
        } else {
            print_prompt();
            if (read_line(line_buf, sizeof(line_buf)) < 0) break;
        }
        line_hp = HP;
        putchar(' ');
        if (!interpret_line(line_buf)) {
            if (!hal_human() || confirm_reboot()) break;
            input_cursor = NULL;
            continue;
        }
        input_cursor = NULL;
        printf(compiling() ? " compiled\n" : " ok\n");
    }
    input_cursor = NULL;
    create_commit();
    vm_abort = NULL;
    putchar('\n');
}
