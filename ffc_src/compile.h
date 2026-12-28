#ifndef _COMPILE_H_
#define _COMPILE_H_

#include "fs_dict.h"

#define LOC_CONTINUE			-1
#define emit_bytes(word, val, len) emit_bytes_loc((word), LOC_CONTINUE, (val), (len))
#define BYTES_PER_SLOT 			(TOKENS_PER_PAGE_MAX/SLOTS_PER_PAGE)
#define UNASSIGNED				0xFFFFU
#define SLOT(v)					((uint8_t)(v & 0x1FU))

#define TOK_INDEX(tok)          ((tok) & 0x7FFFU)
#define TOK_PAGE(tok)           (TOK_INDEX(tok) / SLOTS_PER_PAGE)
#define TOK_FLASH_PAGE(img, tok) ((img)->tok_storage / PAGE_SIZE + TOK_PAGE(tok))

typedef struct word word_t;
typedef struct symbol symbol_t;

struct word {
    char		*name;
    int			len;
    uint16_t	token;
    uint8_t		*data;
    int			replaces;							// The dictionary already has this name (-r)
    word_t		*next;
};

struct symbol {
    char		*word_name;
    char		*sym_name;
    int			loc;
    symbol_t	*next;
};

void *safe_malloc(size_t size);
int primitive_id(const char *name);
word_t *find_word_name(const char *name);
void emit_bytes_loc(word_t *word, int loc, uint32_t val, int len);
int compile_file(const char *fname, fs_dict_ctx_t *ctx, int system);

// replace.c
extern int replace_words;							// Set via -r flag
void replace_finish(fs_dict_ctx_t *ctx, word_t *list);
char *work_image_new(char *name);                   // Empty working image
char *work_image_open(char *name);                  // Working copy of the image
int work_image_commit(void);
uint32_t page_bitmap(fs_dict_ctx_t *ctx, uint16_t token);   // Entry bits of its page, 0 = word
int word_end(fs_dict_ctx_t *ctx, uint16_t token);   // End of the area of the word in its page

// compact.c: new image without deleted words and files. Returns 0 on success
int compact_image(char *from, char *to, int force_yes);
int word_code(fs_dict_ctx_t *ctx, const fs_word_entry_t *e, uint8_t *code);     // its length, -1 = no code

// package.c: compiled words of unit_uic as a text file. Returns 0 on success
int package_unit(char *image, const char *name);

// Unit: all words and source files of one UIC (-u, -D)
extern uint16_t unit_uic;							// UIC_UNASSIGNED = no unit
const char *base_name(const char *path);
int unit_begin(fs_dict_ctx_t *ctx, int force_yes);	// Removes the old content, returns the number of items
int unit_add_source(fs_dict_ctx_t *ctx, const char *fname);
int unit_finish(fs_dict_ctx_t *ctx);				// Relinks callers from outside, 0 = success

// synonym.c: UIC of a unit name from INIT.SYS, -1 = no such name
int32_t image_synonym(const fs_image_t *img, const char *name, uint32_t len);

#endif /* _COMPILE_H_ */
