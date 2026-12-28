// replace.c - replacing existing words (ffc -r).
// The new version gets a new token, callers of the old one are switched to it,
// then the old code is erased and its entry bit in the token bitmap is released.
// All work is done on a copy of the image: after any error the original is intact.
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

int				replace_words = 0;						// Set via -r flag

uint16_t		unit_uic = UIC_UNASSIGNED;				// Set via -u or -D

#define TOK_GONE			1U							// in new_token: removed without a new version

typedef struct {
    uint16_t	token;
    uint8_t		name_len;
    char		name[MAX_WORD_NAME_LEN];
} old_word_t;

static old_word_t *old_words = NULL;					// words of the unit before this run
static uint32_t	old_count = 0;
static int		lost_calls = 0;							// calls of words that are gone

static uint16_t	new_token[0x8000];						// old token index -> new token, 0 = not replaced
static char		*work_name = NULL;						// copy of the image being changed
static char		*image_name = NULL;

///////////////////////////////////////////////////////////////////////////////
// Working copy of the image

static void work_image_drop(void) {

    if (work_name) remove(work_name);
}

// Name for a new working image. The file is removed at exit unless it is committed.
char *work_image_new(char *name) {

    image_name = name;
    work_name = safe_malloc(strlen(name) + 5);
    sprintf(work_name, "%s.tmp", name);
    atexit(work_image_drop);
    remove(work_name);
    return work_name;
}

// Returns the name of the working copy or NULL. A missing image is not an error.
char *work_image_open(char *name) {
    uint8_t	buf[4096];
    size_t	n;
    FILE	*in, *out;
    int		failed;

    work_image_new(name);
    if (access(name, F_OK) != 0) return work_name;

    in = fopen(name, "rb");
    out = fopen(work_name, "wb");
    failed = (in == NULL || out == NULL);
    while (!failed && (n = fread(buf, 1, sizeof(buf), in)) > 0)
        if (fwrite(buf, 1, n, out) != n) failed = 1;
    if (in && ferror(in)) failed = 1;
    if (in) fclose(in);
    if (out && fclose(out) != 0) failed = 1;
    if (failed) {
        perror(work_name);
        return NULL;
    }
    return work_name;
}

int work_image_commit(void) {

    if (rename(work_name, image_name) != 0) {
        perror(image_name);
        return -1;
    }
    free(work_name);
    work_name = NULL;
    return 0;
}

///////////////////////////////////////////////////////////////////////////////
// Bytecode

uint32_t page_bitmap(fs_dict_ctx_t *ctx, uint16_t token) {
    uint8_t raw[TOK_BITMAP_BYTES_PER_PAGE];

    safe_fseek(ctx->img->fp, ctx->img->tok_bitmap + TOK_BITMAP_BYTES_PER_PAGE * TOK_PAGE(token), SEEK_SET);
    safe_fread(raw, 1, sizeof(raw), ctx->img->fp);
    return bytesToUint32(raw);
}

// End of the word inside its page: the next entry point or the page end
int word_end(fs_dict_ctx_t *ctx, uint16_t token) {
    uint32_t bits = page_bitmap(ctx, token);
    uint32_t slot;

    for (slot = SLOT(token) + 1; slot < SLOTS_PER_PAGE; slot++)
        if (((bits >> slot) & 1U) == 0) break;			// 0 = entry point
    return (int)(slot * BYTES_PER_SLOT);
}

// IP of the code after the first DOES> of the word, or -1
static int does_ip(fs_dict_ctx_t *ctx, uint16_t token) {
    page_t	page;
    int		pc, start = SLOT(token) * BYTES_PER_SLOT;
    int		end = word_end(ctx, token);

    page_read(ctx->img->fp, TOK_FLASH_PAGE(ctx->img, token), &page);
    for (pc = start; pc < end && page.data[pc] != 0xFF; pc += bc_op_len(page.data, pc, end))
        if (page.data[pc] == BC_DOES) return pc + 1 - start;
    return -1;
}

static void report_lost(const fs_word_entry_t *e, uint16_t token) {
    uint32_t i;

    for (i = 0; i < old_count && old_words[i].token != token; i++);
    if (i < old_count)
        fprintf(stderr, ERR_LOST_CALL, e->name_len, e->name, old_words[i].name_len, old_words[i].name);
    lost_calls++;
}

