#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <ctype.h>
#include <errno.h>

#include "global.h"
#include "fs.h"
#include "fs_misc.h"
#include "bytecode.h"
#include "parser.tab.h"
#include "fc_messages.h"
#include "prims.h"
#include "compile.h"

// Global compiler state variables
extern int				system_page;				// Set via -S flag to compile into page 0
extern fs_dict_ctx_t	*dict_ctx;
extern word_t			*words;
extern symbol_t			*symbols;

static word_t			*word = NULL;
static symbol_t			*symbol = NULL;
static uint8_t buffer[TOKENS_PER_PAGE_MAX];

#define MAX_DO_NEST		16
#define MAX_LEAVES		32

static int				do_depth = 0;
static int				do_leaves[MAX_DO_NEST];		// leave_count at each open DO
static int				leave_count = 0;
static int				leave_loc[MAX_LEAVES];		// LEAVE operands to patch at LOOP
static int				zero_end = -1;				// End of the literal 0 just compiled, -1 = none


// "[10,1]name" or "blink:name", but not a primitive
static int is_unit_ref(const char *name) {

    if (primitive_id(name) >= 0) return 0;
    return strchr(name, ':') != NULL || (name[0] == '[' && strchr(name, ']') != NULL);
}

// Begin compiling a new Forth colon definition (':' handler):
// resets the word builder buffer and validates the word identifier length.
void start_new_word(const char* name) {
    size_t			nlen;
    const size_t	len = strlen(name);
    char			*new_name;
    word_t			*new_word;
    fs_word_entry_t	old;
    int				replaces;

    nlen = (len < MAX_WORD_NAME_LEN) ? len : MAX_WORD_NAME_LEN;
    new_name = (char *)safe_malloc(nlen + 1);
    strncpy(new_name, name, nlen);
    new_name[nlen] = '\0';

    if (nlen < len) fprintf(stderr, MSG_WNAME_LONG, new_name);  // Warn about truncated name

    if (primitive_id(new_name) >= 0) {
        fprintf(stderr, ERR_IS_PRIMITIVE, new_name);
        exit(EXIT_FAILURE);
    }
    if (is_unit_ref(new_name)) {
        fprintf(stderr, ERR_NAME_IS_REF, new_name);
        exit(EXIT_FAILURE);
    }
    if (strcmp(new_name, "'") == 0) {
        fprintf(stderr, ERR_NAME_RESERVED, new_name);
        exit(EXIT_FAILURE);
    }
    // The same name in another unit is another word
    replaces = (fs_dict_find_by_name(dict_ctx, unit_uic, new_name, (uint8_t)nlen, &old) >= 0);
    if (replaces && !replace_words) {
        fprintf(stderr, ERR_EXISTS_IN_DIR, new_name);
        exit(EXIT_FAILURE);
    }
    if (replaces && !(old.token_id & 0x8000U)) {		// Page 0 calls are 1 byte long
        fprintf(stderr, ERR_REPLACE_SYSTEM, new_name);
        exit(EXIT_FAILURE);
    }
    if (find_word_name(new_name) != NULL) {
        fprintf(stderr, ERR_EXISTS_IN_UNIT, new_name);
        exit(EXIT_FAILURE);
    }
    memset(buffer, 0xFF, TOKENS_PER_PAGE_MAX);		// Reset buffer

    new_word = (word_t *)safe_malloc(sizeof(word_t));
    if (words == NULL) {
        words = new_word;							// Initialize list head if empty
        word = NULL;								// Reset tail pointer from previous run
    }
    if (word != NULL) word->next = new_word;		// Append new_word to previous node if present
    word = new_word;

    word->name = new_name;
    word->data = buffer;
    word->len = 0;
    word->next = NULL;
    word->token = UNASSIGNED;
    word->replaces = replaces;

    do_depth = 0;
    leave_count = 0;
    zero_end = -1;
}

// Finalize the current Forth word definition (';' handler):
void end_new_word() {
    uint8_t		*buffer;
    symbol_t	*s;

    emit_bytes(word, BC_EXIT, 1);					// Append EXIT primitive

    if (!system_page) {									// Page 0 has 1-byte placeholders
        word->len = bc_tail_calls(word->data, word->len, TOKENS_PER_PAGE_MAX);
        // (JUMP) took the place of the token: unresolved tokens moved by 1 byte
        for (s = symbols; s != NULL; s = s->next)
            if (s->word_name == word->name && word->data[s->loc] == BC_JUMP) s->loc++;
    }

    buffer = word->data;							// Store byte code 
    word->data = safe_malloc(word->len);
    memcpy(word->data, buffer, word->len);
}

