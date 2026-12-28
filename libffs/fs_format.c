#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>

#include "global.h"
#include "fs_dict.h"

// The structures have the same places for all fields as the bytes in the flash, so an entry may
// be read into its structure and unpacked there: raw == the structure
_Static_assert(offsetof(fs_entry_t, flags) == 30 && offsetof(fs_entry_t, name) == 32
    && sizeof(fs_entry_t) == DIR_ENTRY_SIZE, "fs_entry_t");
_Static_assert(offsetof(fs_word_entry_t, flags) == 6 && offsetof(fs_word_entry_t, name) == 8
    && offsetof(fs_word_entry_t, src_file) == 32 && sizeof(fs_word_entry_t) >= WORD_ENTRY_SIZE,
    "fs_word_entry_t");

typedef struct {
    unsigned char raw[4];
} bytes4;

// 4-byte structure wrapper
bytes4 uint32toBytes_impl(uint32_t v) {
    bytes4 b;

    b.raw[0] = (v >> 24) & 0xFF;
    b.raw[1] = (v >> 16) & 0xFF;
    b.raw[2] = (v >> 8)  & 0xFF;
    b.raw[3] =  v        & 0xFF;
    return b;
}

uint32_t bytesToUint32(const uint8_t raw[4]) {

    return ((uint32_t)raw[0] << 24) |
           ((uint32_t)raw[1] << 16) |
           ((uint32_t)raw[2] << 8)  |
            (uint32_t)raw[3];
}

uint32_t bytesToUint16(const uint8_t raw[2]) {

    return ((uint16_t)raw[0] << 8) | raw[1];
}

// "[10,1]" or "[*,*]"
const char *uic_text(uint16_t uic, char buf[UIC_TEXT_LEN]) {

    if (uic == UIC_UNASSIGNED) snprintf(buf, UIC_TEXT_LEN, "[*,*]");
    else snprintf(buf, UIC_TEXT_LEN, "[%u,%u]", GET_UIC_GROUP(uic), GET_UIC_USER(uic));
    return buf;
}

static int uic_part(const char **p, char delim) {
    const char *s = *p;
    int val = 0;

    if (*s == '*') {
        val = 255;
        s++;
    } else {
        if (*s < '0' || *s > '9') return -1;
        for (; *s >= '0' && *s <= '9'; s++)
            if ((val = val * 10 + *s - '0') > 255) return -1;
    }
    if (*s != delim) return -1;
    *p = s + 1;
    return val;
}

int32_t uic_parse(const char **p, char end) {
    int grp, usr;

    if ((grp = uic_part(p, ',')) < 0 || (usr = uic_part(p, end)) < 0) return -1;
    return (int32_t)MAKE_UIC(grp, usr);
}

// Pack structure to 64 bytes array (Big-Endian)
void pack_fs_entry(const fs_entry_t *dir, uint8_t raw[DIR_ENTRY_SIZE]) {
    uint8_t len;
    int i;

    memset(raw, 0xFF, DIR_ENTRY_SIZE);				// preserve untouched bytes as flash-friendly  0xFF

    if (IS_ENTRY_FREE(dir->flags)) return;

    raw[0] = (dir->dir_id >> 8) & 0xFF;
    raw[1] =  dir->dir_id       & 0xFF;

    for (i = 0; i < MAX_FILE_SECTORS; i++) {
        raw[2 + i * 2]     = (dir->sectors[i] >> 8) & 0xFF;
        raw[2 + i * 2 + 1] =  dir->sectors[i]       & 0xFF;
    }
    raw[30] = dir->flags;

    len = (dir->name_len > MAX_FILENAME_LEN) ? MAX_FILENAME_LEN : dir->name_len;
    raw[31] = len;
    if (len > 0)
        memcpy(&raw[32], dir->name, len);
}

// Unpack 64-byte raw vector (Big-Endian) into fs_entry_t structure
void unpack_fs_entry(const uint8_t raw[DIR_ENTRY_SIZE], fs_entry_t *dir) {
    uint32_t i;
    uint8_t len;

    dir->dir_id = ((uint16_t)raw[0] << 8) | raw[1];

    for (i = 0; i < MAX_FILE_SECTORS; i++) {
        dir->sectors[i] = ((uint16_t)raw[2 + i * 2] << 8) | raw[2 + i * 2 + 1];
    }
    dir->flags = (int8_t)raw[30];

    len = raw[31];
    if (len > MAX_FILENAME_LEN) {
        len = IS_ENTRY_FREE(dir->flags) ? 0: MAX_FILENAME_LEN; // Guard against corrupted or erased (0xFF) entries
    }
    dir->name_len = len;

    memmove(dir->name, &raw[32], len);
    memset(dir->name + len, 0, sizeof(dir->name) - len);
}

void pack_word_entry(const fs_word_entry_t *entry, uint8_t raw[WORD_ENTRY_SIZE]) {
    uint8_t len;
    size_t slen;

    memset(raw, 0xFF, WORD_ENTRY_SIZE);
    if (IS_WORD_FREE(entry->flags)) return;

    raw[0] = (entry->token_id >> 8) & 0xFF;
    raw[1] =  entry->token_id       & 0xFF;

    raw[2] = (entry->storage_ref >> 8) & 0xFF;
    raw[3] =  entry->storage_ref       & 0xFF;

    raw[4] = (entry->src_uic >> 8) & 0xFF;
    raw[5] =  entry->src_uic       & 0xFF;

    raw[6] = (uint8_t)entry->flags;

    len = (entry->name_len > MAX_WORD_NAME_LEN) ? MAX_WORD_NAME_LEN : entry->name_len;
    raw[7] = len;
    if (len > 0) {
        memcpy(&raw[8], entry->name, len);
    }

    // Copy source filename up to MAX_FILENAME_LEN (keep remaining bytes 0xFF)
    slen = strnlen(entry->src_file, MAX_FILENAME_LEN);
    if (slen > 0 && (uint8_t)entry->src_file[0] != 0xFF) {
        memcpy(&raw[32], entry->src_file, slen);
    }
}

void unpack_word_entry(const uint8_t raw[WORD_ENTRY_SIZE], fs_word_entry_t *entry) {
    uint8_t len, c;
    size_t i;

    entry->token_id    = ((uint16_t)raw[0] << 8) | raw[1];
    entry->storage_ref = ((uint16_t)raw[2] << 8) | raw[3];
    entry->src_uic     = ((uint16_t)raw[4] << 8) | raw[5];
    entry->flags       = (int8_t)raw[6];

    len = raw[7];
    if (len > MAX_WORD_NAME_LEN) {
        len = IS_WORD_FREE(entry->flags) ? 0 : MAX_WORD_NAME_LEN;
    }
    entry->name_len = len;

    memmove(entry->name, &raw[8], len);
    memset(entry->name + len, 0, sizeof(entry->name) - len);

    for (i = 0; i < MAX_FILENAME_LEN; i++) {
        c = raw[32 + i];
        if (c == 0xFF || c == 0x00) break;
        entry->src_file[i] = (char)c;
    }
    memset(entry->src_file + i, 0, sizeof(entry->src_file) - i);
    entry->src_file[MAX_FILENAME_LEN - 1] = '\0';
}

int is_forth_name(const char *name, size_t len) {

    return len > 3 && memcmp(name + len - 3, ".fs", 3) == 0;
}
