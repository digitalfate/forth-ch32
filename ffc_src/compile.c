#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <ctype.h>
#include <errno.h>

#include "global.h"
#include "fs.h"
#include "fs_misc.h"
#include "fs_dict.h"

#include "parser.tab.h"
#include "prims.h"
#include "fc_messages.h"
#include "fs_format.h"
#include "compile.h"

extern int yyparse(void);
extern FILE* yyin;
extern int yylineno;
extern int parse_errors;

const char		*src_file		= "<console>";		// Set in main() before invoking yyparse()
int				system_page;						// Set via -S flag to compile into page 0
fs_dict_ctx_t	*dict_ctx;
word_t			*words			= NULL;
symbol_t		*symbols		= NULL;				// Contains a list of words to resolve

void *safe_malloc(size_t size) {
    void *mem = malloc(size);

    if (mem == NULL && size > 0) {
        fprintf(stderr, ERR_NO_MEMORY);
        exit(EXIT_FAILURE);
    }
    return mem;
}

word_t *find_word_name(const char *name) {
    word_t			*w_ptr;

    for (w_ptr = words; w_ptr != NULL; w_ptr = w_ptr->next)
        if (strcmp(name, w_ptr->name) == 0) return w_ptr;

    return NULL;
}

// Look up a built-in primitive ID by its case-insensitive name.
// Returns the primitive ID (0x01..0xFF) if found, or -1 otherwise.
int primitive_id(const char *name) {
    size_t		i;

    for (i = 0; i < sizeof(g_prims)/sizeof(g_prims[0]); i++)
        if (strcasecmp(name, g_prims[i].name) == 0) return g_prims[i].id;

    return -1;
}

// BIG ENDIAN !!! Append a len-byte token to the current word builder buffer.
void emit_bytes_loc(word_t *word, int loc, uint32_t val, int len) {
    int			i;
    int			*location;

    if (word == NULL) {
        fprintf(stderr, ERR_EMIT_INTERNAL);
        exit(EXIT_FAILURE);
    }
    location = (loc == LOC_CONTINUE) ? &word->len : &loc;

    if (*location + len > TOKENS_PER_PAGE_MAX) {
        fprintf(stderr, MSG_UNIT_OVERFLOW, src_file, (int)val, word->name, TOKENS_PER_PAGE_MAX);
        exit(EXIT_FAILURE);
    }
    for (i = len; i > 0;) {								// BIG ENDIAN
        word->data[(*location)++] = (uint8_t)(val >> (--i * 8));
    }
}

// Write a completed 256-byte code page and its 32-bit entry-point bitmap to the flash image.
// Note: NOR Flash erased state is 1, so the entry-point bitmap is bitwise-inverted on disk
// (0 = valid word entry point, 1 = continuation slot or unused).
static int code_page_write(uint16_t pnum, uint32_t idxmap, page_t page) {
    fs_image_t *img = dict_ctx->img;

    idxmap = ~idxmap;
    safe_fseek(img->fp, img->tok_bitmap + (TOK_BITMAP_BYTES_PER_PAGE * pnum), SEEK_SET);
    safe_fwrite(uint32toBytes(idxmap), 1, TOK_BITMAP_BYTES_PER_PAGE, img->fp);

    safe_fseek(img->fp, img->tok_storage + (PAGE_SIZE * pnum), SEEK_SET);
    safe_fwrite(page.data, 1, sizeof(page), img->fp);
    return 0;
}

// Scan the token bitmap area for the first completely unallocated page (all bits = 1 on disk).
// Page 0 is reserved for system metadata and is never allocated.
static int tok_alloc_page() {
    uint32_t		page;
    uint8_t			raw[TOK_BITMAP_BYTES_PER_PAGE];
    unsigned int	offset;
    fs_image_t		*img = dict_ctx->img;

    for (page = 1; page < END_TOK_PAGES; page++) {
        offset = img->tok_bitmap + TOK_BITMAP_BYTES_PER_PAGE * page;
        safe_fseek(img->fp, offset, SEEK_SET);
        safe_fread(raw, 1, TOK_BITMAP_BYTES_PER_PAGE, img->fp);

        // Disk encoding (see code_page_write): 0 = entry point, 1 = no word
        if (bytesToUint32(raw) == 0xFFFFFFFF) {
            // Reserve slot 0 immediately
            safe_fseek(img->fp, offset, SEEK_SET);
            safe_fwrite(uint32toBytes(0xFFFFFFFEU), 1, TOK_BITMAP_BYTES_PER_PAGE, img->fp);
            return page;
        }
    }
    return 0;
}

