\ rtc.fs - the clock DS3231 on I2C, see i2c.fs for the wires. It has a thermometer too.
\ ./ffc -u 31,2 -f img.bin examples/rtc.fs, then a package, see README, and in the console:
\   2026 12 28 5 30 0 [31,2]time-set execute  year month date hour minute second
\   [31,2]now execute                       prints 2026-12-28 05:30:00
\   [31,2]temp execute .                    tenths of a degree

104 CONSTANT chip

: ok? ( n -- )          IF ." the clock does not answer" ABORT THEN ;

\ The bytes go through the free RAM at HERE, the first one is the number of the register
: read ( reg n -- )     SWAP HERE C! HERE 1 ROT chip I2C ok? ;
: write ( n -- )        HERE SWAP 1+ 0 chip I2C ok? ;

\ Two decimal digits in a byte
: bcd ( n -- x )        DUP 10 / 6 * + ;
: .bcd ( x -- )         DUP 4 RSHIFT 48 + EMIT 15 AND 48 + EMIT ;
: put ( n i -- )        SWAP bcd SWAP HERE + C! ;
: part ( i mask -- )    SWAP HERE + C@ AND .bcd ;

\ The day of the week is not used, it is always 1. The last write clears "the clock has stood"
: time-set ( year month date hour minute second -- )
    1 put 2 put 3 put 1 4 put 5 put 6 put 2000 - 7 put
    0 HERE C! 7 write
    15 HERE C! 0 HERE 1+ C! 1 write ;

: now ( -- )
    15 1 read HERE C@ 127 > IF ." the clock has stood, set it" cr EXIT THEN
    0 7 read
    ." 20" 6 255 part 45 EMIT 5 31 part 45 EMIT 4 63 part space
    2 63 part 58 EMIT 1 127 part 58 EMIT 0 127 part cr ;

: temp ( -- x )
    17 2 read
    HERE C@ DUP 127 > IF 256 - THEN 4 * HERE 1+ C@ 6 RSHIFT + 10 * 4 / ;
