\ A temporary buffer inside a word: 16 leds WS2812, 3 bytes each (G R B)
\ ./vm -e ws-demo prints 3040 232 3040
: ws-demo ( -- )
    UNUSED .
    HERE 48 ALLOT                       \ ( buf )
    16 0 DO
        I OVER I 3 * + C!               \ G = number of the led
        0 OVER I 3 * + 1 + C!           \ R = 0
        7 OVER I 3 * + 2 + C!           \ B = 7
    LOOP
    0 48 0 DO OVER I + C@ + LOOP .      \ sum of all bytes: 232
    DROP -48 ALLOT                      \ the buffer is free again
    UNUSED . ;
