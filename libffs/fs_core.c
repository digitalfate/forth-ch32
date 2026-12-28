#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "global.h"
#include "fs_core.h"
#include "fs_misc.h"
#include "fs_format.h"
#include "fs_messages.h"


// Default layout. The caller may change it before fs_mount() creates a new image.
void fs_image_init(fs_image_t *img) {

    memset(img, 0, sizeof(*img));
    img->flash_size  = DEFAULT_FLASH_SIZE;
    img->tok_bitmap  = DEFAULT_TOK_BITMAP;
    img->tok_storage = DEFAULT_TOK_STORAGE;
    img->fs_offset   = DEFAULT_FS_OFFSET;
    img->dir_sectors = DEFAULT_DIR_SECTORS;
    img->version     = FLASH_VERSION;
}

int fs_close(fs_image_t *img) {
    int res = img->fp ? fclose(img->fp) : 0;

    free(img->dir);
    free(img->bitmap);
    free(img->dirty_map);
    img->fp = NULL;
    img->dir = NULL;
    img->bitmap = NULL;
    img->dirty_map = NULL;
    img->dirty_sector = 0;
    return res;
}

// First sector after the directory table, bit 0 of the bitmap
uint32_t fs_data_start(const fs_image_t *img) {

    return img->fs_offset / SECTOR_SIZE + img->dir_sectors;
}

// Number of sectors covered by the bitmap
uint32_t fs_data_sectors(const fs_image_t *img) {
    uint32_t start = fs_data_start(img);
    uint32_t total = img->flash_size / SECTOR_SIZE;

    if (total <= start) return 0;
    total -= start;
    return (total > SECTOR_SIZE * 8) ? SECTOR_SIZE * 8 : total;
}

static inline int fs_name_eq(const fs_entry_t *dir, const char *name, uint8_t len) {
    return (dir->name_len == len) && (memcmp(dir->name, name, len) == 0);
}

// Fast-fill the file with 0xFF bytes in 64 KB blocks
#define FILL_BUFFER_SIZE (64 * 1024)
void fill_with_ff(int fd, char *fname, size_t total_size) {
    unsigned char *buffer = malloc(FILL_BUFFER_SIZE);
    size_t res, to_write, written = 0;

    if (!buffer) {
        perror("");
        close(fd);
        exit(EXIT_FAILURE);
    }
    memset(buffer, 0xff, FILL_BUFFER_SIZE);

    while (written < total_size) {
        to_write = total_size - written;
        if (to_write > FILL_BUFFER_SIZE) to_write = FILL_BUFFER_SIZE;

        res = write(fd, buffer, to_write);
        if (res == -1) {
            if (errno == EINTR) continue;			// Retry if interrupted by a system signal
            perror(fname);
            free(buffer);
            close(fd);
            exit(EXIT_FAILURE);
        }
        written += res;
    }
    free(buffer);
}

int fs_data_init(fs_image_t *img) {
    uint32_t i, bitmap_sec, entries = img->dir_sectors * 64;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
    fs_entry_t fs_inode0 = {
        .dir_id   = UIC_SYSTEM,
        .flags    = FLAGS_FILE_SYSTEM,
        .name_len = BITMAP_FILENAME_LEN,
        .name     = BITMAP_FILENAME,
        .sectors  = { [0 ... MAX_FILE_SECTORS - 1] = INVALID_SECTOR }
    };
#pragma GCC diagnostic pop

    // A new image: the directory, JOURNAL.SYS, BITMAP.SYS (this one may move later).
    // An old image has no journal
    bitmap_sec = fs_data_start(img);
    if (img->journal != 0xFFFFFFFFU) bitmap_sec = img->journal + JOURNAL_SECTORS;
    fs_inode0.sectors[0] = (uint16_t)bitmap_sec;
    if (img->dir == NULL) img->dir = malloc(entries * sizeof(fs_entry_t));
    if (img->bitmap == NULL) img->bitmap = malloc(SECTOR_SIZE);
    if (img->dir == NULL || img->bitmap == NULL) {
        fprintf(stderr, MSG_MEM_ALLOC_ERR, strerror(errno));
        return -1;
    }
    memset(img->dir, 0xFF, entries * sizeof(fs_entry_t));
    img->dir[0] = fs_inode0;

    memset(img->bitmap, 0xFF, SECTOR_SIZE);
    BIT_CLEAR(img->bitmap, bitmap_sec - fs_data_start(img));    /* reserved for BITMAP.SYS */

    // vm rewrites sectors through JOURNAL.SYS, the directory too. So its place is also
    // in the superblock
    if (img->journal != 0xFFFFFFFFU) {
        img->dir[1] = fs_inode0;
        img->dir[1].name_len = JOURNAL_FILENAME_LEN;
        memset(img->dir[1].name, 0, MAX_FILENAME_LEN);
        memcpy(img->dir[1].name, JOURNAL_FILENAME, JOURNAL_FILENAME_LEN);
        for (i = 0; i < JOURNAL_SECTORS; i++) {
            img->dir[1].sectors[i] = (uint16_t)(img->journal + i);
            BIT_CLEAR(img->bitmap, img->journal + i - fs_data_start(img));
        }
    }

    free(img->dirty_map);           /* created only when it is needed */
    img->dirty_map = NULL;
    img->dirty_sector = 0;
    img->bitmap_rotate = 0;

    return 0;
}

