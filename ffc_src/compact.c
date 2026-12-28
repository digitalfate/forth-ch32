// compact.c - compact copy of an image (ffc -c).
// Deleted dictionary records, deleted files, DIRTY.MAP and the journal stay behind. The words are
// packed again and get new tokens, all calls are switched to them.
// The old image is only read.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>

#include "global.h"
#include "fs.h"
#include "fs_core.h"
#include "fs_dict.h"
#include "fs_format.h"
#include "fs_misc.h"
#include "prims.h"
#include "bytecode.h"
#include "fc_messages.h"
#include "compile.h"

#define IS_SYSTEM_TOKEN(tok)    (((tok) & 0x8000U) == 0)    // page 0: 1-byte calls, never moves

typedef struct {
    fs_word_entry_t entry;
    uint16_t    token;                                  // new token
    int         len;
    int         slots;
    uint8_t     code[PAGE_SIZE];
} item_t;

static uint16_t moved[0x8000];                          // old token index -> new token, 0 = no word

// Read the code of the word (up to PAGE_SIZE bytes) and find its exact length. Returns -1
// if there is none.
int word_code(fs_dict_ctx_t *ctx, const fs_word_entry_t *e, uint8_t *code) {
    uint16_t    token = e->token_id;
    int         start = SLOT(token) * BYTES_PER_SLOT;
    int         size = word_end(ctx, token) - start;
    int         len = size;
    page_t      page;

    page_read(ctx->img->fp, TOK_FLASH_PAGE(ctx->img, token), &page);
    memcpy(code, &page.data[start], (size_t)size);

    while (len > 0 && code[len - 1] == 0xFF) len--;
    // A word ends with EXIT, 0 or (JUMP) and a token. Only the token may have 0xFF at the end
    if (len > 1 && len < size && code[len - 1] >= 0x80 && code[len - 2] == BC_JUMP) len++;
    if (len == 0) {
        fprintf(stderr, ERR_COMPACT_NO_CODE, e->name_len, e->name);
        return -1;
    }
    return len;
}

static int load_code(fs_dict_ctx_t *ctx, item_t *w) {
    int len = word_code(ctx, &w->entry, w->code);

    if (len < 0) return -1;
    w->len = len;
    w->slots = (len + BYTES_PER_SLOT - 1) / BYTES_PER_SLOT;
    return 0;
}

// Long words first. Equal ones keep their order, so compacting twice changes nothing.
static int cmp_items(const void *a, const void *b) {
    const item_t *wa = *(const item_t * const *)a;
    const item_t *wb = *(const item_t * const *)b;

    if (wa->slots != wb->slots) return wb->slots - wa->slots;
    return (int)wa->entry.token_id - (int)wb->entry.token_id;
}

static int relink_call(const item_t *w, uint8_t *p) {
    uint16_t tok = (uint16_t)(((uint16_t)p[0] << 8) | p[1]);

    if (moved[TOK_INDEX(tok)] == 0) {
        fprintf(stderr, ERR_COMPACT_CALL, w->entry.name_len, w->entry.name, tok);
        return -1;
    }
    tok = moved[TOK_INDEX(tok)];
    p[0] = (uint8_t)(tok >> 8);
    p[1] = (uint8_t)tok;
    return 0;
}

static int relink_code(item_t *w) {
    int pc, result = 0;

    if (w->code[0] == BC_DODOES) {                    // CREATEd word: only the DOES> reference
        if (w->code[1] == 0xFF && w->code[2] == 0xFF) return 0;
        return relink_call(w, &w->code[1]);
    }
    for (pc = 0; pc < w->len; pc += bc_op_len(w->code, pc, w->len))
        if (w->code[pc] >= 0x80 && pc + 1 < w->len && relink_call(w, &w->code[pc]) < 0) result = -1;
    return result;
}

