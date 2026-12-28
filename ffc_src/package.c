// package.c - the compiled words of a unit as a file for a VM without the compiler (ffc -b).
// ffs -p puts it into a package as words.bin, together with the sources and other files.
// The unit is taken from an image, so words made in the REPL go there too. The board gives
// the words its own tokens. The image is only read.
//
// The file, numbers are big endian:
//   2  length of all this, with the checksum
//   4  checksum of token page 0 and its entry bits: words of page 0 are called by number
//   2  number of words
//   1  slots taken by the word, for every word
//   then the words in the order of the dictionary:
//      1  length of the name, the name
//      1  length of the source file name, the name; 255 = the same file as before
//      1  length of the code - 1, the code
//      1  number of calls, then for every call:
//         1  its place in the code
//         2  number of the called word, from 0
//   4  checksum of everything before it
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

#define PKG_MAX         50000U                          // a package is up to 56 KB
#define SAME_FILE       255
#define SUM_START       5381U
#define SUM_LEN         4

static uint8_t  pkg[PKG_MAX];
static uint32_t pkg_len;
static uint16_t numbers[0x8000];                        // token index -> number of the word + 1

static void put(uint32_t val, int len) {

    while (len-- > 0) {
        if (pkg_len >= PKG_MAX) {
            fprintf(stderr, ERR_PKG_BIG, PKG_MAX);
            exit(EXIT_FAILURE);
        }
        pkg[pkg_len++] = (uint8_t)(val >> (len * 8));
    }
}

static void put_text(const char *s, int len) {
    int i;

    put((uint32_t)len, 1);
    for (i = 0; i < len; i++) put((uint8_t)s[i], 1);
}

// Short in Forth: SWAP 33 * XOR
static uint32_t checksum(uint32_t sum, const uint8_t *p, uint32_t len) {

    while (len-- > 0) sum = (sum * 33U) ^ *p++;
    return sum;
}

static uint32_t page0_sum(fs_dict_ctx_t *ctx) {
    page_t      page;
    uint32_t    sum;

    page_read(ctx->img->fp, ctx->img->tok_storage / PAGE_SIZE, &page);
    sum = checksum(SUM_START, page.data, PAGE_SIZE);
    return checksum(sum, uint32toBytes(page_bitmap(ctx, 0)), TOK_BITMAP_BYTES_PER_PAGE);
}

static int file_len(const fs_word_entry_t *e) {
    int n;

    for (n = 0; n < (int)MAX_FILENAME_LEN && e->src_file[n] && (uint8_t)e->src_file[n] != 0xFF; n++);
    return n;
}

// Adds the call at code[pc] to the list, its token in the code becomes 0.
// Returns the new number of calls, -1 = the word is not in the unit
static int take_call(const fs_word_entry_t *e, uint8_t *code, int pc, uint8_t *at, uint16_t *to, int count) {
    uint16_t token = (uint16_t)(((uint16_t)code[pc] << 8) | code[pc + 1]);

    if (numbers[TOK_INDEX(token)] == 0) {
        fprintf(stderr, ERR_PKG_CALL, e->name_len, e->name, token);
        return -1;
    }
    at[count] = (uint8_t)pc;
    to[count] = (uint16_t)(numbers[TOK_INDEX(token)] - 1);
    code[pc] = 0;
    code[pc + 1] = 0;
    return count + 1;
}

