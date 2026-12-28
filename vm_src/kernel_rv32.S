// kernel_rv32.S - the inner loop of the VM for CH32: rv32e registers only, so it is good
// for rv32i chips too.
//
// It only makes things faster. A primitive that is not here, and any trouble (an empty or
// a full stack, a wrong address, the end of a page) goes to "slow" with nothing changed yet:
// the C code does this token again from the start and gives the message if there is one.
//
//   s0  next byte of the code, a real address in the cache
//   s1  SP
//   t0  first byte of the word, s0 - t0 is IP
//   t1  RP
//   t2  Token_ptr
//   a3  table of handlers
//   a4  SP_low
//   a5  end of the page in the cache
//   a0, a1, a2 are free, ra too between calls. UP stays in memory.
//   0(sp)  RP at the start: the word is done when RP is there again
#include "kernel.h"

#if ASM_KERNEL

    .section .text.vm_kernel, "ax", @progbits
    .globl  vm_kernel
    .type   vm_kernel, @function

// Registers to the variables of C, a0 stays
.macro SYNC
    sw      s1, SP, a1
    sw      t1, RP, a1
    sh      t2, Token_ptr, a1
    sub     a2, s0, t0
    sh      a2, IP, a1
.endm

// a2 = address of the n-th cell from the top, slow if there are less than n
.macro NEED n
    addi    a2, s1, -4 * \n
    bltu    a2, a4, slow
.endm

.macro ROOM
    bgeu    s1, t1, slow
.endm

.macro PUSH_A0
    sw      a0, 0(s1)
    addi    s1, s1, 4
    j       next
.endm

// ( a1 a0 -- ): the code between BIN and BIN_END leaves the result in a0
.macro BIN
    NEED    2
    lw      a1, 0(a2)
    lw      a0, 4(a2)
.endm

.macro BIN_END
    sw      a0, 0(a2)
    addi    s1, a2, 4
    j       next
.endm

// ( a0 -- ): the result goes to the same cell
.macro UN
    NEED    1
    lw      a0, 0(a2)
.endm

.macro UN_END
    sw      a0, 0(a2)
    j       next
.endm

// a2 = UP without the loop frame, slow if there is no frame
.macro DROP_FRAME
    lw      a2, UP
    addi    a1, a2, 4
    la      a0, vm_ram + KERNEL_UP_BASE
    bgeu    a1, a0, slow
    addi    a2, a2, 8
    sw      a2, UP, a1
.endm

// a0 = address in the flash window -> the same byte in the cache, as cache_find() does.
// slow if it is not there. Uses a1, a2, ra
.macro IN_CACHE
    li      a1, KERNEL_FLASH_WIN
    sub     a1, a0, a1
    lw      a2, tok_storage_base
    sub     a1, a1, a2
    srli    a1, a1, 8                           // page
    addi    a2, a1, -1                          // not for page 0
    li      ra, KERNEL_TOKEN_PAGES - 1
    bgeu    a2, ra, slow
    la      a2, cache_tags + 2
    .rept   KERNEL_CACHE_PAGES - 1
    lhu     ra, 0(a2)
    beq     ra, a1, 9f
    addi    a2, a2, 2
    .endr
    j       slow
9:  la      a1, cache_tags
    sub     a2, a2, a1
    slli    a2, a2, 7                           // buffer * 256
    andi    a0, a0, 0xFF
    add     a0, a0, a2
    la      a1, vm_ram + KERNEL_CACHE_BASE
    add     a0, a0, a1
.endm

// void vm_kernel(uint32_t *rp_end): runs the word entered by vm_call() until RP is rp_end
vm_kernel:
    addi    sp, sp, -16
    sw      ra, 12(sp)
    sw      s0, 8(sp)
    sw      s1, 4(sp)
    sw      a0, 0(sp)
    j       reload

// A page that is not in the cache, Ctrl-C: let the C code look at it
resync:
    SYNC
reload:
    lw      a0, 0(sp)
    lw      a1, RP
    bgeu    a1, a0, done
    call    vm_resume                           // a0 = first byte of the word in the cache
    mv      t0, a0
    lhu     a1, IP
    add     s0, t0, a1
    lw      s1, SP
    lw      t1, RP
    lw      a4, SP_low
    lhu     t2, Token_ptr
    andi    a1, t2, KERNEL_SLOTS_MASK
    slli    a1, a1, KERNEL_SLOT_BITS
    sub     a5, t0, a1
    addi    a5, a5, 256
    la      a3, table