int safe_open(char *fname, int *fd) {
    int new_image = 0;

    // Open (or create) flash image
    *fd = open(fname, O_RDWR);
    if (*fd == -1) {
        if (errno == ENOENT) {
            new_image = 1;
            *fd = open(fname, O_CREAT | O_EXCL | O_RDWR, 0644);

            if (*fd == -1) {
                perror(fname);
                exit(EXIT_FAILURE);
            }
        } else {
            perror(fname);
            exit(EXIT_FAILURE);
        }
    }
    return new_image;
}

void safe_fseek(FILE *fp, long offset, int whence) {

    if (fseek(fp, offset, whence) != 0) {
        fprintf(stderr, MSG_SEEK_FAIL, strerror(errno));
        exit(EXIT_FAILURE);
    }
}

void safe_fread(void *ptr, size_t size, size_t count, FILE *fp) {

    if (fread(ptr, size, count, fp) != count) {
        if (ferror(fp)) fprintf(stderr, MSG_READ_FAIL, strerror(errno));
        else if (feof(fp)) fprintf(stderr, MSG_UNEXP_END);
        exit(EXIT_FAILURE);
    }
}

void safe_fwrite(const void *ptr, size_t size, size_t count, FILE *fp) {

    if (fwrite(ptr, size, count, fp) != count) {
        fprintf(stderr, MSG_WRITE_FAIL, strerror(errno));
        exit(EXIT_FAILURE);
    }
}

void page_read(FILE *fp, uint32_t pnum, page_t *page) {

    if (!fp) {
        fprintf(stderr, MSG_INV_FP);
        exit(EXIT_FAILURE);
    }
    safe_fseek(fp, (long)pnum * PAGE_SIZE, SEEK_SET);
    safe_fread(page->data, 1, PAGE_SIZE, fp);
}

// Write a single 256-byte page atomically by its global page number
void page_write(FILE *fp, uint32_t pnum, const page_t *page) {

    if (!fp) {
        fprintf(stderr, MSG_INV_FP);
        exit(EXIT_FAILURE);
    }
    safe_fseek(fp, (long)pnum * PAGE_SIZE, SEEK_SET);
    safe_fwrite(page->data, 1, PAGE_SIZE, fp);
}

static uint16_t read_indirect_ptr(const fs_image_t *img, uint16_t ind_phys_sec, uint32_t ptr_idx) {
    page_t ind_page;
    uint32_t flash_page = SECTOR_TO_PAGE(ind_phys_sec) + (ptr_idx >> 7);
    uint32_t byte_off = (ptr_idx & 0x7FU) * 2;

    page_read(img->fp, flash_page, &ind_page);
    return ((uint16_t)ind_page.data[byte_off] << 8) | ind_page.data[byte_off + 1];
}

