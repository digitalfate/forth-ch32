// fs_boot.c - minimal read-only filesystem bootstrap for target VM.
// No write support, no RAM-resident directory array, no dirty_map.
// Just: find file entry -> resolve page -> read page.

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "global.h"									// PAGE_SIZE, SECTOR_SIZE, PAGES_PER_SECTOR, etc.
#include "fs_dict.h"								// fs_word_entry_t, MAX_WORD_NAME_LEN, IS_WORD_*
#include "fs_format.h"
#include "fs_messages.h"

// superblock offsets (bytes from flash start)
#define SUPERBLOCK_BASE			(1 * PAGE_SIZE)		/* 0x100, page 1 */
#define SB_MAGIC_OFF			(SUPERBLOCK_BASE + 0)
#define SB_TOK_ST_OFF			(SUPERBLOCK_BASE + 0x04)
#define SB_BITMAP_OFF			(SUPERBLOCK_BASE + 0x08)
#define SB_FS_BASE_OFF			(SUPERBLOCK_BASE + 0x0C)
#define SB_DIR_SECS_OFF			(SUPERBLOCK_BASE + 0x10)
#define SB_FLASH_SIZE_OFF		(SUPERBLOCK_BASE + 0x14)
#define SB_JOURNAL_OFF          (SUPERBLOCK_BASE + 0x18)
#define SB_VERSION_OFF			(SUPERBLOCK_BASE + 0x1C)

#define ENTRIES_PER_SECTOR		(SECTOR_SIZE / DIR_ENTRY_SIZE)

typedef int (*fs_read_fn)(uint32_t addr, uint8_t *buf, size_t len);

int default_read_stub(uint32_t addr, uint8_t *buf, size_t len);
static VM_LOCAL fs_read_fn flash_read_data = default_read_stub;

static VM_LOCAL uint32_t version = VERSION_NONE;
static VM_LOCAL uint32_t fs_base_offset;
static VM_LOCAL uint32_t dir_sectors;
static VM_LOCAL uint32_t tok_bitmap_base;
VM_LOCAL uint32_t tok_storage_base;
static VM_LOCAL uint32_t flash_size = 0x80000;				// temporary preset to 512 Kbyte

// ---- dict.sys search (cached entry) ----
static VM_LOCAL fs_entry_t dict_entry;
static VM_LOCAL int dict_ready = 0;


int default_read_stub(uint32_t addr __attribute__((unused)),
    uint8_t *buf __attribute__((unused)), size_t len __attribute__((unused))) {

    printf(MSG_NO_FS_READ);
    return -1;
}

void fs_boot_set_reader(fs_read_fn fn) {

    flash_read_data = (fn != NULL) ? fn : default_read_stub;
}

uint32_t fs_flash_size() {
    
    return flash_size;
}

void fs_boot_set_flash_size(uint32_t size) {

    flash_size = size;
}

uint32_t get_fs_base(void) {

    return fs_base_offset;
}

uint32_t get_dir_sectors(void) {

    return dir_sectors;
}

void fs_dict_refresh(void) {

    dict_ready = 0;
}

uint32_t get_tok_storage_base() {
    
    return tok_storage_base;
}

uint32_t get_tok_bitmap_base() {
    
    return tok_bitmap_base;
}

// Of the image, VERSION_NONE = there is no image or it is older than the versions
uint32_t fs_boot_version(void) {

    return version;
}

static int sb_read(uint32_t addr, uint32_t *value) {
    uint8_t buf[4];

    if (flash_read_data(addr, buf, 4) != 0) return -1;
    *value = bytesToUint32(buf);

    return 0;
}

// ---- init: read FS geometry from superblock ----
// 0 = ok, -1 = no superblock, -2 = the image is for another version of the VM
int fs_boot_init(void) {
    uint32_t magic, size, journal;

    version = VERSION_NONE;
    if (sb_read(SB_MAGIC_OFF, &magic) != 0 || magic != FLASH_MAGIC) return -1;
    if (sb_read(SB_VERSION_OFF, &magic) != 0) return -1;
    version = magic;
    if (!VERSION_FITS(version, FLASH_VERSION)) return -2;

    if (sb_read(SB_FS_BASE_OFF, &fs_base_offset) != 0
        || sb_read(SB_DIR_SECS_OFF, &dir_sectors) != 0
        || sb_read(SB_TOK_ST_OFF, &tok_storage_base) != 0
        || sb_read(SB_BITMAP_OFF, &tok_bitmap_base) != 0
        || sb_read(SB_JOURNAL_OFF, &journal) != 0
        || sb_read(SB_FLASH_SIZE_OFF, &size) != 0) return -1;

    // The areas go one after another, all of them are in the flash
    if (size > FLASH_SIZE_MAX || fs_base_offset >= size
        || dir_sectors == 0 || dir_sectors >= (size - fs_base_offset) / SECTOR_SIZE
        || tok_bitmap_base < SECTOR_SIZE || tok_storage_base < tok_bitmap_base
        || tok_storage_base >= fs_base_offset
        || fs_base_offset - tok_storage_base < TOK_STORAGE_LEN
        || (journal != 0xFFFFFFFFU && journal != fs_base_offset / SECTOR_SIZE + dir_sectors)) return -1;
    flash_size = size;

    return 0;
}

