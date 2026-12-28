\ install.fs - puts a package made by ffs -p into its unit. Unit [1,2]:
\   ./ffc -u 1,2 -f image.bin lib/install.fs
\   fcl load v003.pkg 40,1 sends the package as [40,1]app.pkg, then: 40 1 [1,2]install execute
\
\ The unit has one .pkg file, its format is in ffs_src/package.c, words.bin is described in
\ ffc_src/package.c. First everything is checked: the package, its version, what it needs. Then
\ the files are written, the new words replace all words of the unit, the lines of install.sys
\ run. At the end finish writes package.sys with the new version and deletes the package.
\ So a package that is still in the unit is not installed completely: install it once more.
\ The words of system.fs are used here.

\ Cells in the free RAM after HERE:
\ 0 directory entry of the file      8 not 0: an older version is not refused
\ 1 position in it                   9 position of words.bin, 0 = none
\ 2 end of the text                  10 is there install.sys?
\ 4 checksum                         11 number of files
\ 5 unit                             16 dictionary entry, 64 bytes
\ 6 number of words                  32 code of the word or name of the file, 256 bytes
\ 7 version of the package           96 tokens of the words, 2 bytes each
: v ( n -- addr )           4 * HERE + 3 + -4 AND ;
: entry ( -- addr )         16 v ;
: code ( -- addr )          32 v ;
: tok ( n -- addr )         2* 96 v + ;

: be16 ( addr -- n )        DUP C@ 8 LSHIFT SWAP 1+ C@ OR ;
: be32 ( addr -- n )        DUP be16 16 LSHIFT SWAP 2 + be16 OR ;
: be16! ( n addr -- )       OVER 8 RSHIFT OVER C! 1+ C! ;
: super ( offset -- n )     0x80000100 + be32 ;     \ a field of the superblock

\ ---- The directory ----

: entries ( -- n )          16 super 64 * ;
: nth ( n -- entry )        64 * 12 super + 0x80000000 + ;
: live? ( entry uic -- f )                          \ is it a file of the unit?
    OVER 30 + C@ 0x81 AND 0x80 = IF SWAP be16 = ELSE 2drop 0 THEN ;
: pkg? ( entry -- f )                               \ does its name end with .pkg?
    DUP 31 + C@ + 28 + be32 0x20202020 OR 0x2E706B67 = ;
: sys? ( entry -- f )                               \ is it package.sys?
    DUP 31 + C@ 11 = OVER 32 + be32 0x7061636B = AND
    SWAP 39 + be32 0x2E737973 = AND ;

: find-pkg ( -- n )                                 \ how many of them has the unit?
    0 entries 0 DO
        I nth DUP 5 v @ live? IF
            DUP pkg? IF DUP 0 v ! SWAP 1+ SWAP THEN
        THEN DROP
    LOOP ;

: find-sys ( uic -- entry | 0 )
    entries 0 DO
        I nth 2DUP SWAP live? IF
            DUP sys? IF nip UNLOOP EXIT THEN
        THEN DROP
    LOOP DROP 0 ;

\ ---- The file ----

: at ( position -- addr | 0 )                       \ where this byte is in the flash
    DUP 12 RSHIFT                                   \ ( position sector )
    DUP 13 > IF 2drop 0 EXIT THEN
    2* 0 v @ + 2 + be16
    DUP 0xFFFF = IF 2drop 0 EXIT THEN
    12 LSHIFT SWAP 4095 AND + 0x80000000 + ;

: byte ( -- n )                                     \ next byte, 255 after the end
    1 v @ at DUP IF C@ ELSE DROP 255 THEN 1 1 v +! ;
: two ( -- n )              byte 8 LSHIFT byte OR ;
: four ( -- n )             two 16 LSHIFT two OR ;
: text ( n addr -- )                                \ next n bytes to RAM
    SWAP ?dup IF 0 DO byte OVER C! 1+ LOOP THEN DROP ;

: part ( n -- addr m )                              \ next bytes in one sector, m <= n
    1 v @ 4095 AND 4096 SWAP - min
    1 v @ at SWAP DUP 1 v +! ;
