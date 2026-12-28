#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "global.h"
#include "vm.h"										// func_ptr_t and extern prim_tbl[]
#include "vm_error.h"
#include "stacks.h"
#include "primitives.h"
#include "fsw.h"									// flash_read_data()
#include "vm_messages.h"
#include "units.h"
#include "tasks.h"
#include "load.h"
#include "sectors.h"
#include "hal.h"

#define KEY_TIMEOUT_MS      200U

//	Primitives

void empty() {

    vm_error(ERR_UNDEFINED_PRIM);
}

void prim_add() {
    uint32_t a = POP_SP();
    uint32_t b = POP_SP();

    PUSH_SP(b + a);
}

void prim_sub() {
    uint32_t a = POP_SP();
    uint32_t b = POP_SP();

    PUSH_SP(b - a);
}
void prim_mult() {
    uint32_t b = POP_SP();
    uint32_t a = POP_SP();

    PUSH_SP((uint32_t)(a * b));						// The low 32 bits are the same for signed
}

void prim_div() {
    int32_t b = (int32_t)POP_SP();					// Divisor
    int32_t a = (int32_t)POP_SP();					// Dividend

    if (b == 0 || (b == -1 && a == INT32_MIN))		// would raise SIGFPE on the host
        vm_error(ERR_DIVISION);

    PUSH_SP((uint32_t)(a / b));
}

void prim_mod() {
    int32_t b = (int32_t)POP_SP();					// Divisor
    int32_t a = (int32_t)POP_SP();					// Dividend

    if (b == 0 || (b == -1 && a == INT32_MIN))		// would raise SIGFPE on the host
        vm_error(ERR_DIVISION);

    PUSH_SP((uint32_t)(a % b));
}

void prim_divmod() {
    int32_t b = (int32_t)POP_SP();					// Divisor
    int32_t a = (int32_t)POP_SP();					// Dividend

    if (b == 0 || (b == -1 && a == INT32_MIN))		// would raise SIGFPE on the host
        vm_error(ERR_DIVISION);

    // In Forth, /MOD pops ( a b -- rem quot )
    // First it pushes the remainder, then the quotient
    PUSH_SP((uint32_t)(a % b));
    PUSH_SP((uint32_t)(a / b));
}

void prim_and() {
    uint32_t b = POP_SP();
    uint32_t a = POP_SP();

    PUSH_SP((a & b));
}

void prim_or() {
    uint32_t b = POP_SP();
    uint32_t a = POP_SP();

    PUSH_SP((a | b));
}

void prim_xor() {
    uint32_t b = POP_SP();
    uint32_t a = POP_SP();

    PUSH_SP((a ^ b));
}

void prim_invert() {
    uint32_t b = ~POP_SP();

    PUSH_SP(b);
}

void prim_equal() {                                 // = ( a b -- flag )
    int32_t b = POP_SP();
    int32_t a = POP_SP();

    PUSH_SP((a == b) ? -1U : 0U);
}

void prim_less() {                                  // < ( a b -- flag )
    int32_t b = (int32_t)POP_SP();
    int32_t a = (int32_t)POP_SP();

    PUSH_SP((a < b) ? -1U : 0U);
}

void prim_greater() {                               // > ( a b -- flag )
    int32_t b = (int32_t)POP_SP();
    int32_t a = (int32_t)POP_SP();

    PUSH_SP((a > b) ? -1U : 0U);
}

void prim_uless() {                                 // U< ( u1 u2 -- flag )
    uint32_t b = POP_SP();
    uint32_t a = POP_SP();

    PUSH_SP((a < b) ? -1U : 0U);
}

void prim_0greater() {                              // 0> ( n -- flag )
    int32_t a = (int32_t)POP_SP();

    PUSH_SP((a > 0) ? -1U : 0U);
}

void prim_lshift() {                                // LSHIFT ( x u -- x<<u )
    uint32_t n = POP_SP();
    uint32_t x = POP_SP();

    PUSH_SP((n < 32) ? x << n : 0U);
}

void prim_rshift() {                                // RSHIFT ( x u -- x>>u ), logical
    uint32_t n = POP_SP();
    uint32_t x = POP_SP();

    PUSH_SP((n < 32) ? x >> n : 0U);
}

