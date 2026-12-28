/* qemu.ld - the VM as a program for qemu-riscv32, see check_rv32.sh.
   There is no __global_pointer$ here, so the linker never makes addresses from gp: with it
   "relocation truncated to fit" came for some sizes of the code */
ENTRY(_start)
SECTIONS
{
    . = 0x10000 + SIZEOF_HEADERS;
    .text   : { *(.text._start) *(.text .text.*) }
    .rodata : { *(.rodata .rodata.* .srodata .srodata.* .sdata2 .sdata2.*) }
    .eh_frame : { *(.eh_frame) }
    . = ALIGN(0x1000);
    .tdata  : { *(.tdata .tdata.*) }
    .tbss   : { *(.tbss .tbss.*) }
    .init_array : { KEEP(*(.init_array .init_array.*)) }
    .data   : { *(.data .data.*) }
    .sdata  : { *(.sdata .sdata.*) }
    .bss    : { *(.sbss .sbss.*) *(.bss .bss.*) *(COMMON) }
    _end = .;
}
