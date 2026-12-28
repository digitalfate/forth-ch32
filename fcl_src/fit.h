// fit.h - an image of the flash fits the chip of a device before it goes there. For fcl and for
// every other program that sends an image
#ifndef _FIT_H_
#define _FIT_H_

#include <stdint.h>

// Image of the flash, see libffs/global.h and fs_boot.c. Numbers are big-endian
#define IMG_MAGIC           0xC001C0DEU
#define IMG_MAGIC_POS       0x100
#define IMG_FS_POS          0x10C
#define IMG_DIR_POS         0x110
#define IMG_SIZE_POS        0x114
#define IMG_JOURNAL_POS     0x118
#define IMG_VERSION_POS     0x11C
#define IMG_RECORD          8                   // of the journal, see sectors.c. The last byte
                                                // is 0 when the work is done
#define IMG_TABLES_MAX      8                   // of sector numbers in one file
#define IMG_SECTOR          4096
#define IMG_PAGE            256
#define IMG_MAX             (16 * 1024 * 1024)

void        fit_put(uint8_t *p, uint32_t n);
uint32_t    fit_get(const uint8_t *p);
int         fit_is_blank(const uint8_t *data, int len);

// data has room for the whole flash. Returns NULL or what is wrong, data is spoiled then
const char *fit_image(uint8_t *data, uint32_t size, uint32_t flash);

#endif /* _FIT_H_ */