// [10,1]name or blink:name: the token is looked up at run time, the other unit may be compiled again
static void compile_find(const char *ref) {
    const char  *name = ref, *colon = strchr(ref, ':');
    int32_t     uic;
    size_t      i, len;

    if (ref[0] != '[' && colon) {
        name = colon + 1;
        uic = image_synonym(dict_ctx->img, ref, (uint32_t)(colon - ref));
        if (uic < 0) {
            fprintf(stderr, ERR_NO_SYNONYM, ref);
            exit(EXIT_FAILURE);
        }
    } else {
        uic = parse_filename(&name);
    }
    len = strlen(name);
    if (uic < 0) {
        fprintf(stderr, ERR_BAD_UNIT_REF, ref);
        exit(EXIT_FAILURE);
    }
    if (len > MAX_WORD_NAME_LEN) {
        fprintf(stderr, ERR_WORD_NAME_LENGTH, len, MAX_WORD_NAME_LEN);
        exit(EXIT_FAILURE);
    }
    emit_bytes(word, BC_FIND, 1);
    emit_bytes(word, (uint32_t)uic, 2);
    emit_bytes(word, (uint32_t)len, 1);
    for (i = 0; i < len; i++) emit_bytes(word, (uint8_t)name[i], 1);
}

// Resolve a Forth word name and emit its corresponding 16-bit token into the active word body.
// Lookup order: 1) words of this unit in DICT.SYS, 2) its words that are not saved yet,
// 3) words of page 0, 4) built-in primitives. Words of other units are not visible.
void compile_token_by_name(const char* name) {
    int			p;
    fs_word_entry_t found;
    size_t		nlen = strlen(name);
    symbol_t	*new_symbol;

    if (is_unit_ref(name)) {
        compile_find(name);
        return;
    }
    if (strcmp(name, "'") == 0) {
        fprintf(stderr, ERR_TICK_IN_DEF, word->name);
        exit(EXIT_FAILURE);
    }
    // Dictionary lookup (user-defined words)
    if (nlen == 0 || nlen > MAX_WORD_NAME_LEN) {
        fprintf(stderr, ERR_WORD_NAME_LENGTH,
            nlen, MAX_WORD_NAME_LEN);
        exit(EXIT_FAILURE);
    }
    if (fs_dict_find_by_name(dict_ctx, unit_uic, name, (uint8_t)nlen, &found) >= 0
        || (find_word_name(name) == NULL
        && fs_dict_find_by_name(dict_ctx, FIND_SYSTEM_PAGE, name, (uint8_t)nlen, &found) >= 0)) {
        emit_bytes(word, found.token_id, found.token_id < 128 ? 1 : 2);
        return;
    }
    // Built-in primitive lookup
    p = primitive_id(name);
    if (p >= 0) {
        if (p == BC_GREATER && zero_end == word->len) {	// 0 >  becomes  0>
            word->len -= 2;
            p = BC_0GREATER;
        }
        zero_end = -1;
        emit_bytes(word, p, 1);
        return;
    }
    // Queue unresolved word for pass-2 backpatching
    new_symbol = (symbol_t *)safe_malloc(sizeof(symbol_t));
    if (symbols == NULL) {
        symbols = new_symbol;						// Initialize list head if empty
        symbol = NULL;								// Reset tail pointer from previous run
    }
    if (symbol != NULL) symbol->next = new_symbol;	// Append new_symbol to previous node if present
    symbol = new_symbol;

    symbol->sym_name = (char *)safe_malloc(nlen + 1);
    strncpy(symbol->sym_name, name, nlen + 1);
    symbol->sym_name[nlen] = '\0';
    symbol->loc = word->len;
    symbol->word_name = word->name;
    symbol->next = NULL;

    // Emmit placeholder for unresolved words
    emit_bytes(word, 0xF1C0U, system_page ? 1 : 2);	// Everybody will be fixed some time
}

