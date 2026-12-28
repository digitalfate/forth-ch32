// fit.c - see fit.h
#include <string.h>

#include "global.h"
#include "fit.h"
#include "fcl_messages.h"

void fit_put(uint8_t *p, uint32_t n) {

    p[0] = (uint8_t)(n >> 24);
    p[1] = (uint8_t)(n >> 16);
    p[2] = (uint8_t)(n >> 8);
    p[3] = (uint8_t)n;
}

uint32_t fit_get(const uint8_t *p) {

    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

int fit_is_blank(const uint8_t *data, int len) {

    while (len > 0 && data[len - 1] == 0xFF) len--;

    return len == 0;
}

// The image fits any flash: the directory grows, all the files move after it. The numbers of
// their sectors are in the directory, in the pointer tables of big files and in the superblock.
// BITMAP.SYS counts from the end of the directory and has bits for 128 MB, it stays as it is

typedef struct {
    uint8_t *data;
    uint32_t first;                             // sector after the directory
    uint32_t end;                               // of the image
    uint32_t shift;
} fit_t;

static uint32_t get_sector(const uint8_t *p) {

    return (uint32_t)p[0] << 8 | p[1];
}

// The flag of a pointer table stays. Returns 0 if the number is wrong
static int move_number(const fit_t *f, uint8_t *p) {
    uint32_t n = get_sector(p), sector = GET_PHYSICAL_SECTOR(n);

    if (n == INVALID_SECTOR) return 1;
    if (sector < f->first || sector >= f->end) return 0;
    n += f->shift;
    p[0] = (uint8_t)(n >> 8);
    p[1] = (uint8_t)n;

    return 1;
}

static int move_file(const fit_t *f, uint8_t *entry) {
    uint8_t *p, *table;
    uint32_t i, k, n, tables = 0;

    for (i = 0; i < MAX_FILE_SECTORS; i++) {
        p = entry + 2 + i * 2;
        n = get_sector(p);
        if (!move_number(f, p)) return 0;
        if (!IS_INDIRECT_SECTOR(n)) continue;
        while (n != INVALID_SECTOR) {           // checked by move_number()
            if (++tables > IMG_TABLES_MAX) return 0;
            table = f->data + GET_PHYSICAL_SECTOR(n) * SECTOR_SIZE;
            n = get_sector(table + INDIRECT_NEXT_IDX * 2);
            for (k = 0; k < PTRS_PER_INDIRECT_SEC; k++)
                if (!move_number(f, table + k * 2)) return 0;
        }
    }
    return 1;
}

// A power loss in the middle of a rewrite, ./vm finishes it at the start
static int is_journal_open(const uint8_t *journal) {
    uint32_t i;

    for (i = 0; i < JOURNAL_SECTORS * SECTOR_SIZE; i += IMG_RECORD)
        if (!fit_is_blank(journal + i, IMG_RECORD) && journal[i + IMG_RECORD - 1] != 0) return 1;

    return 0;
}

const char *fit_image(uint8_t *data, uint32_t size, uint32_t flash) {
    uint32_t fs = fit_get(data + IMG_FS_POS), dir = fit_get(data + IMG_DIR_POS);
    uint32_t journal = fit_get(data + IMG_JOURNAL_POS);
    uint32_t i, dir_new = FS_DIR_SECTORS(flash, fs);
    uint8_t *entry;
    fit_t f = { .data = data, .end = size / SECTOR_SIZE };

    if (size == flash) return NULL;
    f.first = fs / SECTOR_SIZE + dir;
    if (fs % SECTOR_SIZE || fs >= size || dir == 0 || dir >= f.end || f.first >= f.end)
        return ERR_SUPERBLOCK;
    memset(data + size, 0xFF, flash - size);
    fit_put(data + IMG_SIZE_POS, flash);
    if (dir_new <= dir || f.end + dir_new - dir > flash / SECTOR_SIZE) return NULL;
    f.shift = dir_new - dir;

    if (journal != 0xFFFFFFFFU) {
        if (journal < f.first || journal >= f.end || journal + JOURNAL_SECTORS > f.end)
            return ERR_SUPERBLOCK;
        if (is_journal_open(data + journal * SECTOR_SIZE))
            return ERR_NOT_FINISHED;
        fit_put(data + IMG_JOURNAL_POS, journal + f.shift);
    }
    for (i = 0; i < dir * SECTOR_SIZE; i += DIR_ENTRY_SIZE) {
        entry = data + fs + i;
        if (IS_ENTRY_ACTIVE((int8_t)entry[30]) && !move_file(&f, entry))
            return ERR_DIRECTORY;
    }
    fit_put(data + IMG_DIR_POS, dir_new);
    entry = data + f.first * SECTOR_SIZE;
    memmove(entry + f.shift * SECTOR_SIZE, entry, (f.end - f.first) * SECTOR_SIZE);
    memset(entry, 0xFF, f.shift * SECTOR_SIZE);

    return NULL;
}