static uint32_t count_token_pages(fs_dict_ctx_t *ctx) {
    uint32_t page, count = 0;

    for (page = 1; page < NUMBER_TOK_ST_PAGES; page++)
        if (page_bitmap(ctx, (uint16_t)(page * SLOTS_PER_PAGE)) != 0xFFFFFFFFU) count++;
    return count;
}

static int compact_words(fs_dict_ctx_t *from, fs_dict_ctx_t *to) {
    uint8_t     used[NUMBER_TOK_ST_PAGES] = {0};        // slots taken in every new page
    uint8_t     *storage = safe_malloc(TOK_STORAGE_LEN);
    uint32_t    *bits = safe_malloc(NUMBER_TOK_ST_PAGES * sizeof(uint32_t));
    item_t      *list = safe_malloc((from->total_entries + 1) * sizeof(item_t));
    item_t      **sorted = safe_malloc((from->total_entries + 1) * sizeof(item_t *));
    item_t      *w;
    uint32_t    i, p, count = 0, pages = 1;
    int         result = 0;
    page_t      page;

    memset(moved, 0, sizeof(moved));
    memset(storage, 0xFF, TOK_STORAGE_LEN);
    memset(bits, 0xFF, NUMBER_TOK_ST_PAGES * sizeof(uint32_t));

    for (i = 0; i < from->total_entries; i++) {
        w = &list[count];
        if (fs_dict_get_entry(from, i, &w->entry) < 0 || !IS_WORD_ACTIVE(w->entry.flags)) continue;
        if (load_code(from, w) < 0) result = -1;
        sorted[count++] = w;
    }
    if (result < 0) goto done;

    // The system page stays as it is
    page_read(from->img->fp, from->img->tok_storage / PAGE_SIZE, &page);
    memcpy(storage, page.data, PAGE_SIZE);
    bits[0] = page_bitmap(from, 0);

    // First fit, from long words to short ones
    qsort(sorted, count, sizeof(item_t *), cmp_items);
    for (i = 0; i < count; i++) {
        w = sorted[i];
        w->token = w->entry.token_id;
        if (IS_SYSTEM_TOKEN(w->token)) continue;

        for (p = 1; p < pages && used[p] + w->slots > SLOTS_PER_PAGE; p++);
        if (p >= END_TOK_PAGES) {
            fprintf(stderr, ERR_PAGES_OVERFLOW);
            result = -1;
            goto done;
        }
        if (p == pages) pages++;
        w->token = (uint16_t)MAKE_TOK_REF(p, used[p]);
        bits[p] &= ~((uint32_t)1 << used[p]);
        used[p] = (uint8_t)(used[p] + w->slots);
        moved[TOK_INDEX(w->entry.token_id)] = w->token;
    }
    for (i = 0; i < count; i++) {
        w = &list[i];
        if (relink_code(w) < 0) result = -1;
        memcpy(&storage[TOK_INDEX(w->token) * BYTES_PER_SLOT], w->code, (size_t)w->len);
    }
    if (result < 0) goto done;

    for (p = 0; p < pages; p++) {
        memcpy(page.data, &storage[p * PAGE_SIZE], PAGE_SIZE);
        page_write(to->img->fp, to->img->tok_storage / PAGE_SIZE + p, &page);
        safe_fseek(to->img->fp, to->img->tok_bitmap + TOK_BITMAP_BYTES_PER_PAGE * p, SEEK_SET);
        safe_fwrite(uint32toBytes(bits[p]), 1, TOK_BITMAP_BYTES_PER_PAGE, to->img->fp);
    }
    // The dictionary keeps its order: the last word with the same name wins
    for (i = 0; i < count && result == 0; i++) {
        list[i].entry.token_id = list[i].token;
        list[i].entry.storage_ref = list[i].token;
        result = fs_dict_append(to, &list[i].entry);
    }
    if (result == 0) result = fs_dict_flush(to);
    if (result < 0) fprintf(stderr, ERR_DICT_APPEND);
    else printf(MSG_COMPACT_WORDS, count, count_token_pages(from), pages - 1, from->total_entries, count);

done:
    free(storage);
    free(bits);
    free(list);
    free(sorted);
    return result;
}