// ---- resolve page inside an already-found entry ----
// Returns global flash page number (256-byte page units), or 0 on error/out-of-range.
//
// Sector-layout recap:
//   - A file entry holds up to MAX_FILE_SECTORS (14) 16-bit sector slots.
//   - Each slot is one of:
//       * direct physical sector number (0..32767);
//       * INVALID_SECTOR (0xFFFF) - unused / end of the direct list;
//       * indirect marker (bit 15 set, 0x8000) - the slot points to a
//         4 KB indirect pointer table, not to file data.
//   - Files <= 14 sectors (56 KB) are fully described by direct slots.
//     When the file grows beyond that, slot 13 becomes an indirect marker
//     and all further sectors are addressed through the indirect chain.
//   - An indirect table is one 4 KB sector = 2048 big-endian uint16 values:
//       pointers 0..2046  - physical data-sector pointers;
//       pointer 2047      - "next indirect table" link (last 2 bytes of
//                           the table, i.e. page 15, byte 254..255).
//     So one indirect table covers 2047 sectors ~ 8 MB of file data.
//
// `page_idx` is a file-relative 256-byte page index (page 0 = first page
// of the file). A 4 KB sector holds 16 such pages.
uint32_t fs_resolve_page(const fs_entry_t *e, uint32_t page_idx) {
    // Decompose the requested page into (sector index, page inside sector).
    uint32_t rel_sector  = page_idx >> 4;      // page_idx / 16
    uint32_t page_in_sec = page_idx & 0x0F;    // page_idx % 16
    uint32_t direct_slots = 0;
    uint32_t indirect_offset, chain_hops, ptr_idx, hop;
    uint32_t ind_page, byte_off;
    uint16_t phys, ind, ind_sec, next, data_sec;
    uint8_t buf[2];

    // Count leading direct slots: stop at the first INVALID (0xFFFF) or
    // at an indirect marker (bit 15 set). Everything after this point is
    // either unused or belongs to the indirect chain.
    while (direct_slots < MAX_FILE_SECTORS &&
           e->sectors[direct_slots] != 0xFFFF &&
           (e->sectors[direct_slots] & 0x8000) == 0)
        direct_slots++;

    // Fast path: the requested sector is covered by direct slots.
    if (rel_sector < direct_slots) {
        phys = e->sectors[rel_sector];
        return ((uint32_t)phys << 4) + page_in_sec;   // sector*16 + page
    }
    // No indirect marker present - the file cannot be larger than its
    // direct slots allow.
    if (direct_slots >= MAX_FILE_SECTORS) return 0;

    // Slow path: walk the indirect chain.
    // Slot `direct_slots` must be an indirect marker; its low 15 bits hold
    // the physical sector number of the first indirect table.
    ind = e->sectors[direct_slots];
    if (ind == 0xFFFF || ((ind & 0x8000) == 0)) return 0;
    ind_sec = ind & 0x7FFF;

    // Position inside the indirect chain:
    //   indirect_offset - number of indirect data sectors before the target
    //                     (0 = first data sector covered by the first table);
    //   chain_hops      - how many "next table" links to follow;
    //   ptr_idx         - pointer slot index inside the final table.
    indirect_offset = rel_sector - direct_slots;
    chain_hops      = indirect_offset / 2047;
    if (chain_hops >= IND_CHAIN_MAX) return 0;      // the table points to itself
    ptr_idx         = indirect_offset % 2047;

    // Follow the "next indirect table" links. Each link sits at pointer
    // slot 2047 = page 15, byte offset 254 of the current indirect sector.
    for (hop = 0; hop < chain_hops; hop++) {
        ind_page = ((uint32_t)ind_sec << 4) + (2047 >> 7);  // page 15
        byte_off = (2047 & 0x7F) * 2;		// 127*2 = 254
        if (flash_read_data(ind_page * 256 + byte_off, buf, 2) != 0) return 0;
        next = bytesToUint16(buf);
        if (next == 0xFFFF) return 0;				// chain truncated
        ind_sec = next & 0x7FFF;
    }

    // Fetch the data-sector pointer at `ptr_idx` from the final indirect
    // table: page = ptr_idx / 128 (128 pointers per 256-byte page),
    // byte offset = (ptr_idx % 128) * 2.
    ind_page = ((uint32_t)ind_sec << 4) + (ptr_idx >> 7);
    byte_off = (ptr_idx & 0x7F) * 2;
    if (flash_read_data(ind_page * 256 + byte_off, buf, 2) != 0) return 0;
    data_sec = bytesToUint16(buf);
    if (data_sec == 0xFFFF) return 0;				// unallocated / erased

    return ((uint32_t)data_sec << 4) + page_in_sec;
}

