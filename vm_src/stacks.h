#ifndef STACKS_H
#define STACKS_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "vm.h"
#include "vm_error.h"

// Current stack pointers pointing to the next free slot (defined in .c)
extern VM_LOCAL uint32_t				*SP;
extern VM_LOCAL uint32_t				*RP;
extern VM_LOCAL uint32_t				*UP;
extern VM_LOCAL uint32_t				HP;						// First free byte of the ALLOT area (VM address)

extern VM_LOCAL uint32_t *SP_low;                        // Bottom of the data stack for the running task
extern VM_LOCAL uint32_t HP_low;                         // ALLOT cannot give back memory below it

#define RAM_FILL            0xA5A5A5A5U         // in the free cells, see lib/ram.fs
void prim_ram_fill(void);

// DEBUG ON/OFF in the REPL: 0 turns the boundary checks below off
extern VM_LOCAL uint8_t					stack_checks;

// Stack boundary checks (cast to size_t to prevent pointer alias UB in GCC)
#define STACKS_CAN_PUSH()   (!stack_checks || (size_t)SP < (size_t)RP)
#define SP_CAN_POP()        (!stack_checks || (size_t)SP > (size_t)SP_low)
#define RP_CAN_POP()        (!stack_checks || (size_t)RP < (size_t)RP_BASE)
#define UP_CAN_POP()        (!stack_checks || (size_t)UP < (size_t)UP_BASE)
// UP must not reach the ALLOT area below it
#define UP_CAN_PUSH()       (!stack_checks || (size_t)UP >= (size_t)(MEM_BASE + HP))
// Bytes between the ALLOT area and the last used cell of UP
#define HEAP_FREE()         ((uint32_t)((size_t)(UP + 1) - (size_t)(MEM_BASE + HP)))

// Stack depth in 32-bit words
#define SP_DEPTH()			((size_t)(SP - SP_BASE))

// Safe stack operations (bounds-checked via ternary expressions)
// Grow up
#define PUSH_SP(v)			(STACKS_CAN_PUSH() ? (*SP++ = (uint32_t)(v)) : stack_overflow_handler("SP"))
#define POP_SP()			(SP_CAN_POP()      ? (*--SP)		: stack_underflow_handler("SP"))
#define PEEK_SP()			(SP_CAN_POP()      ? (*(SP - 1))	: stack_underflow_handler("SP"))
// Grow down
#define PUSH_RP(v)			(STACKS_CAN_PUSH() ? (*RP-- = (uint32_t)(v)) : stack_overflow_handler("RP"))
#define POP_RP()			(RP_CAN_POP()      ? (*++RP)		: stack_underflow_handler("RP"))
// Grow down
#define PUSH_UP(v)			(UP_CAN_PUSH()     ? (*UP-- = (uint32_t)(v)) : stack_overflow_handler("UP"))
#define POP_UP()			(UP_CAN_POP()      ? (*++UP)		: stack_underflow_handler("UP"))
#define PEEK_UP()			(*(UP + 1))
#define PEEK_UP_N(n)		(*(UP + 1 + (n)))

#endif // STACKS_H