static int compact_files(const fs_image_t *from, fs_image_t *to) {
    int         i, bitmap_slot = fs_find_bitmap_slot(from), dirty_slot = fs_find_dirty_slot(from);
    int         entries = (int)from->dir_sectors * 64;
    uint32_t    count = 0;
    const fs_entry_t *e;

    for (i = 0; i < entries; i++) {
        e = &from->dir[i];
        if (!IS_ENTRY_ACTIVE(e->flags) || i == bitmap_slot || i == dirty_slot) continue;
        if (e->dir_id == UIC_DICT && e->name_len == DICT_FILENAME_LEN
            && memcmp(e->name, DICT_FILENAME, DICT_FILENAME_LEN) == 0) continue;
        if (e->dir_id == UIC_SYSTEM && e->name_len == JOURNAL_FILENAME_LEN
            && memcmp(e->name, JOURNAL_FILENAME, JOURNAL_FILENAME_LEN) == 0) continue;
        if (fs_file_copy(to, from, e) < 0) return -1;
        count++;
    }
    printf(MSG_COMPACT_FILES, count, fs_count_free_sectors(from), fs_count_free_sectors(to));
    return 0;
}

// Everything before the filesystem that is not a token page or an entry bit. The new
// image has its own superblock, the rest of sector 0 was the journal of old images
static void copy_reserved_pages(const fs_image_t *from, const fs_image_t *to) {
    uint32_t    p, addr;
    page_t      page;

    for (p = 0; p < from->fs_offset / PAGE_SIZE; p++) {
        addr = p * PAGE_SIZE;
        if (addr >= PAGE_SIZE && addr < SECTOR_SIZE) continue;
        if (addr >= from->tok_bitmap && addr < from->tok_bitmap + TOK_BITMAP_LEN) continue;
        if (addr >= from->tok_storage && addr < from->tok_storage + TOK_STORAGE_LEN) continue;
        page_read(from->fp, p, &page);
        page_write(to->fp, p, &page);
    }
}

int compact_image(char *from, char *to, int force_yes) {
    int             result;
    char            *work;
    fs_image_t      old, img;
    fs_dict_ctx_t   old_dict, dict;

    if (access(from, F_OK) != 0) {                      // fs_mount() would create it
        perror(from);
        return 1;
    }
    if (access(to, F_OK) == 0 && !confirm_prompt(force_yes, MSG_COMPACT_OVERWRITE, to)) {
        fprintf(stderr, ERR_COMPACT_ABORTED);
        return 1;
    }
    fs_image_init(&old);
    if (fs_mount(&old, from, 0)) return 1;

    // The new image has the same layout
    fs_image_init(&img);
    img.flash_size  = old.flash_size;
    img.tok_bitmap  = old.tok_bitmap;
    img.tok_storage = old.tok_storage;
    img.fs_offset   = old.fs_offset;
    img.dir_sectors = old.dir_sectors;
    work = work_image_new(to);
    if (fs_mount(&img, work, 1)) {
        fs_close(&old);
        return 1;
    }
    result = 1;
    if (fs_dict_open(&old_dict, &old) < 0 || fs_dict_open(&dict, &img) < 0) {
        fprintf(stderr, ERR_DICT_OPEN, DICT_FILENAME);
    } else {
        copy_reserved_pages(&old, &img);
        if (compact_words(&old_dict, &dict) == 0 && compact_files(&old, &img) == 0
            && fs_sync(&img) == 0) result = 0;
    }
    fs_close(&old);
    if (fs_close(&img) != 0) {
        perror(PEMSG_CLOSE_FAIL);
        result = 1;
    }
    if (result != 0 || work_image_commit() < 0) {
        fprintf(stderr, ERR_COMPACT_FAILED, to);
        return 1;
    }
    printf(MSG_COMPACT_DONE, to);
    return 0;
}
