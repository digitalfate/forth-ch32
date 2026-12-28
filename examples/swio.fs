\ swio.fs - a programmer for CH32V003 at the pin PD3 of this chip
\ PD3 goes to PD1 of the CH32V003 with 4.7 kOhm to 3.3 V, the grounds are common
\ ./ffc -u 30,3 -f img.bin examples/swio.fs, then a package, see README
\ [30,3]chip execute       what is it, its program keeps running
\ 40 1 [30,3]flash execute     writes the file v003.bin of the unit [40,1], see v003.sh
\ [30,3]demo execute       erases a page, writes a small program and starts it: a LED at PC1

: digit ( n -- )        DUP 9 > IF 7 + THEN 48 + EMIT ;
: .hex ( x -- )         8 0 DO DUP 28 I 4 * - RSHIFT 15 AND digit LOOP DROP ;
: ms ( n -- )           MS@ + BEGIN DUP MS@ - 0 < UNTIL DROP ;

\ The chip wants every value twice after its start
: twice ( x reg -- )    2DUP SWIO! SWIO! ;

: wake ( -- f )                         \ -1: the chip answers
    20 0 DO
        0x5AA50400 0x7E twice
        0x5AA50400 0x7D twice
        1 0x10 twice
        0x7D SWIO@ 16 RSHIFT 0x5AA5 = IF UNLOOP -1 EXIT THEN
    LOOP 0 ;

: v003? ( -- f )        0x7F SWIO@ 0xFFF00F00 AND 0x00300500 = ;

: chip ( -- )
    wake IF
        0x7F SWIO@ .hex
        v003? IF ."  CH32V003" ELSE ."  another chip" THEN
    ELSE ." no answer" THEN 10 EMIT ;

\ ---- Its core
: stop ( -- )           0x80000001 0x10 twice ;
: resume ( -- )         0x40000001 0x10 SWIO! ;
: reset ( -- )          0x80000003 0x10 SWIO! ;
: stopped? ( -- f )     0x11 SWIO@ 0x200 AND 0= 0= ;
: restart ( -- )        stop reset resume ;             \ its program from the beginning

\ ---- Its memory, only when it is stopped. The registers x8 and x9 of its core are used
: run ( command -- )    0x17 SWIO! ;
: reg! ( x n -- )       SWAP 4 SWIO! 0x00231000 OR run ;
: t@ ( addr -- x )
    0x90024004 0x20 SWIO! 8 reg!        \ c.lw x9,0(x8)  c.ebreak
    0x00240000 run 0x00221009 run 4 SWIO@ ;
: t! ( x addr -- )
    0x9002C004 0x20 SWIO! 8 reg!        \ c.sw x9,0(x8)  c.ebreak
    9 reg! 0x00240000 run ;

\ ---- Its flash: pages of 64 bytes from 0x08000000. An error is found by the comparison
: ctl ( x -- )          0x40022010 t! ;
: page ( addr -- )      0x40022014 t! ;
: ready ( -- )          100 0 DO 0x4002200C t@ 1 AND 0= IF UNLOOP EXIT THEN LOOP ;
: keys ( addr -- )      0x45670123 OVER t! 0xCDEF89AB SWAP t! ;

\ Stops the chip in its first command. 0 = no CH32V003, or it does not stop
: open ( -- f )
    wake 0= IF 0 EXIT THEN
    v003? 0= IF 0 EXIT THEN
    stop reset stop 10 ms
    stopped? DUP IF 0x700 0x16 SWIO! 0x40022004 keys 0x40022024 keys THEN ;

: erase ( addr -- )     0x20000 ctl page 0x20040 ctl ready ;

: burn ( from addr -- )              \ 16 cells to an erased page
    0x10000 ctl 0x90000 ctl ready
    16 0 DO OVER I 4 * + @ OVER I 4 * + t! 0x50000 ctl LOOP
    page DROP 0x10040 ctl ready 0 ctl ;

\ The chip reads the next cell itself after every value: one frame for 4 bytes
: same? ( from addr -- f )
    0x04114004 0x20 SWIO! 0x00019002 0x21 SWIO!     \ c.lw x9,0(x8)  c.addi x8,4  c.ebreak
    8 reg! 0x00240000 run
    1 0x18 SWIO! 0x00261009 run
    -1 16 0 DO                          \ ( from f )
        OVER I 4 * + @ 4 SWIO@ = AND
    LOOP nip
    0 0x18 SWIO! 0x700 0x16 SWIO! ;     \ it was one cell too far, maybe an error

: page! ( from addr -- f )              \ from: 64 bytes, aligned. -1: written and compared
    DUP erase 2DUP burn same? ;

\ ---- A program from a file of this chip. Only the pages that differ are written, the pages
\ after the end of the file are erased. A second run finishes what was interrupted

: v ( n -- addr )       4 * HERE + 3 + -4 AND ;         \ free RAM: 0..15 empty page, 16 entry
: be16 ( addr -- n )    DUP C@ 8 LSHIFT SWAP 1+ C@ OR ;
: be32 ( addr -- n )    DUP be16 16 LSHIFT SWAP 2 + be16 OR ;
: super ( offset -- n ) 0x80000100 + be32 ;

: bin? ( entry -- f )                   \ v003.bin
    DUP 30 + C@ 0x81 AND 0x80 = OVER 31 + C@ 8 = AND
    OVER 32 + be32 0x76303033 = AND SWAP 36 + be32 0x2E62696E = AND ;
: find ( uic -- entry | 0 )
    16 super 64 * 0 DO
        I 64 * 12 super + 0x80000000 +
        2DUP be16 = IF DUP bin? IF nip UNLOOP EXIT THEN THEN DROP
    LOOP DROP 0 ;
: from ( offset -- addr )               \ of 64 bytes of the file
    DUP 12 RSHIFT 2* 16 v @ + 2 + be16
    DUP 0xFFFF = IF 2drop 0 v EXIT THEN
    12 LSHIFT SWAP 4095 AND + 0x80000000 + ;

: failed ( -- )         10 EMIT ABORT ;
: flash ( group user -- )
    SWAP 8 LSHIFT OR find DUP 16 v !
    0= IF ." no v003.bin in the unit" failed THEN
    16 v @ 10 + be16 0xFFFF = 0= IF ." v003.bin is longer than 16 KB" failed THEN
    0 v 64 255 fill
    open 0= IF ." no CH32V003" failed THEN
    0 256 0 DO                          \ ( written )
        I 64 * from I 64 * 0x08000000 +
        2DUP same? IF 2drop ELSE
            page! 0= IF ." error in the page " I . failed THEN 1+
        THEN
    LOOP
    restart . ." page(s) written" 10 EMIT ;

\ ---- A program for the first try: PC1 changes a few times a second, nothing else is used
: cell ( addr x -- addr2 )      OVER ! 4 + ;
: blink ( addr -- )
    DUP 64 255 fill
    0x40021537 cell 0xCD0C45C1 cell 0x40011537 cell 0x444445B7 cell
    0x41458593 cell 0x454CC10C cell 0x0025C593 cell 0xA637C54C cell
    0x167D0007 cell 0xBFC5FE7D cell 0x00000001 cell DROP ;

: demo ( -- )
    open 0= IF ." no CH32V003" 10 EMIT EXIT THEN
    HERE 3 + -4 AND 68 ALLOT            \ ( buffer )
    DUP blink
    0x08000000 page! IF ." written" ELSE ." error" THEN 10 EMIT
    -68 ALLOT restart ;