next:
    bgeu    s0, a5, slow_fetch
    lb      a0, 0(s0)
    addi    s0, s0, 1
    bltz    a0, long_token
    slli    a1, a0, 2
    add     a1, a1, a3
    lw      a1, 0(a1)
    jr      a1

done:
    lw      ra, 12(sp)
    lw      s0, 8(sp)
    lw      s1, 4(sp)
    addi    sp, sp, 16
    ret

// The token is at s0 - 1, nothing else is changed
slow:
    lbu     a0, -1(s0)
slow_call:
    SYNC
    call    vm_call
    j       reload

// The code runs over the end of the page: get_token() says it
slow_fetch:
    SYNC
    call    get_token
    call    vm_call
    j       reload

///////////////////////////////////////////////////////////////////////////////
// Words

long_token:
    bgeu    s0, a5, 1f
    lbu     a1, 0(s0)
    addi    s0, s0, 1
    andi    a0, a0, 0xFF
    slli    a0, a0, 8
    or      a0, a0, a1
    j       enter
1:  addi    s0, s0, -1
    j       slow_fetch

// a0 = token of a word, s0 - the place to return to
enter:
    bgeu    s1, t1, slow_call
    sub     a1, s0, t0
    slli    a2, t2, 8
    or      a1, a1, a2
    sw      a1, 0(t1)
    addi    t1, t1, -4
enter_word:                                     // the return address is on RP already
    xor     a1, a0, t2                          // bits 5..14 are the page
    mv      t2, a0
    slli    a1, a1, 17
    srli    a1, a1, 22
    bnez    a1, 2f
    lbu     a1, cur_cache_idx                   // the entry bit must be 0
    slli    a1, a1, 2
    la      a2, vm_ram
    add     a1, a1, a2
    lw      a1, 0(a1)
    srl     a1, a1, a0
    andi    a1, a1, 1
    bnez    a1, 1f
    lbu     a1, vm_poll
    bnez    a1, 1f
    andi    a0, a0, KERNEL_SLOTS_MASK
    slli    a0, a0, KERNEL_SLOT_BITS
    add     t0, a5, a0
    addi    t0, t0, -256
    mv      s0, t0
    j       next
1:  mv      s0, t0                              // IP = 0
    j       resync
2:  li      s0, 0

// t2 = token on another page, s0 = IP in it. The same as open_page() when the page is in
// the cache; if not, C does it from the start
other_page:
    li      t0, 0                               // s0 - t0 is IP for resync
    lbu     a1, vm_poll
    bnez    a1, resync
    slli    a0, t2, 17
    srli    a0, a0, 22                          // a0 = page
    li      a2, 0
    beqz    a0, 3f                              // page 0 is always in buffer 0
    la      a1, cache_tags + 2
    addi    ra, a1, 2 * (KERNEL_CACHE_PAGES - 1)
1:  lhu     a2, 0(a1)
    beq     a2, a0, 2f
    addi    a1, a1, 2
    bne     a1, ra, 1b
    j       resync
2:  la      a2, cache_tags
    sub     a2, a1, a2
    srli    a2, a2, 1                           // a2 = buffer
    la      ra, cache_hits
    add     ra, ra, a2
    lbu     a1, 0(ra)
    addi    a1, a1, -KERNEL_HITS_MAX
    beqz    a1, 3f                              // no more
    addi    a1, a1, KERNEL_HITS_MAX + 1
    sb      a1, 0(ra)
3:  sh      a0, current_page, a1
    sb      a2, cur_cache_idx, a1
    la      a0, vm_ram
    bnez    s0, 4f                              // back to the middle of a word
    slli    a1, a2, 2                           // the entry bit must be 0
    add     a1, a1, a0
    lw      a1, 0(a1)
    srl     a1, a1, t2
    andi    a1, a1, 1
    bnez    a1, resync
4:  slli    a2, a2, 8
    add     a0, a0, a2
    li      a1, KERNEL_CACHE_BASE
    add     a0, a0, a1
    addi    a5, a0, 256
    andi    a1, t2, KERNEL_SLOTS_MASK
    slli    a1, a1, KERNEL_SLOT_BITS
    add     t0, a0, a1
    add     s0, s0, t0
    j       next