void prim_2mul() {                                  // 2* ( x -- x*2 )
    uint32_t x = POP_SP();

    PUSH_SP(x << 1);
}

void prim_2div() {                                  // 2/ ( n -- n/2 ), arithmetic
    int32_t x = (int32_t)POP_SP();

    PUSH_SP((uint32_t)(x >> 1));
}

void prim_iszero() {
    int32_t b = POP_SP() ? 0 : -1;

    PUSH_SP(b);
}

///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////
void prim_dup() {                                   // DUP ( n -- n n )
    uint32_t top = PEEK_SP();

    PUSH_SP(top);
}

void prim_2dup() {                                  // 2DUP ( n1 n2 -- n1 n2 n1 n2 )
    uint32_t n2 = POP_SP();
    uint32_t n1 = PEEK_SP();

    PUSH_SP(n2);
    PUSH_SP(n1);
    PUSH_SP(n2);
}

void prim_drop() {                                  // DROP ( n -- )

    (void)POP_SP();
}

void prim_swap() {                                  // SWAP ( n1 n2 -- n2 n1 )
    uint32_t n2 = POP_SP();
    uint32_t n1 = POP_SP();

    PUSH_SP(n2);
    PUSH_SP(n1);
}

void prim_over() {                                  // OVER ( n1 n2 -- n1 n2 n1 )
    uint32_t n2 = POP_SP();
    uint32_t n1 = PEEK_SP();

    PUSH_SP(n2);
    PUSH_SP(n1);
}

void prim_rot() {                                   // ROT ( n1 n2 n3 -- n2 n3 n1 )
    uint32_t n3 = POP_SP();
    uint32_t n2 = POP_SP();
    uint32_t n1 = POP_SP();

    PUSH_SP(n2);
    PUSH_SP(n3);
    PUSH_SP(n1);
}

///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////
// Read from the W25Q window. Returns 0 if addr is outside of it.
static int flash_window(uint32_t addr, void *buf, size_t len) {
    if (addr < FLASH_WIN_BASE || addr >= FLASH_WIN_END) return 0;
    if (flash_read_data(addr - FLASH_WIN_BASE, buf, len) != 0)
        vm_error(ERR_FLASH_READ, addr);
    return 1;
}

// The same for @ and C@: the page may be in the cache already
static int flash_fetch(uint32_t addr, void *buf, size_t len) {
    const uint8_t *from = NULL;

    if (addr >= FLASH_WIN_BASE && addr < FLASH_WIN_END) from = cache_find(addr - FLASH_WIN_BASE);
    if (from == NULL) return flash_window(addr, buf, len);
    memcpy(buf, from, len);
    return 1;
}

// RAM of the VM, or memory of the chip
static volatile void *mem_addr(uint32_t addr, int write) {
    volatile void *p;

    if (addr < RAMSIZE) return (void *)(MEM_BASE + addr);
    p = hal_mem(addr, write);
    if (p == NULL) vm_error(ERR_MEMORY, addr);
    return p;
}

void prim_fetch(void) {                             // @ ( a-addr -- x )
    uint32_t addr = POP_SP();
    uint32_t val;

    if (!IS_ALIGNED(addr, sizeof(uint32_t)))
        vm_error(ERR_UNALIGNED, addr);

    if (flash_fetch(addr, &val, sizeof(val))) {		// little-endian, as in RAM
        PUSH_SP(val);
        return;
    }
    val = *(volatile uint32_t *)mem_addr(addr, 0);
    PUSH_SP(val);
}

void prim_store() {									// ! ( x a-addr -- )
    uint32_t addr = POP_SP();
    uint32_t val = POP_SP();

    if (!IS_ALIGNED(addr, sizeof(uint32_t)))
        vm_error(ERR_UNALIGNED, addr);
    *(volatile uint32_t *)mem_addr(addr, 1) = val;
}

void prim_cfetch(void) {                           // C@ ( c-addr -- char )
    uint32_t addr = POP_SP();
    uint8_t val;

    if (flash_fetch(addr, &val, 1)) {
        PUSH_SP((uint32_t)val);
        return;
    }
    val = *(volatile uint8_t *)mem_addr(addr, 0);
    PUSH_SP((uint32_t)val);						// Upper 24 bits are zeroed out automatically
}

