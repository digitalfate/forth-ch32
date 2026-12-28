// vm/prims_def.h - X-Macro table (NO include guards by design)
// The only place with the numbers of the primitives in C: see also opcodes.h
// HOST_PRIM - only with the compiler in the VM, not on the chip
// PIN_PRIM  - only on a platform with numbered pins, see PINS in config.h. ffc knows all of them

#ifndef PRIM
#error "Define PRIM(id, name, func) before including prims_def.h"
#endif

#include "config.h"

#ifndef ALIAS
#define ALIAS(id, name, func)
#endif

#ifndef HOST_PRIM
#if COMPILER
#define HOST_PRIM(id, name, func) PRIM(id, name, func)
#else
#define HOST_PRIM(id, name, func)
#endif
#endif

#ifndef PIN_PRIM
#if PINS
#define PIN_PRIM(id, name, func) PRIM(id, name, func)
#else
#define PIN_PRIM(id, name, func)
#endif
#endif

PRIM(0x20,	"+",			prim_add)                       
PRIM(0x21,	"-",			prim_sub)                       
PRIM(0x22,	"*",			prim_mult)
PRIM(0x23,	"/",			prim_div)
PRIM(0x24,	"MOD",			prim_mod)
PRIM(0x25,	"/MOD",			prim_divmod)
PRIM(0x26,	"AND",			prim_and)
PRIM(0x27,	"OR",			prim_or)
PRIM(0x28,	"XOR",			prim_xor)
PRIM(0x29,	"INVERT",		prim_invert)
HOST_PRIM(0x2A,	",",			prim_comma)
PRIM(0x2C,	"=",			prim_equal)
PRIM(0x2D,	"<",			prim_less)
PRIM(0x2E,	">",			prim_greater)
PRIM(0x2F,	"0=",			prim_iszero)
PRIM(0x30,	"DUP",			prim_dup)
PRIM(0x31,	"DROP",			prim_drop)
PRIM(0x32,	"SWAP",			prim_swap)
PRIM(0x33,	"OVER",			prim_over)
PRIM(0x34,	"ROT",			prim_rot)
PRIM(0x35,	"@",			prim_fetch)
PRIM(0x36,	"!",			prim_store)
PRIM(0x37,	"C@",			prim_cfetch)
PRIM(0x38,	"C!",			prim_cstore)
PRIM(0x39,	">R",			prim_toR)
PRIM(0x3A,	"R>",			prim_fromR)
PRIM(0x3B,	"R@",			prim_rfetch)
ALIAS(0x3B,	"I",			prim_rfetch)
PRIM(0x3C,	".",			prim_dot)
PRIM(0x3D,	"KEY?",			prim_key_q)
PRIM(0x3E,	"KEY",			prim_key)
PRIM(0x3F,	"EMIT",			prim_emit)
PRIM(0x40,	"LIT",			prim_lit)
PRIM(0x41,	"LITNEG",		prim_lit_neg8)
PRIM(0x42,	"LIT16",		prim_lit16)
PRIM(0x43,	"LIT32",		prim_lit32)
PRIM(0x44,	".\"",			prim_dot_quote)
PRIM(0x45,	"S\"",			prim_s_quote)
PRIM(0x46,	"(DODOES)",		prim_dodoes)
HOST_PRIM(0x47,	"DOES>",		prim_does)
HOST_PRIM(0x48,	"CREATE",		prim_create)
PRIM(0x49,	"J",			prim_j)
PRIM(0x4A,	"DO",			prim_do)
PRIM(0x4B,	"LOOP",			prim_loop)
PRIM(0x4C,	"?BRANCH",		prim_cbranch)
PRIM(0x4D,	"BRANCH",		prim_branch)
PRIM(0x4E,	"EXECUTE",		prim_execute)
PRIM(0x50,	"REWRITE",		prim_rewrite)
PRIM(0x51,	"PROGRAM",		prim_program)
PRIM(0x52,	"REWRITE-END",	prim_rewrite_end)
PRIM(0x53,	"+LOOP",		prim_plus_loop)
PRIM(0x54,	"LEAVE",		prim_leave)
PRIM(0x55,	"UNLOOP",		prim_unloop)
PRIM(0x56,	"LSHIFT",		prim_lshift)
PRIM(0x57,	"RSHIFT",		prim_rshift)
PRIM(0x58,	"2*",			prim_2mul)
PRIM(0x59,	"2/",			prim_2div)
PRIM(0x5A,	"U<",			prim_uless)
PRIM(0x5B,	"2DUP",			prim_2dup)
PRIM(0x5C,	"0>",			prim_0greater)
HOST_PRIM(0x5D,	"CONSTANT",		prim_constant)
PRIM(0x5E,	"(JUMP)",		prim_jump)
PRIM(0x5F,	"HERE",			prim_here)
PRIM(0x60,	"ALLOT",		prim_allot)
PRIM(0x61,	"UNUSED",		prim_unused)
PRIM(0x62,	"(FIND)",		prim_find)
PRIM(0x63,	"MY",			prim_my)
PRIM(0x64,	"MS@",			prim_ms)
PRIM(0x65,  "PKG-BEGIN",    prim_pkg_begin)
PRIM(0x66,  "PKG-TOKEN",    prim_pkg_token)
PRIM(0x67,  "PKG-WORD",     prim_pkg_word)
PRIM(0x68,  "PKG-END",      prim_pkg_end)
PRIM(0x69,  "(')",          prim_tick)
PRIM(0x6A,  "DELETE-FILES", prim_delete_files)
PRIM(0x6B,  "RAM-FILL",     prim_ram_fill)
PRIM(0x6C,  "WS2812",       prim_ws2812)
PRIM(0x6D,  "REWRITE-WORDS", prim_rewrite_words)
PRIM(0x6E,  "SWIO!",        prim_swio_store)
PRIM(0x6F,  "SWIO@",        prim_swio_fetch)
PRIM(0x70,  "VM-VERSION",   prim_version)
PRIM(0x71,  "CHECKSUM",     prim_sum)
PRIM(0x72,  "FILE-NEW",     prim_file_new)
PRIM(0x73,  "FILE-ADD",     prim_file_add)
PRIM(0x74,  "FILE-END",     prim_file_end)
PRIM(0x75,  "FILE-DELETE",  prim_file_delete)
PRIM(0x76,  "SCRIPT",       prim_script)
PRIM(0x77,  "ABORT",        prim_abort)
PRIM(0x78,  "I2C",          prim_i2c)
PIN_PRIM(0x79,  "PIN-MODE", prim_pin_mode)
PIN_PRIM(0x7A,  "PIN!",     prim_pin_store)
PIN_PRIM(0x7B,  "PIN@",     prim_pin_fetch)
PRIM(0x7F,  "EXIT",         prim_exit)

#undef PRIM
#undef ALIAS
#undef HOST_PRIM
#undef PIN_PRIM