: summed ( n -- )                                   \ checksum of n bytes in the cell 4
    5381 4 v !
    BEGIN DUP WHILE
        DUP part DUP >R 4 v @ ROT ROT CHECKSUM 4 v ! R> -
    REPEAT DROP ;
: copied ( n -- )                                   \ n bytes to the new file
    BEGIN DUP WHILE DUP part DUP >R FILE-ADD R> - REPEAT DROP ;

: head ( -- len n )                                 \ name of len bytes to code, n bytes of data follow
    byte DUP code text four ;
: named ( len addr len2 -- f )                      \ is it the name in code?
    ROT OVER = 0= IF 2drop 0 EXIT THEN
    0 DO
        DUP I + C@ code I + C@ = 0= IF DROP UNLOOP 0 EXIT THEN
    LOOP DROP -1 ;
: info? ( len -- f )        S" package.sys" named ;
: words? ( len -- f )       S" words.bin" named ;
: script? ( len -- f )      S" install.sys" named ;

\ ---- Versions: 8 bits, 8 bits, 16 bits ----

: digits ( n -- )                                   \ up to 65535, without a space
    10000 BEGIN 2DUP < OVER 1 > AND WHILE 10 / REPEAT
    BEGIN DUP WHILE
        2DUP / 48 + EMIT SWAP OVER MOD SWAP 10 /
    REPEAT 2drop ;
: .version ( n -- )
    DUP 24 RSHIFT digits 46 EMIT
    DUP 16 RSHIFT 255 AND digits 46 EMIT
    0xFFFF AND digits ;
: .unit ( uic -- )
    91 EMIT DUP 8 RSHIFT digits 44 EMIT 255 AND digits 93 EMIT ;

\ As in cargo: not smaller and the same major number, for 0.x the same minor one too
: fit? ( have need -- f )
    2DUP < IF 2drop 0 EXIT THEN
    DUP 24 RSHIFT IF 24 ELSE 16 THEN
    DUP >R RSHIFT SWAP R> RSHIFT = ;

\ package.sys, ffs has checked its lines
: char ( -- c )             1 v @ 2 v @ < IF byte ELSE 1 1 v +! 255 THEN ;
: skip ( -- c )             BEGIN char DUP 33 < WHILE DROP REPEAT ;
: pass ( -- )               BEGIN char DUP 33 < SWAP 255 = OR UNTIL ;   \ the rest of the word
: back ( -- )               -1 1 v +! ;
: num ( -- n )                                      \ and the character after it
    0 BEGIN char 48 - DUP 10 U< WHILE SWAP 10 * + REPEAT DROP ;
: ver ( -- n )               skip DROP back num 8 LSHIFT num OR 16 LSHIFT num OR ;
: unit ( -- uic )           num 8 LSHIFT num OR ;

: installed ( uic -- n )                            \ version of the unit, 0 = unknown
    find-sys DUP 0= IF EXIT THEN
    0 v @ >R 1 v @ >R 2 v @ >R
    0 v ! 0 1 v ! 4096 2 v !
    pass ver
    R> 2 v ! R> 1 v ! R> 0 v ! ;

: enough? ( uic need -- f )                         \ uic 0 = the VM
    OVER IF OVER installed ELSE VM-VERSION THEN     \ ( uic need have )
    2DUP SWAP fit? IF 2drop DROP -1 EXIT THEN
    ROT ." needs " DUP IF .unit ELSE DROP ." vm" THEN
    space SWAP .version
    DUP IF ." , this is " .version ELSE DROP ." , it is not installed" THEN
    space 0 ;

: needs ( -- f )                                    \ after the word needs
    skip 118 = IF pass 0 ELSE back unit THEN
    ver enough? ;

: versions? ( n -- f )                              \ n = length of package.sys
    1 v @ + 2 v !
    pass ver 7 v !
    BEGIN skip 255 < WHILE
        pass needs 0= IF 0 EXIT THEN
    REPEAT
    5 v @ installed
    DUP 7 v @ > 8 v @ 0= AND IF
        7 v @ .version ."  is older than " .version space 0 EXIT
    THEN DROP -1 ;

\ ---- Checks, nothing is changed yet ----

