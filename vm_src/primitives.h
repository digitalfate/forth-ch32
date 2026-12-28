#ifndef _PRIMITIES_H_
#define _PRIMITIES_H_

void empty(void);

#define ALIAS(id, name, func)
#define PRIM(id, name, func) void func(void);
#include "prims_def.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
const func_ptr_t prim_tbl[] = {
    [0x00 ... 0x7F] = empty,			// index 0-31 reserved for vectors (system page 0)

#define PRIM(id, name, func) [id] = func,
#include "prims_def.h"

};
#pragma GCC diagnostic pop

extern VM_LOCAL uint32_t	*SP;
extern VM_LOCAL uint32_t	*RP;
extern VM_LOCAL uint32_t	*UP;
extern VM_LOCAL uint16_t	IP;
extern VM_LOCAL uint16_t	Token_ptr;

// definitions from main.c
uint8_t get_byte();
uint16_t get_word();
uint32_t get_dword();

uint16_t get_token(void);
uint8_t* map_virtual_address(uint32_t);

#endif /* _PRIMITIES_H_ */
