\ garland.fs - lights on a ring of 12 leds WS2812 at the pin PC3. The brightness is up to 15 of 255
\ ./ffc -u 30,1 -f img.bin examples/garland.fs, then a package, see README
\ [30,1]dots execute      a white dot runs 5 times around, a test of the ring
\ [30,1]garland execute   until a key

: pause ( ms -- )       MS@ BEGIN 2DUP MS@ SWAP - > 0= UNTIL 2drop ;
: put ( g r b addr -- ) >R R@ 2 + C! R@ 1 + C! R> C! ;

: off ( -- )
    HERE 36 ALLOT
    DUP 36 0 fill
    36 WS2812 -36 ALLOT ;

: dot ( n -- )
    HERE 36 ALLOT                       \ ( n buf )
    DUP 36 0 fill
    SWAP 3 * OVER + >R 12 12 12 R> put
    36 WS2812 -36 ALLOT ;

: dots ( -- )           60 0 DO I 12 MOD dot 80 pause LOOP off ;

\ A led is green for a second, then it flashes up and goes out in one of three colors
: level ( phase -- 0..15 )
    DUP 31 > IF DROP 0 EXIT THEN
    DUP 15 > IF 31 SWAP - THEN ;

: color ( level n -- g r b )
    3 MOD
    DUP 0= IF DROP 0 SWAP 0 EXIT THEN   \ red
    1 = IF DUP 2/ SWAP 0 EXIT THEN      \ yellow
    0 0 ROT ;                           \ blue

: led ( addr i -- )
    SWAP >R
    37 * MS@ 5 RSHIFT +                 \ ( time ), each led has its own
    DUP 63 AND level                    \ ( time level )
    DUP 0= IF 2drop 2 0 0 ELSE SWAP 6 RSHIFT color THEN
    R> put ;

: frame ( -- )
    HERE 36 ALLOT
    12 0 DO DUP I 3 * + I led LOOP
    36 WS2812 -36 ALLOT ;

: garland ( -- )        BEGIN frame 20 pause KEY? UNTIL KEY DROP off ;