void prim_here(void) {                             // HERE ( -- addr )

    PUSH_SP(HP);
}

// ALLOT ( n -- ): take n bytes, or give back -n. Checked with DEBUG OFF too
void prim_allot(void) {
    uint32_t n = POP_SP();
    uint32_t used = HP - HP_low;

    if ((int32_t)n < 0) {
        if (0U - n > used) vm_error(ERR_ALLOT_BACK, 0U - n, used);
    } else if (n > HEAP_FREE()) {
        vm_error(ERR_ALLOT, n, HEAP_FREE());
    }
    HP += n;
}

// MY ( -- addr ): RAM of the unit of this task, INIT.SYS gives its size
void prim_my(void) {
    uint32_t addr = task_ram();

    if (addr == 0) vm_error(ERR_NO_TASK_RAM);
    PUSH_SP(addr);
}

void prim_unused(void) {                           // UNUSED ( -- n )

    PUSH_SP(HEAP_FREE());
}

// RAM-FILL ( -- ): the free cells of all stacks and after HERE get RAM_FILL, so that lib/ram.fs
// can see which of them were in use. vm_start() does it too
void prim_ram_fill(void) {
    uint32_t *p;

    for (p = (uint32_t *)(MEM_BASE + ((HP + 3U) & ~3U)); (size_t)p <= (size_t)UP; p++) *p = RAM_FILL;
    for (p = SP; (size_t)p <= (size_t)RP; p++) *p = RAM_FILL;
}

void prim_cstore(void) {                           // C! ( char c-addr -- )
    uint32_t addr = POP_SP();
    uint8_t val = POP_SP();							// Truncate 32-bit to byte

    *(volatile uint8_t *)mem_addr(addr, 1) = val;
}

void prim_toR() {
    uint32_t data = POP_SP();

    PUSH_UP(data);
}

void prim_fromR() {
    uint32_t data = POP_UP();

    PUSH_SP(data);
}

void prim_rfetch() {

    PUSH_SP(PEEK_UP());
}

void prim_dot() {
    int32_t val = (int32_t)POP_SP();

    printf("%d ", val);
    hal_flush();
}

///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////

// KEY? ( -- flag )
// Checks if a character is available from input without blocking or consuming it.
// Pushes canonical Forth TRUE (-1) if available, or FALSE (0) otherwise.
void prim_key_q(void) {

    PUSH_SP(hal_key_ready() ? (uint32_t)-1 : 0U);
}

// MS@ ( -- u ): milliseconds, only the difference of two values makes sense
void prim_ms(void) {

    PUSH_SP(hal_ms());
}

// KEY ( -- char ): waits up to 200 ms, 0 = there is no character
void prim_key(void) {
    uint32_t start = hal_ms(), passed = 0;
    int key = HAL_NO_KEY;

    // hal_key() may return before its time is over
    while (key == HAL_NO_KEY && passed < KEY_TIMEOUT_MS) {
        key = hal_key((int)(KEY_TIMEOUT_MS - passed));
        passed = hal_ms() - start;
    }
    PUSH_SP(key > 0 ? (uint32_t)key : 0U);
}

void prim_emit() {

    putchar((unsigned char)POP_SP());
    hal_flush();
}

// WS2812 ( addr len -- ): sends bytes of the RAM to a chain of leds, G R B for each of them
void prim_ws2812(void) {
    uint32_t len = POP_SP();
    uint32_t addr = POP_SP();

    if (addr >= RAMSIZE || len > RAMSIZE - addr) vm_error(ERR_MEMORY, addr);
    hal_leds((const uint8_t *)(MEM_BASE + addr), len);
}

// SWIO! ( x reg -- ), SWIO@ ( reg -- x ): a debug register of another chip, see hal.h
void prim_swio_store(void) {
    uint32_t reg = POP_SP();
    uint32_t value = POP_SP();

    hal_swio_write((uint8_t)reg, value);
}

void prim_swio_fetch(void) {
    uint32_t reg = POP_SP();

    PUSH_SP(hal_swio_read((uint8_t)reg));
}

#if PINS
// PIN-MODE ( mode pin -- ), PIN! ( x pin -- ), PIN@ ( pin -- f ), see hal.h
void prim_pin_mode(void) {
    uint32_t pin = POP_SP();
    uint32_t mode = POP_SP();

    if (mode > PIN_MODE_MAX || hal_pin_mode(pin, mode) != 0) vm_error(ERR_PIN, pin);
}