// Switch calls of replaced words to their new tokens. The size does not change.
static void relink_word(fs_dict_ctx_t *ctx, const fs_word_entry_t *e) {
    page_t		page;
    uint16_t	tok;
    int			ip, count = 0;
    int			pc = SLOT(e->token_id) * BYTES_PER_SLOT;
    int			end = word_end(ctx, e->token_id);
    uint8_t		*code = page.data;

    page_read(ctx->img->fp, TOK_FLASH_PAGE(ctx->img, e->token_id), &page);

    if (code[pc] == BC_DODOES) {						// CREATEd word: only the DOES> reference
        tok = ((uint16_t)code[pc + 1] << 8) | code[pc + 2];
        if (tok != 0xFFFF && new_token[TOK_INDEX(tok)] == TOK_GONE) {
            report_lost(e, tok);
            return;
        }
        if (tok != 0xFFFF && new_token[TOK_INDEX(tok)] != 0) {
            tok = new_token[TOK_INDEX(tok)];
            ip = does_ip(ctx, tok);
            if (ip < 0) {
                fprintf(stderr, ERR_REPLACE_DOES, e->name_len, e->name);
                exit(EXIT_FAILURE);
            }
            code[pc + 1] = (uint8_t)(tok >> 8);
            code[pc + 2] = (uint8_t)tok;
            code[pc + 3] = (uint8_t)ip;
            count++;
        }
    } else {
        for (; pc < end && code[pc] != 0xFF; pc += bc_op_len(code, pc, end)) {
            if (code[pc] < 0x80 || pc + 1 >= end) continue;
            tok = new_token[TOK_INDEX(((uint16_t)code[pc] << 8) | code[pc + 1])];
            if (tok == 0) continue;
            if (tok == TOK_GONE) {
                report_lost(e, (uint16_t)(((uint16_t)code[pc] << 8) | code[pc + 1]));
                continue;
            }
            code[pc]     = (uint8_t)(tok >> 8);
            code[pc + 1] = (uint8_t)tok;
            count++;
        }
    }
    if (count == 0) return;
    page_write(ctx->img->fp, TOK_FLASH_PAGE(ctx->img, e->token_id), &page);
    printf(MSG_RELINKED, e->name_len, e->name, count);
}

// Erase the code and release the entry bit (1 = no word here)
static void erase_word(fs_dict_ctx_t *ctx, uint16_t token) {
    page_t		page;
    uint32_t	bits = page_bitmap(ctx, token) | (1UL << SLOT(token));
    int			start = SLOT(token) * BYTES_PER_SLOT;
    int			end = word_end(ctx, token);

    page_read(ctx->img->fp, TOK_FLASH_PAGE(ctx->img, token), &page);
    memset(&page.data[start], 0xFF, (size_t)(end - start));
    page_write(ctx->img->fp, TOK_FLASH_PAGE(ctx->img, token), &page);

    safe_fseek(ctx->img->fp, ctx->img->tok_bitmap + TOK_BITMAP_BYTES_PER_PAGE * TOK_PAGE(token), SEEK_SET);
    safe_fwrite(uint32toBytes(bits), 1, TOK_BITMAP_BYTES_PER_PAGE, ctx->img->fp);
}

// Called when the new words are already in the token storage and in DICT.SYS
void replace_finish(fs_dict_ctx_t *ctx, word_t *list) {
    fs_word_entry_t	e;
    word_t			*w;
    uint32_t		i;

    memset(new_token, 0, sizeof(new_token));

    // Old images may hold several words with the same name: all of them go
    for (w = list; w != NULL; w = w->next) {
        if (!w->replaces) continue;
        for (i = 0; i < ctx->total_entries; i++) {
            if (fs_dict_get_entry(ctx, i, &e) < 0 || !IS_WORD_ACTIVE(e.flags)) continue;
            if (e.src_uic != UIC_UNASSIGNED) continue;          // a word of a unit is another word
            if (e.token_id == w->token || e.name_len != strlen(w->name)
                || memcmp(e.name, w->name, e.name_len) != 0) continue;
            if (!(e.token_id & 0x8000U)) {
                fprintf(stderr, ERR_REPLACE_SYSTEM, w->name);
                exit(EXIT_FAILURE);
            }
            new_token[TOK_INDEX(e.token_id)] = w->token;
        }
    }
    for (i = 0; i < ctx->total_entries; i++) {
        if (fs_dict_get_entry(ctx, i, &e) < 0 || !IS_WORD_ACTIVE(e.flags)) continue;
        if (new_token[TOK_INDEX(e.token_id)] == 0) relink_word(ctx, &e);
    }
    for (i = 0; i < ctx->total_entries; i++) {
        if (fs_dict_get_entry(ctx, i, &e) < 0 || !IS_WORD_ACTIVE(e.flags)) continue;
        if (new_token[TOK_INDEX(e.token_id)] == 0) continue;
        erase_word(ctx, e.token_id);
        if (fs_dict_delete(ctx, i) < 0) {
            fprintf(stderr, ERR_DICT_DELETE, e.name_len, e.name);
            exit(EXIT_FAILURE);
        }
        printf(MSG_REPLACED, e.name_len, e.name, e.token_id, new_token[TOK_INDEX(e.token_id)]);
    }
}

///////////////////////////////////////////////////////////////////////////////
// Unit: all words and source files of one UIC. It is replaced or deleted as a whole.
// The words leave the dictionary before the compilation, so the new sources cannot
// use them by mistake. Their code is erased at the end, when callers are relinked.

