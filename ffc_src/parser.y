%{
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "codegen.h"
#include "fc_messages.h"

int yylex(void);
void yyerror(const char *s);

int parse_errors = 0;               // of the lexer too, yyparse() does not see those
%}

%union {
    uint32_t num_val;
    char*    str_val;
}

%type <num_val> if_head begin_head do_head

%token COLON SEMICOLON PLUS_LOOP LEAVE_KW CONSTANT_KW TICK
%token <num_val> NUMBER IF ELSE THEN BEGIN_KW UNTIL WHILE REPEAT DO LOOP
%token <str_val> IDENT  DOT_QUOTE S_QUOTE

%%

program:
    /* empty */
    | program definition
    ;

definition:
    COLON IDENT {
        // Start compiling a new high-level word
        start_new_word($2);
        free($2);
    }
    statements SEMICOLON {
        // Seal the word with EXIT primitive
        end_new_word();
    }
    | NUMBER CONSTANT_KW IDENT {
        // The same code as : <name> <number> ;
        start_new_word($3);
        compile_literal($1);
        end_new_word();
        free($3);
    }
    ;
    
statements:
    /* empty */
    | statements statement
    ;
    
if_head:
    IF {
        compile_0branch(0);
        $$ = get_here();							// Save the address to patch IF later
    }
    ;

begin_head:
    BEGIN_KW {
        $$ = get_here();							// Save the loop start address
    }
    ;

do_head:
    DO {
        compile_do();
        $$ = get_here();							// Start address of the loop body
    }
    ;

statement:
    IDENT {
        // Compile either a built-in primitive (PRIM_BASE + ID) or a high-level CALL
        compile_token_by_name($1);
        free($1);
    }
    | NUMBER {
        // Automatically determine the shortest of LIT8, LIT16, LIT32
        compile_literal($1);
    }
    /* --- CONDITIONALS: IF ... THEN and IF ... ELSE ... THEN --- */
    | if_head statements THEN {
        patch_branch($1, get_here()); // Patch IF to jump after THEN
    }
    | if_head statements ELSE {
        compile_branch(0);							// Emit unconditional jump over ELSE
        $<num_val>$ = get_here();					// $4: save the address to patch ELSE
        patch_branch($1, get_here());				// Patch IF to jump to the start of ELSE
    } statements THEN {
        patch_branch($<num_val>4, get_here()); // Patch ELSE to jump after THEN
    }
    /* --- POST-TEST LOOP: BEGIN ... UNTIL --- */
    | begin_head statements UNTIL {
        compile_0branch($1); // If 0, jump back to BEGIN
    }
    /* --- PRE-TEST LOOP: BEGIN ... WHILE ... REPEAT --- */
    | begin_head statements WHILE {
        compile_0branch(0);							// If 0, exit the loop (target unknown)
        $<num_val>$ = get_here();					// $4: save the address to patch WHILE
    } statements REPEAT {
        compile_branch($1);							// Unconditional jump back to BEGIN
        patch_branch($<num_val>4, get_here()); // Patch WHILE to jump after REPEAT
    }
    | do_head statements LOOP {
        compile_loop($1);							// Emit BC_LOOP and 1-byte jump target
    }
    | do_head statements PLUS_LOOP {
        compile_plus_loop($1);
    }
    | LEAVE_KW {
        compile_leave();								// Target is patched by LOOP / +LOOP
    }
    | CONSTANT_KW {
        compile_token_by_name("CONSTANT");
    }
    | TICK IDENT {
        compile_tick($2);                           // The token of the word, not a call
        free($2);
    }
    | TICK CONSTANT_KW {
        compile_tick("CONSTANT");
    }
    | DOT_QUOTE {
        compile_dot_quote($1);
        free($1);
    }
    | S_QUOTE {
        compile_s_quote($1);
        free($1);
    }
    ;

%%

void yyerror(const char *s) {
    extern int yylineno;
    extern char* yytext;

    parse_errors++;
    fprintf(stderr, ERR_PARSE, s, yytext, yylineno);
}
