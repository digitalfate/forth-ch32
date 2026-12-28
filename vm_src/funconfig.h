// funconfig.h - settings of ch32fun, it includes this file. 48 MHz from the internal oscillator
#ifndef FUNCONFIG_H
#define FUNCONFIG_H

#define FUNCONF_USE_HSI             1
#define FUNCONF_USE_HSE             0
#define FUNCONF_USE_PLL             1
#define FUNCONF_USE_CLK_SEC         0
#define FUNCONF_SYSTICK_USE_HCLK    1
#define FUNCONF_ENABLE_HPE          0           // no nested interrupts, see modbus.h
#define FUNCONF_USE_DEBUGPRINTF     0           // _write() is in hal_ch32.c
#define FUNCONF_USE_UARTPRINTF      0
#define FUNCONF_DEBUG_HARDFAULT     0

#endif /* FUNCONFIG_H */
