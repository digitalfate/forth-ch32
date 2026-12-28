#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "global.h"
#include "fs_core.h"
#include "fs.h"
#include "fs_dict.h"
#include "fs_format.h"

#define TOK_REF_PAGE(ref)		((ref >> 5) & 0x3FFU)
#define TOK_REF_SLOT(ref)		(ref & 0x1FU)

// Ensure relative file page 'rel_page' is allocated in [0,1]DICT.SYS and return its global Flash page
static uint32_t dict_ensure_flash_page(fs_dict_ctx_t *ctx, uint32_t rel_page) {
    uint32_t flash_page;
    fs_entry_t *e = &ctx->img->dir[ctx->dir_slot];
    uint32_t rel_sector = rel_page >> 4;
    uint32_t page_in_sec = rel_page & 0x0FU;
    uint32_t direct_slots = 0;
    uint32_t indirect_offset, chain_hops, ptr_idx, hop;
    uint32_t next_flash_page, next_byte_off, target_ind_page, byte_off;
    uint16_t new_sec, first_ind, displaced_sec, ind_phys_sec, next_ind, alloc_next;
    page_t ind_page;

    flash_page = file_get_flash_page(ctx->img, &ctx->img->dir[ctx->dir_slot], rel_page);
    if (flash_page != 0) {
        return flash_page;
    }

    // Need to allocate a new 4KB sector for this relative sector index
    new_sec = fs_alloc_sector(ctx->img);
    if (new_sec == INVALID_SECTOR) return 0;

    // Count existing direct slots
    while (direct_slots < MAX_FILE_SECTORS &&
           e->sectors[direct_slots] != INVALID_SECTOR &&
           !IS_INDIRECT_SECTOR(e->sectors[direct_slots])) {
        direct_slots++;
    }

    // The last slot is always indirect: DICT.SYS grows in place, and on NOR a
    // direct sector number there could not be turned into an indirect marker.
    if (direct_slots < MAX_FILE_SECTORS - 1 && rel_sector < MAX_FILE_SECTORS - 1 &&
        !IS_INDIRECT_SECTOR(e->sectors[direct_slots])) {
        e->sectors[rel_sector] = new_sec;
        return SECTOR_TO_PAGE(new_sec) + page_in_sec;
    }

    // Indirect addressing needed (>= 14 sectors)
    if (!IS_INDIRECT_SECTOR(e->sectors[MAX_FILE_SECTORS - 1])) {
        first_ind = alloc_indirect_sector(ctx->img);
        if (first_ind == INVALID_SECTOR) {
            fs_free_sector(ctx->img, new_sec);
            return 0;
        }
        displaced_sec = e->sectors[MAX_FILE_SECTORS - 1];
        e->sectors[MAX_FILE_SECTORS - 1] = first_ind | INDIRECT_SECTOR_FLAG;

        // Older images have 14 direct sectors: move the 14th into the table
        if (displaced_sec != INVALID_SECTOR) {
            memset(ind_page.data, 0xFF, PAGE_SIZE);
            ind_page.data[0] = (displaced_sec >> 8) & 0xFF;
            ind_page.data[1] =  displaced_sec       & 0xFF;
            page_write(ctx->img->fp, SECTOR_TO_PAGE(first_ind), &ind_page);
        }
        direct_slots = MAX_FILE_SECTORS - 1;
    }

    indirect_offset = rel_sector - direct_slots;
    chain_hops = indirect_offset / DATA_PTRS_PER_IND_SEC;
    ptr_idx    = indirect_offset % DATA_PTRS_PER_IND_SEC;

    ind_phys_sec = GET_PHYSICAL_SECTOR(e->sectors[direct_slots]);

    for (hop = 0; hop < chain_hops; hop++) {
        next_flash_page = SECTOR_TO_PAGE(ind_phys_sec) + (INDIRECT_NEXT_IDX >> 7);
        next_byte_off   = (INDIRECT_NEXT_IDX & 0x7FU) * 2;
        page_read(ctx->img->fp, next_flash_page, &ind_page);

        next_ind = ((uint16_t)ind_page.data[next_byte_off] << 8) |
                    ind_page.data[next_byte_off + 1];

        if (next_ind == INVALID_SECTOR) {
            alloc_next = alloc_indirect_sector(ctx->img);
            if (alloc_next == INVALID_SECTOR) {
                fs_free_sector(ctx->img, new_sec);
                return 0;
            }
            ind_page.data[next_byte_off]     = (alloc_next >> 8) & 0xFF;
            ind_page.data[next_byte_off + 1] =  alloc_next       & 0xFF;
            page_write(ctx->img->fp, next_flash_page, &ind_page);
            ind_phys_sec = alloc_next;
        } else {
            ind_phys_sec = GET_PHYSICAL_SECTOR(next_ind);
        }
    }

    target_ind_page = SECTOR_TO_PAGE(ind_phys_sec) + (ptr_idx >> 7);
    byte_off        = (ptr_idx & 0x7FU) * 2;

    page_read(ctx->img->fp, target_ind_page, &ind_page);
    ind_page.data[byte_off]     = (new_sec >> 8) & 0xFF;
    ind_page.data[byte_off + 1] =  new_sec       & 0xFF;
    page_write(ctx->img->fp, target_ind_page, &ind_page);

    return SECTOR_TO_PAGE(new_sec) + page_in_sec;
}

