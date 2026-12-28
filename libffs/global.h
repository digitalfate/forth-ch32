#ifndef _GLOBAL_H_
#define _GLOBAL_H_

#include <stdalign.h>
#include <stdint.h>

// Before every variable of the VM. With -DVM_LOCAL=_Thread_local one program has several VMs, each
// in its own thread and with its own flash, and a new thread is a restart
#ifndef VM_LOCAL
#define VM_LOCAL
#endif

#define FLASH_MAGIC				0xC001C0DEU

// Version of the layout of the image, it is in the superblock. A version is one number: major
// 8 bits, minor 8, patch 16. An image is refused if VERSION_FITS() gives 0, make a new one then.
// Another layout: next minor (next major after 1.0.0). Only something new: next patch
#define FLASH_VERSION           0x00020000U                 // 0.2.0
#define VERSION_NONE            0xFFFFFFFFU                 // images made before the versions
#define VERSION_SHIFT(v)        ((v) >> 24 ? 24 : 16)       // 0.x: another minor is not compatible too
#define VERSION_FITS(have, need) ((have) >= (need) \
                                && (have) >> VERSION_SHIFT(need) == (need) >> VERSION_SHIFT(need))
#define PAGE_SIZE				256U
#define DIR_ENTRY_SIZE			64U
#define MAX_FILE_SECTORS		14U
#define MAX_FILENAME_LEN		32U
#define POSIX_FILENAME_LEN		512U

#define BITMAP_FILENAME			"BITMAP.SYS"
#define BITMAP_FILENAME_LEN     (sizeof(BITMAP_FILENAME) - 1)
#define DIRTYMAP_FILENAME       "DIRTY.MAP"
#define DIRTYMAP_FILENAME_LEN   (sizeof(DIRTYMAP_FILENAME) - 1)
#define JOURNAL_FILENAME        "JOURNAL.SYS"
#define JOURNAL_FILENAME_LEN    (sizeof(JOURNAL_FILENAME) - 1)
#define JOURNAL_SECTORS         4U          // right after the directory, never move
#define DICT_FILENAME           "DICT.SYS"
#define DICT_FILENAME_LEN       (sizeof(DICT_FILENAME) - 1)
#define UIC_DICT                UIC_SYSTEM1

#define PAGES_PER_SECTOR        (SECTOR_SIZE / PAGE_SIZE)   // 16 pages per 4KB sector
#define ENTRIES_PER_PAGE        (PAGE_SIZE / DIR_ENTRY_SIZE) // 4 directory entries per 256B page

#define SECTOR_SIZE             4096U
#define INDIRECT_SECTOR_FLAG    0x8000U				// MSB = indirect pointer table sector flag
#define SECTOR_NUM_MASK         0x7FFFU				// Mask to extract the actual sector number (0..32767)
#define INVALID_SECTOR          0xFFFFU				// Erased state in Flash

#define PTRS_PER_INDIRECT_SEC   (SECTOR_SIZE / sizeof(uint16_t)) // 2048 pointers total
#define DATA_PTRS_PER_IND_SEC   (PTRS_PER_INDIRECT_SEC - 1)      // 2047 data pointers + 1 next-indirect link
#define INDIRECT_NEXT_IDX       (PTRS_PER_INDIRECT_SEC - 1)      // Slot 2047 = pointer to next indirect sector

#define IND_CHAIN_MAX           17      // enough tables for 32768 sectors, more is a broken chain

#define NUMBER_TOK_ST_PAGES		1024
#define END_TOK_PAGES           1016    // words are only in the pages before it: the tokens
                                        // of the others begin with 0xFF, as empty flash
#define SLOTS_PER_PAGE			32U					// Maximum number of token slots per page
#define TOKENS_PER_PAGE_MAX		PAGE_SIZE
#define TOK_BITMAP_BYTES_PER_PAGE 4U
#define TOK_STORAGE_LEN			(NUMBER_TOK_ST_PAGES * PAGE_SIZE)
#define TOK_BITMAP_LEN			(NUMBER_TOK_ST_PAGES * TOK_BITMAP_BYTES_PER_PAGE)
#define MAKE_TOK_REF(page, slot) (((page) ? 0x8000U : 0) | (((page) & 0x3FFU) << 5) | ((slot) & 0x1FU))

