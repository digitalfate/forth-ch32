\ leds.fs - a ring of 12 leds WS2812 at the pin PC3 shows what a program does. The leds keep the
\ last colors when it hangs. One picture takes less than a millisecond
\ ./ffc -u 30,2 -f img.bin examples/leds.fs, then a package, see README
\ 3 [30,2]step execute     the leds 0..3 are green

: leds ( -- buf )       HERE 36 ALLOT DUP 36 0 fill ;
: show ( buf -- )       36 WS2812 -36 ALLOT ;
: limit ( n -- 0..11 )  DUP 0 < IF DROP 0 THEN DUP 11 > IF DROP 11 THEN ;

: step ( n -- )                         \ the leds 0..n are green
    limit 1 + leds SWAP                 \ ( buf n+1 )
    0 DO 12 OVER I 3 * + C! LOOP
    show ;

: fail ( n -- )                         \ only the led n, red
    limit 3 * 1 + leds                  \ ( offset buf )
    SWAP OVER + 12 SWAP C!
    show ;

: binary ( x -- )                       \ 12 bits in blue, the led 0 is the bit 0
    leds
    12 0 DO
        OVER I RSHIFT 1 AND IF 12 OVER I 3 * + 2 + C! THEN
    LOOP
    show DROP ;

\ One led of any color, the others stay. The buffer from leds is yours until -36 ALLOT
: led! ( g r b n buf -- )
    DUP >R SWAP 3 * +                   \ ( g r b addr )
    SWAP OVER 2 + C!
    SWAP OVER 1 + C!
    C!
    R> 36 WS2812 ;