: page0 ( -- n )                                    \ checksum of page 0 and its entry bits
    5381 4 super 0x80000000 + 256 CHECKSUM
    8 super 0x80000000 + 4 CHECKSUM ;

: whole? ( -- f )                                   \ format, length and checksum
    0 1 v ! four
    DUP 0x504B4732 = 0= IF
        8 RSHIFT 0x504B47 = IF ." another format of packages " ELSE ." it is not a package " THEN
        0 EXIT
    THEN DROP
    four DUP 13 < OVER 57344 > OR IF DROP 0 ELSE
        0 1 v ! 4 - summed four 4 v @ =
    THEN
    DUP 0= IF ." the package is damaged " THEN ;

: look ( -- )                                       \ which of the special files are there
    0 9 v ! 0 10 v !
    8 1 v ! byte DUP 11 v !
    0 DO
        head
        OVER words? IF 1 v @ 9 v ! THEN
        SWAP script? IF -1 10 v ! THEN
        1 v +!
    LOOP ;

: words-fit? ( -- f )
    9 v @ DUP 0= IF 0= EXIT THEN
    2 + 1 v !
    four page0 = 0= IF ." made for other words of page 0 " 0 EXIT THEN
    two DUP 6 v !
    2* 512 + UNUSED > IF ." no RAM " 0 EXIT THEN
    -1 ;

: first ( -- n )            9 1 v ! head nip ;      \ to the data of package.sys

: good? ( -- f )
    whole? 0= IF 0 EXIT THEN
    look
    first versions? 0= IF 0 EXIT THEN
    words-fit? ;

\ ---- Files and words ----

: file ( len n -- )                                 \ its name is in code
    SWAP code SWAP 5 v @ FILE-NEW copied FILE-END ;

: files ( -- )                                      \ package.sys is not among them, see finish
    first 1 v +!
    11 v @ 1- ?dup IF
        0 DO
            head OVER words? IF nip 1 v +! ELSE file THEN
        LOOP
    THEN ;

: one ( n -- )
    tok be16 entry be16!
    entry 7 + 25 255 fill
    byte DUP entry 7 + C! entry 8 + text
    byte DUP 255 = IF DROP ELSE                     \ 255: the same source file
        entry 32 + 32 0 fill
        entry 32 + text
    THEN
    byte 1+ DUP code text                           \ ( length )
    byte ?dup IF
        0 DO byte two tok be16 SWAP code + be16! LOOP
    THEN
    entry code ROT PKG-WORD ;

: replace ( -- )
    9 v @ 8 + 1 v !
    5 v @ PKG-BEGIN
    6 v @ 0 DO byte PKG-TOKEN I tok be16! LOOP
    6 v @ 0 DO I one LOOP
    PKG-END ;

: no-script ( -- )                                  \ of the version before
    S" install.sys" DUP >R 0 DO DUP I + C@ code I + C! LOOP DROP
    code R> 5 v @ FILE-DELETE ;

: only-one? ( -- f )
    find-pkg
    DUP 0= IF ." no .pkg file in the unit " EXIT THEN
    1 = DUP 0= IF ." the unit has more than one .pkg file " THEN ;

\ After the last line of install.sys, its words could change our cells
: finish ( uic -- )
    5 v !
    only-one? 0= IF EXIT THEN
    9 1 v ! head OVER info? 0= IF 2drop EXIT THEN
    1 v @ OVER + 2 v !
    1 v @ pass ver 7 v ! 1 v !
    file
    0 v @ 31 + C@ DUP 0 DO 0 v @ 32 + I + C@ code I + C! LOOP
    code SWAP 5 v @ FILE-DELETE
    5 v @ .unit space 7 v @ .version ."  is installed " ;

: go ( group user forced -- )
    UNUSED 512 < IF 2drop DROP ." no RAM " EXIT THEN
    8 v ! SWAP 8 LSHIFT OR 5 v !
    only-one? 0= IF EXIT THEN
    good? 0= IF EXIT THEN
    files
    10 v @ 0= IF no-script THEN
    5 v @                                           \ replace may delete the words of this file
    9 v @ IF replace THEN
    SCRIPT ;                                        \ its last line is finish

: install ( group user -- )     0 go ;
: force ( group user -- )       -1 go ;             \ an older version may replace the new one