void prim_pin_store(void) {
    uint32_t pin = POP_SP();
    uint32_t value = POP_SP();

    if (hal_pin_write(pin, value != 0) != 0) vm_error(ERR_PIN, pin);
}

void prim_pin_fetch(void) {
    uint32_t pin = POP_SP();
    int value = hal_pin_read(pin);

    if (value < 0) vm_error(ERR_PIN, pin);
    PUSH_SP(value ? 0xFFFFFFFFU : 0);
}
#endif

// I2C ( addr out in chip -- n ): sends out bytes from the RAM at addr, then reads in bytes to the
// same place. n: see hal.h. Both 0: is there such a chip
void prim_i2c(void) {
    uint32_t chip = POP_SP();
    uint32_t in = POP_SP();
    uint32_t out = POP_SP();
    uint32_t addr = POP_SP();

    if (addr >= RAMSIZE || out > RAMSIZE - addr || in > RAMSIZE - addr) vm_error(ERR_MEMORY, addr);
    PUSH_SP((uint32_t)hal_i2c((uint8_t)chip, (uint8_t *)(MEM_BASE + addr), out, in));
}

///////////////////////////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////////
void prim_lit() {

    PUSH_SP((uint32_t)get_byte());
}

void prim_lit_neg8() {

    PUSH_SP((uint32_t)(int32_t)(int8_t)get_byte());
}

void prim_lit16() {

    PUSH_SP((uint32_t)get_word());
}

void prim_lit32() {

    PUSH_SP((uint32_t)get_dword());
}

void prim_dot_quote() {
    uint8_t ch;

    while ((ch = get_byte()) != 0)
        putchar((unsigned char)ch);
    hal_flush();
}

void prim_s_quote() {
    uint8_t len = get_byte();
    uint16_t slot_idx = Token_ptr & (SLOTSPERPAGE - 1);
    uint16_t page     = (Token_ptr & 0x7FFF) >> SLOTIDXWIDTH;
    uint32_t addr     = ((page + LEADINOFFSET) * 256) + (slot_idx * BYTESPERSLOT) + IP;

    PUSH_SP(0x80000000 | addr);
    PUSH_SP((uint32_t)len);
    IP += len;
}

// Code field of a CREATEd word: op, does-token (hi, lo), does-IP, data...
// Pushes the data address, then continues after DOES> (or returns).
void prim_exit(void);

void prim_dodoes() {
    uint16_t slot_idx = Token_ptr & (SLOTSPERPAGE - 1);
    uint16_t page     = (Token_ptr & 0x7FFF) >> SLOTIDXWIDTH;
    uint16_t does_tok = get_word();
    uint8_t  does_ip  = get_byte();

    PUSH_SP(FLASH_WIN_BASE | (FLASH_POS(page) + slot_idx * BYTESPERSLOT + IP));
    if (does_tok == 0xFFFF) {						// no DOES>
        prim_exit();
        return;
    }
    Token_ptr = does_tok;							// jump: the caller is already on RP
    IP = does_ip;
}

void prim_j() {

    PUSH_SP(PEEK_UP_N(2));							// Push outer loop index onto data stack
}

void prim_do() {
    uint32_t index = POP_SP();						// Pop initial index first (top of SP)
    uint32_t limit = POP_SP();						// Pop loop limit second

    PUSH_UP(limit);									// Push limit deeper: *(UP + 1)
    PUSH_UP(index);									// Push index on top: *UP (for I / R@)
}

void prim_loop() {
    // Increment the current loop index (top of the stack, UP + 1)
    int32_t index = (int32_t)(PEEK_UP() + 1);

    // Compare the updated index against the loop limit (second element, UP + 2)
    if (index < (int32_t)PEEK_UP_N(1)) {
        PEEK_UP() = (uint32_t)index;				// Save updated index back to the top
        IP = get_byte();							// Continue loop: jump to the start of the loop body
    } else {
        (void)POP_UP();								// Loop finished: drop index from UP stack
        (void)POP_UP();								// Drop limit from UP stack
        IP++;										// Skip the 1-byte branch target address in bytecode
    }
}