// Resolve a sequential page index inside a file (0, 1, 2...) to a global Flash page number.
// Returns 0 (reserved page 0) if the page index is out of bounds or unallocated.
uint32_t file_get_flash_page(const fs_image_t *img, const fs_entry_t *dir, uint32_t file_page_idx) {
    uint16_t phys_sec, ind_phys_sec, data_phys_sec, next_ind;
    uint32_t indirect_offset, chain_hops, ptr_idx, hop;
    uint32_t rel_sector = file_page_idx >> 4;
    uint32_t page_in_sec = file_page_idx & 0x0FU;
    uint32_t direct_slots = 0;

    // Count the number of direct slots (14 for files <= 56 KB, 13 if slot[13] is indirect)
    while (direct_slots < MAX_FILE_SECTORS &&
           dir->sectors[direct_slots] != INVALID_SECTOR &&
           !IS_INDIRECT_SECTOR(dir->sectors[direct_slots])) {
        direct_slots++;
    }
    // 1. Direct addressing
    if (rel_sector < direct_slots) {
        phys_sec = dir->sectors[rel_sector];
        return SECTOR_TO_PAGE(phys_sec) + page_in_sec;
    }
    // 2. Chained indirect addressing (slot 2047 points to the next indirect sector)
    if (direct_slots >= MAX_FILE_SECTORS || !IS_INDIRECT_SECTOR(dir->sectors[direct_slots])) {
        return 0;
    }
    indirect_offset = rel_sector - direct_slots;
    chain_hops = indirect_offset / DATA_PTRS_PER_IND_SEC;
    if (chain_hops >= IND_CHAIN_MAX) return 0;
    ptr_idx    = indirect_offset % DATA_PTRS_PER_IND_SEC;

    ind_phys_sec = GET_PHYSICAL_SECTOR(dir->sectors[direct_slots]);
    for (hop = 0; hop < chain_hops; hop++) {
        next_ind = read_indirect_ptr(img, ind_phys_sec, INDIRECT_NEXT_IDX);
        if (next_ind == INVALID_SECTOR) return 0;
        ind_phys_sec = GET_PHYSICAL_SECTOR(next_ind);
    }
    data_phys_sec = read_indirect_ptr(img, ind_phys_sec, ptr_idx);
    if (data_phys_sec == INVALID_SECTOR) {
        return 0;
    }
    return SECTOR_TO_PAGE(data_phys_sec) + page_in_sec;
}

// Erase all 16 pages of a physical 4KB sector with 0xFF
static void erase_physical_sector(const fs_image_t *img, uint16_t phys_sec) {
    page_t blank;
    uint32_t p;

    memset(blank.data, 0xFF, PAGE_SIZE);
    for (p = 0; p < PAGES_PER_SECTOR; p++) {
        page_write(img->fp, SECTOR_TO_PAGE(phys_sec) + p, &blank);
    }
}

// For a new filesystem: the sectors may hold something else
void fs_journal_erase(const fs_image_t *img) {
    uint32_t i;

    if (img->journal == 0xFFFFFFFFU) return;
    for (i = 0; i < JOURNAL_SECTORS; i++) erase_physical_sector(img, (uint16_t)(img->journal + i));
}

// Count free data sectors, clean and dirty
uint32_t fs_count_free_sectors(const fs_image_t *img) {
    uint32_t bit, count = 0, avail_bits = fs_data_sectors(img);

    for (bit = 0; bit < avail_bits; bit++)
        if (BIT_TEST(img->bitmap, bit)) count++;
    return count;
}

// Allocate a free data sector:
//   Pass 1: Prefer sectors that are both free in bitmap (1) and clean/erased in dirty_map (1).
//   Pass 2: If none left and dirty_map exists, take a free dirty sector (0) and erase it to 0xFF.
uint16_t fs_alloc_sector(fs_image_t *img) {
    uint32_t data_start = fs_data_start(img);
    uint32_t avail_bits = fs_data_sectors(img);
    uint32_t bit;
    uint16_t sec;

    // Pass 1: Fast path - find a free and already erased (clean) sector
    if (img->dirty_sector == 0) {
        // Keep 1 free sector in reserve for lazy DIRTY.MAP creation
        if (fs_count_free_sectors(img) <= 1) return INVALID_SECTOR;
    }
    for (bit = 0; bit < avail_bits; bit++) {
        if (BIT_TEST(img->bitmap, bit) && (img->dirty_sector == 0 || BIT_TEST(img->dirty_map, bit))) {
            BIT_CLEAR(img->bitmap, bit);
            if (img->dirty_sector != 0) BIT_CLEAR(img->dirty_map, bit);
            return (uint16_t)(data_start + bit);
        }
    }
    // Pass 2: Fallback - reclaim a free dirty sector and perform physical Sector Erase (0xFF)
    if (img->dirty_sector != 0) {
        for (bit = 0; bit < avail_bits; bit++) {
            if (BIT_TEST(img->bitmap, bit)) {
                sec = (uint16_t)(data_start + bit);
                BIT_CLEAR(img->bitmap, bit);
                erase_physical_sector(img, sec);
                return sec;
            }
        }
    }

    return INVALID_SECTOR;
}