const char *base_name(const char *path) {
    const char *p = strrchr(path, '/');

    return p ? p + 1 : path;
}

// Words added in the REPL exist only in the image
static void confirm_unsourced(fs_dict_ctx_t *ctx, int force_yes) {
    fs_word_entry_t e;
    uint32_t        i, count = 0;
    char            buf[UIC_TEXT_LEN];

    for (i = 0; i < ctx->total_entries; i++) {
        if (fs_dict_get_entry(ctx, i, &e) < 0 || !IS_WORD_ACTIVE(e.flags)) continue;
        if (e.src_uic != unit_uic || e.src_file[0]) continue;
        printf(MSG_UNIT_NO_SOURCE, uic_text(unit_uic, buf), e.name_len, e.name);
        count++;
    }
    if (count && !confirm_prompt(force_yes, MSG_UNIT_LOSE_WORDS, count)) {
        printf("\n");
        fprintf(stderr, ERR_REPLACE_FAILED, image_name);
        exit(EXIT_FAILURE);
    }
}

int unit_begin(fs_dict_ctx_t *ctx, int force_yes) {
    fs_image_t		*img = ctx->img;
    fs_word_entry_t	e;
    uint32_t		i, files = 0, entries = img->dir_sectors * 64;

    confirm_unsourced(ctx, force_yes);
    old_words = safe_malloc((ctx->total_entries + 1) * sizeof(old_word_t));
    old_count = 0;
    for (i = 0; i < ctx->total_entries; i++) {
        if (fs_dict_get_entry(ctx, i, &e) < 0 || !IS_WORD_ACTIVE(e.flags)) continue;
        if (e.src_uic != unit_uic) continue;

        old_words[old_count].token = e.token_id;
        old_words[old_count].name_len = e.name_len;
        memcpy(old_words[old_count++].name, e.name, MAX_WORD_NAME_LEN);
        if (fs_dict_delete(ctx, i) < 0) {
            fprintf(stderr, ERR_DICT_DELETE, e.name_len, e.name);
            exit(EXIT_FAILURE);
        }
    }
    for (i = 0; i < entries; i++) {
        if (!IS_ENTRY_ACTIVE(img->dir[i].flags) || img->dir[i].dir_id != unit_uic) continue;
        // DIRTY.MAP must exist before sectors are released, see fs_file_remove()
        if (IS_ENTRY_PROTECTED(img->dir[i].flags) || fs_ensure_dirty_map(img) < 0) {
            fprintf(stderr, ERR_UNIT_FILE_DELETE, img->dir[i].name_len, img->dir[i].name);
            exit(EXIT_FAILURE);
        }
        ENTRY_DELETE(img->dir[i].flags);
        fs_free_entry_sectors(img, &img->dir[i]);
        files++;
    }
    printf(MSG_UNIT_REMOVED, GET_UIC_GROUP(unit_uic), GET_UIC_USER(unit_uic), old_count, files);
    return (int)(old_count + files);
}

int unit_add_source(fs_dict_ctx_t *ctx, const char *fname) {
    const char	*name = base_name(fname);
    size_t		len = strlen(name);
    int8_t		flags = FLAGS_FILE_NORMAL;

    if (len >= MAX_FILENAME_LEN) {						// DICT.SYS keeps one character less
        fprintf(stderr, ERR_UNIT_NAME_LONG, name, MAX_FILENAME_LEN - 1);
        return 1;
    }
    if (fs_find_file(ctx->img, unit_uic, name, (uint8_t)len) >= 0) {
        fprintf(stderr, ERR_UNIT_SAME_NAME, name);
        return 1;
    }
    ENTRY_SET_FORTH(flags);
    if (fs_file_write(ctx->img, fname, unit_uic, flags, 1) != 0) return 1;
    return 0;
}

int unit_finish(fs_dict_ctx_t *ctx) {
    fs_word_entry_t	e;
    uint32_t		i;

    memset(new_token, 0, sizeof(new_token));
    for (i = 0; i < old_count; i++) {
        if (fs_dict_find_by_name(ctx, unit_uic, old_words[i].name, old_words[i].name_len, &e) < 0)
            new_token[TOK_INDEX(old_words[i].token)] = TOK_GONE;
        else
            new_token[TOK_INDEX(old_words[i].token)] = e.token_id;
    }
    lost_calls = 0;
    for (i = 0; i < ctx->total_entries; i++) {
        if (fs_dict_get_entry(ctx, i, &e) < 0 || !IS_WORD_ACTIVE(e.flags)) continue;
        relink_word(ctx, &e);
    }
    if (lost_calls) return 1;

    for (i = 0; i < old_count; i++) erase_word(ctx, old_words[i].token);
    free(old_words);
    old_words = NULL;
    old_count = 0;

    return fs_dict_flush(ctx) < 0 ? 1 : 0;
}
