#ifndef _FS_CORE_H_
#define _FS_CORE_H_

#include "fs_image.h"

void		fill_with_ff(int fd, char *fname, size_t total_size);
int32_t		parse_filename(const char **arg);
int			safe_open(char *fname, int *fd);

//	Prepare RAM-only FS metadata (dir slot 0 = BITMAP.SYS, bitmap, no dirty_map).
//	Returns 0 on success, -1 on allocation failure. Does NOT write to image;
//	caller is expected to fs_sync() afterwards for a fresh image.
int			fs_data_init(fs_image_t *img);

uint32_t	fs_data_start(const fs_image_t *img);			// First sector after the directory table
uint32_t	fs_data_sectors(const fs_image_t *img);			// Number of sectors covered by the bitmap

int			fs_find_bitmap_slot(const fs_image_t *img);
int			fs_find_dirty_slot(const fs_image_t *img);
int			fs_find_free_slot(const fs_image_t *img);
uint32_t	fs_count_free_slots(const fs_image_t *img);
uint32_t    fs_count_free_sectors(const fs_image_t *img);
uint16_t	fs_alloc_sector(fs_image_t *img);
void		fs_free_sector(fs_image_t *img, uint16_t phys_sec);
uint16_t	alloc_indirect_sector(fs_image_t *img);
void		pack_fs_entry(const fs_entry_t *dir, uint8_t raw[DIR_ENTRY_SIZE]);
void		unpack_fs_entry(const uint8_t raw[DIR_ENTRY_SIZE], fs_entry_t *dir);
uint32_t	fs_count_file_sectors(const fs_image_t *img, const fs_entry_t *dir,
                uint32_t *ind_sectors_out);
uint32_t	fs_count_file_pages(const fs_image_t *img, const fs_entry_t *dir,
                uint32_t *data_secs_out, uint32_t *ind_secs_out);
int			fs_find_file_any(const fs_image_t *img, const char *name);
int			fs_find_file(const fs_image_t *img, uint16_t dir_id, const char *name, uint8_t len);
void		page_read(FILE *fp, uint32_t pnum, page_t *page);
void		page_write(FILE *fp, uint32_t pnum, const page_t *page);
uint32_t	file_get_flash_page(const fs_image_t *img, const fs_entry_t *dir, uint32_t file_page_idx);
int			fs_ensure_dirty_map(fs_image_t *img);
void		fs_free_entry_sectors(fs_image_t *img, const fs_entry_t *dir);
void		fs_journal_erase(const fs_image_t *img);
int			fs_layout_ok(const fs_image_t *img);                    // else a message
int			check_superblock(fs_image_t *img, uint32_t pnum, int resp);
int			fs_load(fs_image_t *img);

#endif /* _FS_CORE_H_ */
