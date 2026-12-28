// compiler.c - colon definitions, same bytecode as ffc (codegen.c)
#include <string.h>
#include <stdio.h>

#include "vm.h"
#include "vm_error.h"
#include "fs_boot.h"
#include "bytecode.h"
#include "fsw.h"
#include "compiler.h"
#include "repl.h"
#include "stacks.h"
#include "vm_messages.h"
#include "units.h"
#include "load.h"

#if COMPILER

#define MAX_CODE	256		// a word must fit one token page, branches are 1 byte
#define MAX_NEST	16
#define MAX_LEAVES	16
#define DOES_HDR	4			// (DODOES), does-token, does-IP

extern VM_LOCAL uint16_t IP, Token_ptr;
void prim_exit(void);

enum { CF_IF = 1, CF_ELSE, CF_BEGIN, CF_WHILE, CF_DO };

static VM_LOCAL uint8_t	code[MAX_CODE];
static VM_LOCAL uint16_t	here;
static VM_LOCAL char		name[MAX_WORD_NAME_LEN + 1];	// empty = not compiling
static VM_LOCAL struct { uint8_t tag; uint8_t pos; uint8_t leaves; } cf[MAX_NEST];
static VM_LOCAL uint8_t	cf_depth;
static VM_LOCAL uint8_t	leave_pos[MAX_LEAVES];			// operands of LEAVE to patch at LOOP
static VM_LOCAL uint8_t	leave_count;
static VM_LOCAL uint16_t	zero_end;						// end of the literal 0 just compiled, 0 = none
// A CREATEd word is collected in code[] and written to flash as a whole:
// NOR cannot be rewritten and the word must fit one token page.
static VM_LOCAL uint8_t	creating;

int compiling(void) {
    return name[0] != '\0' && !creating;
}

void compile_abort(void) {
    if (creating) printf(MSG_DISCARDED, name);
    creating = 0;
    name[0] = '\0';
    here = 0;
    cf_depth = 0;
    leave_count = 0;
    zero_end = 0;
}

static void emit(uint8_t b) {
    if (here >= MAX_CODE) vm_error(ERR_DEF_OVER_LIMIT, name, MAX_CODE);
    code[here++] = b;
}

void compile_token(uint16_t token) {
    if (token == BC_GREATER && zero_end && zero_end == here) {	// 0 >  becomes  0>
        here -= 2;
        token = BC_0GREATER;
    }
    zero_end = 0;
    if (token > 127) emit((uint8_t)(token >> 8));
    emit((uint8_t)token);
}

// The token is written as in a call, so LOAD, FORGET and ffc see that the word is in use
void compile_tick(uint16_t token) {

    emit(BC_TICK);
    compile_token(token);
}

// The token is looked up at run time: the other unit may be compiled again
void compile_find(uint16_t uic, const char *nm) {
    size_t i, len = strlen(nm);

    if (len > MAX_WORD_NAME_LEN) vm_error(ERR_NAME_TOO_LONG, nm, MAX_WORD_NAME_LEN);
    emit(BC_FIND);
    emit((uint8_t)(uic >> 8));
    emit((uint8_t)uic);
    emit((uint8_t)len);
    for (i = 0; i < len; i++) emit((uint8_t)nm[i]);
    zero_end = 0;
}

void compile_literal(uint32_t value) {
    int32_t sv = (int32_t)value;
    int shift = 24;

    if (value <= 0xFF) {
        emit(BC_LIT);
        shift = 0;
    } else if (sv >= -128 && sv < 0) {
        emit(BC_LITNEG);
        shift = 0;
    } else if (value <= 0xFFFF) {
        emit(BC_LIT16);
        shift = 8;
    } else {
        emit(BC_LIT32);
    }
    for (; shift >= 0; shift -= 8) emit((uint8_t)(value >> shift));
    zero_end = (value == 0) ? here : 0;
}

void compile_string(int print, const char *s, int len) {
    int i;

    if (len > 255) vm_error(ERR_STRING_TOO_LONG);
    emit(print ? BC_DOT_QUOTE : BC_S_QUOTE);
    if (!print) emit((uint8_t)len);
    for (i = 0; i < len; i++) emit((uint8_t)s[i]);
    if (print) emit(0);
}

// Write code[] to flash as the word "name"
static void save_word(void) {
    fsw_add_word(unit_current(), name, (uint8_t)strlen(name), load_name(), code, here);
    vm_flash_changed();								// token page cache is stale now
}

void create_commit(void) {
    if (!creating) return;
    // Non-0xFF last byte: fsw looks for it to find the first free slot
    code[here++] = 0;
    save_word();
    creating = 0;
    compile_abort();
}

// The created word is about to be looked up
void create_commit_if(const char *w) {
    if (creating && strcmp(w, name) == 0) create_commit();
}

void prim_create(void) {							// CREATE <name>
    const char *w;

    create_commit();
    w = repl_next_name();
    memcpy(name, w, strlen(w) + 1);
    memset(code, 0xFF, DOES_HDR);
    code[0] = BC_DODOES;
    here = DOES_HDR;
    creating = 1;
}