// Comparator for qsort: sort words in descending order by length
static int cmp_words_desc(const void *a, const void *b) {
    const word_t *wa = *(const word_t * const *)a;
    const word_t *wb = *(const word_t * const *)b;
    return wb->len - wa->len;
}

// Comparator for qsort: sort words in ascending order by token reference
static int cmp_words_by_token(const void *a, const void *b) {
    const word_t *wa = *(const word_t * const *)a;
    const word_t *wb = *(const word_t * const *)b;
    return (int)wa->token - (int)wb->token;
}

// Pass 1: Assign virtual slots to all words in memory (First Fit Decreasing).
// Sets word->vslot and outputs total virtual pages required.
// Returns 0 on success, or a negative error code on failure.
static word_t **layout_words(int *page_count, int *word_count) {
    size_t p, i, idx = 0;
    int target_vpage;
    uint8_t vpage_used[NUMBER_TOK_ST_PAGES] = {0};	// Track used slots per virtual page (0..1014)
    uint8_t slot, slots_needed;
    word_t *w_ptr, **sorted;

    *page_count = 0;
    *word_count = 0;

    // Count words
    for (w_ptr = words; w_ptr != NULL; w_ptr = w_ptr->next) (*word_count)++;

    // Collect pointers for sorting without mutating the original list
    sorted = safe_malloc(*word_count * sizeof(word_t *));
    for (w_ptr = words; w_ptr != NULL; w_ptr = w_ptr->next) sorted[idx++] = w_ptr;
    if (!system_page) qsort(sorted, *word_count, sizeof(word_t *), cmp_words_desc);

    // Pack words into virtual pages
    for (i = 0; i < *word_count; i++) {
        w_ptr = sorted[i];
        slots_needed = ALIGN_UP(w_ptr->len, BYTES_PER_SLOT) / BYTES_PER_SLOT;

        // Find the first virtual page with enough free slots
        target_vpage = -1;
        for (p = 0; p < *page_count; p++) {
            if (SLOTS_PER_PAGE - vpage_used[p] >= slots_needed) {
                target_vpage = p;
                break;
            }
        }
        // Open a new virtual page if needed
        if (target_vpage < 0) {
            if (*page_count >= END_TOK_PAGES - 1) {
                free(sorted);
                return NULL;						// Exceeded maximum 1015 pages limit
            }
            target_vpage = (*page_count)++;
        }
        // Record virtual slot offset (vpage * 32 + slot_in_page)
        slot = vpage_used[target_vpage];
        w_ptr->token = MAKE_TOK_REF(target_vpage, slot);
        vpage_used[target_vpage] += slots_needed;
    }
    if (!system_page) qsort(sorted, *word_count, sizeof(word_t *), cmp_words_by_token);

    return sorted;
}

// Pass 2: Allocate physical pages, compute final tokens, and resolve symbols
int commit_words_layout(uint16_t page_count) {
    uint16_t phys_pages[NUMBER_TOK_ST_PAGES];
    uint16_t vp;
    uint8_t slot;
    word_t *w_ptr;

    // Map virtual page index (0..page_count-1) -> physical page number (1..1015)
    for (vp = 0; vp < page_count; vp++)
        if ((phys_pages[vp] = tok_alloc_page()) == 0) return 1;

    // Assign final physical tokens to all words
    for (w_ptr = words; w_ptr != NULL; w_ptr = w_ptr->next) {
        slot = SLOT(w_ptr->token);
        vp = ((uint16_t)w_ptr->token & 0x7FFF) / SLOTS_PER_PAGE;
        w_ptr->token = MAKE_TOK_REF(phys_pages[vp], slot);
    }
    return 0;
}

