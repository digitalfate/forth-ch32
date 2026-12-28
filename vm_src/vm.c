#include <stdio.h>
#include <stdint.h>

#include "vm.h"
#include "stacks.h"
#include "vm_error.h"
#include "fs_dict.h"
#include "fs_boot.h"
#include "fs_format.h"
#include "vm_trace.h"
#include "repl.h"
#include "vm_messages.h"
#include "units.h"
#include "tasks.h"
#include "fsw.h"
#include "load.h"
#include "sectors.h"
#include "hal.h"
#include "kernel.h"
#include "bootstrap.h"

VM_LOCAL uint8_t vm_ram[RAMSIZE] __attribute__((aligned(4)));

#define cache               ((volatile page_t *)(MEM_BASE + CACHE_BASE_OFFSET))
#define bitmap              ((volatile uint32_t *)(MEM_BASE + CH_BITMAP_BASE_OFFSET))

// Set by Ctrl-C in the REPL to stop a running word
VM_LOCAL volatile uint8_t vm_break = 0;
VM_LOCAL volatile uint8_t vm_poll = 0;

VM_LOCAL uint32_t *SP_low;                               // Bottom of the data stack for the running task
VM_LOCAL uint32_t HP_low = HEAP_BASE_OFFSET;             // ALLOT cannot give back memory below it

// VM Virtual Registers
VM_LOCAL uint32_t			*SP;							// Stack Pointer (32-bit data stack)
VM_LOCAL uint32_t			*RP;							// Return Stack Pointer (token and IP, 32 bits)
VM_LOCAL uint32_t			*UP;							// User stake for local storage
VM_LOCAL uint32_t			HP = HEAP_BASE_OFFSET;			// End of the ALLOT area
VM_LOCAL uint16_t			IP;								// Instruction Pointer (16-bit address, token relative)
VM_LOCAL uint16_t			Token_ptr;
VM_LOCAL uint8_t				stack_checks = 1;				// DEBUG ON/OFF

VM_LOCAL uint16_t			current_page = 0;
VM_LOCAL uint8_t				cur_cache_idx = 0;
// kernel_rv32.S works with them too. Buffer 0 is always page 0
VM_LOCAL uint16_t			cache_tags[CACHEPAGESNUM];		// page in the buffer
VM_LOCAL uint8_t				cache_hits[CACHEPAGESNUM];

// Ctrl-C, maybe from an interrupt
void vm_break_request(void) {

    if (vm_break < 2) vm_break++;               // a task is stopped by the second one
    vm_poll = 1;
}

#ifdef CACHE_STAT                               // only for tests/cache.sh
static VM_LOCAL uint32_t stat_opened, stat_read;
#endif

// Page 0 is in buffer 0 already, all the others are empty
void cache_init(void) {
    uint8_t i;

    for (i = 0; i < CACHEPAGESNUM; i++) {
        cache_tags[i] = i ? CACHE_NO_PAGE : 0;
        cache_hits[i] = 0;
    }
}

// Returns the buffer (1 .. CACHEPAGESNUM - 1) with this page. Not for page 0.
// The page with the least hits goes away. The counters are halved after every
// CACHE_AGE_MISSES misses: while all the needed pages are here nothing gets old,
// and pages of the previous work go away soon.
uint8_t cache_get_page(uint16_t page_id) {
    static VM_LOCAL uint8_t misses;
    uint8_t i, victim = 0;
    uint8_t buf[4];

    for (i = 1; i < CACHEPAGESNUM; i++) {
        if (cache_tags[i] != page_id) continue;
        if (cache_hits[i] < CACHE_HITS_MAX) cache_hits[i]++;
        return i;
    }

#ifdef CACHE_STAT
    stat_read++;
#endif
    if (++misses == CACHE_AGE_MISSES) {
        misses = 0;
        for (i = 1; i < CACHEPAGESNUM; i++) cache_hits[i] >>= 1;
    }
    for (i = 1; i < CACHEPAGESNUM; i++) {
        if (i == cur_cache_idx) continue;       // the executing page
        if (victim == 0 || cache_hits[i] < cache_hits[victim]) victim = i;
    }

    cache_tags[victim] = CACHE_NO_PAGE;         // until all of it is read
    if (flash_read_data(FLASH_POS(page_id), (uint8_t *)cache[victim].data, PAGE_SIZE) != 0
        || flash_read_data(BITMAP_POS(page_id), buf, sizeof(buf)) != 0)
        vm_error(ERR_FLASH_READ, (unsigned)FLASH_POS(page_id));
    bitmap[victim] = bytesToUint32(buf);
    cache_tags[victim] = page_id;
    cache_hits[victim] = 1;

    return victim;
}

