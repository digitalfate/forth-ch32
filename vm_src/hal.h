// hal.h - all that the VM needs from the platform: hal_linux.c, hal_ch32.c.
// The platform also has main(): it calls vm_start(), and vm_break_request() of vm.h
// on Ctrl-C. Text goes out through printf() and putchar(). vm_start() returns after BYE:
// the chip restarts then, the program of the host ends.
#ifndef HAL_H
#define HAL_H

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include "modbus.h"

// ---- Flash (W25Q). addr is an offset in the flash. All return 0 on success
int flash_read_data(uint32_t addr, uint8_t *buf, size_t len);
// Can only turn 1 bits into 0. The data must not cross a page of 256 bytes
int flash_program(uint32_t addr, const uint8_t *data, size_t len);
// Erase of the 4 KB sector at addr: all its bytes become 0xFF
int flash_erase_sector(uint32_t addr);
// Size of the chip: 1 << the third byte of its JEDEC ID, 0 = no answer. The host: of the file
uint32_t hal_flash_size(void);

// ---- Memory of the chip: its RAM and registers, for @ C@ ! C!
// Returns a pointer for the address, NULL if there is nothing or it cannot be written.
// Words come here aligned
volatile void *hal_mem(uint32_t addr, int write);

// ---- A chain of WS2812: 3 bytes for each led, G R B. The host has none and does nothing
void hal_leds(const uint8_t *data, size_t len);

// ---- SWIO: debug registers 0..0x7F of another chip, CH32V003. No chip = 0xFFFFFFFF, as the
// host always has. Halt, reset and the flash of that chip are in Forth, see examples/swio.fs
void hal_swio_write(uint8_t reg, uint32_t value);
uint32_t hal_swio_read(uint8_t reg);

// ---- I2C, this side is the master: writes out bytes of data to the chip with the address
// 0..0x7F, then reads in bytes to the beginning of data. The host has no chips
#define I2C_OK              0
#define I2C_NO_ANSWER       1                   // no such chip or it refused a byte
#define I2C_HELD            2                   // something holds a wire low, or no pull-up resistors
int hal_i2c(uint8_t chip, uint8_t *data, size_t out, size_t in);

// ---- Pins with numbers, only if PINS is 1, see config.h. The platform decides which of them
// programs may use. -1: a wrong pin
// Modes: 0 input, 1 input with a pull-up, 2 with a pull-down, 3 output, 4 output, open drain
#define PIN_MODE_MAX        4
int hal_pin_mode(uint32_t pin, uint32_t mode);
int hal_pin_write(uint32_t pin, int value);
int hal_pin_read(uint32_t pin);

// ---- Console
#define HAL_NO_KEY          (-1)
#define HAL_END             (-2)                // the input is closed
#define HAL_FOREVER         (-1)

int  hal_key_ready(void);
// Returns a character, HAL_NO_KEY or HAL_END. May return HAL_NO_KEY before the time is over
// (after an interrupt), so that the caller can look at vm_break and at the registers
int  hal_key(int timeout_ms);
int  hal_human(void);                           // somebody can answer a question at the console of
                                                // a device. 0: a script, or ./vm in a terminal
int  hal_redraw(void);                          // a client has come: show the prompt again. Only once
void hal_write(const char *s, size_t len);
void hal_flush(void);
int  hal_room(int n);                           // 0: n characters would wait for the master now
void hal_error(const char *fmt, va_list args);  // a line with a message of vm_error()

// ---- Registers of Modbus, see mb_take() and mb_done() in modbus.h
int  hal_reg_take(mb_reg_t *r);
void hal_reg_done(uint8_t code, uint16_t value);

// ---- This board on the line, see MB_NODE in modbus.h
uint8_t hal_uuid(int i);                        // byte 0..MB_ID_SIZE - 1
uint8_t hal_address(void);
int  hal_set_address(uint8_t address);          // 0 on success. The chip keeps it without power, the
                                                // host only until the VM ends
const uint32_t *hal_board_key(void);            // 4 words, NULL: not in service, see MB_KEY
int  hal_set_board_key(const uint32_t *key);    // or NULL. Kept as the address, 0 on success
volatile uint32_t *hal_seed(void);              // 2 words for modbus.c, a restart does not clear them
uint32_t hal_noise(void);                       // a fast clock
int  hal_jumper(void);                          // it was closed at the start

// ---- Time and control
uint32_t hal_ms(void);                          // only the difference of two values makes sense
void hal_start(void);                           // console input
void hal_catch_break(void);                     // from now on Ctrl-C calls vm_break_request()
void hal_halt(void) __attribute__((noreturn));  // an error outside the REPL
void hal_alive(void);                           // words work, see vm_poll in vm.h
// The same as BYE, but at once, for mb_reset() of modbus.h. A word may hang at this time.
// Only a change of the flash is completed first
// boot: hal_boot_asked() returns 1 after the restart
void hal_reset(int boot) __attribute__((noreturn));

// ---- Bootstrap, see bootstrap.h
int  hal_has_boot(void);                        // a master can send an image
int  hal_boot_asked(void);                      // hal_reset(1), or the jumper of the board. On the
                                                // chip also too many failures one after another
void hal_idle(int ms);                          // nothing to do, the requests go on

// ---- The last start, for the registers MB_REG_START.. of modbus.h
#define HAL_START_UNKNOWN   0                   // the host
#define HAL_START_POWER     1
#define HAL_START_PIN       2                   // the reset pin, or a debugger
#define HAL_START_COMMAND   3                   // BYE, fcl bye, a new image
#define HAL_START_WATCHDOG  4                   // from here on it is a failure: all hangs
#define HAL_START_TASK      5                   // task_hangs()
#define HAL_START_FAULT     6                   // a wrong address
#define HAL_START_ERROR     7                   // hal_halt()
#define HAL_START_STACK     8                   // the C stack was full
#define HAL_START_AGAIN     9                   // in service after several failures: a new try. This
                                                // is not a failure
uint16_t hal_start_reason(void);
uint16_t hal_failures(void);                    // since power-on
int  hal_tasks_off(void);                       // INIT.SYS is not used after several failures
uint16_t hal_stack_free(void);                  // of the C stack, the least since the start. 0: not known

#endif /* HAL_H */
