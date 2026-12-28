\ i2c.fs - chips on I2C: SDA is PC1, SCL is PC2, both with 4.7 kOhm to 3.3 V.
\ ./ffc -u 31,1 -f img.bin examples/i2c.fs, then a package, see README, and in the console:
\   [31,1]scan execute              addresses of all the chips
\   0x0F 0x18 [31,1]reg@ execute .  one register of the chip with the address 0x18

: digit ( n -- )        DUP 9 > IF 7 + THEN 48 + EMIT ;
: .hex ( n -- )         DUP 4 RSHIFT 15 AND digit 15 AND digit space ;

\ 0 = ok, 1 = no such chip or it refused a byte, 2 = a wire is held low or has no resistor
: ok? ( n -- )
    DUP 0= IF DROP EXIT THEN
    1 = IF ." I2C: no answer" ELSE ." I2C: a wire is low" THEN
    ABORT ;

\ The bytes go through the free RAM at HERE
: reg@ ( reg chip -- x )    >R HERE C! HERE 1 1 R> I2C ok? HERE C@ ;
: reg! ( x reg chip -- )    >R HERE C! HERE 1+ C! HERE 2 0 R> I2C ok? ;

: scan ( -- )                                   \ the other addresses are not for chips
    120 8 DO
        HERE 0 0 I I2C
        DUP 2 = IF ok? THEN
        0= IF I .hex THEN
    LOOP cr ;
