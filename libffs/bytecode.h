// bytecode.h - bytecode helpers shared by ffc and the VM compiler
#ifndef _BYTECODE_H_
#define _BYTECODE_H_

#include <stdint.h>

#include "opcodes.h"

// Length of the instruction at code[pc] with its inline operand.
// (JUMP) and (') count as 1 byte: the token after them is read as a separate call, so
// everything that looks for calls of a word finds these too.
int bc_op_len(const uint8_t *code, int pc, int end);

// Primitives that need inline bytecode or a loop/return frame of a colon definition:
// they have no sense in the REPL and for EXECUTE
int bc_compile_only(uint8_t id);

// Tail calls: "call, return" becomes (JUMP). Works in place on a finished colon
// definition with 2-byte tokens. The code may grow by 1 byte, but not over max.
// Returns the new length.
int bc_tail_calls(uint8_t *code, int len, int max);

#endif /* _BYTECODE_H_ */
