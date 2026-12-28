#ifndef _DECODE_H_
#define _DECODE_H_

#include <stdint.h>
#include <stddef.h>
#include "global.h"
#include "fs_dict.h"

// Output modes
#define DECODE_DISASM       0
#define DECODE_DECOMPILE    1

// Options
#define DECODE_OPT_RAW      (1 << 0)   // + hex/ASCII dump
#define DECODE_OPT_PRETTY   (1 << 1)   // group SIMPLE chains onto one line
#define DECODE_OPT_WARN     (1 << 2)   // warn on missing EXIT / padding

typedef struct {
    fs_dict_ctx_t          *dict;
    const fs_word_entry_t **tok_map;       // owned; index = (page<<5)|slot
    uint32_t                tok_map_size;  // 32768
    fs_word_entry_t        *entries;       // owned; stable copies of dict entries
    uint32_t                n_entries;
    uint8_t                *image;         // owned; full image bytes
    size_t                  image_size;
    uint32_t                tok_storage;   // offset from superblock
} decode_ctx_t;

int  decode_open (decode_ctx_t *dc, fs_dict_ctx_t *dict);
void decode_close(decode_ctx_t *dc);

void decode_word(decode_ctx_t *dc, const fs_word_entry_t *e, int mode, int opts, int max_inline);
int  decode_by_name(decode_ctx_t *dc, const char *name, int mode, int opts, int max_inline);
void decode_all(decode_ctx_t *dc, int mode, int opts, int max_inline);

#endif /* _DECODE_H_ */