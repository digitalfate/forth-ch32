// bytecode.c - bytecode helpers shared by ffc and the VM compiler
#include <stdint.h>
#include <string.h>

#include "bytecode.h"

#define MAX_HOPS		32							// BRANCH to BRANCH to ...

#define IS_CALL(op)			((op) < 0x20 || (op) >= 0x80)
#define SET_TARGET(map, a)	((map)[(a) >> 3] |= (uint8_t)(1U << ((a) & 7)))
#define IS_TARGET(map, a)	(((map)[(a) >> 3] >> ((a) & 7)) & 1U)

// Instructions with a 1-byte target inside the word
static int has_target(uint8_t op) {

    return op == BC_LOOP || op == BC_PLUS_LOOP || op == BC_LEAVE
        || op == BC_0BRANCH || op == BC_BRANCH;
}

int bc_op_len(const uint8_t *code, int pc, int end) {
    int len;

    if (code[pc] >= 0x80) return 2;
    if (has_target(code[pc])) return 2;

    switch (code[pc]) {
        case BC_LIT: case BC_LITNEG:
            return 2;
        case BC_LIT16:
            return 3;
        case BC_LIT32:
            return 5;
        case BC_DOT_QUOTE:
            for (len = 1; pc + len < end && code[pc + len] != 0; len++);
            return len + 1;
        case BC_S_QUOTE:
            return (pc + 1 < end) ? 2 + code[pc + 1] : 2;
        case BC_FIND:                                   // UIC (2), length, name
            return (pc + 3 < end) ? 4 + code[pc + 3] : 4;
        default:
            return 1;
    }
}

int bc_compile_only(uint8_t id) {

    switch (id) {
        case BC_TO_R: case BC_FROM_R: case BC_R_FETCH:
        case BC_LIT: case BC_LITNEG: case BC_LIT16: case BC_LIT32:
        case BC_DOT_QUOTE: case BC_S_QUOTE:
        case BC_DODOES: case BC_DOES:
        case BC_J: case BC_DO: case BC_LOOP:
        case BC_0BRANCH: case BC_BRANCH: case BC_EXIT:
        case BC_PLUS_LOOP: case BC_LEAVE: case BC_UNLOOP:
        case BC_JUMP: case BC_FIND: case BC_TICK:
            return 1;
        default:
            return 0;
    }
}

// Does the BRANCH at pc lead to EXIT, maybe through other BRANCHes?
static int leads_to_exit(const uint8_t *code, int len, int pc) {
    int hops;

    for (hops = 0; hops < MAX_HOPS && pc < len && code[pc] == BC_BRANCH; hops++)
        pc = code[pc + 1];

    return pc < len && code[pc] == BC_EXIT;
}

int bc_tail_calls(uint8_t *code, int len, int max) {
    uint8_t	target[32];								// 1 bit per byte of the page
    int		pc, next, changed, last_call;

    do {
        changed = 0;
        last_call = -1;
        memset(target, 0, sizeof(target));
        for (pc = 0; pc < len; pc += bc_op_len(code, pc, len))
            if (has_target(code[pc])) SET_TARGET(target, code[pc + 1]);

        for (pc = 0; pc < len; pc = next) {
            next = pc + bc_op_len(code, pc, len);
            if (code[pc] == BC_JUMP || code[pc] == BC_TICK) {
                // Already done, or the token is only a number: skip it too
                next += bc_op_len(code, next, len);
                continue;
            }
            if (!IS_CALL(code[pc]) || next >= len) continue;
            if (next == len - 1 && code[next] == BC_EXIT) last_call = pc;
            if (IS_TARGET(target, next)) continue;	// others come here and need the return

            if (code[next] == BC_BRANCH) {
                if (!leads_to_exit(code, len, next)) continue;
                code[next + 1] = BC_EXIT;			// never executed, keeps the size
            } else if (code[next] != BC_EXIT) {
                continue;
            }
            memmove(&code[pc + 1], &code[pc], (size_t)(next - pc));
            code[pc] = BC_JUMP;
            next++;
            changed = 1;
        }
    } while (changed);

    // The last call before an EXIT that is also a branch target: EXIT moves by 1 byte
    if (last_call < 0 || len >= max || len > 255) return len;

    for (pc = 0; pc < len; pc += bc_op_len(code, pc, len))
        if (has_target(code[pc]) && code[pc + 1] == len - 1) code[pc + 1]++;
    memmove(&code[last_call + 1], &code[last_call], (size_t)(len - last_call));
    code[last_call] = BC_JUMP;

    return len + 1;
}