do_prim_exit:                                   // RP is not at its base here
    lw      a0, 4(t1)
    addi    t1, t1, 4
    lw      a1, 0(sp)
    srli    a2, a0, 8
    andi    a0, a0, 0xFF
    bgeu    t1, a1, 1f
    xor     a1, a2, t2
    slli    a1, a1, 17
    srli    a1, a1, 22
    bnez    a1, 2f
    mv      t2, a2
    andi    a2, a2, KERNEL_SLOTS_MASK
    slli    a2, a2, KERNEL_SLOT_BITS
    add     t0, a5, a2
    addi    t0, t0, -256
    add     s0, t0, a0
    j       next
1:  mv      t2, a2
    add     s0, t0, a0                          // only the difference is used
    j       resync
2:  mv      t2, a2
    mv      s0, a0
    j       other_page

do_prim_jump:                                   // the last call of a word
    bgeu    s0, a5, slow
    lb      a0, 0(s0)
    bgez    a0, enter_word
    addi    a1, s0, 1
    bgeu    a1, a5, slow
    lbu     a1, 1(s0)
    andi    a0, a0, 0xFF
    slli    a0, a0, 8
    or      a0, a0, a1
    j       enter_word

// (DODOES) token (hi, lo), IP, data: pushes the address of the data, goes on after DOES>
do_prim_dodoes:
    addi    a0, s0, 2
    bgeu    a0, a5, slow
    ROOM
    slli    a0, t2, 17                          // page * 256 + slot * 8
    srli    a0, a0, 14
    lw      a1, tok_storage_base
    add     a0, a0, a1
    sub     a1, s0, t0
    add     a0, a0, a1
    li      a1, KERNEL_FLASH_WIN + 3
    add     a0, a0, a1
    sw      a0, 0(s1)
    addi    s1, s1, 4
    lbu     a0, 0(s0)
    lbu     a1, 1(s0)
    slli    a0, a0, 8
    or      a0, a0, a1
    li      a1, 0xFFFF
    beq     a0, a1, do_prim_exit            // no DOES>
    lbu     s0, 2(s0)
    mv      t2, a0
    j       other_page                          // good for the same page too

do_prim_execute:
    NEED    1
    lw      a0, 0(a2)
    slli    a0, a0, 16
    srli    a0, a0, 16
    srli    a1, a0, 15
    bnez    a1, 1f
    li      a1, 32
    bgeu    a0, a1, slow
1:  mv      s1, a2
    j       enter

///////////////////////////////////////////////////////////////////////////////
// Numbers in the code

do_prim_lit:
    bgeu    s0, a5, slow
    ROOM
    lbu     a0, 0(s0)
    addi    s0, s0, 1
    PUSH_A0

do_prim_lit_neg8:
    bgeu    s0, a5, slow
    ROOM
    lb      a0, 0(s0)
    addi    s0, s0, 1
    PUSH_A0

do_prim_lit16:
    addi    a0, s0, 1
    bgeu    a0, a5, slow
    ROOM
    lbu     a0, 0(s0)
    lbu     a1, 1(s0)
    addi    s0, s0, 2
    slli    a0, a0, 8
    or      a0, a0, a1
    PUSH_A0

do_prim_lit32:
    addi    a0, s0, 3
    bgeu    a0, a5, slow
    ROOM
    lbu     a0, 0(s0)
    lbu     a1, 1(s0)
    slli    a0, a0, 8
    or      a0, a0, a1
    lbu     a1, 2(s0)
    slli    a0, a0, 8
    or      a0, a0, a1
    lbu     a1, 3(s0)
    slli    a0, a0, 8
    or      a0, a0, a1
    addi    s0, s0, 4
    PUSH_A0

///////////////////////////////////////////////////////////////////////////////
// Branches and loops. Every jump looks at Ctrl-C, so no loop can run forever

do_prim_cbranch:
    bgeu    s0, a5, slow
    NEED    1
    lw      a0, 0(a2)
    mv      s1, a2
    beqz    a0, jump
    addi    s0, s0, 1
    j       next

do_prim_branch:
    bgeu    s0, a5, slow
