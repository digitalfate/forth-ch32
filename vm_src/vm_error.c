// vm_error.c
#include <stdint.h>
#include <stdarg.h>
#include "vm_error.h"
#include "vm_messages.h"
#include "hal.h"

VM_LOCAL jmp_buf *vm_abort = NULL;

void vm_error(const char *fmt, ...) {
    va_list args;

    va_start(args, fmt);
    hal_error(fmt, args);
    va_end(args);

    if (vm_abort) longjmp(*vm_abort, 1);
    hal_halt();
}

uint32_t stack_underflow_handler(const char *stack_name) {
    vm_error(ERR_STACK_UNDERFLOW, stack_name);
    return 0U;
}

uint32_t stack_overflow_handler(const char *stack_name) {
    vm_error(ERR_STACK_OVERFLOW, stack_name);
    return 0U;
}