// +LOOP ( n -- ): leaves when the index crosses the border between limit-1 and limit
void prim_plus_loop() {
    uint32_t step = POP_SP();
    uint32_t index = PEEK_UP();
    uint32_t dist = index - PEEK_UP_N(1);
    uint32_t next = dist + step;

    if ((int32_t)((dist ^ next) & (dist ^ step)) >= 0) {
        PEEK_UP() = index + step;
        IP = get_byte();
    } else {
        (void)POP_UP();
        (void)POP_UP();
        IP++;
    }
}

void prim_unloop() {								// UNLOOP: drop the loop frame before EXIT

    (void)POP_UP();
    (void)POP_UP();
}

void prim_leave() {									// LEAVE: drop the frame and jump after the loop

    prim_unloop();
    IP = get_byte();
}

void prim_cbranch() {

    IP = (POP_SP()) ? IP + 1 : get_byte();			// Branch to [rel to token addr] when false at TOS
}

void prim_branch() {

    IP = get_byte();
}

void prim_jump() {									// (JUMP) <token>: a call without return
    uint16_t token = get_token();

    Token_ptr = token;								// the caller of this word is already on RP
    IP = 0;
}

void prim_execute() {								// EXECUTE ( xt -- )

    vm_call((uint16_t)POP_SP());
}

// (FIND) UIC (hi, lo), length, name: pushes the token of a word of another unit
void prim_find() {
    uint16_t uic = get_word();
    uint8_t len = get_byte();
    uint8_t i, ch;
    char name[MAX_WORD_NAME_LEN + 1] = {0};
    char buf[UIC_TEXT_LEN];
    fs_word_entry_t word;

    for (i = 0; i < len; i++) {
        ch = get_byte();
        if (i < MAX_WORD_NAME_LEN) name[i] = (char)ch;
    }
    if (!word_find(uic, name, &word)) vm_error(ERR_NO_WORD_IN_UNIT, uic_text(uic, buf), name);
    PUSH_SP((uint32_t)word.token_id);
}

void prim_tick(void) {                              // (') <token>: pushes the token

    PUSH_SP((uint32_t)get_token());
}

void prim_exit() {
    uint32_t ret = POP_RP();

    IP = ret & 0xFF;								// Pop the old IP from RP
    Token_ptr = (ret >> 8) & 0xFFFF;
}

///////////////////////////////////////////////////////////////////////////////

// REWRITE ( sector -- addr ): starts a new content of a sector with words or of DICT.SYS.
// It is erased and lies at addr, the old one can be read until REWRITE-END
void prim_rewrite(void) {
    uint32_t addr = POP_SP();

    if (load_active()) vm_error(ERR_NOT_IN_FILE, "REWRITE");
    addr = sector_rewrite(addr);
    vm_flash_changed();                         // it may finish the previous one
    PUSH_SP(FLASH_WIN_BASE + addr);
}

// PROGRAM ( from to len -- ): from RAM or flash to the sector given by REWRITE
void prim_program(void) {
    uint32_t len = POP_SP();
    uint32_t to = POP_SP();
    uint32_t from = POP_SP();
    uint32_t n, i;
    uint8_t buf[64];

    while (len) {
        n = len < sizeof(buf) ? len : sizeof(buf);
        if (!flash_window(from, buf, n))
            for (i = 0; i < n; i++) buf[i] = *(uint8_t *)RAM_ADDR(from + i);
        sector_put(to - FLASH_WIN_BASE, buf, n);
        // n is less than a page, so these are all the pages. Others stay in the cache
        if (cache_find(to - FLASH_WIN_BASE) || cache_find(to - FLASH_WIN_BASE + n - 1))
            vm_flash_changed();
        from += n;
        to += n;
        len -= n;
    }
}

// REWRITE-END ( -- ): the new content replaces the old one, a power loss does not hurt
void prim_rewrite_end(void) {

    sector_rewrite_end();
    vm_flash_changed();
    fsw_forget();
    tasks_forget();
}

// REWRITE-WORDS ( -- ): the same for a sector where words only move or die. First the dictionary
// is read again: if a live word is lost or changed, it is an error and the old content stays
void prim_rewrite_words(void) {

    sector_check_words();
    prim_rewrite_end();
}