jump:
    lbu     a0, 0(s0)
    lbu     a1, vm_poll
    add     s0, t0, a0
    beqz    a1, next
    j       resync

do_prim_do:
    NEED    2
    lw      a0, UP
    addi    a0, a0, -4
    la      a1, vm_ram
    lw      a2, HP
    add     a1, a1, a2
    bltu    a0, a1, slow
    lw      a1, -8(s1)                          // limit
    sw      a1, 4(a0)
    lw      a1, -4(s1)                          // index
    sw      a1, 0(a0)
    addi    a0, a0, -4
    sw      a0, UP, a1
    addi    s1, s1, -8
    j       next

do_prim_loop:
    bgeu    s0, a5, slow
    lw      a2, UP
    lw      a0, 4(a2)
    lw      a1, 8(a2)
    addi    a0, a0, 1
    bge     a0, a1, 1f
    sw      a0, 4(a2)
    j       jump
1:  DROP_FRAME
    addi    s0, s0, 1
    j       next

do_prim_plus_loop:                              // see prim_plus_loop()
    bgeu    s0, a5, slow
    NEED    1
    lw      a0, 0(a2)                           // step
    lw      a2, UP
    lw      a1, 4(a2)                           // index
    lw      ra, 8(a2)                           // limit
    sub     ra, a1, ra                          // ra = index - limit
    add     a1, a1, a0                          // new index
    xor     a0, a0, ra
    lw      a2, 8(a2)
    sub     a2, a1, a2                          // new index - limit
    xor     a2, a2, ra
    and     a0, a0, a2                          // < 0: the border is crossed
    bltz    a0, 1f
    lw      a2, UP
    sw      a1, 4(a2)
    addi    s1, s1, -4
    j       jump
1:  DROP_FRAME
    addi    s1, s1, -4
    addi    s0, s0, 1
    j       next

do_prim_leave:
    bgeu    s0, a5, slow
    DROP_FRAME
    j       jump

do_prim_unloop:
    DROP_FRAME
    j       next

do_prim_j:
    ROOM
    lw      a2, UP
    lw      a0, 12(a2)
    PUSH_A0

do_prim_rfetch:                                 // and I
    ROOM
    lw      a2, UP
    lw      a0, 4(a2)
    PUSH_A0

do_prim_toR:
    NEED    1
    lw      a0, UP
    la      a1, vm_ram
    lw      a2, HP
    add     a1, a1, a2
    bltu    a0, a1, slow
    addi    s1, s1, -4
    lw      a1, 0(s1)
    sw      a1, 0(a0)
    addi    a0, a0, -4
    sw      a0, UP, a1
    j       next

do_prim_fromR:
    ROOM
    lw      a2, UP
    la      a0, vm_ram + KERNEL_UP_BASE
    bgeu    a2, a0, slow
    addi    a2, a2, 4
    lw      a0, 0(a2)
    sw      a2, UP, a1
    PUSH_A0

///////////////////////////////////////////////////////////////////////////////
// Stack

do_prim_dup:
    NEED    1
    ROOM
    lw      a0, 0(a2)
    PUSH_A0

do_prim_drop:
    NEED    1
    mv      s1, a2
    j       next

do_prim_swap:
    BIN
    sw      a0, 0(a2)
    sw      a1, 4(a2)
    j       next

do_prim_over:
    NEED    2
    ROOM
    lw      a0, 0(a2)
    PUSH_A0

do_prim_2dup:
    NEED    2
    addi    a0, s1, 4
    bgeu    a0, t1, slow
    lw      a0, 0(a2)
    lw      a1, 4(a2)
    sw      a0, 0(s1)
    sw      a1, 4(s1)
    addi    s1, s1, 8
    j       next

do_prim_rot:
    NEED    3
    lw      a0, 0(a2)
    lw      a1, 4(a2)
    sw      a1, 0(a2)
    lw      a1, 8(a2)
    sw      a1, 4(a2)
    sw      a0, 8(a2)
    j       next

///////////////////////////////////////////////////////////////////////////////
// Arithmetic

do_prim_add:
    BIN
    add     a0, a1, a0
    BIN_END

do_prim_sub:
    BIN
    sub     a0, a1, a0
    BIN_END

do_prim_mult:
    BIN
    mul     a0, a1, a0
    BIN_END

do_prim_and:
    BIN
    and     a0, a1, a0
    BIN_END