// Free a physical sector in the bitmap (set bit back to 1; dirty_map stays 0 until erased).
void fs_free_sector(fs_image_t *img, uint16_t phys_sec) {
    uint32_t data_start = fs_data_start(img);
    uint32_t bit;

    if (phys_sec < data_start) return;
    bit = phys_sec - data_start;
    if (bit < fs_data_sectors(img) && !BIT_TEST(img->bitmap, bit)) {
        BIT_SET(img->bitmap, bit);
        img->bitmap_rotate = 1;
    }
}

uint16_t alloc_indirect_sector(fs_image_t *img) {
    uint16_t ind_sec = fs_alloc_sector(img);
    if (ind_sec == INVALID_SECTOR) return INVALID_SECTOR;

    // If dirty_map is not active yet, sector is already 0xFF; otherwise Pass 1/2 already ensured 0xFF
    return ind_sec;
}

int fs_find_bitmap_slot(const fs_image_t *img) {
    uint32_t i, entries = img->dir_sectors * 64;

    for (i = 0; i < entries; i++) {
        if (IS_ENTRY_ACTIVE(img->dir[i].flags) &&
            IS_ENTRY_SYSTEM(img->dir[i].flags) &&
            img->dir[i].dir_id == UIC_SYSTEM &&
            fs_name_eq(&img->dir[i], BITMAP_FILENAME, BITMAP_FILENAME_LEN)) {
            return (int)i;
        }
    }
    return -1;
}

int fs_find_dirty_slot(const fs_image_t *img) {
    uint32_t i, entries = img->dir_sectors * 64;

    for (i = 0; i < entries; i++) {
        if (IS_ENTRY_ACTIVE(img->dir[i].flags) &&
            IS_ENTRY_SYSTEM(img->dir[i].flags) &&
            img->dir[i].dir_id == UIC_SYSTEM &&
            fs_name_eq(&img->dir[i], DIRTYMAP_FILENAME, DIRTYMAP_FILENAME_LEN)) {
            return (int)i;
        }
    }
    return -1;
}

// Find the first clean (unused, 0xFF) slot in the directory table.
int fs_find_free_slot(const fs_image_t *img) {
    uint32_t i, entries = img->dir_sectors * 64;

    for (i = 0; i < entries; i++) {
        if (IS_ENTRY_FREE(img->dir[i].flags)) {
            return (int)i;
        }
    }
    return -1;
}

// Count clean (unused, 0xFF) slots in the directory table.
uint32_t fs_count_free_slots(const fs_image_t *img) {
    uint32_t i, count = 0, entries = img->dir_sectors * 64;

    for (i = 0; i < entries; i++) {
        if (IS_ENTRY_FREE(img->dir[i].flags)) {
            count++;
        }
    }
    return count;
}

// Lazily create DIRTY.MAP before the first sector release (delete or overwrite).
// Copies current bitmap (since all currently allocated sectors are dirty), allocates 1 clean sector
// for DIRTY.MAP itself, and registers it in the directory table.
int fs_ensure_dirty_map(fs_image_t *img) {
    uint32_t data_start = fs_data_start(img);
    uint32_t avail_bits = fs_data_sectors(img);
    uint32_t bit;
    uint16_t sec = INVALID_SECTOR;
    int slot;

    if (img->dirty_sector != 0) return 0;

    slot = fs_find_free_slot(img);
    if (slot < 0) return -1;

    if (img->dirty_map == NULL && (img->dirty_map = malloc(SECTOR_SIZE)) == NULL) return -1;

    // Find the reserved free clean sector directly (bypassing the 1-sector reserve check)
    for (bit = 0; bit < avail_bits; bit++) {
        if (BIT_TEST(img->bitmap, bit)) {
            memcpy(img->dirty_map, img->bitmap, SECTOR_SIZE);
            BIT_CLEAR(img->bitmap, bit);
            BIT_CLEAR(img->dirty_map, bit);
            sec = (uint16_t)(data_start + bit);
            break;
        }
    }
    if (sec == INVALID_SECTOR) return -1;

    memset(&img->dir[slot], 0xFF, sizeof(fs_entry_t));
    img->dir[slot].dir_id = UIC_SYSTEM;
    img->dir[slot].flags = FLAGS_FILE_SYSTEM;
    img->dir[slot].name_len = DIRTYMAP_FILENAME_LEN;
    memcpy(img->dir[slot].name, DIRTYMAP_FILENAME, DIRTYMAP_FILENAME_LEN);
    img->dir[slot].sectors[0] = sec;

    img->dirty_sector = sec;
    return 0;
}

