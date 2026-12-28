// hal_ch32.c - the platform for CH32V006 with W25Q on SPI1 and RS485 on USART1.
// Needs ch32fun, see chip_ch32.sh. Pins and options are in board_ch32.h
//
// Two interrupts, they never interrupt each other: the tick of 1 ms and USART1. The requests
// of the master are done in the tick, so they work while a word hangs. Only the bootstrap does
// them in hal_idle(): an erase is too long for an interrupt.

// ch32fun.h has its own jmp_buf, the one of the C library is needed here
#define jmp_buf             ch32_jmp_buf
#define setjmp              ch32_setjmp
#define longjmp             ch32_longjmp
#include "ch32fun.h"
#undef jmp_buf
#undef setjmp
#undef longjmp
#undef _JBTYPE
#undef _JBLEN

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#include "vm.h"
#include "fs_boot.h"
#include "hal.h"
#include "modbus.h"
#include "tasks.h"
#include "vm_messages.h"
#include "bootstrap.h"
#include "board_ch32.h"

#define TICK_CLOCKS         (FUNCONF_SYSTEM_CORE_CLOCK / 1000)
#define TICK_CTLR           0x0F                // on, interrupt, HCLK, from 0 after CMP

// Modes of a pin
#define PIN_INPUT_PULL      0x8                 // up or down, the output bit tells
#define PIN_OUTPUT          0x1
#define PIN_OUTPUT_OD       0x5                 // only pulls down
#define PIN_FUNCTION_OD     0xD                 // only pulls down
#define PIN_FUNCTION        0x9                 // output of SPI or USART

#define HALT_MS             3000                // for the last words before a restart

static volatile uint32_t ticks;
static volatile uint8_t  flash_busy;            // a change of the flash goes on

///////////////////////////////////////////////////////////////////////////////
// The watchdog of the chip has its own clock and restarts the board if nobody calls feed().
// Only the program that works does it, never an interrupt. It cannot be stopped.
// Hung tasks are found by the tick, see watch()

#define WATCHDOG_MS         4000                // the clock is not exact: 3 to 6 s
#define POLL_TICKS          256                 // so often a word that works must show itself

static uint32_t fed_ms;

static void watchdog_start(void) {

    // DBGMCU_CR: minichlink stops the program for long, the watchdog must stop with it
    __asm__ volatile(ADD_ARCH_ZICSR "csrs 0x7C0, %0" : : "r" (DBGMCU_IWDG_STOP));
    IWDG->CTLR = 0x5555;                        // opens the next two
    IWDG->PSCR = IWDG_Prescaler_128;            // 128 kHz / 128
    IWDG->RLDR = WATCHDOG_MS;
    IWDG->CTLR = 0xCCCC;
}

// Without the tick there is no Modbus and no time, so it must restart then too
static void feed(void) {

    if (ticks == fed_ms) return;
    fed_ms = ticks;
    IWDG->CTLR = 0xAAAA;
}

void hal_alive(void) {

    feed();
}

///////////////////////////////////////////////////////////////////////////////
// The part of the C library that ch32fun does not have

static const FILE console_file = {0};           // only its address is used, so it is in flash
FILE *const stdout = (FILE *)&console_file;