#define FLASH_SIZE_MAX          (0x8000U * SECTOR_SIZE)     // a sector number has 15 bits
#define DEFAULT_FLASH_SIZE		(2 * 1024 * 1024)
#define DEFAULT_DIR_SECTORS		8
// Size of the directory for a flash and a place of the filesystem in it: one entry for each
// sector of data. 2 MB: 8 sectors, 8 MB: 32
#define MAX_DIR_SECTORS(flash, fs)  ((((flash) - (fs)) / SECTOR_SIZE - 1 + 64) / 65 + 1)
#define FS_DIR_SECTORS(flash, fs)   (MAX_DIR_SECTORS(flash, fs) > DEFAULT_DIR_SECTORS \
    ? MAX_DIR_SECTORS(flash, fs) : DEFAULT_DIR_SECTORS)
#define DEFAULT_TOK_BITMAP		0x01000U
#define DEFAULT_TOK_STORAGE		(DEFAULT_TOK_BITMAP + TOK_BITMAP_LEN)
#define DEFAULT_FS_OFFSET      	(DEFAULT_TOK_STORAGE + TOK_STORAGE_LEN)

#define UIC_SYSTEM				MAKE_UIC(0, 0)		// [0,0] - system files
#define UIC_SYSTEM1				MAKE_UIC(0, 1)		// [0,1] - system files
#define UIC_UNASSIGNED			0xFFFFU				// Root / unassigned (can be reassigned without erasing!)

#define BIT_SET(arr, bit)		((arr)[(bit) >> 3] |=  (1U << ((bit) & 7)))
#define BIT_CLEAR(arr, bit)		((arr)[(bit) >> 3] &= ~(1U << ((bit) & 7)))
#define BIT_TEST(arr, bit)		(((arr)[(bit) >> 3] >> ((bit) & 7)) & 1U)

#define MAKE_UIC(grp, usr)		(((uint16_t)((grp) & 0xFF) << 8) | ((usr) & 0xFF))
#define GET_UIC_GROUP(uic)		(((uic) >> 8) & 0xFF)
#define GET_UIC_USER(uic)		((uic) & 0xFF)

// Convert physical sector number (0..32767) to its starting global page number
#define SECTOR_TO_PAGE(sec)     ((uint32_t)(sec) << 4)

// Check if a sector table entry is an indirect sector (and not empty)
#define IS_INDIRECT_SECTOR(s)   (((s) != INVALID_SECTOR) && (((s) & INDIRECT_SECTOR_FLAG) != 0))

// Extract the physical sector number (0..32767)
#define GET_PHYSICAL_SECTOR(s)  ((s) & SECTOR_NUM_MASK)

// ============================================================================
// Bit masks (0 = property active, 1 = default / erased)
// ============================================================================
#define FLAG_BIT_ALLOCATED		(1U << 0)   // 0x01: 0 = slot allocated, 1 = slot free
#define FLAG_BIT_SYSTEM			(1U << 1)   // 0x02: 0 = system file, 1 = user file
#define FLAG_BIT_BINARY			(1U << 2)   // 0x04: 0 = binary file, 1 = text/source
#define FLAG_BIT_PROTECTED		(1U << 3)   // 0x08: 0 = protected (read-only), 1 = writable/deletable
#define FLAG_BIT_FORTH			(1U << 4)   // 0x10: 0 = Forth image/word, 1 = regular data
#define FLAG_BIT_DELETED		(1U << 7)   // 0x80: 0 = deleted (sign >= 0), 1 = active (sign < 0)