// ---- scan directory table for an entry by UIC + name ----
// *out is garbage if there is none
int fs_find_entry(uint16_t uic, const char *name, uint8_t len, fs_entry_t *out) {
    uint8_t *raw = (uint8_t *)out;              // unpacked in the same place
    uint32_t i, entries = dir_sectors * ENTRIES_PER_SECTOR;

    for (i = 0; i < entries; i++) {
        if (flash_read_data(fs_base_offset + i * DIR_ENTRY_SIZE, raw, DIR_ENTRY_SIZE) != 0) return -1;

        if ((raw[30] & 0x81) != 0x80) continue;     // not active
        if (bytesToUint16(raw) != uic) continue;
        if (raw[31] != len) continue;
        if (memcmp(raw + 32, name, len) != 0) continue;

        unpack_fs_entry(raw, out);
        return 0;
    }
    return -1;
}

// ---- combined "find page in file" (primary function) ----
uint32_t fs_page_of(uint16_t uic, const char *name, uint8_t len, uint32_t page_idx) {
    fs_entry_t e;

    if (fs_find_entry(uic, name, len, &e) < 0) return 0;
    return fs_resolve_page(&e, page_idx);
}

static int dict_ensure_ready(void) {

    if (!dict_ready) {
        if (fs_find_entry(0x0001, "DICT.SYS", 8, &dict_entry) < 0) return -1;
        dict_ready = 1;
    }
    return 0;
}

uint32_t fs_dict_page(uint32_t page_idx) {

    if (dict_ensure_ready() < 0) return 0;
    return fs_resolve_page(&dict_entry, page_idx);
}

int fs_dict_get(uint32_t idx, fs_word_entry_t *out) {
    uint8_t *raw = (uint8_t *)out;              // unpacked in the same place
    uint32_t rel_page, slot, flash_page;
 
    if (out == NULL) return -1;
    if (dict_ensure_ready() < 0) return -1;

    rel_page = idx / 4;
    slot     = idx % 4;
    flash_page = fs_resolve_page(&dict_entry, rel_page);

    if (flash_page == 0) return -1;
    if (flash_read_data(flash_page * PAGE_SIZE + slot * 64, raw, 64) != 0)
        return -1;
    unpack_word_entry(raw, out);

    return 0;
}

int fs_dict_find(uint16_t token, const char *name, uint8_t len, fs_word_entry_t *out) {
    uint32_t idx;
    int found = -1;

    if ((name != NULL && len == 0) || len > MAX_WORD_NAME_LEN || out == NULL) return -1;
    if (dict_ensure_ready() < 0) return -1;

    for (idx = 0; idx < 0x8000U; idx++) {
        if (fs_dict_get(idx, out) < 0) break;
        if (out->flags & 0x01) break;				// free slot -> end of dict
        if ((out->flags & 0x81) != 0x80) continue;	// not active
        if (IS_WORD_SMUDGED(out->flags)) continue;	// hidden
        if (name == NULL) {
            if (out->token_id != token) continue;
        } else {
            if (out->name_len != len) continue;
            if (memcmp(out->name, name, len) != 0) continue;
        }
        found = idx;								// keep track of the last match
        // continue - "last" match (like in fs_dict_find_by_name)
    }
    if (found == -1) memset(out, 0, sizeof(fs_word_entry_t));
    else fs_dict_get(found, out);

    return found == -1 ? 0: 1;						// Returns 0 if not found and 1 if found
}