static int lower(int c) {

    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

int strcasecmp(const char *a, const char *b) {

    while (*a && lower((uint8_t)*a) == lower((uint8_t)*b)) {
        a++;
        b++;
    }
    return lower((uint8_t)*a) - lower((uint8_t)*b);
}

char *strpbrk(const char *s, const char *set) {

    for (; *s; s++)
        if (strchr(set, *s)) return (char *)s;

    return NULL;
}

// Only what the REPL asks for: the text is checked already, end is always NULL
unsigned long strtoul(const char *s, char **end, int base) {
    unsigned long n = 0;
    int c;

    (void)end;
    if (base == 16 && s[0] == '0' && lower(s[1]) == 'x') s += 2;
    for (; *s; s++) {
        c = lower((uint8_t)*s);
        n = n * (unsigned long)base + (unsigned long)(c <= '9' ? c - '0' : c - 'a' + 10);
    }
    return n;
}

long strtol(const char *s, char **end, int base) {

    if (*s == '-') return -(long)strtoul(s + 1, end, base);

    return (long)strtoul(s, end, base);
}

///////////////////////////////////////////////////////////////////////////////
// Pins and the LED

static void pin_mode(GPIO_TypeDef *port, int pin, uint32_t mode) {

    port->CFGLR = (port->CFGLR & ~(0xFU << (pin * 4))) | mode << (pin * 4);
}

// A short flash once a second: the VM works. 4 times a second: the bootstrap.
// Two flashes once a second: the tasks are off after several failures.
// Half a second on, half a second off: the terminal is open, this is the board you talk to.
// Light all the time: a word has been working for more than 2 seconds
#if HEARTBEAT
#define LED_STUCK_MS        2000
#define LED_ON_MS           50
#define LED_SECOND_MS       200                 // the second flash

static volatile uint32_t alive_ms;

static void alive(void) {

    feed();
    alive_ms = ticks;
}

static void heartbeat(void) {
    uint32_t phase = ticks & (boot_active() ? 255 : 1023);

    if (hal_tasks_off() && !boot_active() && phase >= LED_SECOND_MS) phase -= LED_SECOND_MS;
    if (term_human()) phase = ticks & 512 ? LED_ON_MS : 0;
    if (phase < LED_ON_MS || ticks - alive_ms > LED_STUCK_MS) GPIOC->BCR = 1U << PIN_LED;
    else GPIOC->BSHR = 1U << PIN_LED;
}
#else
#define alive()             feed()
#define heartbeat()         ((void)0)
#endif

///////////////////////////////////////////////////////////////////////////////
// W25Q. The tick must run: the time comes from it

#define W25Q_PROGRAM        0x02
#define W25Q_READ           0x03                // up to 50 MHz, see SPI_MHZ
#define W25Q_STATUS         0x05
#define W25Q_WRITE_ENABLE   0x06
#define W25Q_ERASE          0x20                // 4 KB
#define W25Q_ID             0x9F
#define W25Q_WIP            0x01                // of the status: write in progress

#define PROGRAM_MS          20                  // the chip needs up to 3
#define ERASE_MS            1000                // up to 400

#if SPI_MHZ == 24                               // HCLK is 48
#define SPI_SPEED           0
#elif SPI_MHZ == 12
#define SPI_SPEED           SPI_CTLR1_BR_0
#elif SPI_MHZ == 6
#define SPI_SPEED           SPI_CTLR1_BR_1
#elif SPI_MHZ == 3
#define SPI_SPEED           (SPI_CTLR1_BR_0 | SPI_CTLR1_BR_1)
#else
#error "SPI_MHZ must be 24, 12, 6 or 3"
#endif

#define SPI_TRIES           2000                // a byte needs 128 clocks at 3 MHz
#define DMA_TRIES           100000              // 256 bytes need 33000

static uint8_t spi_lost;                        // the SPI did not answer, for flash_release()

static void spi_start(void) {

    RCC->APB2PRSTR |= RCC_APB2Periph_SPI1;
    RCC->APB2PRSTR &= ~RCC_APB2Periph_SPI1;
    // Mode 0, 8 bits
    SPI1->CTLR1 = SPI_CTLR1_MSTR | SPI_CTLR1_SSM | SPI_CTLR1_SSI | SPI_SPEED;
#if SPI_MHZ == 24
    SPI1->HSCR = SPI_HSCR_HSRXEN;               // samples later, HCLK / 2 is too fast without it
#endif
    SPI1->CTLR1 |= SPI_CTLR1_SPE;
}

// The clock is ours, so it waits only if a word has written to the registers of the SPI
static uint8_t spi_byte(uint8_t out) {
    uint32_t n = SPI_TRIES;

    while (!(SPI1->STATR & SPI_STATR_TXE) && --n);
    SPI1->DATAR = out;
    while (!(SPI1->STATR & SPI_STATR_RXNE) && n && --n);
    if (n == 0) spi_lost = 1;

    return (uint8_t)SPI1->DATAR;
}

// DMA: out goes to the SPI while in gets the answer. A step is DMA_MemoryInc_Enable, or 0 to stay
// at one byte. The end of the receiving is the end of the exchange, so nothing is left in the SPI
static void spi_dma(const uint8_t *out, uint32_t out_step, uint8_t *in, uint32_t in_step, size_t len) {
    uint32_t n = DMA_TRIES;

    DMA1->INTFCR = DMA_CGIF2 | DMA_CGIF3;
    DMA1_Channel2->MADDR = (uint32_t)in;
    DMA1_Channel2->CNTR = len;
    DMA1_Channel3->MADDR = (uint32_t)out;
    DMA1_Channel3->CNTR = len;
    __asm__ volatile("" : : : "memory");        // the compiler does not know who reads and writes
    DMA1_Channel2->CFGR = in_step | DMA_Priority_High | DMA_CFGR1_EN;
    DMA1_Channel3->CFGR = out_step | DMA_DIR_PeripheralDST | DMA_CFGR1_EN;
    SPI1->CTLR2 = SPI_CTLR2_RXDMAEN | SPI_CTLR2_TXDMAEN;
    while (!(DMA1->INTFR & DMA_TCIF2) && --n);
    if (n == 0) spi_lost = 1;
    SPI1->CTLR2 = 0;
    DMA1_Channel3->CFGR = 0;
    DMA1_Channel2->CFGR = 0;
    __asm__ volatile("" : : : "memory");
}

static void flash_select(uint8_t command) {

    GPIOC->BCR = 1U << PIN_CS;
    spi_byte(command);
}

// Not 0 if the SPI did not work. It is started again then, for the next command
static int flash_release(void) {

    GPIOC->BSHR = 1U << PIN_CS;
    if (!spi_lost) return 0;
    spi_lost = 0;
    spi_start();

    return -1;
}

static void flash_address(uint8_t command, uint32_t addr) {

    flash_select(command);
    spi_byte((uint8_t)(addr >> 16));
    spi_byte((uint8_t)(addr >> 8));
    spi_byte((uint8_t)addr);
}

// Waits for the end of a change. Not 0 if the time is over
static int flash_wait(uint32_t limit_ms) {
    uint32_t start = ticks;
    uint8_t status;

    do {
        flash_select(W25Q_STATUS);
        status = spi_byte(0);
        if (flash_release() != 0) return -1;
        alive();
        if (!(status & W25Q_WIP)) return 0;
    } while (ticks - start <= limit_ms);

    return -1;
}

static void flash_write_enable(void) {

    flash_busy = 1;                             // no reset until flash_done()
    flash_select(W25Q_WRITE_ENABLE);
    flash_release();
}

static int flash_done(uint32_t limit_ms) {
    int res = flash_release();

    if (flash_wait(limit_ms) != 0) res = -1;
    flash_busy = 0;

    return res;
}

static int is_outside(uint32_t addr, size_t len) {

    return addr > fs_flash_size() || len > fs_flash_size() - addr;
}

static int flash_try(uint32_t addr, uint8_t *buf, size_t len) {

    flash_address(W25Q_READ, addr);
    if (len >= DMA_MIN) spi_dma(buf, 0, buf, DMA_MemoryInc_Enable, len);    // it sends anything
    else while (len--) *buf++ = spi_byte(0);
    feed();                                     // C code that reads a lot: LOAD, WORDS

    return flash_release();
}

// The second time the SPI is new, see flash_release()
int flash_read_data(uint32_t addr, uint8_t *buf, size_t len) {

    if (!buf || is_outside(addr, len)) return -1;
    if (flash_try(addr, buf, len) == 0) return 0;

    return flash_try(addr, buf, len);
}

int flash_program(uint32_t addr, const uint8_t *data, size_t len) {
    uint8_t nothing;

    if (!data || len > PAGE_SIZE || is_outside(addr, len)) return -1;
    flash_write_enable();
    flash_address(W25Q_PROGRAM, addr);
    if (len >= DMA_MIN) spi_dma(data, DMA_MemoryInc_Enable, &nothing, 0, len);
    else while (len--) spi_byte(*data++);

    return flash_done(PROGRAM_MS);
}

int flash_erase_sector(uint32_t addr) {

    if (addr % SECTOR_SIZE != 0 || is_outside(addr, SECTOR_SIZE)) return -1;
    flash_write_enable();
    flash_address(W25Q_ERASE, addr);

    return flash_done(ERASE_MS);
}

uint32_t hal_flash_size(void) {
    uint8_t n;

    flash_select(W25Q_ID);
    spi_byte(0);                                // the maker
    spi_byte(0);                                // the type
    n = spi_byte(0);
    if (flash_release() != 0) return 0;

    return n > 0 && n < 32 ? 1UL << n : 0;
}

///////////////////////////////////////////////////////////////////////////////
// WS2812 on TIM1_CH3. The timer makes the pulses, so the speed of the program does not change
// them, it only must give the next bit in time. Interrupts wait for one led, 32 us: a byte of
// the USART takes 87 us at 115200

#define LEDS_BIT            63                  // clocks of 48 MHz: 1.31 us
#define LEDS_0              15                  // high for 0.31 us
#define LEDS_1              34                  // high for 0.71 us
#define LEDS_RESET          240                 // bits, 315 us: the leds take the colors
#define LEDS_GAP            (40 * (FUNCONF_SYSTEM_CORE_CLOCK / 1000000))    // old ones take after 50 us
#define LEDS_TRIES          4

static void leds_start(void) {

    RCC->APB2PCENR |= RCC_APB2Periph_TIM1;
    TIM1->PSC = 0;
    TIM1->ATRLR = LEDS_BIT - 1;
    TIM1->CH3CVR = 0;
    // High while the counter is below CH3CVR, a new value of it works from the next bit
    TIM1->CHCTLR2 = TIM1_CHCTLR2_OC3M_1 | TIM1_CHCTLR2_OC3M_2 | TIM1_CHCTLR2_OC3PE;
    TIM1->CCER = TIM1_CCER_CC3E;
    TIM1->BDTR = TIM1_BDTR_MOE;
    TIM1->SWEVGR = TIM1_SWEVGR_UG;
    TIM1->CTLR1 = TIM1_CTLR1_CEN;
    pin_mode(GPIOC, PIN_LEDS, PIN_FUNCTION);
}

static inline __attribute__((always_inline)) void leds_bit(void) {

    while (!(TIM1->INTFR & TIM1_INTFR_UIF));
}

// 1 to 4 bytes. The loop has 63 clocks for a bit and the flash is slow: no calls in it, all in
// registers, the next value is ready before the wait. Late by one bit means wrong colors
static __attribute__((noinline)) void leds_send(const uint8_t *data, size_t len) {
    uint32_t bits = 0, width, n;

    for (n = 0; n < len; n++) bits |= (uint32_t)data[n] << (24 - 8 * n);
    n = len * 8;
    TIM1->INTFR = 0;
    do {
        width = (uint32_t)((int32_t)bits >> 31 & (LEDS_1 - LEDS_0)) + LEDS_0;
        bits <<= 1;
        leds_bit();
        TIM1->CH3CVR = width;
        TIM1->INTFR = 0;
    } while (--n);
    leds_bit();
    TIM1->CH3CVR = 0;                           // low after the last bit
}

// Not 0 if an interrupt between two leds was too long: they take it for the end
static int leds_try(const uint8_t *data, size_t len) {
    uint32_t start = 0, gap;
    size_t sent, n;
    int i;

    for (i = 0; i < LEDS_RESET; i++) {
        leds_bit();
        TIM1->INTFR = 0;
    }
    for (sent = 0; sent < len; sent += n) {
        n = len - sent < 3 ? len - sent : 3;
        __disable_irq();
        gap = SysTick->CNT - start;
        if ((int32_t)gap < 0) gap += TICK_CLOCKS;           // it starts from 0 every tick
        if (sent && gap > LEDS_GAP) {
            __enable_irq();
            return -1;
        }
        leds_send(data + sent, n);
        start = SysTick->CNT;
        __enable_irq();
    }
    return 0;
}

void hal_leds(const uint8_t *data, size_t len) {
    int i;

    if (!(RCC->APB2PCENR & RCC_APB2Periph_TIM1)) leds_start();
    for (i = 0; i < LEDS_TRIES && leds_try(data, len) != 0; i++);
}

///////////////////////////////////////////////////////////////////////////////
// SWIO on TIM2_CH2: the debug wire of CH32V003. A frame is 41 bits: 1, 7 bits of the register,
// 1 = write or 0 = read, 32 bits of the value, high bits first. Every bit is a low pulse, short
// for 1 and long for 0. In a read all 32 pulses are short, the chip makes them longer for 0.
// The timer makes the pulses, as for the leds. Interrupts wait for a frame, 55 us

#define SWIO_BIT            63                  // clocks of 48 MHz: 1.31 us
#define SWIO_1              12                  // low for 0.25 us
#define SWIO_0              41                  // low for 0.85 us
#define SWIO_SAMPLE         15                  // the flag for a read. The program sees it later
                                                // and reads the pin after 0.4 to 0.7 us
#define SWIO_BITS           41
#define SWIO_STOP           8                   // bits without a pulse: the end of a frame

static void swio_start(void) {

    RCC->APB1PCENR |= RCC_APB1Periph_TIM2;
    TIM2->PSC = 0;
    TIM2->ATRLR = SWIO_BIT - 1;
    TIM2->CH1CVR = SWIO_SAMPLE;                 // no pin, only its flag
    TIM2->CH2CVR = 0;
    // Low while the counter is below CH2CVR, a new value of it works from the next bit
    TIM2->CHCTLR1 = TIM2_CHCTLR1_OC2M_1 | TIM2_CHCTLR1_OC2M_2 | TIM2_CHCTLR1_OC2PE;
    TIM2->CCER = TIM2_CCER_CC2E | TIM2_CCER_CC2P;
    TIM2->SWEVGR = TIM2_SWEVGR_UG;
    TIM2->CTLR1 = TIM2_CTLR1_CEN;
    pin_mode(GPIOD, PIN_SWIO, PIN_FUNCTION_OD);
}

// Waits for the next bit and returns its level. The pin first: the chip holds 0 for 0.85 us
static inline __attribute__((always_inline)) uint32_t swio_bit(void) {
    uint32_t pins;

    while (!(TIM2->INTFR & TIM2_INTFR_CC1IF));
    pins = GPIOD->INDR;
    TIM2->INTFR = 0;

    return pins >> PIN_SWIO & 1;
}

// Returns the last 32 bits seen on the wire. head: 9 bits before the value
static __attribute__((noinline)) uint32_t swio_send(uint32_t head, uint32_t value) {
    uint32_t bits = head << 23 | value >> 9, rest = value << 23, seen = 0, n = SWIO_BITS, width;

    TIM2->INTFR = 0;
    do {
        width = SWIO_0 - (uint32_t)((int32_t)bits >> 31 & (SWIO_0 - SWIO_1));
        seen = seen << 1 | swio_bit();          // the bit before
        TIM2->CH2CVR = width;
        bits = bits << 1 | rest >> 31;
        rest <<= 1;
    } while (--n);
    seen = seen << 1 | swio_bit();
    TIM2->CH2CVR = 0;                           // high after the last bit

    return seen;
}

static uint32_t swio_frame(uint32_t head, uint32_t value) {
    uint32_t seen;
    int i;

    if (!(RCC->APB1PCENR & RCC_APB1Periph_TIM2)) swio_start();
    __disable_irq();
    seen = swio_send(head, value);
    __enable_irq();
    for (i = 0; i < SWIO_STOP; i++) swio_bit();

    return seen;
}

void hal_swio_write(uint8_t reg, uint32_t value) {

    swio_frame(0x101 | (reg & 0x7FU) << 1, value);
}

uint32_t hal_swio_read(uint8_t reg) {

    return swio_frame(0x100 | (reg & 0x7FU) << 1, 0xFFFFFFFFUL);
}

///////////////////////////////////////////////////////////////////////////////
// I2C by the program, up to 100 kHz. Both wires are only pulled down here, the resistors pull
// them up. Interrupts may come at any place: they only make a pulse longer. The chip may hold
// SCL low while it is busy, but not longer than the whole transfer is allowed to take

#define I2C_HALF            (5 * (FUNCONF_SYSTEM_CORE_CLOCK / 1000000))     // half of a bit, 5 us
#define I2C_BUSY_MS         25                  // the chips may be busy so long, all together
#define I2C_BYTES_MS        4                   // and 1 ms for so many bytes, twice as they need

static uint32_t i2c_start_ms, i2c_limit_ms;
static uint8_t  i2c_held;

static void i2c_wait(void) {
    uint32_t start = SysTick->CNT, gap;

    do {
        gap = SysTick->CNT - start;
        if ((int32_t)gap < 0) gap += TICK_CLOCKS;           // it starts from 0 every tick
    } while (gap < I2C_HALF);
}

static uint32_t i2c_level(int pin) {

    return GPIOC->INDR >> pin & 1;
}

static void i2c_sda(uint32_t level) {

    if (level) GPIOC->BSHR = 1U << PIN_SDA;
    else GPIOC->BCR = 1U << PIN_SDA;
}

static void i2c_scl_low(void) {

    GPIOC->BCR = 1U << PIN_SCL;
    i2c_wait();
}

static void i2c_scl_high(void) {

    GPIOC->BSHR = 1U << PIN_SCL;
    i2c_wait();
    while (!i2c_held && !i2c_level(PIN_SCL))
        if (ticks - i2c_start_ms > i2c_limit_ms) i2c_held = 1;
}

// SCL is low before and after it. Returns what is on the wire: SDA = 1 lets the chip answer
static uint32_t i2c_bit(uint32_t level) {

    i2c_sda(level);
    i2c_wait();
    i2c_scl_high();
    level = i2c_level(PIN_SDA);
    i2c_scl_low();

    return level;
}

// Also in the middle of a transfer, then SCL is low
static void i2c_begin(void) {

    i2c_sda(1);
    i2c_wait();
    i2c_scl_high();
    i2c_sda(0);
    i2c_wait();
    i2c_scl_low();
}

static void i2c_end(void) {

    i2c_sda(0);
    i2c_wait();
    i2c_scl_high();
    i2c_sda(1);
    i2c_wait();
}

// Not 0: the chip did not take it
static uint32_t i2c_write(uint32_t byte) {
    int i;

    for (i = 7; i >= 0; i--) i2c_bit(byte >> i & 1);

    return i2c_bit(1);
}

static uint8_t i2c_read(int last) {
    uint32_t byte = 0;
    int i;

    for (i = 0; i < 8; i++) byte = byte << 1 | i2c_bit(1);
    i2c_bit((uint32_t)last);

    return (uint8_t)byte;
}

// After a restart in the middle of a read the chip still sends its byte and may hold SDA low.
// 9 bits let it finish
static void i2c_free(void) {
    int i;

    i2c_scl_high();
    for (i = 0; i < 9 && !i2c_held && !i2c_level(PIN_SDA); i++) {
        i2c_scl_low();
        i2c_scl_high();
    }
    if (i) {
        i2c_scl_low();
        i2c_end();
    }
    if (!i2c_level(PIN_SDA)) i2c_held = 1;
}

int hal_i2c(uint8_t chip, uint8_t *data, size_t out, size_t in) {
    uint32_t head = (chip & 0x7FU) << 1, refused = 0;
    size_t i;

    i2c_start_ms = ticks;
    i2c_limit_ms = I2C_BUSY_MS + (out + in) / I2C_BYTES_MS;
    i2c_held = 0;
    GPIOC->BSHR = 1U << PIN_SDA | 1U << PIN_SCL;
    pin_mode(GPIOC, PIN_SDA, PIN_OUTPUT_OD);
    pin_mode(GPIOC, PIN_SCL, PIN_OUTPUT_OD);
    i2c_wait();
    i2c_free();
    if (i2c_held) return I2C_HELD;

    if (out || !in) {
        i2c_begin();
        refused = i2c_write(head);
        for (i = 0; i < out && !refused && !i2c_held; i++) refused = i2c_write(data[i]);
    }
    if (in && !refused && !i2c_held) {
        i2c_begin();
        refused = i2c_write(head | 1);
        for (i = 0; i < in && !refused && !i2c_held; i++) data[i] = i2c_read(i + 1 == in);
    }
    i2c_end();
    if (i2c_held) return I2C_HELD;

    return refused ? I2C_NO_ANSWER : I2C_OK;
}

///////////////////////////////////////////////////////////////////////////////
// Memory of the chip. @ and C@ below RAMSIZE read the RAM of the VM, not the program

#define CHIP_FLASH_SIZE     (62 * 1024U)
#define RECORD_PAGE         256                 // two of them at the end, see below. No word reads the key

volatile void *hal_mem(uint32_t addr, int write) {

    if (addr - MCU_SRAM_BASE < MCU_RAM_SIZE) return (volatile void *)addr;
    if (addr >= MCU_PERIPH_MIN && addr < MCU_PERIPH_MAX) return (volatile void *)addr;
    if (addr >= MCU_CPERIPH_MIN && addr < MCU_CPERIPH_MAX) return (volatile void *)addr;
    if (!write && addr < CHIP_FLASH_SIZE - 2 * RECORD_PAGE) return (volatile void *)addr;

    return NULL;
}

///////////////////////////////////////////////////////////////////////////////
// The Modbus address and the key of a board in service, in the flash of the chip, so a new image of the W25Q does not change it.
// The chip writes only whole pages of 256 bytes. Two of them take turns: the old record is good
// until the new one is ready, a power loss does no harm. chip_ch32.sh checks that the program
// does not come here

#define RECORD_BASE         (FLASH_BASE + CHIP_FLASH_SIZE - 2 * RECORD_PAGE)
#define RECORD_MAGIC        0x4D424144UL
#define RECORD_KEY          4                   // place of the key
#define RECORD_WORDS        (RECORD_KEY + MB_KEY_SIZE / 4)
#define CHIP_KEY1           0x45670123UL
#define CHIP_KEY2           0xCDEF89ABUL

#define RECORD_SERVICE      0x100               // with the address: the board is in service, the key is there

static uint8_t own_address;
static const uint32_t *board_key;               // in the record, NULL: not in service

// magic, number of the record, address and RECORD_SERVICE, check, key
static const volatile uint32_t *record(int page) {

    return (const volatile uint32_t *)(RECORD_BASE + (uint32_t)page * RECORD_PAGE);
}

static uint32_t record_check(const volatile uint32_t *r) {
    uint32_t sum = r[0] + r[1] + r[2];
    int i;

    if (r[2] & RECORD_SERVICE)
        for (i = RECORD_KEY; i < RECORD_WORDS; i++) sum += r[i];

    return ~sum;
}

static int is_record(const volatile uint32_t *r) {
    uint32_t address = r[2] & ~(uint32_t)RECORD_SERVICE;

    return r[0] == RECORD_MAGIC && address >= 1 && address <= MB_ADDRESS_MAX && r[3] == record_check(r);
}

// The page of the last record, -1: there is none
static int last_record(void) {
    int first = is_record(record(0)), second = is_record(record(1));

    if (first && second) return (int32_t)(record(1)[1] - record(0)[1]) > 0;
    if (first) return 0;

    return second ? 1 : -1;
}

static void address_start(void) {
    int page = last_record();

    own_address = page < 0 ? MB_ADDRESS : (uint8_t)record(page)[2];
    board_key = NULL;
    if (page >= 0 && (record(page)[2] & RECORD_SERVICE)) board_key = (const uint32_t *)record(page) + RECORD_KEY;
}

// The program stands still while the chip changes its flash, some ms
static void chip_wait(void) {

    while (FLASH->STATR & FLASH_STATR_BSY);
}

static void chip_start(uint32_t mode, const volatile uint32_t *page) {

    FLASH->CTLR = mode;
    FLASH->ADDR = (uint32_t)page;
    FLASH->CTLR = mode | FLASH_CTLR_STRT;
    chip_wait();
}

static void chip_write(const volatile uint32_t *page, const uint32_t *words) {
    uint32_t i;

    FLASH->KEYR = CHIP_KEY1;
    FLASH->KEYR = CHIP_KEY2;
    FLASH->MODEKEYR = CHIP_KEY1;
    FLASH->MODEKEYR = CHIP_KEY2;
    chip_wait();
    chip_start(FLASH_CTLR_PAGE_FTER, page);

    FLASH->CTLR = FLASH_CTLR_PAGE_FTPG;
    FLASH->CTLR = FLASH_CTLR_PAGE_FTPG | FLASH_CTLR_BUF_RST;
    chip_wait();
    for (i = 0; i < RECORD_PAGE / 4; i++) {
        FLASH->CTLR = FLASH_CTLR_PAGE_FTPG;
        ((volatile uint32_t *)page)[i] = i < RECORD_WORDS ? words[i] : 0xFFFFFFFFUL;
        FLASH->CTLR = FLASH_CTLR_PAGE_FTPG | FLASH_CTLR_BUF_LOAD;
        chip_wait();
    }
    chip_start(FLASH_CTLR_PAGE_FTPG, page);
    FLASH->CTLR = FLASH_CTLR_LOCK | FLASH_CTLR_FLOCK;
}

// In the order of minichlink: the high byte of every word first
uint8_t hal_uuid(int i) {

    return ((const volatile uint8_t *)&ESIG->UNIID1)[i ^ 3];
}

uint8_t hal_address(void) {

    return own_address;
}

// key: NULL or 4 words, it may be the one in the old record
static int save(uint8_t address, const uint32_t *key) {
    uint32_t words[RECORD_WORDS] = { RECORD_MAGIC, 0, address, 0 };
    int i, page = last_record(), next = page == 0;

    for (i = 0; key && i < MB_KEY_SIZE / 4; i++) words[RECORD_KEY + i] = key[i];
    if (key) words[2] |= RECORD_SERVICE;
    if (page >= 0) words[1] = record(page)[1] + 1;
    words[3] = record_check(words);
    chip_write(record(next), words);
    for (i = 0; i < RECORD_WORDS; i++)
        if (record(next)[i] != words[i]) return -1;
    address_start();

    return 0;
}

int hal_set_address(uint8_t address) {

    return address == own_address && last_record() >= 0 ? 0 : save(address, board_key);
}

const uint32_t *hal_board_key(void) {

    return board_key;
}

int hal_set_board_key(const uint32_t *key) {

    return save(own_address, key);
}

uint32_t hal_noise(void) {

    return hal_ms() << 16 ^ SysTick->CNT;
}

///////////////////////////////////////////////////////////////////////////////
// Time and restart

// After a failure the board starts as always. If they come one after another: without tasks,
// then the bootstrap. A minute of work without a failure begins the count again
#define FAILURES_TASKS      3
#define FAILURES_BOOT       6
#define FAILURES_MS         60000
#define AGAIN_MS            600000              // in service nobody comes: a new try after this time

#define LIFE_MAGIC          0xB0075AFEUL

// The start does not clear it, so it is there after a restart. After power-on it is garbage.
// volatile: without it the compiler drops the reason, nobody reads it before the reset
static volatile struct {
    uint32_t magic;
    uint8_t  reason;                            // of the coming restart, 0: not by the program
    uint8_t  boot;                              // the bootstrap is asked for
    uint8_t  row;                               // failures one after another
    uint8_t  total;                             // since power-on, up to 255
    uint32_t seed[2];                           // garbage after power-on, it is good for this
} life __attribute__((noinit));

static uint8_t start_reason;
static uint8_t tasks_off;
static uint8_t jumper;                          // closed at the start

// Once at the start: why did it happen
static void life_start(void) {
    uint32_t flags = RCC->RSTSCKR;

    RCC->RSTSCKR |= RCC_RMVF;                   // the flags of the chip stay without it
    if (life.magic != LIFE_MAGIC || (flags & RCC_PORRSTF)) {
        life.magic = LIFE_MAGIC;
        life.reason = 0;
        life.boot = 0;
        life.row = 0;
        life.total = 0;
        start_reason = HAL_START_POWER;
    } else if (flags & RCC_IWDGRSTF) {
        start_reason = HAL_START_WATCHDOG;
    } else {
        start_reason = life.reason ? life.reason : HAL_START_PIN;
    }
    life.reason = 0;
    if (start_reason < HAL_START_WATCHDOG || start_reason == HAL_START_AGAIN) {
        life.row = 0;
    } else {
        if (life.row < FAILURES_BOOT) life.row++;
        if (life.total < 255) life.total++;
    }
    tasks_off = life.row >= FAILURES_TASKS;
}

static void __attribute__((noreturn)) restart(uint8_t reason) {

    life.reason = reason;
    NVIC_SystemReset();
    for (;;);
}

volatile uint32_t *hal_seed(void) {

    return life.seed;
}

uint16_t hal_start_reason(void) {

    return start_reason;
}

uint16_t hal_failures(void) {

    return life.total;
}

int hal_tasks_off(void) {

    return tasks_off;
}

// The stack grows down to the variables. life is the last of them, so nothing else may be
// noinit: chip_ch32.sh checks it. The free part is filled at
// the start. If its lowest words change, the next step is the memory of the VM
#define STACK_LOW           ((volatile uint32_t *)((uint32_t)&life + sizeof(life)))
#define STACK_FREE          0x57ACF4EEUL
#define STACK_GUARD         4                   // words
#define STACK_USED          64                  // bytes, now by main() and stack_start()

static void stack_start(void) {
    volatile uint32_t *p = STACK_LOW;
    uint32_t here = (uint32_t)&p;

    while ((uint32_t)p < here - STACK_USED) *p++ = STACK_FREE;
}

static int stack_full(void) {
    int i;

    for (i = 0; i < STACK_GUARD; i++)
        if (STACK_LOW[i] != STACK_FREE) return 1;

    return 0;
}

uint16_t hal_stack_free(void) {
    volatile uint32_t *p = STACK_LOW;

    while (*p == STACK_FREE) p++;

    return (uint16_t)((p - STACK_LOW) * 4);
}

// Every tick
static void watch(void) {

    if (ticks % POLL_TICKS == 0) vm_poll = 1;
    if (ticks == FAILURES_MS) life.row = 0;
    if (flash_busy) return;
    if (stack_full()) restart(HAL_START_STACK);
    if (task_hangs()) restart(HAL_START_TASK);
    if (ticks >= AGAIN_MS && (tasks_off || boot_active()) && mb_locked()) restart(HAL_START_AGAIN);
}

uint32_t hal_ms(void) {

    return ticks;
}

// Every interrupt wakes it, so 1 ms at most
static void sleep_tick(void) {

    alive();
    __WFI();
}

int hal_jumper(void) {

    return jumper;
}

void hal_reset(int boot) {

    life.boot = (uint8_t)boot;
    restart(HAL_START_COMMAND);
}

// A wrong address in @ or ! of a word, or an error in the VM
void HardFault_Handler(void) {

    restart(HAL_START_FAULT);
}

#if !TEXT_CONSOLE

///////////////////////////////////////////////////////////////////////////////
// Modbus RTU: address, PDU, CRC16. A pause ends a frame. A wrong frame, or one for another
// device, has no answer at all

// The longest PDU is MB_IMAGE_WRITE with 128 bytes from fcl. The console needs less:
// its answer has up to 128 bytes of text
#define PDU_MAX             (MB_IMAGE_DATA + 128)
#define FRAME_MAX           (1 + PDU_MAX + 2)
// In ticks: 3.5 characters by the standard, but an USB adapter makes pauses of its own
#define PAUSE_TICKS         (3 + 38500 / BAUD)
#define REG_MS              500                 // the VM must answer in this time

#define RTU_RECEIVES        0
#define RTU_READY           1                   // a good frame, for the tick or for hal_idle()
#define RTU_WORKS           2
#define RTU_WAITS           3                   // for a word of the VM
#define RTU_SENDS           4

static uint8_t          frame[FRAME_MAX];
static volatile uint8_t rtu_state;
static volatile uint8_t frame_len;              // FRAME_MAX + 1: it is too long
static volatile uint8_t frame_pos;              // of the next byte to send
static uint8_t          quiet;                  // ticks after the last byte
static uint32_t         asked_ms;

static uint16_t crc16(const uint8_t *p, int len) {
    uint16_t crc = 0xFFFF;
    int i;

    while (len--) {
        crc ^= *p++;
        for (i = 0; i < 8; i++) crc = (uint16_t)(crc & 1 ? crc >> 1 ^ 0xA001 : crc >> 1);
    }
    return crc;
}

static void rtu_start(int len) {

    frame_len = (uint8_t)len;
    frame_pos = 0;
    rtu_state = RTU_SENDS;
    GPIOD->BSHR = 1U << PIN_DE;
    USART1->CTLR1 |= USART_CTLR1_TXEIE;
}

static void rtu_send(int len) {
    uint16_t crc;

    len++;                                      // the address
    crc = crc16(frame, len);
    frame[len++] = (uint8_t)crc;
    frame[len++] = (uint8_t)(crc >> 8);
    rtu_start(len);
}

// A request to all the boards
static void rtu_answer_any(void) {
    int len = mb_any(frame + 1, frame_len - 3);

    if (len == MB_PULSE) {
        frame[0] = 0;
        rtu_start(1);
    } else if (len) {
        rtu_send(len);
    } else {
        frame_len = 0;
        rtu_state = RTU_RECEIVES;
    }
}

static void rtu_answer(void) {
    int len;

    rtu_state = RTU_WORKS;
    if (frame[0] == MB_ANY) {
        rtu_answer_any();
        return;
    }
    len = mb_request(frame + 1, frame_len - 3);
    if (len) {
        rtu_send(len);
        return;
    }
    asked_ms = ticks;
    rtu_state = RTU_WAITS;
}

// CRC16 of a frame together with its CRC is 0
static int is_frame_good(void) {

    return frame_len >= 4 && frame_len <= FRAME_MAX
        && (frame[0] == own_address || frame[0] == MB_ANY) && crc16(frame, frame_len) == 0;
}

static void rtu_tick(void) {
    int len;

    if (rtu_state == RTU_RECEIVES && frame_len && ++quiet >= PAUSE_TICKS) {
        if (is_frame_good()) rtu_state = RTU_READY;
        else frame_len = 0;
    }
    if (rtu_state == RTU_READY && !boot_active()) {
        rtu_answer();
    } else if (rtu_state == RTU_WAITS) {
        len = mb_answer(frame + 1);
        if (len == 0 && ticks - asked_ms >= REG_MS) len = mb_late(frame + 1);
        if (len) rtu_send(len);
    } else if (rtu_state == RTU_RECEIVES && mb_reset() && !flash_busy) {
        hal_reset(mb_reset() == MB_RESET_BOOT); // the answer has gone
    }
}

__attribute__((interrupt)) void USART1_IRQHandler(void) {
    uint32_t status = USART1->STATR;
    uint8_t c;

    if (status & (USART_STATR_RXNE | USART_STATR_ORE)) {
        c = (uint8_t)USART1->DATAR;             // it clears the errors too, CRC16 finds them
        if (rtu_state == RTU_RECEIVES) {
            if (frame_len < FRAME_MAX) frame[frame_len++] = c;
            else frame_len = FRAME_MAX + 1;
            quiet = 0;
        }
    }
    if (rtu_state != RTU_SENDS) return;
    if ((status & USART_STATR_TXE) && (USART1->CTLR1 & USART_CTLR1_TXEIE)) {
        USART1->DATAR = frame[frame_pos++];
        if (frame_pos == frame_len)
            USART1->CTLR1 = (USART1->CTLR1 & ~USART_CTLR1_TXEIE) | USART_CTLR1_TCIE;
    } else if ((status & USART_STATR_TC) && (USART1->CTLR1 & USART_CTLR1_TCIE)) {
        USART1->CTLR1 &= ~USART_CTLR1_TCIE;     // the last bit has gone
        GPIOD->BCR = 1U << PIN_DE;
        frame_len = 0;
        rtu_state = RTU_RECEIVES;
    }
}

// In the bootstrap the requests are done here, not in the tick
static void console_idle(void) {

    if (rtu_state == RTU_READY && boot_active()) rtu_answer();
    else sleep_tick();
}

static int console_put(uint8_t c) {
    int res;

    __disable_irq();
    res = term_put(c);
    __enable_irq();

    return res;
}

static int console_get(void) {
    int c;

    __disable_irq();
    c = term_get();
    __enable_irq();

    return c;
}

static int console_keys(void) {

    return term_keys();
}

static int console_unread(void) {
    int n;

    __disable_irq();
    n = term_unread();
    __enable_irq();

    return n;
}

int hal_room(int n) {
    int res;

    alive();
    __disable_irq();
    res = term_room(n);
    __enable_irq();

    return res;
}

static void console_wait(int on) {

    term_wait(on);
}

// A register waits: its word must run between two keys
static int console_waits(void) {

    return mb_waits();
}

int hal_human(void) {
    int res;

    __disable_irq();
    res = term_human();
    __enable_irq();

    return res;
}

int hal_redraw(void) {
    int res;

    __disable_irq();
    res = term_redraw();
    __enable_irq();

    return res;
}

int hal_reg_take(mb_reg_t *r) {
    int res;

    alive();
    __disable_irq();
    res = mb_take(r);
    __enable_irq();

    return res;
}

void hal_reg_done(uint8_t code, uint16_t value) {

    __disable_irq();
    mb_done(code, value);
    __enable_irq();
}

int hal_has_boot(void) {

    return 1;
}

int hal_boot_asked(void) {
    int asked;

    jumper = !(GPIOD->INDR & (1U << PIN_JUMPER));
    asked = life.boot || life.row >= FAILURES_BOOT || jumper;
    life.boot = 0;

    return asked;
}

#else /* TEXT_CONSOLE */

///////////////////////////////////////////////////////////////////////////////
// Plain text for the first tests of a board

#define KEYS_SIZE           64                  // a power of two
#define KEY_BREAK           0x03                // Ctrl-C

static volatile uint8_t keys[KEYS_SIZE];
static uint8_t          key_pos;
static volatile uint8_t key_count;

#define rtu_tick()          ((void)0)

__attribute__((interrupt)) void USART1_IRQHandler(void) {
    uint32_t status = USART1->STATR;
    uint8_t c;

    if (!(status & (USART_STATR_RXNE | USART_STATR_ORE))) return;
    c = (uint8_t)USART1->DATAR;
    if (c == KEY_BREAK) {
        key_count = 0;
        vm_break_request();
    } else if (key_count < KEYS_SIZE) {
        keys[(key_pos + key_count) % KEYS_SIZE] = c;
        key_count++;
    }
}

static void console_idle(void) {

    sleep_tick();
}

static int console_put(uint8_t c) {

    if (c == '\n') console_put('\r');
    while (!(USART1->STATR & USART_STATR_TXE)) alive();
    USART1->DATAR = c;

    return 1;
}

static int console_get(void) {
    int c = -1;

    __disable_irq();
    if (key_count) {
        c = keys[key_pos];
        key_pos = (uint8_t)((key_pos + 1) % KEYS_SIZE);
        key_count--;
    }
    __enable_irq();

    return c;
}

static int console_keys(void) {

    return key_count;
}

// The same message comes again after the restart, so not too often
static int console_unread(void) {

    return 1;
}

int hal_room(int n) {

    (void)n;

    return 1;
}

static void console_wait(int on) {

    (void)on;
}

static int console_waits(void) {

    return 0;
}

int hal_human(void) {

    return 1;
}

int hal_redraw(void) {

    return 0;
}

int hal_reg_take(mb_reg_t *r) {

    (void)r;
    alive();

    return 0;
}

void hal_reg_done(uint8_t code, uint16_t value) {

    (void)code;
    (void)value;
}

int hal_has_boot(void) {

    return 0;
}

int hal_boot_asked(void) {

    return 0;
}

#endif /* TEXT_CONSOLE */

///////////////////////////////////////////////////////////////////////////////
// Console

int hal_key_ready(void) {

    alive();

    return console_keys() > 0;
}

int hal_key(int timeout_ms) {
    uint32_t start = ticks;
    int c;

    alive();
    while ((c = console_get()) < 0 && !vm_break && !console_waits()) {
        if (timeout_ms != HAL_FOREVER && ticks - start >= (uint32_t)timeout_ms) break;
        console_wait(1);
        sleep_tick();
        console_wait(0);
    }
    return c < 0 ? HAL_NO_KEY : c;
}

int fputc(int c, FILE *f) {

    (void)f;
    while (!console_put((uint8_t)c)) console_idle();

    return c;
}

// The compiler makes it from printf("\n")
int (putchar)(int c) {

    return fputc(c, stdout);
}

// puts() of ch32fun comes here, printf() is in hal_printf.c
int _write(int fd, const char *buf, int size) {
    int i;

    (void)fd;
    for (i = 0; i < size; i++) fputc(buf[i], stdout);

    return size;
}

void hal_write(const char *s, size_t len) {

    _write(1, s, (int)len);
}

void hal_flush(void) {
}

void hal_error(const char *fmt, va_list args) {

    hal_write("\nVM Error: ", 11);
    vprintf(fmt, args);
    fputc('\n', stdout);
}

///////////////////////////////////////////////////////////////////////////////
// Control

void hal_start(void) {
}

void hal_catch_break(void) {
}

void hal_idle(int ms) {
    uint32_t start = ticks;

    do console_idle(); while (ticks - start < (uint32_t)ms);
}

// The master must see the last words
static void console_finish(void) {
    uint32_t start = ticks;

    while (console_unread() && ticks - start < HALT_MS) console_idle();
}

void hal_halt(void) {

    console_finish();
    restart(HAL_START_ERROR);
}

__attribute__((interrupt)) void SysTick_Handler(void) {

    SysTick->SR = 0;
    ticks++;
    heartbeat();
    watch();
    rtu_tick();
}

static void start_board(void) {

    RCC->APB2PCENR |= RCC_APB2Periph_GPIOC | RCC_APB2Periph_GPIOD | RCC_APB2Periph_SPI1
        | RCC_APB2Periph_USART1;

    GPIOC->BSHR = 1U << PIN_CS;
    pin_mode(GPIOC, PIN_CS, PIN_OUTPUT);
    pin_mode(GPIOC, PIN_SCK, PIN_FUNCTION);
    pin_mode(GPIOC, PIN_MOSI, PIN_FUNCTION);
    GPIOC->BSHR = 1U << PIN_MISO;               // pull-up
    pin_mode(GPIOC, PIN_MISO, PIN_INPUT_PULL);
#if HEARTBEAT
    GPIOC->BSHR = 1U << PIN_LED;
    pin_mode(GPIOC, PIN_LED, PIN_OUTPUT);
#endif
    pin_mode(GPIOD, PIN_TX, PIN_FUNCTION);
    GPIOD->BSHR = 1U << PIN_RX;
    pin_mode(GPIOD, PIN_RX, PIN_INPUT_PULL);
#if !TEXT_CONSOLE
    GPIOD->BCR = 1U << PIN_DE;
    pin_mode(GPIOD, PIN_DE, PIN_OUTPUT);
    GPIOD->BSHR = 1U << PIN_JUMPER;
    pin_mode(GPIOD, PIN_JUMPER, PIN_INPUT_PULL);
#endif

    spi_start();
    RCC->AHBPCENR |= RCC_AHBPeriph_DMA1;
    DMA1_Channel2->PADDR = (uint32_t)&SPI1->DATAR;      // receives
    DMA1_Channel3->PADDR = (uint32_t)&SPI1->DATAR;      // sends

    USART1->BRR = (FUNCONF_SYSTEM_CORE_CLOCK + BAUD / 2) / BAUD;
    USART1->CTLR1 = USART_CTLR1_UE | USART_CTLR1_TE | USART_CTLR1_RE | USART_CTLR1_RXNEIE;
    NVIC_EnableIRQ(USART1_IRQn);

    SysTick->CTLR = 0;
    SysTick->CNT = 0;
    SysTick->CMP = TICK_CLOCKS - 1;
    SysTick->SR = 0;
    SysTick->CTLR = TICK_CTLR;
    NVIC_EnableIRQ(SysTick_IRQn);
}

int main(void) {

    stack_start();
    SystemInit();
    life_start();
    address_start();
    watchdog_start();
    start_board();
    flash_wait(ERASE_MS);                       // the restart may come in the middle of an erase
    if (tasks_off) printf(MSG_TASKS_OFF);
    vm_start(NULL, !tasks_off);
    console_finish();                           // BYE
    hal_reset(0);
}
