// source.h - text files of the filesystem, they end with 0xFF
#ifndef SOURCE_H
#define SOURCE_H

#include <stdint.h>
#include "global.h"
#include "fs_boot.h"

#define SOURCE_BYTES    32U                     // PAGE_SIZE is a multiple of it

typedef struct {
    fs_entry_t  file;
    uint32_t    block;                          // which part of the file is in buf
    uint8_t     buf[SOURCE_BYTES];              // small: it is on the stack during LOAD
} source_t;

int source_open(source_t *s, uint16_t uic, const char *name);   // 1 = there is such file
int source_char(void *source, uint32_t pos);    // character at pos, -1 after the end of the file

#endif /* SOURCE_H */
