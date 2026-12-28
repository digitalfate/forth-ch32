#ifndef _PRIMS_H_
#define _PRIMS_H_

#include "opcodes.h"

// Built-in Forth primitive lookup table (case-insensitive).
// IDs must match prim_tbl[] definitions in primitives.h (0x20 - 0x7F).
#define PRIM(id, name, func) { name, id },
#define ALIAS(id, name, func) { name, id },
#define PIN_PRIM(id, name, func) { name, id },

static const struct { const char *name; uint8_t id; } g_prims[] = {
#include "prims_def.h"
};

#endif /* _PRIMS_H_ */