// The byte at this offset of the flash, if its page is in the cache, or NULL. Not for page 0:
// vm_flash_changed() does not read it again
const uint8_t *cache_find(uint32_t addr) {
    uint32_t page = addr / PAGE_SIZE - LEADINOFFSET;
    uint8_t i;

    if (page == 0 || page >= NUMBER_TOK_ST_PAGES) return NULL;
    for (i = 1; i < CACHEPAGESNUM; i++)
        if (cache_tags[i] == page) return (const uint8_t *)cache[i].data + addr % PAGE_SIZE;

    return NULL;
}

// A running word is not hurt: its page is opened again for the next token
void vm_flash_changed(void) {

    cache_init();
    current_page = 0;
    cur_cache_idx = 0;
}

///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////

// Makes this page the executing one
static void open_page(uint16_t page) {

#ifdef CACHE_STAT
    stat_opened++;
#endif
    cur_cache_idx = page ? cache_get_page(page) : 0;
    current_page = page;                        // after the call: it may not return
}

uint8_t get_byte() {
    uint16_t slot_idx = Token_ptr & (SLOTSPERPAGE - 1);
    uint16_t page     = (Token_ptr & 0x7FFF) >> SLOTIDXWIDTH;
    uint16_t int_word_idx;

    if (page != current_page) open_page(page);

    // Entry-point check: only when starting a new word (IP == 0).
    // The page's bitmap is already in cache[cur_cache_idx].entry_bits
    // (loaded with the data).
    if (IP == 0) {
        if (((bitmap[cur_cache_idx] >> slot_idx) & 1U) != 0) {
            vm_error(ERR_BAD_ENTRY,
                     Token_ptr, page, slot_idx);
        }
    }
    // Compute the offset of the byte in its page of 256
    int_word_idx = (slot_idx * BYTESPERSLOT) + IP++;
    if (int_word_idx > 255)
        vm_error(ERR_PAGE_OVERFLOW, int_word_idx);

    return cache[cur_cache_idx].data[int_word_idx];
}

uint16_t get_word() {
    uint16_t i = get_byte();
    return (i << 8) | get_byte();
}

uint32_t get_dword() {
    uint32_t i = get_word();
    return (i << 16) | get_word();
}

uint16_t get_token() {
    uint16_t token;

    token = get_byte();
    if (token > 127) token = token << 8 | get_byte();

    return token;
}

void vm_reset(void) {

    SP = SP_BASE;
    SP_low = SP_BASE;
    RP = RP_BASE;
    UP = UP_BASE;

    IP = 0;
    Token_ptr = 0;
    current_page = 0;
    cur_cache_idx = 0;
    vm_break = 0;
}

// Dispatch one token: run a primitive, or enter a threaded word
void vm_call(uint16_t token) {

    if ((token - 32u) < 96u) {						// system primitive
        prim_tbl[token]();
    } else if (token < 0x20 || (token & 0x8000)) {	// page 0 or high-level word
        PUSH_RP(((uint32_t)Token_ptr << 8) | IP);	// return address
        Token_ptr = token;
        IP = 0;
    } else {
        vm_error(ERR_BAD_TOKEN, token);
    }
}

// The first Ctrl-C is for the REPL, a hung task never returns there
static void check_break(void) {

    if (vm_poll) {
        vm_poll = 0;                            // first: Ctrl-C may come right now
        hal_alive();
    }
    if (vm_break > (task_running() ? 1 : 0)) {
        vm_break = 0;
        vm_error(ERR_INTERRUPTED);
    }
}