// All words must be known before the first change of the image
static void check_symbols(void) {
    symbol_t        *s;
    fs_word_entry_t entry;
    char            buf[UIC_TEXT_LEN];

    for (s = symbols; s != NULL; s = s->next) {
        if (find_word_name(s->sym_name) != NULL) continue;

        fprintf(stderr, ERR_UNDEFINED_WORD, s->sym_name, s->word_name);
        if (fs_dict_find_by_name(dict_ctx, FIND_ANY_UNIT, s->sym_name,
            (uint8_t)strlen(s->sym_name), &entry) >= 0) {
            uic_text(entry.src_uic, buf);
            fprintf(stderr, ERR_OTHER_UNIT, buf, s->sym_name, buf, s->sym_name);
        }
        exit(EXIT_FAILURE);
    }
}

// Flush the current unit page buffer to flash and reset unit builder state.
// packs tokens into 8-byte slots on a unit page, and registers the word in DICT.SYS.
static int unit_flush() {
    uint32_t		unit_bitmap = 0;
    uint16_t		p, saved_p = 0xFFFF;
    size_t			i;
    int				word_count, page_count;
    word_t			**sorted;
    word_t			*w_ptr, *next_word, *word_to_patch;
    symbol_t		*s_ptr, *next_symbol;
    page_t			page;
    fs_word_entry_t entry;

    check_symbols();

    // Layout pass, assign token IDs
    sorted = layout_words(&page_count, &word_count);
    if (!sorted) {
        fprintf(stderr, ERR_PAGES_OVERFLOW);
        exit(EXIT_FAILURE);
    }
    if ((page_count > 1) && system_page) {
        for (w_ptr = words; w_ptr != NULL; w_ptr = w_ptr->next)
            if ((w_ptr->token / SLOTS_PER_PAGE) > 0) break;

        fprintf(stderr, ERR_SYS_PAGE_OVERFLOW, w_ptr->name);
        exit(EXIT_FAILURE);
    }
    // Allocate physical pages, compute final tokens
    if (!system_page) {
        if (commit_words_layout(page_count) != 0) {
            fprintf(stderr, ERR_LAYOUT_NO_MEMORY);
            exit(EXIT_FAILURE);
        }
    }
    // Resolve pending symbol references
    for (s_ptr = symbols; s_ptr != NULL; s_ptr = s_ptr->next) {
        w_ptr = find_word_name(s_ptr->sym_name);
        word_to_patch = find_word_name(s_ptr->word_name);
        if (w_ptr == NULL || word_to_patch == NULL) {
            fprintf(stderr, ERR_UNIT_FLUSH);
            exit(EXIT_FAILURE);
        }
        if (w_ptr->token & 0x8000U) {
            // 2-byte call token (pages 1..1015) in Big-Endian
            word_to_patch->data[s_ptr->loc]     = (uint8_t)(w_ptr->token >> 8);
            word_to_patch->data[s_ptr->loc + 1] = (uint8_t)w_ptr->token;
        } else {
            // 1-byte zero-page call token (0..31)
            word_to_patch->data[s_ptr->loc]     = (uint8_t)w_ptr->token;
        }
    }
    // Fill and store pages
    for (i = 0; i < word_count; i++) {
        w_ptr = sorted[i];
        p = ((uint16_t)w_ptr->token & 0x7FFF) / SLOTS_PER_PAGE;

        if (saved_p != p) {							// Found new page
            // If saved page numbers point to the valid pages save it first
            if (saved_p != 0xFFFF && code_page_write(saved_p, unit_bitmap, page) < 0)
                return -1;

            unit_bitmap = 0;
            memset(page.data, 0xFF, PAGE_SIZE);		// Clear page, flash friendly
        }
        saved_p = p;

        // Mark starting slot as a valid entry point
        unit_bitmap |= 1U << SLOT(w_ptr->token);

        // Parser guarantees every word has at least an EXIT token (len > 0)
        memcpy(&page.data[SLOT(w_ptr->token) * BYTES_PER_SLOT], w_ptr->data, w_ptr->len);

        // Populate dictionary metadata entry and append it to [0,1]DICT.SYS
        memset(&entry, 0xFF, sizeof(entry));
        entry.token_id		= w_ptr->token;
        entry.storage_ref	= w_ptr->token;		// Same encoding as token_id
        entry.src_uic		= unit_uic;
        entry.flags			= WFLAGS_WORD_NORMAL;

        entry.name_len		= strlen(w_ptr->name);
        memcpy(entry.name, w_ptr->name, entry.name_len);

        strncpy(entry.src_file, unit_uic == UIC_UNASSIGNED ? src_file : base_name(src_file), MAX_FILENAME_LEN);
        entry.src_file[MAX_FILENAME_LEN] = '\0';

        if (fs_dict_append(dict_ctx, &entry) < 0) {
            fprintf(stderr, ERR_DICT_APPEND);
            exit(EXIT_FAILURE);
        }
        printf("[FFC] 0x%04X [page=%04u slot:%02u] %s\n",
            w_ptr->token, p, SLOT(w_ptr->token), w_ptr->name);
    }
    if (saved_p != 0xFFFF && code_page_write(saved_p, unit_bitmap, page) < 0)
        return -1;

    // Switch callers to the new versions and erase the old ones
    if (replace_words) replace_finish(dict_ctx, words);

    // Free all allocated memory
    free(sorted);

    s_ptr = symbols;
    while (s_ptr != NULL) {
        next_symbol = s_ptr->next;

        free(s_ptr->sym_name);
        // NOTE: And do not free word_name (owned by words list node)
        free(s_ptr);

        s_ptr = next_symbol;
    }
    symbols = NULL;

    w_ptr = words;
    while (w_ptr != NULL) {
        next_word = w_ptr->next;

        free(w_ptr->name);
        free(w_ptr->data);
        free(w_ptr);

        w_ptr = next_word;
    }
    words = NULL;

    return 0;
}

