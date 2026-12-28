// kernel.h - which inner loop runs the words: vm.c (C) or kernel_rv32.S. Read by both.
#ifndef KERNEL_H
#define KERNEL_H

// The assembler is for the chips only. -DC_KERNEL: the C one there too, to compare them
#if defined(__riscv) && __riscv_xlen == 32 && !defined(C_KERNEL)
#define ASM_KERNEL              1
#else
#define ASM_KERNEL              0
#endif

// The same as in vm.h, but plain numbers for the assembler. vm.c checks that they are equal
#define KERNEL_RAM_SIZE         5888            // RAMSIZE
#define KERNEL_UP_BASE          3068            // UP_BASE_OFFSET
#define KERNEL_CACHE_BASE       3072            // CACHE_BASE_OFFSET
#define KERNEL_CACHE_PAGES      8               // CACHEPAGESNUM
#define KERNEL_FLASH_WIN        0x80000000      // FLASH_WIN_BASE
#define KERNEL_HITS_MAX         15              // CACHE_HITS_MAX
#define KERNEL_TOKEN_PAGES      1024            // NUMBER_TOK_ST_PAGES
#define KERNEL_SLOT_BITS        3               // 8 bytes in a slot
#define KERNEL_SLOTS_MASK       31              // 32 slots in a page

#endif /* KERNEL_H */