// Find an active file by dir_id and name. Returns the slot index, or -1 if not found.
int fs_find_file(const fs_image_t *img, uint16_t dir_id, const char *name, uint8_t len) {
    uint32_t i, entries = img->dir_sectors * 64;

    for (i = 0; i < entries; i++) {
        if (IS_ENTRY_ACTIVE(img->dir[i].flags) &&
            img->dir[i].dir_id == dir_id &&
            fs_name_eq(&img->dir[i], name, len)) {
            return (int)i;
        }
    }
    return -1;
}

// Check if a 256-byte page is completely erased (all 0xFF)
static int is_page_erased(const page_t *page) {
    uint32_t i;

    for (i = 0; i < PAGE_SIZE; i++) {
        if (page->data[i] != 0xFF) return 0;
    }
    return 1;
}

uint32_t fs_count_file_sectors(const fs_image_t *img, const fs_entry_t *dir, uint32_t *ind_sectors_out) {
    uint32_t p, ofs, max_ofs, data_secs = 0, ind_secs = 0;
    uint16_t s, phys_ind, ptr, next_ind;
    page_t ind_page;
    int i;

    for (i = 0; i < MAX_FILE_SECTORS; i++) {
        s = dir->sectors[i];
        if (s == INVALID_SECTOR) continue;

        if (IS_INDIRECT_SECTOR(s)) {
            phys_ind = GET_PHYSICAL_SECTOR(s);
            while (phys_ind != INVALID_SECTOR && ind_secs < IND_CHAIN_MAX) {
                ind_secs++;
                for (p = 0; p < PAGES_PER_SECTOR; p++) {
                    page_read(img->fp, SECTOR_TO_PAGE(phys_ind) + p, &ind_page);
                    max_ofs = (p == PAGES_PER_SECTOR - 1) ? (PAGE_SIZE - 2) : PAGE_SIZE;
                    for (ofs = 0; ofs < max_ofs; ofs += 2) {
                        ptr = ((uint16_t)ind_page.data[ofs] << 8) | ind_page.data[ofs + 1];
                        if (ptr != INVALID_SECTOR) data_secs++;
                    }
                }
                // Last 2 bytes of the 15-th page is the pointer to next indirect sector
                next_ind = ((uint16_t)ind_page.data[PAGE_SIZE - 2] << 8) | ind_page.data[PAGE_SIZE - 1];
                phys_ind = (next_ind == INVALID_SECTOR) ? INVALID_SECTOR : GET_PHYSICAL_SECTOR(next_ind);
            }
        } else {
            data_secs++;
        }
    }
    if (ind_sectors_out) *ind_sectors_out = ind_secs;
    return data_secs;
}

