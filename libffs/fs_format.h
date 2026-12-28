#ifndef _FS_FORMAT_H_
#define _FS_FORMAT_H_

#include <stddef.h>
#include <stdint.h>

#include "global.h"
#include "fs_dict.h"

typedef struct { unsigned char raw[4]; } bytes4;
bytes4 uint32toBytes_impl(uint32_t);
#define uint32toBytes(v) (uint32toBytes_impl((v)).raw)

uint32_t bytesToUint32(const uint8_t raw[4]);
uint32_t bytesToUint16(const uint8_t raw[2]);

void pack_fs_entry(const fs_entry_t *dir, uint8_t raw[DIR_ENTRY_SIZE]);
void unpack_fs_entry(const uint8_t raw[DIR_ENTRY_SIZE], fs_entry_t *dir);

// Pack / unpack 64-byte word entry (Big-Endian)
void pack_word_entry(const fs_word_entry_t *entry, uint8_t raw[WORD_ENTRY_SIZE]);
void unpack_word_entry(const uint8_t raw[WORD_ENTRY_SIZE], fs_word_entry_t *entry);

// blink.fs: such a file gets the Forth flag
int is_forth_name(const char *name, size_t len);

#endif /* _FS_FORMAT_H_ */