void prim_comma(void) {								// , ( x -- )
    uint32_t x = POP_SP();
    int i;

    if (!creating) vm_error(ERR_COMMA_NO_CREATE);
    if (here + sizeof(x) >= MAX_CODE) vm_error(ERR_TOO_MUCH_DATA, name);	// keeps room for the last 0
    for (i = 0; i < 4; i++, x >>= 8) code[here++] = (uint8_t)x;
}

void prim_does(void) {								// DOES>
    if (!creating) vm_error(ERR_DOES_NO_CREATE);
    code[1] = (uint8_t)(Token_ptr >> 8);
    code[2] = (uint8_t)Token_ptr;
    code[3] = (uint8_t)IP;							// the code right after DOES>
    prim_exit();									// leave the defining word
}

// CONSTANT <name> ( x -- ): the same code as : <name> x ;
void prim_constant(void) {
    uint32_t x = POP_SP();
    const char *w;

    create_commit();
    w = repl_next_name();
    compile_abort();
    memcpy(name, w, strlen(w) + 1);
    compile_literal(x);
    emit(BC_EXIT);
    save_word();
    compile_abort();
}

void compile_begin(const char *w) {
    size_t len = strlen(w);

    if (len > MAX_WORD_NAME_LEN) vm_error(ERR_NAME_TOO_LONG, w, MAX_WORD_NAME_LEN);
    create_commit();
    compile_abort();
    memcpy(name, w, len + 1);
}

static void cf_push(uint8_t tag, uint16_t pos) {
    if (cf_depth >= MAX_NEST) vm_error(ERR_NESTING);
    if (pos >= MAX_CODE) vm_error(ERR_DEF_TOO_LONG, name);
    cf[cf_depth].tag = tag;
    cf[cf_depth].leaves = leave_count;
    cf[cf_depth++].pos = (uint8_t)pos;
}

static uint8_t cf_pop(uint8_t tag1, uint8_t tag2, const char *w) {
    if (!cf_depth || (cf[cf_depth - 1].tag != tag1 && cf[cf_depth - 1].tag != tag2))
        vm_error(ERR_UNBALANCED, w);
    return cf[--cf_depth].pos;
}

// Emit a branch; its operand is patched later or is already known
static void branch(uint8_t op, uint8_t target) {
    emit(op);
    emit(target);
}

static void patch_here(uint8_t pos) {
    if (here >= MAX_CODE) vm_error(ERR_DEF_TOO_LONG, name);
    code[pos] = (uint8_t)here;
    zero_end = 0;									// a jump may land here
}

static void compile_leave(void) {
    int i;

    for (i = cf_depth; i > 0 && cf[i - 1].tag != CF_DO; i--);
    if (i == 0) vm_error(ERR_LEAVE_NO_DO);
    if (leave_count >= MAX_LEAVES) vm_error(ERR_NESTING);
    branch(BC_LEAVE, 0);
    leave_pos[leave_count++] = (uint8_t)(here - 1);
}

// LOOP or +LOOP: jump back, then all LEAVEs of this loop land here
static void close_loop(uint8_t op, const char *w) {
    branch(op, cf_pop(CF_DO, CF_DO, w));
    while (leave_count > cf[cf_depth].leaves) patch_here(leave_pos[--leave_count]);
}

int compile_keyword(const char *w) {
    uint8_t pos, begin;

    if (name_eq_nocase(w, "IF")) {
        branch(BC_0BRANCH, 0); cf_push(CF_IF, here - 1);
    } else if (name_eq_nocase(w, "ELSE")) {
        pos = cf_pop(CF_IF, CF_IF, w);
        branch(BC_BRANCH, 0); cf_push(CF_ELSE, here - 1);
        patch_here(pos);
    } else if (name_eq_nocase(w, "THEN")) {
        patch_here(cf_pop(CF_IF, CF_ELSE, w));
    } else if (name_eq_nocase(w, "BEGIN")) {
        cf_push(CF_BEGIN, here);
        zero_end = 0;
    } else if (name_eq_nocase(w, "UNTIL")) {
        branch(BC_0BRANCH, cf_pop(CF_BEGIN, CF_BEGIN, w));
    } else if (name_eq_nocase(w, "WHILE")) {
        if (!cf_depth || cf[cf_depth - 1].tag != CF_BEGIN) vm_error(ERR_UNBALANCED, w);
        branch(BC_0BRANCH, 0); cf_push(CF_WHILE, here - 1);
    } else if (name_eq_nocase(w, "REPEAT")) {
        pos = cf_pop(CF_WHILE, CF_WHILE, w);
        begin = cf_pop(CF_BEGIN, CF_BEGIN, w);
        branch(BC_BRANCH, begin);
        patch_here(pos);
    } else if (name_eq_nocase(w, "DO")) {
        emit(BC_DO); cf_push(CF_DO, here);
    } else if (name_eq_nocase(w, "LOOP")) {
        close_loop(BC_LOOP, w);
    } else if (name_eq_nocase(w, "+LOOP")) {
        close_loop(BC_PLUS_LOOP, w);
    } else if (name_eq_nocase(w, "LEAVE")) {
        compile_leave();
    } else {
        return 0;
    }
    return 1;
}

void compile_end(void) {
    if (cf_depth) vm_error(ERR_UNBALANCED_DEF, name);
    emit(BC_EXIT);
    here = (uint16_t)bc_tail_calls(code, here, MAX_CODE);
    save_word();
    compile_abort();
}

#endif /* COMPILER */
