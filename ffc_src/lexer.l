%{
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "parser.tab.h"
#include "fc_messages.h"

void yyerror(const char *s);

static char str_buf[256];
static int str_len = 0;
static int str_long = 0;                            /* the error is printed once */
static int str_token_type = 0;						/* keep token type: S_QUOTE or DOT_QUOTE */

static void str_append(char c) {
    if (str_len < 255) {
        str_buf[str_len++] = c;
    } else if (!str_long) {
        str_long = 1;
        yyerror(ERR_STRING_TOO_LONG);
    }
}

static uint32_t number(const char *text, int base) {
    long long value = strtoll(text, NULL, base);

    if (value > 0xFFFFFFFFLL || value < -0x80000000LL) yyerror(ERR_NUMBER_BIG);
    return (uint32_t)value;
}

%}

%option noyywrap yylineno nounput noinput case-insensitive

/* Declare exclusive state for string parsing */
%x STRING

/* Regular expressions for Forth tokens */
WHITESPACE		[ \t\r\n]+
COMMENT_LINE	\\.*
COMMENT_PAREN	"("[^)]*")"
HEX_NUM			0[xX][0-9a-fA-F]+
DEC_NUM			-?[0-9]+
/* blink:main is a word of another unit */
IDENTIFIER		[^ \t\r\n()\\:]+(":"[^ \t\r\n()\\:]+)?

%%

{WHITESPACE}	{ /* Skip whitespace */ }
{COMMENT_LINE}	{ /* Skip line comments starting with backslash */ }
{COMMENT_PAREN}	{ /* Skip stack comments in parentheses */ }

":"				{ return COLON; }
";"				{ return SEMICOLON; }

    /* Enter string mode: consume S" or ." and the required trailing space */
"S\""[ ]        {
                    str_len = 0;
                    str_long = 0;
                    str_token_type = S_QUOTE;
                    BEGIN(STRING);
                }

".\""[ ]        {
                    str_len = 0;
                    str_long = 0;
                    str_token_type = DOT_QUOTE;
                    BEGIN(STRING);
                }

    /* --- Rules inside STRING state --- */
<STRING>{
    \"			{
                    /* Closing quote: return to normal mode and yield the token */
                    BEGIN(INITIAL);
                    str_buf[str_len] = '\0';
                    yylval.str_val = strdup(str_buf);
                    return str_token_type;
                }

\\[nrte\"\\]	{
                    switch (yytext[1]) {
                        case 'n':  str_append('\n'); break;
                        case 'r':  str_append('\r'); break;
                        case 't':  str_append('\t'); break;
                        case 'e':  str_append('\x1B'); break;
                        case '\"': str_append('\"'); break;
                        case '\\': str_append('\\'); break;
                        default:
                            yyerror(ERR_UPPER_ESCAPE);
                            str_append(yytext[1]);
                            break;
                    }
                }

    /* Hexadecimal character code, e.g., \x1B (ESC for ANSI terminals) */
    \\x[0-9a-fA-F]{2} {
                    char val;

                    if (yytext[1] != 'x') {
                        yyerror(ERR_LOWER_HEX);
                    }
                    val = (char)strtol(yytext + 2, NULL, 16);
                    if (val == 0) yyerror(ERR_ZERO_ESCAPE);
                    str_append(val);
                }

    /* Unknown escape sequence */
    \\.			{
                    yyerror(ERR_UNKNOWN_ESCAPE);
                    str_append(yytext[1]);
                }

    /* Guard against unclosed quote at EOF */
    <<EOF>>		{
                    BEGIN(INITIAL);
                    yyerror(ERR_UNTERMINATED_STRING);
                    return 0;
                }

    /* All other regular characters (including newlines, if multiline literals are needed) */
    [^\\\"\n]+	{
                    int i;

                    for (i = 0; i < yyleng; i++) {
                        str_append(yytext[i]);
                    }
                }
}

<STRING>\n		{
                    BEGIN(INITIAL);
                    yyerror(ERR_UNTERMINATED_LINE);
                }

{HEX_NUM}		{
                    yylval.num_val = number(yytext, 16);
                    return NUMBER;
                }

{DEC_NUM}		{
                    yylval.num_val = number(yytext, 10);
                    return NUMBER;
                }

"[']"           { return TICK; }
"IF"			{ return IF; }
"ELSE"			{ return ELSE; }
"THEN"			{ return THEN; }
"BEGIN"			{ return BEGIN_KW; }				/* BEGIN is a reserved word in Flex! */
"UNTIL"			{ return UNTIL; }
"WHILE"			{ return WHILE; }
"REPEAT"		{ return REPEAT; }
"DO"			{ return DO; }
"LOOP"			{ return LOOP; }
"+LOOP"			{ return PLUS_LOOP; }
"LEAVE"			{ return LEAVE_KW; }
"CONSTANT"		{ return CONSTANT_KW; }

{IDENTIFIER}	{
                    yylval.str_val = strdup(yytext);
                    return IDENT;
                }

.				{ yyerror(ERR_UNKNOWN_CHAR); }

%%
