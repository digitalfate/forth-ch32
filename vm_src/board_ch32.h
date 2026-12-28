// board_ch32.h - options of hal_ch32.c. The build may change them: chip_ch32.sh, or -DNAME=value
#ifndef BOARD_CH32_H
#define BOARD_CH32_H

// 0: the console is Modbus RTU, for fcl. 1: plain text for any terminal program, without
// registers and without the bootstrap: the W25Q must be programmed before
#ifndef TEXT_CONSOLE
#define TEXT_CONSOLE        0
#endif

#ifndef BAUD
#define BAUD                115200              // 8 bits, no parity, 1 stop bit
#endif

#ifndef MB_ADDRESS
#define MB_ADDRESS          1                   // 1..247, until fcl address gives another one
#endif

// 0: no LED, its pin is free for the words
#ifndef HEARTBEAT
#define HEARTBEAT           1
#endif

// Clock of the W25Q in MHz: 24, 12, 6 or 3. Single bytes were read wrong at 24 on a breadboard
#ifndef SPI_MHZ
#define SPI_MHZ             12
#endif

// The W25Q is read and written by DMA from this length on. 1000 is over any length: no DMA, it
// failed on a real CH32V006 at 24, 12 and 6. DMA=1 of chip_ch32.sh sets 16 for experiments
#ifndef DMA_MIN
#define DMA_MIN             1000
#endif

// Pins of port C
#define PIN_LED             0                   // to the plus through the LED, low = on
#define PIN_SDA             1                   // I2C, both with 4.7 kOhm to the plus. Free until
#define PIN_SCL             2                   // the word I2C runs
#define PIN_LEDS            3                   // WS2812, TIM1_CH3. Free until the word WS2812 runs
#define PIN_CS              4
#define PIN_SCK             5                   // SPI1, cannot be moved
#define PIN_MOSI            6
#define PIN_MISO            7

// Pins of port D
#define PIN_JUMPER          0                   // to the ground at power-on = the bootstrap
#define PIN_SWIO            3                   // SWIO of another chip, TIM2_CH2, 4.7 kOhm to
                                                // the plus. Free until SWIO! or SWIO@ runs
#define PIN_DE              4                   // of the RS485 driver, high = sends
#define PIN_TX              5                   // USART1, cannot be moved
#define PIN_RX              6

#endif /* BOARD_CH32_H */