// Words of page 0 are never added or replaced: their callers keep 1-byte tokens
static int system_page_used(void) {
    uint8_t     raw[TOK_BITMAP_BYTES_PER_PAGE];
    fs_image_t  *img = dict_ctx->img;

    safe_fseek(img->fp, img->tok_bitmap, SEEK_SET);
    safe_fread(raw, 1, TOK_BITMAP_BYTES_PER_PAGE, img->fp);

    return bytesToUint32(raw) != 0xFFFFFFFF;
}

int compile_file(const char *fname, fs_dict_ctx_t *ctx, int system) {

    system_page = system;
    src_file = fname;
    dict_ctx = ctx;

    if (system_page && system_page_used()) {
        fprintf(stderr, ERR_SYS_PAGE_USED);
        return 1;
    }
    yyin = fopen(src_file, "r");
    if (!yyin) {
        perror(PEMSG_SRC_OPEN_FAIL);
        return 1;
    }
    printf("[SYS] Parsing file      : %s\n", src_file);

    // Open the Forth source file for lexical analysis and parsing
    yylineno = 1;
    parse_errors = 0;
    if (yyparse() != 0 || parse_errors != 0) {
        fprintf(stderr, ERR_SYNTAX);
        return 1;
    }
    fclose(yyin);

    if (words == NULL) {
        fprintf(stderr, ERR_NO_WORDS);
        return 1;
    }

    // Compilation succeeded: flush remaining unit page and persist dictionary updates
    if (unit_flush() != 0) {
        fprintf(stderr, ERR_FLUSH_UNIT);
        return 1;
    } else if (fs_dict_flush(dict_ctx) < 0) {
        fprintf(stderr, ERR_FLUSH_DICT);
        return 1;
    } else {
        printf("[FFC SUCCESS] Compilation finished clean.\n\n");
    }

    return 0;
}