do_prim_or:
    BIN
    or      a0, a1, a0
    BIN_END

do_prim_xor:
    BIN
    xor     a0, a1, a0
    BIN_END

do_prim_equal:
    BIN
    sub     a0, a1, a0
    seqz    a0, a0
    neg     a0, a0
    BIN_END

do_prim_less:
    BIN
    slt     a0, a1, a0
    neg     a0, a0
    BIN_END

do_prim_greater:
    BIN
    slt     a0, a0, a1
    neg     a0, a0
    BIN_END

do_prim_uless:
    BIN
    sltu    a0, a1, a0
    neg     a0, a0
    BIN_END

do_prim_lshift:                                 // 0 if the shift is 32 or more
    BIN
    sll     a1, a1, a0
    sltiu   a0, a0, 32
    neg     a0, a0
    and     a0, a0, a1
    BIN_END

do_prim_rshift:
    BIN
    srl     a1, a1, a0
    sltiu   a0, a0, 32
    neg     a0, a0
    and     a0, a0, a1
    BIN_END

do_prim_invert:
    UN
    not     a0, a0
    UN_END

do_prim_iszero:
    UN
    seqz    a0, a0
    neg     a0, a0
    UN_END

do_prim_0greater:
    UN
    sgtz    a0, a0
    neg     a0, a0
    UN_END

do_prim_2mul:
    UN
    slli    a0, a0, 1
    UN_END

do_prim_2div:
    UN
    srai    a0, a0, 1
    UN_END

///////////////////////////////////////////////////////////////////////////////
// Memory: RAM of the VM only, all other addresses go to C

do_prim_fetch:
    UN
    andi    a1, a0, 3
    bnez    a1, slow
    li      a1, KERNEL_RAM_SIZE
    bgeu    a0, a1, 1f
    la      a1, vm_ram
    add     a1, a1, a0
    lw      a0, 0(a1)
    UN_END
1:  IN_CACHE
    lw      a0, 0(a0)
    sw      a0, -4(s1)
    j       next

do_prim_cfetch:
    UN
    li      a1, KERNEL_RAM_SIZE
    bgeu    a0, a1, 1f
    la      a1, vm_ram
    add     a1, a1, a0
    lbu     a0, 0(a1)
    UN_END
1:  IN_CACHE
    lbu     a0, 0(a0)
    sw      a0, -4(s1)
    j       next

do_prim_store:
    NEED    2
    lw      a0, 4(a2)
    andi    a1, a0, 3
    bnez    a1, slow
    li      a1, KERNEL_RAM_SIZE
    bgeu    a0, a1, slow
    la      a1, vm_ram
    add     a1, a1, a0
    lw      a0, 0(a2)
    mv      s1, a2
    sw      a0, 0(a1)
    j       next

do_prim_cstore:
    NEED    2
    lw      a0, 4(a2)
    li      a1, KERNEL_RAM_SIZE
    bgeu    a0, a1, slow
    la      a1, vm_ram
    add     a1, a1, a0
    lw      a0, 0(a2)
    mv      s1, a2
    sb      a0, 0(a1)
    j       next

    .size   vm_kernel, . - vm_kernel

///////////////////////////////////////////////////////////////////////////////
// Table of the tokens 0x00-0x7F. It is made from prims_def.h: prim_add goes to do_prim_add
// if there is such a label here, and to "slow" (done by C) if not

    .altmacro
    .macro  SET_OP n, label
    .set    .Lop_\n, \label
    .endm

    .macro  OP_WORD n
    .word   .Lop_\n
    .endm

    .macro  FAST_OP n, label
    .ifdef  \label
    SET_OP  %(\n), \label
    .endif
    .endm

    .set    op, 0x20
    .rept   128 - 0x20
    SET_OP  %(op), slow
    .set    op, op + 1
    .endr

#define PRIM(id, name, func)    FAST_OP id, do_##func
#include "prims_def.h"

    .section .rodata.vm_kernel, "a", @progbits
    .balign 4
table:
    .rept   32                                  // 0x00: words of page 0
    .word   enter
    .endr
    .set    op, 0x20
    .rept   128 - 0x20
    OP_WORD %(op)
    .set    op, op + 1
    .endr
    .noaltmacro

#endif /* ASM_KERNEL */
