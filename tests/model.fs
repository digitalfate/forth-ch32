\ model.fs - a model of a real device, to see how many pages of the cache it needs: cache.sh.
\ 12 leds WS2812, a board on I2C with CH32V003, control and registers for Modbus.
\ The exchange itself will be in C, here it is only a stub. RAM is taken by [83,1]model
NEW_UNIT [80,1]
12 CONSTANT leds
64 CONSTANT buf
244 CONSTANT phase
248 CONSTANT mode
252 CONSTANT bright
CREATE gamma 0 , 1 , 3 , 8 , 16 , 29 , 46 , 68 , 95 , 128 , 166 , 210 , 255 ,
: led ( n -- addr ) 3 * buf + ;
: rgb! ( r g b n -- ) led DUP >R 2 + C! R@ C! R> 1 + C! ;
: scale ( c -- c2 ) bright @ * 255 / ;
: curve ( c -- c2 ) 20 / 12 min 4 * gamma + @ ;
: wheel1 ( h -- r g b ) 3 * 255 OVER - SWAP 0 ;
: wheel2 ( h -- r g b ) 85 - 3 * 0 SWAP 255 OVER - SWAP ;
: wheel3 ( h -- r g b ) 170 - 3 * DUP 255 SWAP - 0 SWAP ;
: wheel ( h -- r g b ) 255 AND DUP 85 < IF wheel1 EXIT THEN DUP 170 < IF wheel2 ELSE wheel3 THEN ;
: dim ( r g b -- r g b ) scale ROT scale ROT scale ROT ;
: rainbow ( -- ) leds 0 DO I 4 * phase @ + wheel dim I rgb! LOOP ;
: chase ( -- ) leds 0 DO I phase @ 8 / leds MOD = IF 255 128 0 ELSE 0 0 8 THEN dim I rgb! LOOP ;
: triangle ( -- n ) phase @ 255 AND DUP 127 > IF 255 SWAP - THEN 2* ;
: breath ( -- ) triangle curve leds 0 DO DUP DUP 2/ OVER 4 / I rgb! LOOP DROP ;
: fade ( -- ) leds 3 * 0 DO buf I + DUP C@ 7 * 8 / SWAP C! LOOP ;
: spark ( -- ) 255 255 255 phase @ 7 * 13 + leds MOD rgb! ;
: power ( -- mA ) 0 leds 3 * 0 DO buf I + C@ + LOOP 20 * 255 / ;
: limit ( -- ) power 1500 > IF bright @ 10 - 16 max ELSE bright @ 1 + 200 min THEN bright ! ;
: effect ( n -- )
DUP 0= IF DROP rainbow EXIT THEN
DUP 1 = IF DROP chase EXIT THEN
2 = IF breath ELSE fade spark THEN ;
: next-mode ( -- ) mode @ 1 + 3 AND mode ! ;
: send ( -- ) buf C@ DROP ;
: init ( -- ) 200 bright ! 0 phase ! 0 mode ! ;
: main ( -- ) phase @ 3 + phase ! mode @ effect limit send ;
NEW_UNIT [81,1]
256 CONSTANT regs
264 CONSTANT keys
268 CONSTANT old
272 CONSTANT enc
276 CONSTANT temp
280 CONSTANT adc
284 CONSTANT errors
288 CONSTANT seed
: noise ( -- c ) seed @ 1103515245 * 12345 + DUP seed ! 16 RSHIFT 255 AND ;
: start ( addr -- f ) 48 = ;
: read-byte ( reg -- c ) DROP noise ;
: crc8 ( crc c -- crc ) XOR 8 0 DO DUP 128 AND IF 2* 7 XOR ELSE 2* THEN LOOP 255 AND ;
: poll ( -- f )
48 start 0= IF errors @ 1 + errors ! 0 EXIT THEN
0 8 0 DO I read-byte DUP regs I + C! crc8 LOOP DROP -1 ;
: word@ ( n -- x ) regs + DUP C@ 8 LSHIFT SWAP 1 + C@ OR ;
: debounce ( k -- ) DUP old @ AND keys ! old ! ;
: turn ( c -- n ) 3 AND DUP 1 = IF DROP 1 EXIT THEN 2 = IF -1 ELSE 0 THEN ;
: encoder ( c -- ) turn enc @ + 0 max 100 min enc ! ;
: filter ( x addr -- ) DUP @ 7 * ROT + 8 / SWAP ! ;
: celsius ( raw -- t ) 165 * 65536 / 40 - 10 * ;
: decode ( -- )
regs C@ debounce regs 1 + C@ encoder 2 word@ celsius temp filter 4 word@ adc filter ;
: init ( -- ) regs 32 0 fill 1 seed ! ;
: main ( -- ) poll IF decode THEN ;
NEW_UNIT [82,1]
292 CONSTANT relay
296 CONSTANT fan
300 CONSTANT integral
304 CONSTANT alarm
308 CONSTANT count
: keys@ 264 @ ;
: enc@ 272 @ ;
: temp@ 276 @ ;
: adc@ 280 @ ;
: errors@ 284 @ ;
: reg ( n -- addr ) 4 * 320 + ;
: clamp ( x low high -- y ) ROT min max ;
: hyst ( x low high addr -- )
>R ROT DUP ROT > IF DROP DROP 1 R> ! EXIT THEN
> IF 0 R> ! ELSE R> DROP THEN ;
: heat ( -- ) temp@ 250 500 relay hyst ;
: sum ( e -- ) integral @ + -2000 2000 clamp integral ! ;
: cool ( -- ) 400 temp@ - DUP sum 3 * integral @ 8 / + 0 255 clamp fan ! ;
: alarms ( -- )
0 temp@ 800 > IF 1 OR THEN adc@ 60000 > IF 2 OR THEN errors@ 5 > IF 4 OR THEN alarm ! ;
: every ( n -- f ) count @ SWAP MOD 0= ;
: select ( -- ) keys@ 1 AND IF [80,1]next-mode EXECUTE THEN ;
: light ( -- ) enc@ 2* 16 + [80,1]bright EXECUTE ! ;
: publish1 ( -- ) temp@ 0 reg ! adc@ 1 reg ! keys@ 2 reg ! enc@ 3 reg ! ;
: publish2 ( -- ) relay @ 4 reg ! fan @ 5 reg ! alarm @ 6 reg ! count @ 7 reg ! errors@ 8 reg ! ;
: commands ( -- ) 10 reg @ DUP IF 3 AND [80,1]mode EXECUTE ! 0 10 reg ! ELSE DROP THEN ;
: init ( -- ) 292 92 0 fill ;
: main ( -- )
count @ 1 + count ! heat cool alarms
50 every IF select THEN 10 every IF light THEN
commands publish1 publish2 ;
NEW_UNIT [83,1]
: init ( -- ) [80,1]init EXECUTE [81,1]init EXECUTE [82,1]init EXECUTE ;
: round ( -- ) [81,1]main EXECUTE [82,1]main EXECUTE [80,1]main EXECUTE ;
: result ( -- n ) 0 80 0 DO I 4 * 64 + @ OVER 5 LSHIFT XOR + LOOP ;
: model ( -- ) 512 ALLOT init 1000 0 DO round LOOP result . ;