// Count total allocated data sectors and exact used 256-byte pages for a file.
// Note: Trailing pages filled entirely with 0xFF are indistinguishable from erased
// NOR Flash and are not counted toward the used page count.
uint32_t fs_count_file_pages(const fs_image_t *img, const fs_entry_t *dir,
        uint32_t *data_secs_out, uint32_t *ind_secs_out) {

    uint32_t p, ofs, max_ofs, data_secs = 0, ind_secs = 0;
    uint16_t s, phys_ind, ptr, next_ind, used_in_last = 0, last_data_sec = INVALID_SECTOR;
    page_t page;
    int i;

    for (i = 0; i < MAX_FILE_SECTORS; i++) {
        s = dir->sectors[i];
        if (s == INVALID_SECTOR) continue;

        if (IS_INDIRECT_SECTOR(s)) {
            phys_ind = GET_PHYSICAL_SECTOR(s);
            while (phys_ind != INVALID_SECTOR && ind_secs < IND_CHAIN_MAX) {
                ind_secs++;
                for (p = 0; p < PAGES_PER_SECTOR; p++) {
                    page_read(img->fp, SECTOR_TO_PAGE(phys_ind) + p, &page);
                    max_ofs = (p == PAGES_PER_SECTOR - 1) ? (PAGE_SIZE - 2) : PAGE_SIZE;
                    for (ofs = 0; ofs < max_ofs; ofs += 2) {
                        ptr = ((uint16_t)page.data[ofs] << 8) | page.data[ofs + 1];
                        if (ptr != INVALID_SECTOR) {
                            data_secs++;
                            last_data_sec = ptr;
                        }
                    }
                }
                next_ind = ((uint16_t)page.data[PAGE_SIZE - 2] << 8) | page.data[PAGE_SIZE - 1];
                phys_ind = (next_ind == INVALID_SECTOR) ? INVALID_SECTOR : GET_PHYSICAL_SECTOR(next_ind);
            }
        } else {
            data_secs++;
            last_data_sec = s;
        }
    }
    if (data_secs_out) *data_secs_out = data_secs;
    if (ind_secs_out)  *ind_secs_out  = ind_secs;

    if (data_secs == 0 || last_data_sec == INVALID_SECTOR) return 0;

    for (i = PAGES_PER_SECTOR - 1; i >= 0; i--) {
        page_read(img->fp, SECTOR_TO_PAGE(last_data_sec) + (uint32_t)i, &page);
        if (!is_page_erased(&page)) {
            used_in_last = (uint32_t)i + 1;
            break;
        }
    }
    return (data_secs - 1) * PAGES_PER_SECTOR + used_in_last;
}

// Free all data and indirect sectors belonging to an entry in the RAM bitmap
void fs_free_entry_sectors(fs_image_t *img, const fs_entry_t *dir) {
    uint32_t p, ofs, max_ofs, tables = 0;
    uint16_t s, phys_ind, ptr, next_ind;
    page_t ind_page;
    int i;

    for (i = 0; i < MAX_FILE_SECTORS; i++) {
        s = dir->sectors[i];
        if (s == INVALID_SECTOR) continue;

        if (IS_INDIRECT_SECTOR(s)) {
            phys_ind = GET_PHYSICAL_SECTOR(s);
            for (; phys_ind != INVALID_SECTOR && tables < IND_CHAIN_MAX; tables++) {
                for (p = 0; p < PAGES_PER_SECTOR; p++) {
                    page_read(img->fp, SECTOR_TO_PAGE(phys_ind) + p, &ind_page);
                    max_ofs = (p == PAGES_PER_SECTOR - 1) ? (PAGE_SIZE - 2) : PAGE_SIZE;
                    for (ofs = 0; ofs < max_ofs; ofs += 2) {
                        ptr = ((uint16_t)ind_page.data[ofs] << 8) | ind_page.data[ofs + 1];
                        if (ptr != INVALID_SECTOR) {
                            fs_free_sector(img, ptr);
                        }
                    }
                }
                next_ind = ((uint16_t)ind_page.data[PAGE_SIZE - 2] << 8) | ind_page.data[PAGE_SIZE - 1];
                fs_free_sector(img, phys_ind);
                phys_ind = (next_ind == INVALID_SECTOR) ? INVALID_SECTOR : GET_PHYSICAL_SECTOR(next_ind);
            }
        } else {
            fs_free_sector(img, s);
        }
    }
}

// Parse one UIC component ('*' or 0..255) followed by expected delimiter (',' or ']').
// Advances *p past the delimiter. Returns 0..255 on success, or -1 on error.
static int parse_uic_part(const char **p, char delim) {
    const char *s = *p;
    char *endptr;
    uint32_t val;
    unsigned long num;

    if (*s == '*') {
        val = 255;
        s++;
    } else {
        if (!isdigit((unsigned char)*s)) return -1;
        num = strtoul(s, &endptr, 10);
        if (num > 255) return -1;
        val = (uint32_t)num;
        s = endptr;
    }
    if (*s != delim) return -1;
    *p = s + 1;										// advance past delimiter

    return (int)val;
}