// ['] name: the token goes after (') as in a call, so it is relinked together with the calls
void compile_tick(const char *name) {
    int id = primitive_id(name);

    if (is_unit_ref(name)) {
        fprintf(stderr, ERR_TICK_UNIT, name);
        exit(EXIT_FAILURE);
    }
    if (id >= 0 && bc_compile_only((uint8_t)id)) {
        fprintf(stderr, ERR_TICK_PRIMITIVE, name);
        exit(EXIT_FAILURE);
    }
    emit_bytes(word, BC_TICK, 1);
    compile_token_by_name(name);
}

// Emit a numeric literal using compact LIT8 or LIT16
// when possible, or LIT32 with 4 bytes, little-endian.
void compile_literal(uint32_t value) {
    int32_t svalue = (int32_t)value;

    if (value <= 0xFF) {
        emit_bytes(word, BC_LIT, 1);
        emit_bytes(word, value, 1);
        if (value == 0) zero_end = word->len;
    } else if (svalue >= -128 && svalue < 0) {
        emit_bytes(word, BC_LITNEG, 1);
        emit_bytes(word, value & 0xFF, 1);
    } else if (value <= 0xFFFF) {
        emit_bytes(word, BC_LIT16, 1);
        emit_bytes(word, value, 2);
    } else {
        emit_bytes(word, BC_LIT32, 1);
        emit_bytes(word, value, 4);
    }
}

uint32_t get_here(void) {

    zero_end = -1;										// A jump may land here
    return word->len;
}

// Compiles an unconditional branch to a known address (for UNTIL / REPEAT)
void compile_branch(uint32_t target_addr) {

    emit_bytes(word, BC_BRANCH, 1);
    emit_bytes(word, (uint8_t)target_addr, 1);
}

// Compiles a conditional branch (if target_addr == 0, leaves a placeholder for patching)
void compile_0branch(uint32_t target_addr) {

    emit_bytes(word, BC_0BRANCH, 1);
    emit_bytes(word, (uint8_t)target_addr, 1);
}

// Patch the branch
// patch_point is the value of get_here() saved IMMEDIATELY AFTER compile_0branch(0) or compile_branch(0)
void patch_branch(uint32_t patch_point, uint32_t target_addr) {

    // and patch_point is the exact address of the next instruction (the base for calculating the offset!)
    emit_bytes_loc(word, patch_point - 1, (uint8_t)target_addr, 1);
}

void compile_do(void) {

    if (do_depth >= MAX_DO_NEST) {
        fprintf(stderr, ERR_DO_NESTING, word->name);
        exit(EXIT_FAILURE);
    }
    do_leaves[do_depth++] = leave_count;
    emit_bytes(word, BC_DO, 1);
}

void compile_leave(void) {

    if (do_depth == 0) {
        fprintf(stderr, ERR_LEAVE_NO_DO, word->name);
        exit(EXIT_FAILURE);
    }
    if (leave_count >= MAX_LEAVES) {
        fprintf(stderr, ERR_DO_NESTING, word->name);
        exit(EXIT_FAILURE);
    }
    emit_bytes(word, BC_LEAVE, 1);
    leave_loc[leave_count++] = word->len;
    emit_bytes(word, 0, 1);
}

// Jump back, then all LEAVEs of this loop land right after it
static void close_loop(uint8_t op, uint32_t target_addr) {
    uint32_t end;

    emit_bytes(word, op, 1);
    emit_bytes(word, (uint8_t)target_addr, 1);
    end = get_here();
    do_depth--;
    while (leave_count > do_leaves[do_depth])
        emit_bytes_loc(word, leave_loc[--leave_count], (uint8_t)end, 1);
}

void compile_loop(uint32_t target_addr) {

    close_loop(BC_LOOP, target_addr);
}

void compile_plus_loop(uint32_t target_addr) {

    close_loop(BC_PLUS_LOOP, target_addr);
}

void compile_dot_quote(const char *str) {
    const char *p;

    emit_bytes(word, BC_DOT_QUOTE, 1);
    for (p = str; *p != '\0'; p++) {
        emit_bytes(word, (uint8_t)(*p), 1);
    }
    emit_bytes(word, 0x00, 1);
}

void compile_s_quote(const char *str) {
    size_t i, len = strlen(str);

    emit_bytes(word, BC_S_QUOTE, 1);
    emit_bytes(word, (uint8_t)len, 1);
    for (i = 0; i < len; i++) {
        emit_bytes(word, (uint8_t)str[i], 1);
    }
}

