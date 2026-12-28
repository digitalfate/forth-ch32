// opcodes.h - names for the numbers of the primitives. The numbers are only in prims_def.h
#ifndef OPCODES_H
#define OPCODES_H

#define PRIM(id, name, func)        OP_##func = id,
#define HOST_PRIM(id, name, func)   OP_##func = id,
#define PIN_PRIM(id, name, func)    OP_##func = id,

enum {
#include "../vm_src/prims_def.h"
};

// The primitives that the compilers and other tools know by name
#define BC_GREATER          OP_prim_greater
#define BC_TO_R             OP_prim_toR
#define BC_FROM_R           OP_prim_fromR
#define BC_R_FETCH          OP_prim_rfetch
#define BC_LIT              OP_prim_lit
#define BC_LITNEG           OP_prim_lit_neg8
#define BC_LIT16            OP_prim_lit16
#define BC_LIT32            OP_prim_lit32
#define BC_DOT_QUOTE        OP_prim_dot_quote
#define BC_S_QUOTE          OP_prim_s_quote
#define BC_DODOES           OP_prim_dodoes
#define BC_DOES             OP_prim_does
#define BC_J                OP_prim_j
#define BC_DO               OP_prim_do
#define BC_LOOP             OP_prim_loop
#define BC_0BRANCH          OP_prim_cbranch
#define BC_BRANCH           OP_prim_branch
#define BC_EXIT             OP_prim_exit
#define BC_PLUS_LOOP        OP_prim_plus_loop
#define BC_LEAVE            OP_prim_leave
#define BC_UNLOOP           OP_prim_unloop
#define BC_0GREATER         OP_prim_0greater
#define BC_JUMP             OP_prim_jump
#define BC_FIND             OP_prim_find
#define BC_TICK             OP_prim_tick

#endif