// Parse DEC-style "[grp,usr]filename" prefix and advance *arg past ']'.
// Returns:
//   0..0xFFFF : parsed UIC (including 0xFFFF for "[*,*]" or "[255,255]")
//   -1        : no "[grp,usr]" prefix present (*arg remains unchanged)
//   -2        : malformed UIC prefix or empty filename after ']'
int32_t parse_filename(const char **arg) {
    const char *p;
    int grp, usr;

    if (!arg || !*arg) return -2;

    p = *arg;
    if (*p != '[') {
        return (*p == '\0') ? -2 : -1;
    }
    p++;											// skip '['

    grp = parse_uic_part(&p, ',');
    if (grp < 0) return -2;

    usr = parse_uic_part(&p, ']');
    if (usr < 0) return -2;

    if (*p == '\0') return -2;						// Filename after ']' cannot be empty

    *arg = p;
    return (int32_t)MAKE_UIC(grp, usr);
}

// Parse "1,5" or "[1,5]". Returns the UIC or -1
int32_t parse_uic(const char *arg) {
    char tmp[32];
    const char *p = tmp;
    int32_t uic;

    if (arg[0] == '[') snprintf(tmp, sizeof(tmp), "%sx", arg);
    else snprintf(tmp, sizeof(tmp), "[%s]x", arg);

    uic = parse_filename(&p);
    return (uic < 0 || strcmp(p, "x") != 0) ? -1 : uic;
}

// filter_uic (if any uic present)
int fs_find_file_any(const fs_image_t *img, const char *name) {
    uint32_t i, entries = img->dir_sectors * 64;
    size_t len;

    const char *orig_arg = name;
    int32_t uic = parse_filename(&name);

    if (uic == -2) {
        fprintf(stderr, MSG_INV_FILE_SPEC, orig_arg);
        return -1;
    }
    len = strlen(name);
    if (len == 0 || len > MAX_FILENAME_LEN) {
        fprintf(stderr, MSG_INV_FNAME_LEN, name);
        return -1;
    }
    for (i = 0; i < entries; i++) {
        if (!IS_ENTRY_ACTIVE(img->dir[i].flags)) continue;
        if (uic >= 0 && img->dir[i].dir_id != (uint16_t)uic) continue;
        if (fs_name_eq(&img->dir[i], name, len)) {
            return (int)i;
        }
    }
    return -1;
}

// Are all areas in the flash, one after another? A new image is checked before it is created
int fs_layout_ok(const fs_image_t *img) {
    uint32_t sectors = img->fs_offset < img->flash_size ? (img->flash_size - img->fs_offset) / SECTOR_SIZE : 0;

    if (img->flash_size <= FLASH_SIZE_MAX && img->flash_size % SECTOR_SIZE == 0
        && img->fs_offset % SECTOR_SIZE == 0
        && img->dir_sectors > 0 && sectors > JOURNAL_SECTORS + 1       // and BITMAP.SYS
        && img->dir_sectors < sectors - JOURNAL_SECTORS - 1
        && img->tok_storage % PAGE_SIZE == 0 && img->tok_bitmap % PAGE_SIZE == 0
        && img->tok_storage < img->fs_offset && img->fs_offset - img->tok_storage >= TOK_STORAGE_LEN
        && img->tok_bitmap >= SECTOR_SIZE && img->tok_bitmap < img->tok_storage
        && img->tok_storage - img->tok_bitmap >= TOK_BITMAP_LEN
        && (img->journal == 0xFFFFFFFFU || img->journal == fs_data_start(img))) return 1;
    fprintf(stderr, MSG_BAD_LAYOUT, img->tok_storage, img->fs_offset, img->dir_sectors, img->flash_size);

    return 0;
}