int fs_dict_open(fs_dict_ctx_t *ctx, fs_image_t *img) {
    int slot;
    uint32_t used_pages, last_page_idx, flash_page, j;
    uint32_t entries_in_last = 0;
    fs_word_entry_t tmp;

    memset(ctx, 0, sizeof(*ctx));
    ctx->img = img;
    memset(ctx->tail_page.data, 0xFF, PAGE_SIZE);

    slot = fs_find_file(img, UIC_DICT, DICT_FILENAME, DICT_FILENAME_LEN);
    if (slot < 0) {
        // Create [0,1]DICT.SYS in directory table (initially 0 sectors, allocated lazily on first flush)
        slot = fs_find_free_slot(img);
        if (slot < 0) return -1;

        memset(&img->dir[slot], 0xFF, sizeof(fs_entry_t));
        img->dir[slot].dir_id   = UIC_DICT;
        img->dir[slot].flags    = FLAGS_FILE_SYSTEM;
        img->dir[slot].name_len = DICT_FILENAME_LEN;
        memcpy(img->dir[slot].name, DICT_FILENAME, DICT_FILENAME_LEN);

        ctx->dir_slot        = slot;
        ctx->total_entries   = 0;
        ctx->cached_page_idx = 0;
        return 0;
    }

    ctx->dir_slot = slot;
    used_pages = fs_count_file_pages(img, &img->dir[slot], NULL, NULL);
    if (used_pages == 0) {
        ctx->total_entries   = 0;
        ctx->cached_page_idx = 0;
        return 0;
    }

    // Load the last used page into tail_page and count valid entries inside it.
    // Sectors at the end may be empty after lib/clean.fs
    do {
        last_page_idx = --used_pages;
        flash_page = file_get_flash_page(img, &img->dir[slot], last_page_idx);
        if (flash_page == 0) return -1;

        page_read(img->fp, flash_page, &ctx->tail_page);
        unpack_word_entry(ctx->tail_page.data, &tmp);
    } while (used_pages > 0 && IS_WORD_FREE(tmp.flags));
    used_pages++;

    for (j = 0; j < WORDS_PER_PAGE; j++) {
        unpack_word_entry(&ctx->tail_page.data[j * WORD_ENTRY_SIZE], &tmp);
        if (IS_WORD_FREE(tmp.flags)) break;
        entries_in_last++;
    }

    if (entries_in_last == WORDS_PER_PAGE) {
        // Last page on Flash is completely full; prepare a fresh blank tail page for next append
        ctx->total_entries   = used_pages * WORDS_PER_PAGE;
        ctx->cached_page_idx = used_pages;
        memset(ctx->tail_page.data, 0xFF, PAGE_SIZE);
    } else {
        ctx->total_entries   = last_page_idx * WORDS_PER_PAGE + entries_in_last;
        ctx->cached_page_idx = last_page_idx;
    }

    return 0;
}

int fs_dict_append(fs_dict_ctx_t *ctx, const fs_word_entry_t *entry) {
    uint32_t slot_in_page = ctx->total_entries % WORDS_PER_PAGE;
    uint32_t flash_page;

    pack_word_entry(entry, &ctx->tail_page.data[slot_in_page * WORD_ENTRY_SIZE]);
    ctx->total_entries++;
    ctx->tail_dirty = 1;

    // When a 256-byte page becomes full (4 entries), write it immediately to Flash
    if ((ctx->total_entries % WORDS_PER_PAGE) == 0) {
        flash_page = dict_ensure_flash_page(ctx, ctx->cached_page_idx);
        if (flash_page == 0) return -1;

        page_write(ctx->img->fp, flash_page, &ctx->tail_page);
        ctx->cached_page_idx++;
        memset(ctx->tail_page.data, 0xFF, PAGE_SIZE);
        ctx->tail_dirty = 0;
    }

    return 0;
}

int fs_dict_flush(fs_dict_ctx_t *ctx) {
    uint32_t flash_page;

    if (ctx->tail_dirty) {
        flash_page = dict_ensure_flash_page(ctx, ctx->cached_page_idx);
        if (flash_page == 0) return -1;

        page_write(ctx->img->fp, flash_page, &ctx->tail_page);
        ctx->tail_dirty = 0;
    }
    return fs_sync(ctx->img);
}

// Helper: read entry at global index 'idx' (transparently checking RAM tail_page or Flash)
static int dict_read_entry(const fs_dict_ctx_t *ctx, uint32_t idx, fs_word_entry_t *out) {
    uint32_t rel_page = idx / WORDS_PER_PAGE;
    uint32_t slot     = idx % WORDS_PER_PAGE;
    uint32_t flash_page;
    page_t page;

    if (idx >= ctx->total_entries) return -1;

    if (rel_page == ctx->cached_page_idx) {
        unpack_word_entry(&ctx->tail_page.data[slot * WORD_ENTRY_SIZE], out);
        return 0;
    }

    flash_page = file_get_flash_page(ctx->img, &ctx->img->dir[ctx->dir_slot], rel_page);
    if (flash_page == 0) return -1;

    page_read(ctx->img->fp, flash_page, &page);
    unpack_word_entry(&page.data[slot * WORD_ENTRY_SIZE], out);
    return 0;
}

