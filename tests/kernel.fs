\ Words for tests of the inner loop, see check_rv32.sh. kernel_run.fs calls them
: nums 5 . -5 . 255 . -128 . 300 . -300 . 65535 . 65536 . 70000 . -70000 . 0x80000000 . ;
: lp 10 0 do i . loop ;
: lp0 0 0 do i . loop ;
: lpneg 2 -3 do i . loop ;
: lp2 3 0 do 3 0 do i j 10 * + . loop loop ;
: lp3 10 0 do i 5 = if leave then i . loop ;
: lp4 10 0 do i . 3 +loop ;
: lp5 0 10 do i . -3 +loop ;
: lp7 0x7FFFFFFF 0x7FFFFFF0 do i . 7 +loop ;
: lp8 0 0 do i . 0x40000000 +loop ;
: lp9 0 5 do i . -1 +loop ;
: lp10 5 0 do i . +loop ;
: lp11 3 0 do 9 0 do i j + . 4 +loop 2 +loop ;
: lp6 10 0 do i 4 = if i unloop exit then loop 99 ;
: cnt 5 begin dup while dup . 1 - repeat drop ;
: flag if 1 else 2 then . ;
: rs 1 2 3 >r >r r@ . r> r> . . . ;
: down dup if 1 - down then ;
: mem 7 here ! here @ . 513 here ! here c@ . here 1 + c@ . 0x1FF here c! here @ . ;
: ini 1 here 1 + ! ;
: out 1 99996 ! ;
: outc 1 5888 c! ;
: win 1 0x80002000 ! ;
: tail here 4 - @ drop 0x80002000 @ . 0x80002001 c@ . ;
: kdiv 100 7 / . 100 7 mod . -100 7 /mod . . ;
: div0 1 0 / ;
: text ." some text " s" more" type ;
: const create , does> @ ;
77 const kc
create kt 1 , 2 , 3 ,
: tab 3 0 do kt i 4 * + @ . loop kc . ;
: sq dup * ;
: sum 0 100 0 do i sq + loop ;
: rec1 rec1 ;
: rec2 1 rec2 ;
: rec3 1 >r rec3 ;
: rec4 5 0 do rec4 loop ;
: rec5 5 0 do i loop rec5 ;
: bench-loop 500 0 do 1000 0 do i j + drop loop loop ;
: sq1 dup * ;
: bench-call 500 0 do 1000 0 do i sq1 drop loop loop ;
: bench-far 500 0 do 1000 0 do i 1 o1 drop loop loop ;
: bench-step 500 0 do 2000 0 do 2 +loop loop ;
: bench-does 500 0 do 1000 0 do kc drop loop loop ;
\ Nine pages, more than the cache has: returns to pages that are not there any more
: p1 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" drop drop 1 + ;
: p2 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" drop drop p1 1 + p1 ;
: p3 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" drop drop p2 1 + p2 ;
: p4 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" drop drop p3 1 + p3 ;
: p5 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" drop drop p4 1 + p4 ;
: p6 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" drop drop p5 1 + p5 ;
: p7 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" drop drop p6 1 + p6 ;
: p8 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" drop drop p7 1 + p7 ;
: p9 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" drop drop p8 1 + p8 ;
: pages 3 0 do i p9 . loop ;
\ Changes tb in the flash by REWRITE: @ and C@ must not give the old data from the cache
create tb 2222 ,
: fc 4 * here 3 + -4 and + ;
: chg1 0 fc ! tb 0x7FFFFFFF and 4096 / dup rewrite 1 fc ! 4096 * 0x80000000 + 2 fc ! tb 2 fc @ - 3 fc ! ;
: chg2 2 fc @ 1 fc @ 3 fc @ program 0 fc 1 fc @ 3 fc @ + 4 program ;
: chg3 tb 4 + 1 fc @ 3 fc @ + 4 + 4092 3 fc @ - program rewrite-end ;
: bench-prim 200 0 do 1000 0 do i 7 / drop i 7 mod drop loop loop ;
: fresh tb @ . 1111 chg1 chg2 chg3 tb @ . tb c@ . ;
