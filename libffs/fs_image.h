#ifndef _FS_IMAGE_H_
#define _FS_IMAGE_H_

#include <stdint.h>
#include <stdio.h>
#include "global.h"

// One opened flash image. Several images can be open at the same time.
//  fs_image_init()  - default layout, the caller may change it for a new image
//  fs_mount()       - opens the file, an existing superblock overrides the layout
//  fs_sync()        - writes dir, bitmap and dirty_map back
//  fs_close()       - closes the file and frees the memory, does not sync
typedef struct {
    FILE        *fp;

    // Superblock
    uint32_t    flash_size;
    uint32_t    tok_bitmap;                     // offset of the word entry bitmap
    uint32_t    tok_storage;                    // offset of the token storage
    uint32_t    fs_offset;                      // offset of the directory table
    uint32_t    dir_sectors;                    // size of the directory table
    uint32_t    journal;                        // first sector of JOURNAL.SYS, 0xFFFFFFFF = old image
    uint32_t    version;                        // FLASH_VERSION, the last field

    // Filesystem metadata in RAM
    fs_entry_t  *dir;                           // directory table, dir_sectors * 64 entries
    uint8_t     *bitmap;                        // BITMAP.SYS, SECTOR_SIZE bytes, 1 = free
    uint8_t     *dirty_map;                     // DIRTY.MAP, NULL while the image has none
    uint16_t    dirty_sector;                   // sector of DIRTY.MAP, 0 = none
    int         bitmap_rotate;                  // sectors were released, BITMAP.SYS has to move
} fs_image_t;

void        fs_image_init(fs_image_t *img);
int         fs_close(fs_image_t *img);          // Returns the result of fclose()

#endif /* _FS_IMAGE_H_ */