// Existing image: loads the layout from the superblock in page 'pnum'.
// No valid superblock: writes the current layout there. Returns 1 if it was valid.
int check_superblock(fs_image_t *img, uint32_t pnum, int resp) {
    uint32_t	*fields[] = { &img->tok_storage, &img->tok_bitmap, &img->fs_offset,
                    &img->dir_sectors, &img->flash_size, &img->journal,
                    &img->version };	// in the order of the superblock
    size_t		i, count = sizeof(fields) / sizeof(fields[0]);
    uint8_t		buf[4];
    long		actual_size;

    safe_fseek(img->fp, PAGE_SIZE * pnum, SEEK_SET);
    safe_fread(buf, 1, 4, img->fp);

    if (memcmp(buf, uint32toBytes(FLASH_MAGIC), 4) != 0) {
        if (!confirm_prompt(resp, MSG_INVLAID_SB, pnum)) {
            fprintf(stderr, MSG_ABORTED);
            exit(EXIT_FAILURE);
        }
        img->journal = fs_data_start(img);              // see fs_data_init()
        if (!fs_layout_ok(img)) exit(EXIT_FAILURE);
        safe_fseek(img->fp, PAGE_SIZE * pnum, SEEK_SET);
        safe_fwrite(uint32toBytes(FLASH_MAGIC), 1, 4, img->fp);
        for (i = 0; i < count; i++) safe_fwrite(uint32toBytes(*fields[i]), 1, 4, img->fp);
        return 0;
    }
    for (i = 0; i < count; i++) {
        safe_fread(buf, 1, 4, img->fp);
        *fields[i] = bytesToUint32(buf);
    }
    if (!VERSION_FITS(img->version, FLASH_VERSION)) {
        if (img->version == VERSION_NONE) fprintf(stderr, MSG_NO_VERSION);
        else fprintf(stderr, MSG_OTHER_VERSION, img->version >> 24, img->version >> 16 & 0xFF, img->version & 0xFFFF);
        fprintf(stderr, MSG_NEEDS_VERSION, FLASH_VERSION >> 24, FLASH_VERSION >> 16 & 0xFF, FLASH_VERSION & 0xFFFF);
        exit(EXIT_FAILURE);
    }
    if (!fs_layout_ok(img)) exit(EXIT_FAILURE);
    // Verify that the host image file is not truncated
    safe_fseek(img->fp, 0, SEEK_END);
    actual_size = ftell(img->fp);
    if (actual_size >= 0 && (uint64_t)actual_size < (uint64_t)img->flash_size) {
        fprintf(stderr, MSG_TRUNCATED_IMG, img->flash_size, actual_size);
        exit(EXIT_FAILURE);
    }
    return 1;
}

// Load directory table and allocation bitmaps from Flash image into RAM
int fs_load(fs_image_t *img) {

    int			idx, d_idx;
    uint32_t	p, j, total_dir_pages, base_idx, bitmap_start_page;
    uint32_t	dirty_start_page;
    page_t		page;

    img->bitmap_rotate = 0;

    // Read the directory table (4 entries of 64 bytes per 256-byte page)
    total_dir_pages = img->dir_sectors * PAGES_PER_SECTOR;
    for (p = 0; p < total_dir_pages; p++) {
        page_read(img->fp, img->fs_offset / PAGE_SIZE + p, &page);
        base_idx = p * ENTRIES_PER_PAGE;
        for (j = 0; j < ENTRIES_PER_PAGE; j++) {
            unpack_fs_entry(&page.data[j * DIR_ENTRY_SIZE], &img->dir[base_idx + j]);
        }
    }
    // Verify that we have a valid BITMAP.SYS entry
    if ((idx = fs_find_bitmap_slot(img)) < 0) {
        fprintf(stderr, MSG_BITMAP_ERROR);
        return -1;
    }
    // Read the allocation bitmap sector (16 pages = 4096 bytes)
    bitmap_start_page = SECTOR_TO_PAGE(img->dir[idx].sectors[0]);
    for (p = 0; p < PAGES_PER_SECTOR; p++) {
        page_read(img->fp, bitmap_start_page + p, &page);
        memcpy(&img->bitmap[p * PAGE_SIZE], page.data, PAGE_SIZE);
    }
    // Load optional DIRTY.MAP if it exists
    if ((d_idx = fs_find_dirty_slot(img)) >= 0) {
        if (img->dirty_map == NULL && (img->dirty_map = malloc(SECTOR_SIZE)) == NULL) {
            fprintf(stderr, MSG_MEM_ALLOC_ERR, strerror(errno));
            exit(EXIT_FAILURE);								// the image itself is fine: do not "repair" it
        }
        img->dirty_sector = img->dir[d_idx].sectors[0];
        dirty_start_page = SECTOR_TO_PAGE(img->dirty_sector);
        for (p = 0; p < PAGES_PER_SECTOR; p++) {
            page_read(img->fp, dirty_start_page + p, &page);
            memcpy(&img->dirty_map[p * PAGE_SIZE], page.data, PAGE_SIZE);
        }
    }
    return 0;
}
