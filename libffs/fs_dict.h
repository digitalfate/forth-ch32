#ifndef _FS_DICT_H_
#define _FS_DICT_H_

#include <stdint.h>
#include <stdio.h>
#include "global.h"
#include "fs_image.h"

#define WORD_ENTRY_SIZE         64
#define WORDS_PER_PAGE          (PAGE_SIZE / WORD_ENTRY_SIZE) // 4 word entries per 256 Byte page
#define MAX_WORD_NAME_LEN       24
#define UIC_TEXT_LEN            12              // "[255,255]" and the closing 0

// Instead of a UIC in fs_dict_find_by_name()
#define FIND_ANY_UNIT           (-1)
#define FIND_SYSTEM_PAGE        (-2)            // words of token page 0, visible to all units

// Word flags (Flash-friendly: 0 = active, 1 = default / erased)
#define WFLAG_BIT_ALLOCATED     (1U << 0)   // 0x01: 0 = valid entry, 1 = free slot (0xFF)
#define WFLAG_BIT_IMMEDIATE     (1U << 1)   // 0x02: 0 = IMMEDIATE word, 1 = normal
#define WFLAG_BIT_SMUDGE        (1U << 2)   // 0x04: 0 = hidden (being compiled), 1 = visible
#define WFLAG_BIT_PRIMITIVE     (1U << 3)   // 0x08: 0 = native/primitive, 1 = Forth threaded
#define WFLAG_BIT_LOAD_DONE     (1U << 6)   // 0x40: 0 = LOAD is complete, only in its marker
#define WFLAG_BIT_DELETED       (1U << 7)   // 0x80: 0 = deleted/forgotten (sign >= 0), 1 = active

#define WFLAGS_WORD_NORMAL      ((int8_t)(0xFFU & ~WFLAG_BIT_ALLOCATED)) // 0xFE
#define WFLAGS_LOAD_MARKER      ((int8_t)(0xFFU & ~(WFLAG_BIT_ALLOCATED | WFLAG_BIT_SMUDGE))) // see vm_src/load.c

#define IS_WORD_FREE(f)         (((uint8_t)(f) & WFLAG_BIT_ALLOCATED) != 0)
#define IS_WORD_DELETED(f)      ((f) >= 0)
#define IS_WORD_ACTIVE(f)       (!IS_WORD_FREE(f) && !IS_WORD_DELETED(f))
#define IS_WORD_IMMEDIATE(f)    FLAG_TEST((f), WFLAG_BIT_IMMEDIATE)
#define IS_WORD_SMUDGED(f)      FLAG_TEST((f), WFLAG_BIT_SMUDGE)
#define IS_WORD_PRIMITIVE(f)    FLAG_TEST((f), WFLAG_BIT_PRIMITIVE)

typedef struct {
    uint16_t    token_id;                       // 2 bytes: 16-bit token ID
    uint16_t    storage_ref;                    // 2 bytes: 10-bit page + 5-bit slot in token storage
    uint16_t    src_uic;                        // 2 bytes: UIC of source file (0xFFFF if none)
    int8_t      flags;                          // 1 byte: Word flags
    uint8_t     name_len;                       // 1 byte: Word name length (1..24)
    char        name[MAX_WORD_NAME_LEN];        // 24 bytes: Forth word name
    char        src_file[MAX_FILENAME_LEN + 1];	// 32 bytes: Source filename (padded with 0xFF/0x00)
} fs_word_entry_t;

typedef struct {
    fs_image_t  *img;                           // Image that holds the dictionary

    int         dir_slot;                       // Directory slot index of [0,1]DICT.SYS
    uint32_t    total_entries;                  // Total word entries (on Flash + buffered in RAM)
    uint32_t    cached_page_idx;                // Relative file page index currently in tail_page
    page_t      tail_page;                      // RAM buffer for the last (possibly partial) 256B page
    int         tail_dirty;                     // 1 if tail_page has unflushed changes
} fs_dict_ctx_t;

// Open existing [0,1]DICT.SYS or create a new one if missing
int fs_dict_open(fs_dict_ctx_t *ctx, fs_image_t *img);

// Append a new word entry (buffers partial pages in RAM; flushes full 256B pages to Flash)
int fs_dict_append(fs_dict_ctx_t *ctx, const fs_word_entry_t *entry);

// Flush partial tail page to Flash and sync filesystem metadata
int fs_dict_flush(fs_dict_ctx_t *ctx);

// Lookup latest active (and non-smudged) word by name (searches newest -> oldest).
// uic: the unit of the word, or FIND_ANY_UNIT, or FIND_SYSTEM_PAGE
int fs_dict_find_by_name(const fs_dict_ctx_t *ctx, int32_t uic, const char *name, uint8_t len,
                         fs_word_entry_t *out_entry);

// "[10,1]" or "[*,*]", returns buf
const char *uic_text(uint16_t uic, char buf[UIC_TEXT_LEN]);

// "10,1" up to the character 'end', * means 255. Moves *p after it. -1 = not a UIC
int32_t uic_parse(const char **p, char end);

// Lookup latest active word by 16-bit token_id
int fs_dict_find_by_token(const fs_dict_ctx_t *ctx, uint16_t token_id,
                          fs_word_entry_t *out_entry);

// Print word list (for Forth WORDS); pass src_filter = NULL to show all words
void fs_dict_list(const fs_dict_ctx_t *ctx, const char *src_filter);

// Mark the entry as deleted (1 -> 0 on flash). The slot is not reused.
int fs_dict_delete(fs_dict_ctx_t *ctx, uint32_t idx);

int fs_dict_get_entry(const fs_dict_ctx_t *ctx, uint32_t idx, fs_word_entry_t *out);

#endif /* _FS_DICT_H_ */