static int put_word(const fs_word_entry_t *e, uint8_t *code, int len, const fs_word_entry_t *before) {
    uint8_t     at[PAGE_SIZE / 2];
    uint16_t    to[PAGE_SIZE / 2];
    int         i, pc, next, count = 0;
    int         flen = file_len(e);

    if (code[0] == BC_DODOES) {                       // CREATEd word: only the DOES> reference
        if (code[1] != 0xFF || code[2] != 0xFF) count = take_call(e, code, 1, at, to, count);
    } else {
        for (pc = 0; pc < len && count >= 0; pc = next) {
            next = pc + bc_op_len(code, pc, len);
            if (code[pc] >= 0x80 && pc + 1 < len) count = take_call(e, code, pc, at, to, count);
        }
    }
    if (count < 0) return -1;

    put_text(e->name, e->name_len);
    if (before && file_len(before) == flen && memcmp(before->src_file, e->src_file, (size_t)flen) == 0)
        put(SAME_FILE, 1);
    else
        put_text(e->src_file, flen);
    put((uint32_t)len - 1, 1);
    for (i = 0; i < len; i++) put(code[i], 1);
    put((uint32_t)count, 1);
    for (i = 0; i < count; i++) {
        put(at[i], 1);
        put(to[i], 2);
    }
    return 0;
}

static int write_words(const char *name) {
    FILE        *f = fopen(name, "wb");
    int         failed;

    if (!f) {
        perror(name);
        return -1;
    }
    failed = fwrite(pkg, 1, pkg_len, f) != pkg_len;
    if (fclose(f) != 0) failed = 1;
    if (failed) {
        perror(name);
        remove(name);
        return -1;
    }
    return 0;
}

static int make_package(fs_dict_ctx_t *ctx, const char *name) {
    fs_word_entry_t *list = safe_malloc((ctx->total_entries + 1) * sizeof(fs_word_entry_t));
    uint8_t     code[PAGE_SIZE];
    char        buf[UIC_TEXT_LEN];
    uint32_t    i, count = 0, bytes = 0;
    int         len, result = 0;

    for (i = 0; i < ctx->total_entries; i++) {
        if (fs_dict_get_entry(ctx, i, &list[count]) < 0) continue;
        if (!IS_WORD_ACTIVE(list[count].flags) || IS_WORD_SMUDGED(list[count].flags)) continue;
        if (list[count].src_uic != unit_uic) continue;
        numbers[TOK_INDEX(list[count].token_id)] = (uint16_t)(count + 1);
        count++;
    }
    if (count == 0) {
        fprintf(stderr, ERR_PKG_NO_WORDS, uic_text(unit_uic, buf));
        free(list);
        return -1;
    }
    put(0, 2);                                          // the length is not known yet
    put(page0_sum(ctx), 4);
    put(count, 2);
    for (i = 0; i < count && result == 0; i++) {
        len = word_code(ctx, &list[i], code);
        if (len < 0) result = -1;
        else put(((uint32_t)len + BYTES_PER_SLOT - 1) / BYTES_PER_SLOT, 1);
    }
    for (i = 0; i < count && result == 0; i++) {
        len = word_code(ctx, &list[i], code);
        bytes += (uint32_t)len;
        result = put_word(&list[i], code, len, i ? &list[i - 1] : NULL);
    }
    free(list);
    if (result < 0) return -1;

    pkg[0] = (uint8_t)((pkg_len + SUM_LEN) >> 8);
    pkg[1] = (uint8_t)(pkg_len + SUM_LEN);
    put(checksum(SUM_START, pkg, pkg_len), SUM_LEN);
    if (write_words(name) < 0) return -1;
    printf(MSG_PKG_DONE, name, uic_text(unit_uic, buf), count, bytes, pkg_len);
    return 0;
}

int package_unit(char *image, const char *name) {
    fs_image_t      img;
    fs_dict_ctx_t   dict;
    int             result = 1;

    if (access(image, F_OK) != 0) {                     // fs_mount() would create it
        perror(image);
        return 1;
    }
    fs_image_init(&img);
    if (fs_mount(&img, image, 0)) return 1;
    if (fs_find_file(&img, UIC_DICT, DICT_FILENAME, DICT_FILENAME_LEN) < 0 || fs_dict_open(&dict, &img) < 0)
        fprintf(stderr, ERR_DICT_OPEN, DICT_FILENAME);
    else if (make_package(&dict, name) == 0)
        result = 0;
    fs_close(&img);
    return result;
}
