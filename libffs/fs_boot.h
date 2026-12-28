#ifndef _FS_BOOT_H_
#define _FS_BOOT_H_

#include <stdint.h>

#include "global.h"
#include "fs_dict.h"

typedef int (*fs_read_fn)(uint32_t addr, uint8_t *buf, size_t len);

uint32_t get_tok_storage_base();
uint32_t get_tok_bitmap_base();

void fs_boot_set_reader(fs_read_fn fn);

uint32_t fs_flash_size();
void     fs_boot_set_flash_size(uint32_t size);     // for the bootstrap: there is no superblock
uint32_t get_fs_base(void);
uint32_t get_dir_sectors(void);
void     fs_dict_refresh(void);				// DICT.SYS entry changed or moved

// ---- init: read FS geometry from superblock ----
// 0 = ok, -1 = no superblock, -2 = the image is for another version of the VM
int fs_boot_init(void);
uint32_t fs_boot_version(void);                    // of the image

// ---- resolve page inside an already-found entry ----
// Returns global flash page (256B units), or 0 on error / out-of-range.
uint32_t fs_resolve_page(const fs_entry_t *e, uint32_t page_idx);

// ---- scan directory table for an entry by UIC + name ----
int fs_find_entry(uint16_t uic, const char *name, uint8_t len, fs_entry_t *out);

// ---- combined "find page in file" (primary function) ----
uint32_t fs_page_of(uint16_t uic, const char *name, uint8_t len, uint32_t page_idx);

uint32_t fs_dict_page(uint32_t page_idx);       // global flash page of DICT.SYS, 0 = none
int fs_dict_get(uint32_t idx, fs_word_entry_t *out);
int fs_dict_find(uint16_t token, const char *name, uint8_t len, fs_word_entry_t *out);

#endif /* _FS_BOOT_H_ */
