#ifndef _VM_H_
#define _VM_H_

#include "global.h"
#include "fs_boot.h"

// Memory geometry constants
#define BYTESPERSLOT		(8)							// Each slot is strictly aligned to 8 bytes, 4 words per slot
#define SLOTSPERPAGE		(PAGE_SIZE / BYTESPERSLOT)
#define SLOTIDXWIDTH		(5)
#define LEADINOFFSET		(get_tok_storage_base() / PAGE_SIZE)
#define BITMAPBASE			(get_tok_bitmap_base())

// RAM of the chip: C variables and the C stack take C_RAM_SIZE, the VM has the rest
#define MCU_RAM_SIZE        (8192U)
#define C_RAM_SIZE          (2304U)
#define RAMSIZE             (MCU_RAM_SIZE - C_RAM_SIZE)
#define STACKSIZE			(768U)

#define CACHEPAGESIZE       PAGE_SIZE
#ifndef CACHEPAGESNUM                           // tests/cache.sh tries others
#define CACHEPAGESNUM		(8U)
#endif
#define CACHE_NO_PAGE       0xFFFFU
#define CACHE_HITS_MAX      15
#define CACHE_AGE_MISSES    16

#define SP_OFFSET           (RAMSIZE - STACKSIZE)
#define RP_OFFSET           (RAMSIZE - sizeof(uint32_t))	// Grow down

#define CACHE_TOTAL_BYTES   (CACHEPAGESNUM * CACHEPAGESIZE)
#define CACHE_BASE_OFFSET   (SP_OFFSET - CACHE_TOTAL_BYTES)

#define CH_BITMAP_BASE_OFFSET (0)

#define UP_BASE_OFFSET      (CACHE_BASE_OFFSET - sizeof(uint32_t))

// Shared stack region (768 bytes = 192 x 32-bit words).
// SP and RP grow toward each other from opposite ends to prevent fixed-partition waste:
#define SP_BASE             ((uint32_t *)(MEM_BASE + SP_OFFSET))   // Data stack base (grows upward)
#define RP_BASE             ((uint32_t *)(MEM_BASE + RP_OFFSET))   // Return stack base (grows downward)

// Shares heap region; grows downward from the top toward the heap
#define UP_BASE             ((uint32_t *)(MEM_BASE + UP_BASE_OFFSET))

// ALLOT area: grows upward from the cache bitmap toward UP. HP is its end (VM address)
#define HEAP_BASE_OFFSET    (CH_BITMAP_BASE_OFFSET + CACHEPAGESNUM * sizeof(uint32_t))

// Physical base addresses from the MCU datasheet
#define MCU_FLASH_BASE		0x00000000
#define MCU_SRAM_BASE		0x20000000
#define MCU_PERIPH_MIN		0x40000000
#define MCU_PERIPH_MAX		0x40024400
#define MCU_CPERIPH_MIN		0xE0000000
#define MCU_CPERIPH_MAX		0xE0100000

// W25Q window in the VM address space: flash offset = address - FLASH_WIN_BASE
#define FLASH_WIN_BASE		0x80000000U
#define FLASH_WIN_END		0xC0000000U

// The linker places it. VM addresses are offsets in this array
extern VM_LOCAL uint8_t vm_ram[RAMSIZE] __attribute__((aligned(4)));
#define MEM_BASE            ((uintptr_t)vm_ram)

#define FLASH_POS(v)		(((v) + LEADINOFFSET) * PAGE_SIZE)
#define BITMAP_POS(v)		(((v) * sizeof(uint32_t)) + BITMAPBASE)

#define RAM_ADDR(v) \
    (((uint32_t)(v) < (uint32_t)RAMSIZE) \
        ? (void *)(MEM_BASE + (uint32_t)(v)) \
        : (vm_error("Memory out of bounds: 0x%08X", (uint32_t)(v)), (void *)MEM_BASE))

extern void vm_error(const char *fmt, ...);

typedef void (*func_ptr_t)(void);
extern const func_ptr_t prim_tbl[];

extern VM_LOCAL volatile uint8_t vm_break;
// Not 0: a word that works must come to check_break(). Ctrl-C sets it, and the tick of the
// chip from time to time, to know that the VM is alive
extern VM_LOCAL volatile uint8_t vm_poll;

// The platform calls vm_start() from main(), vm_break_request() maybe from an interrupt.
// startup_word: run it and return, NULL: the REPL
void vm_start(const char *startup_word, int with_tasks);
void vm_break_request(void);                    // Ctrl-C

void vm_reset(void);
const uint8_t *cache_find(uint32_t addr);
void vm_flash_changed(void);				// drop cached token pages
void vm_call(uint16_t token);
void vm_exec_token(uint16_t token);
uint16_t get_token(void);

#endif /* _VM_H_ */
