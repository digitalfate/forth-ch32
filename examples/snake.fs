\ snake.fs - the snake that does not eat the RAM: 96 bytes at HERE, only while it plays.
\ There is no copy of the field and no list of cells. The place of the tail is known, and for
\ every link 2 bits: the way to the next one, 256 links are 64 bytes. The size of the field
\ costs nothing. Only the head and the tail are drawn, so it is quick on a slow line too.
\ Keys: arrows or w a s d, q leaves. ./ffc -u 21,1 -f img.bin examples/snake.fs, then a package,
\ see README, and in the console: [21,1]snake execute

\ With the frame it is a screen of 80 x 25. A place is y * 128 + x, the corner is y = 1, x = 1
78 CONSTANT width
23 CONSTANT height
255 CONSTANT longest

: ram ( n -- addr )     HERE 3 + -4 AND + ;
: head ( -- addr )      0 ram ;
: tail ( -- addr )      4 ram ;
: food ( -- addr )      8 ram ;
: way ( -- addr )       12 ram ;                \ 0 up, 1 right, 2 down, 3 left
: links ( -- addr )     16 ram ;                \ how many, without the head
: first ( -- addr )     20 ram ;                \ number of the link of the tail
: grow ( -- addr )      24 ram ;
: seed ( -- addr )      28 ram ;
: links4 ( n -- addr )  2 RSHIFT 63 AND 32 + ram ;

: way@ ( n -- way )     DUP links4 C@ SWAP 3 AND 2* RSHIFT 3 AND ;

: way! ( way n -- )
    DUP links4 >R 3 AND 2*
    3 OVER LSHIFT INVERT R@ C@ AND              \ way shift byte
    ROT ROT LSHIFT OR R> C! ;

: move ( place way -- place )
    DUP 1 AND IF 2 SWAP - ELSE 1- 128 * THEN + ;

: snake? ( place -- flag )
    tail @
    links @ 1+ 0 DO
        2DUP = IF 2drop UNLOOP -1 EXIT THEN
        first @ I + way@ move
    LOOP
    2drop 0 ;

: wall? ( place -- flag )
    DUP 127 AND DUP 2 < SWAP width 1+ > OR
    SWAP 7 RSHIFT DUP 2 < SWAP height 1+ > OR OR ;

: digits ( n -- )       10 /MOD 48 + EMIT 48 + EMIT ;
: at ( place -- )       ." \e[" DUP 7 RSHIFT digits ." ;" 127 AND digits ." H" ;
: put ( char place -- ) at EMIT ;

: random ( n -- 0..n-1 )
    seed @ 25173 * 13849 + 65535 AND DUP seed !
    4 RSHIFT SWAP MOD ;

: feed ( -- )
    BEGIN
        height random 2 + 128 * width random 2 + +
        DUP food ! snake? 0=
    UNTIL
    42 food @ put ;

: line ( -- )           ." +" width 0 DO ." -" LOOP ." +" ;

: field ( -- )
    ." \e[2J\e[?25l\e[H" line
    height 2 + 2 DO 124 I 128 * 1+ put 124 I 128 * width + 2 + put LOOP
    height 2 + 128 * 1+ at line ;

: start ( -- )
    MS@ 65535 AND seed !
    height 2/ 128 * 8 + DUP head ! tail !
    1 way ! 0 links ! 0 first ! 3 grow !
    field feed ;

: pull ( -- )                                   \ the tail follows
    32 tail @ put
    tail @ first @ way@ move tail !
    1 first +! -1 links +! ;

: eat ( -- )
    links @ grow @ + longest 3 - < IF 3 grow +! THEN
    feed ;

: step ( -- flag )                              \ 0: the end
    grow @ IF -1 grow +! ELSE pull THEN
    head @ way @ move
    DUP wall? OVER snake? OR IF DROP 0 EXIT THEN
    111 head @ put
    way @ first @ links @ + way!
    1 links +!
    DUP head !
    64 OVER put
    food @ = IF eat THEN
    -1 ;

: last ( -- way )        first @ links @ + 1- way@ ;

: turn ( way -- )                               \ not back, also with two keys in one step
    links @ IF DUP last XOR 2 = IF DROP EXIT THEN THEN
    way ! ;

: press ( key -- flag )                         \ -1: leave. An arrow is \e [ and A B C D
    DUP 119 = OVER 65 = OR IF 0 turn THEN
    DUP 100 = OVER 67 = OR IF 1 turn THEN
    DUP 115 = OVER 66 = OR IF 2 turn THEN
    DUP 97 = OVER 68 = OR IF 3 turn THEN
    113 = ;

: wait ( -- flag )                              \ time of one step, -1: leave
    MS@ 120 links @ 2 RSHIFT - +
    BEGIN
        KEY? IF KEY press IF DROP -1 EXIT THEN THEN
        MS@ OVER - 0 < 0=
    UNTIL
    DROP 0 ;

: play ( -- )
    BEGIN
        wait IF EXIT THEN
        step 0=
    UNTIL ;

: snake ( -- )
    start play
    height 2 + 128 * 3 + at ."  length " links @ 1+ . ." \e[?25h" cr ;