int fs_dict_find_by_name(const fs_dict_ctx_t *ctx, int32_t uic, const char *name, uint8_t len,
                         fs_word_entry_t *out_entry) {
    uint32_t i;
    fs_word_entry_t cur;

    if (ctx->total_entries == 0 || len == 0 || len > MAX_WORD_NAME_LEN) return -1;

    for (i = ctx->total_entries; i > 0; i--) {
        if (dict_read_entry(ctx, i - 1, &cur) < 0) continue;
        if (!IS_WORD_ACTIVE(cur.flags) || IS_WORD_SMUDGED(cur.flags)) continue;
        if (uic >= 0 && cur.src_uic != (uint16_t)uic) continue;
        if (uic == FIND_SYSTEM_PAGE && (cur.token_id & 0x8000U)) continue;

        if (cur.name_len == len && memcmp(cur.name, name, len) == 0) {
            if (out_entry) *out_entry = cur;
            return (int)(i - 1);
        }
    }
    return -1;
}

int fs_dict_find_by_token(const fs_dict_ctx_t *ctx, uint16_t token_id,
    fs_word_entry_t *out_entry) {

    uint32_t i;
    fs_word_entry_t cur;

    if (ctx->total_entries == 0) return -1;

    for (i = ctx->total_entries; i > 0; i--) {
        if (dict_read_entry(ctx, i - 1, &cur) < 0) continue;
        if (!IS_WORD_ACTIVE(cur.flags)) continue;

        if (cur.token_id == token_id) {
            if (out_entry) *out_entry = cur;
            return (int)(i - 1);
        }
    }
    return -1;
}

void fs_dict_list(const fs_dict_ctx_t *ctx, const char *src_filter) {
    fs_word_entry_t cur;
    uint32_t shown = 0;
    uint32_t i;
    char stor_str[16], flg[4], uic_str[12];

    printf("\nDictionary (%s, %u entries):\n", DICT_FILENAME, ctx->total_entries);
    printf("%-6s %-10s %-24s %-6s %-9s %s\n",
           "Token", "Storage", "Word", "Flags", "SrcUIC", "Source File");
    printf("-----------------------------------------------------------------------------\n");

    for (i = 0; i < ctx->total_entries; i++) {
        if (dict_read_entry(ctx, i, &cur) < 0) continue;
        if (!IS_WORD_ACTIVE(cur.flags)) continue;
        if (src_filter && strncmp(cur.src_file, src_filter, MAX_FILENAME_LEN) != 0) continue;

        snprintf(stor_str, sizeof(stor_str), "%u:%u",
            TOK_REF_PAGE(cur.storage_ref), TOK_REF_SLOT(cur.storage_ref));

        flg[0] = IS_WORD_IMMEDIATE(cur.flags) ? 'I' : '-';
        flg[1] = IS_WORD_SMUDGED(cur.flags)   ? 'H' : '-';
        flg[2] = IS_WORD_PRIMITIVE(cur.flags) ? 'P' : 'F';
        flg[3] = '\0';

        if (cur.src_uic == UIC_UNASSIGNED)
            snprintf(uic_str, sizeof(uic_str), "[*,*]");
        else
            snprintf(uic_str, sizeof(uic_str), "[%u,%u]",
                     GET_UIC_GROUP(cur.src_uic), GET_UIC_USER(cur.src_uic));

        printf("0x%04X %-10s %-24.*s %-6s %-9s %s\n",
               cur.token_id, stor_str, cur.name_len, cur.name, flg, uic_str,
               cur.src_file[0] ? cur.src_file : "<console>");
        shown++;
    }
    printf("Total active words shown: %u\n\n", shown);
}

int fs_dict_delete(fs_dict_ctx_t *ctx, uint32_t idx) {
    uint32_t rel_page = idx / WORDS_PER_PAGE;
    uint32_t flags_off = (idx % WORDS_PER_PAGE) * WORD_ENTRY_SIZE + 6;
    uint32_t flash_page;
    page_t page;

    if (idx >= ctx->total_entries) return -1;

    if (rel_page == ctx->cached_page_idx) {
        ctx->tail_page.data[flags_off] &= (uint8_t)~WFLAG_BIT_DELETED;
        ctx->tail_dirty = 1;
        return 0;
    }
    flash_page = file_get_flash_page(ctx->img, &ctx->img->dir[ctx->dir_slot], rel_page);
    if (flash_page == 0) return -1;

    page_read(ctx->img->fp, flash_page, &page);
    page.data[flags_off] &= (uint8_t)~WFLAG_BIT_DELETED;
    page_write(ctx->img->fp, flash_page, &page);
    return 0;
}

int fs_dict_get_entry(const fs_dict_ctx_t *ctx, uint32_t idx, fs_word_entry_t *out)
{
    return dict_read_entry(ctx, idx, out);
}