// ============================================================================
// Predefined flags byte states
// ============================================================================
#define FLAGS_FILE_NORMAL		((int8_t)(0xFFU & ~FLAG_BIT_ALLOCATED))         // 1111_1110 (0xFE): regular file
#define FLAGS_FILE_SYSTEM		((int8_t)(FLAGS_FILE_NORMAL & ~(FLAG_BIT_SYSTEM | FLAG_BIT_BINARY | FLAG_BIT_PROTECTED))) // 0xF0: BITMAP.SYS

// A file with any other byte is binary: all texts are US-ASCII. The VM and ffs mark it while they write
#define IS_TEXT_BYTE(c)         (((c) >= ' ' && (c) < 0x7F) || ((c) >= '\t' && (c) <= '\r'))

// ============================================================================
// Low-level flag bit manipulation (0 = active, 1 = erased)
// ============================================================================
#define FLAG_SET(f, mask)		((f) = (int8_t)((uint8_t)(f) & ~(uint8_t)(mask)))
#define FLAG_CLEAR(f, mask)		((f) = (int8_t)((uint8_t)(f) |  (uint8_t)(mask)))
#define FLAG_TEST(f, mask)		(((uint8_t)(f) & (uint8_t)(mask)) == 0)

// ============================================================================
// Fast state check macros
// ============================================================================
#define IS_ENTRY_FREE(f)		(((uint8_t)(f) & FLAG_BIT_ALLOCATED) != 0)
#define IS_ENTRY_DELETED(f)		((f) >= 0)			// Check MSB via sign
#define IS_ENTRY_ACTIVE(f)		(!IS_ENTRY_FREE(f) && !IS_ENTRY_DELETED(f))
#define IS_ENTRY_SYSTEM(f)		FLAG_TEST((f), FLAG_BIT_SYSTEM)
#define IS_ENTRY_PROTECTED(f)	FLAG_TEST((f), FLAG_BIT_PROTECTED)
#define IS_ENTRY_BINARY(f)		FLAG_TEST((f), FLAG_BIT_BINARY)

// ============================================================================
// High-level entry state transitions (Flash-safe: 1 -> 0 transitions)
// ============================================================================
#define ENTRY_SET_SYSTEM(f)		FLAG_SET((f), FLAG_BIT_SYSTEM)
#define IS_ENTRY_FORTH(f)       (((f) & FLAG_BIT_FORTH) == 0)
#define ENTRY_SET_BINARY(f)		FLAG_SET((f), FLAG_BIT_BINARY)
#define ENTRY_PROTECT(f)		FLAG_SET((f), FLAG_BIT_PROTECTED)
#define ENTRY_SET_FORTH(f)		FLAG_SET((f), FLAG_BIT_FORTH)
#define ENTRY_DELETE(f)			FLAG_SET((f), FLAG_BIT_DELETED)

// ============================================================================
// High-level entry state transitions (RAM-only / requires block erase: 0 -> 1)
// ============================================================================
#define ENTRY_SET_TEXT(f)		FLAG_CLEAR((f), FLAG_BIT_BINARY)

// Align 'x' up to the nearest multiple of 'a' (must be a power of two)
#define ALIGN_UP(x, a)			(((x) + ((uintptr_t)(a) - 1U)) & ~((uintptr_t)(a) - 1U))
// Check if 'x' is aligned to 'a' (must be a power of two)
#define IS_ALIGNED(x, a)		(((x) & ((uintptr_t)(a) - 1U)) == 0U)

typedef struct {
    alignas(8) uint8_t		data[PAGE_SIZE];
} page_t;

typedef struct {
    uint16_t	dir_id;								// 2 bytes: Directory ID (UIC [group, user])
    uint16_t	sectors[MAX_FILE_SECTORS];			// 28 bytes: 14 sector numbers
    int8_t		flags;								// 1 byte: Flags (e.g., 0xFF = free/erased)
    uint8_t		name_len;							// 1 byte: p-string length (0..32)
    char		name[MAX_FILENAME_LEN];				// 32 bytes: Filename
} fs_entry_t;

#endif /* _GLOBAL_H_ */