#if ASM_KERNEL
_Static_assert(RAMSIZE == KERNEL_RAM_SIZE, "see kernel.h");
_Static_assert(UP_BASE_OFFSET == KERNEL_UP_BASE, "see kernel.h");
_Static_assert(CACHE_BASE_OFFSET == KERNEL_CACHE_BASE, "see kernel.h");
_Static_assert(CACHEPAGESNUM == KERNEL_CACHE_PAGES, "see kernel.h");
_Static_assert(CACHE_HITS_MAX == KERNEL_HITS_MAX, "see kernel.h");
_Static_assert(NUMBER_TOK_ST_PAGES == KERNEL_TOKEN_PAGES, "see kernel.h");
_Static_assert(CACHEPAGESIZE == 256, "see other_page in kernel_rv32.S");
_Static_assert(FLASH_WIN_BASE == KERNEL_FLASH_WIN, "see kernel.h");
_Static_assert(CH_BITMAP_BASE_OFFSET == 0, "see enter in kernel_rv32.S");
_Static_assert(BYTESPERSLOT == 1 << KERNEL_SLOT_BITS, "see kernel.h");
_Static_assert(SLOTSPERPAGE == KERNEL_SLOTS_MASK + 1, "see kernel.h");

void vm_kernel(uint32_t *rp_end);

// For the assembler: brings the page of Token_ptr to the cache, returns the place of the word
uint8_t *vm_resume(void) {
    uint16_t slot_idx = Token_ptr & (SLOTSPERPAGE - 1);
    uint16_t page = (Token_ptr & 0x7FFF) >> SLOTIDXWIDTH;

    check_break();
    if (page != current_page) open_page(page);
    if (IP == 0 && ((bitmap[cur_cache_idx] >> slot_idx) & 1U) != 0)
        vm_error(ERR_BAD_ENTRY, Token_ptr, page, slot_idx);

    return (uint8_t *)cache[cur_cache_idx].data + slot_idx * BYTESPERSLOT;
}
#endif

// Execute one token to completion. The data stack is left untouched between calls.
void vm_exec_token(uint16_t token) {
    uint32_t *rp_end = RP;
#if !ASM_KERNEL
    uint16_t count = 0;
#endif

    vm_call(token);
#if ASM_KERNEL
    vm_kernel(rp_end);
#else
    while (RP < rp_end) {                       // until the word's EXIT
        if (++count == 0) vm_poll = 1;          // the host has no tick
        check_break();
        vm_call(get_token());
    }
#endif
}

// The entry must not stay on the stack while the word works
static NOINLINE uint16_t startup_token(const char *word) {
    fs_word_entry_t e;
    const char *name = word;
    char unit_buf[UIC_TEXT_LEN];

    if (!word_lookup(&name, &e)) {
        if (name == word && word_any(name, &e))
            vm_error(ERR_STARTUP_UNIT, name, uic_text(e.src_uic, unit_buf), name);
        vm_error(ERR_NO_STARTUP_WORD, word);
    }
    return e.token_id;
}

// An error must not look like the end of the dictionary
static int read_or_stop(uint32_t addr, uint8_t *buf, size_t len) {

    flash_rd(addr, buf, len);

    return 0;
}

void vm_start(const char *startup_word, int with_tasks) {
    uint8_t buf[4];
    uint16_t token = 0;
    int result;

    fs_boot_set_reader(flash_read_data);
    if (hal_boot_asked()) boot_run();
    while ((result = fs_boot_init()) != 0) {
        if (!hal_has_boot()) vm_error(result == -2 ? ERR_IMAGE_VERSION : ERR_SUPERBLOCK);
        boot_run();
    }
    fs_boot_set_reader(read_or_stop);
    fsw_init();
    load_recover();                             // after a power loss

    if (startup_word) token = startup_token(startup_word);

    // read to system_cache page
    if (flash_read_data(FLASH_POS(0), (uint8_t *)cache[0].data, PAGE_SIZE) != 0)
        vm_error(ERR_READ_SYS_PAGE);

    if (flash_read_data(BITMAP_POS(0), buf, sizeof(uint32_t)) != 0)
        vm_error(ERR_READ_BITMAP);
    bitmap[0] = bytesToUint32(buf);

    cache_init();
    vm_reset();
    prim_ram_fill();
    hal_start();

    if (startup_word) {
        printf(MSG_EXECUTE_WORD, startup_word, token);
        vm_reset();
        vm_exec_token(token);
#ifdef CACHE_STAT
        printf(" pages opened %u, read from the flash %u\n", (unsigned)stat_opened, (unsigned)stat_read);
#endif
    } else {
        repl_run(with_tasks);
    }
}
