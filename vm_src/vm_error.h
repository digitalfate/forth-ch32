// vm_error.h
#ifndef VM_ERROR_H
#define VM_ERROR_H

#include "global.h"
#include <setjmp.h>
#include <stdint.h>

// vm_error() jumps here (REPL, tasks), NULL: it terminates the program
extern VM_LOCAL jmp_buf *vm_abort;

#if defined(__GNUC__) || defined(__clang__)
#define PRINTF_FMT(fmt_idx, arg_idx) __attribute__((format(printf, fmt_idx, arg_idx)))
#else
#define PRINTF_FMT(fmt_idx, arg_idx)
#endif

void vm_error(const char *fmt, ...) PRINTF_FMT(1, 2);

// Stack error handlers returning a dummy value (0U) for ternary expressions
uint32_t stack_overflow_handler(const char *stack_name);
uint32_t stack_underflow_handler(const char *stack_name);

#endif // VM_ERROR_H
