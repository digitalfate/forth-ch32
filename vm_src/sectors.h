// sectors.h - flash access with checks, the directory, allocation and erase of sectors
#ifndef SECTORS_H
#define SECTORS_H

#include <stdint.h>
#include <stddef.h>
#include "global.h"

#define NO_ADDR     0xFFFFFFFFU

// For functions with a big local: its place on the stack is free again when they return
#define NOINLINE    __attribute__((noinline))

// Errors are reported through vm_error()
void     flash_rd(uint32_t addr, void *buf, size_t len);
void     flash_prog(uint32_t addr, const void *buf, size_t len);
int      flash_erased(uint32_t addr, size_t len);

// Flash address of the next active directory entry (uic, name) starting at *pos.
// e may be NULL
uint32_t dir_next(uint32_t *pos, uint16_t uic, const char *name, fs_entry_t *e);
uint32_t dir_find(uint16_t uic, const char *name, fs_entry_t *e);
uint32_t dir_add(const fs_entry_t *e);          // returns the address of the new entry
void     dir_delete(uint32_t addr);

void     sectors_recover(void);                 // finish what a power loss has interrupted
void     sectors_need(uint32_t n);              // before n calls of sector_alloc()
uint16_t sector_alloc(void);                    // an erased sector
void     sectors_hold(const fs_entry_t *e);     // file not in the directory yet, NULL = none
uint32_t sectors_free(void);                    // with those of deleted files

// New content of a sector with words or of DICT.SYS, for REWRITE
uint32_t sector_rewrite(uint32_t sec);          // returns the flash address to write it to
void     sector_put(uint32_t addr, const void *buf, size_t len);
void     sector_check_words(void);              // before the end: are all live words still there
void     sector_rewrite_end(void);
uint32_t sectors_rewrite(void);                 // the open REWRITE, 0 = none
void     sectors_abort(void);                   // after an error: the old content stays

#endif /* SECTORS_H */
