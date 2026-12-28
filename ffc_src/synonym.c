// synonym.c - names of units from [0,1]INIT.SYS of the image
#include <stdio.h>
#include <stdint.h>

#include "global.h"
#include "fs.h"
#include "fs_core.h"
#include "init_file.h"
#include "compile.h"

typedef struct {
    const fs_image_t    *img;
    const fs_entry_t    *file;
    uint32_t            number;                 // file page in page
    page_t              page;
} image_file_t;

static int image_char(void *file, uint32_t pos) {
    image_file_t    *f = file;
    uint32_t        flash_page;
    uint8_t         c;

    if (pos / PAGE_SIZE != f->number) {
        flash_page = file_get_flash_page(f->img, f->file, pos / PAGE_SIZE);
        if (flash_page == 0) return -1;
        page_read(f->img->fp, flash_page, &f->page);
        f->number = pos / PAGE_SIZE;
    }
    c = f->page.data[pos % PAGE_SIZE];
    return (c == 0xFF || c == 0) ? -1 : c;
}

int32_t image_synonym(const fs_image_t *img, const char *name, uint32_t len) {
    image_file_t    f;
    int             slot = fs_find_file(img, UIC_SYSTEM1, INIT_FILE_NAME, sizeof(INIT_FILE_NAME) - 1);

    if (slot < 0) return -1;
    f.img = img;
    f.file = &img->dir[slot];
    f.number = 0xFFFFFFFFU;
    return init_synonym(image_char, &f, name, len);
}
