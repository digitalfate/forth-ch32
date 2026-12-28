\ clean.fs - takes back the space of deleted words. Unit [1,1]:
\   ./ffc -u 1,1 -f image.bin lib/clean.fs
\   [1,1]clean execute
\
\ Tokens never change: a sector is written again without the dead words, the others
\ stay at their places. So nobody has to be relinked and this code can clean itself.
\ Every sector goes through REWRITE ... REWRITE-WORDS: it survives a power loss, and if a
\ wrong read would lose a word, there is an error and the old sector stays.
\ After an interruption the dictionary may hold some words twice, the next clean fixes it.

\ Cells in the free RAM after HERE:
\ 0 directory entry of DICT.SYS     6 buffer
\ 1 live words of the page          7 dictionary: entries written
\ 2 dead words of the page          8 dictionary: next entry to read
\ 3 new content of the sector       9 dictionary: sector being written
\ 4 entry bits of the page         10 dictionary: sectors before
\ 5 sectors written
: v ( n -- addr )           4 * HERE + 3 + -4 AND ;

: be16 ( addr -- n )        DUP C@ 8 LSHIFT SWAP 1 + C@ OR ;
: be32 ( addr -- n )        DUP be16 16 LSHIFT SWAP 2 + be16 OR ;
: be32! ( n addr -- )
    4 0 DO OVER 24 I 8 * - RSHIFT OVER I + C! LOOP DROP DROP ;
: super ( offset -- n )     0x80000100 + be32 ;     \ a field of the superblock
: win ( sector -- addr )    4096 * 0x80000000 + ;
: finish ( -- )             REWRITE-WORDS 5 v @ 1 + 5 v ! ;

\ ---- Dictionary: reading ----

: find-dict ( -- )
    0 0 v !
    16 super 64 * 0 DO
        I 64 * 12 super + 0x80000000 +
        DUP 30 + C@ 0x81 AND 0x80 = IF
            DUP be16 1 = IF
                DUP 32 + @ 0x54434944 = IF          \ DICT
                    DUP 36 + @ 0x5359532E = IF      \ .SYS
                        DUP 0 v !
                    THEN
                THEN
            THEN
        THEN
        DROP
    LOOP ;

: dsec ( n -- sector )                              \ 0xFFFF = none
    DUP 13 < IF
        2* 0 v @ + 2 + be16
    ELSE
        13 - 2* 0 v @ 28 + be16
        DUP 0xFFFF = IF SWAP DROP ELSE 0x7FFF AND win + be16 THEN
    THEN ;

: ent ( n -- addr )                                 \ 0 = none
    DUP 64 / dsec
    DUP 0xFFFF = IF DROP DROP 0 ELSE win SWAP 64 MOD 64 * + THEN ;

: flags ( n -- c )          ent DUP IF 6 + C@ ELSE DROP 255 THEN ;
: used? ( n -- f )          flags 1 AND 0= ;
: act? ( n -- f )           flags 0x81 AND 0x80 = ;
: token ( n -- token )      ent be16 ;

\ ---- Token storage ----

: bits ( page -- n )        4 * 8 super + 0x80000000 + be32 ;
: code ( page -- addr )     256 * 4 super + 0x80000000 + ;

: live ( page -- )                                  \ cell 1 = its live words
    0 1 v !
    0 BEGIN DUP used? WHILE                         \ ( page n )
        DUP act? IF
            2DUP token                              \ ( page n page token )
            DUP 0x8000 AND IF
                DUP 0x7FFF AND 32 / ROT = IF
                    31 AND 1 SWAP LSHIFT 1 v @ OR 1 v !
                ELSE DROP THEN
            ELSE DROP DROP THEN
        THEN
        1 +
    REPEAT
    DROP DROP ;

: dead ( page -- n )        DUP bits INVERT SWAP live 1 v @ INVERT AND ;

: page-dirty? ( page -- f )                         \ is there code of dead words?
    DUP dead 2 v !
    0 32 0 DO
        2 v @ I RSHIFT 1 AND IF OVER code I 8 * + C@ 255 = 0= OR THEN
    LOOP
    SWAP DROP ;

: dirty? ( page -- f )                              \ the same for 16 pages
    0 SWAP DUP 16 + SWAP DO
        I IF I bits INVERT IF I page-dirty? OR THEN THEN
    LOOP ;

: keep ( page -- )                                  \ copies its live words, page 0 as a whole
    DUP IF DUP live DUP bits ELSE -1 THEN 4 v !
    DUP 0= SWAP code DUP 4095 AND 3 v @ + ROT       \ ( from to keep? )
    32 0 DO
        4 v @ I RSHIFT 1 AND 0= IF DROP 1 v @ I RSHIFT 1 AND THEN
        DUP IF
            ROT ROT 2DUP I 8 * + SWAP I 8 * + SWAP 8 PROGRAM ROT
        THEN
    LOOP
    DROP DROP DROP ;

: clean-code ( -- )
    1024 0 DO
        I dirty? IF
            I code 0x7FFFFFFF AND 4096 / REWRITE 3 v !
            I 16 + I DO I keep LOOP
            finish
        THEN
    16 +LOOP ;

: bits-dirty? ( -- f )
    0 1024 1 DO I bits INVERT IF I dead OR THEN LOOP ;

: new-bits ( page -- n )    DUP IF live 1 v @ INVERT ELSE bits THEN ;

: clean-bits ( -- )
    bits-dirty? IF
        8 super 4096 / REWRITE 3 v !
        1024 0 DO
            I bits INVERT IF
                I new-bits 6 v be32!
                6 v 3 v @ I 4 * + 4 PROGRAM
            THEN
        LOOP
        finish
    THEN ;

\ ---- Dictionary: packing ----
\ An entry only moves to the beginning, so a sector is overwritten when all its
\ live entries are already copied.

: out ( n -- addr )                                 \ entry of the new dictionary
    DUP 64 / 9 v @ = IF 64 MOD 64 * 3 v @ + ELSE ent THEN ;

: copied? ( token -- f )
    0 BEGIN DUP 7 v @ < WHILE
        2DUP out be16 = IF DROP DROP -1 EXIT THEN
        1 +
    REPEAT
    DROP DROP 0 ;

: next ( -- n )                                     \ next live entry, -1 = no more
    BEGIN 8 v @ DUP used? WHILE
        DUP 1 + 8 v !
        DUP act? IF DUP token copied? 0= IF EXIT THEN THEN
        DROP
    REPEAT
    DROP -1 ;

: garbage? ( -- f )
    0 7 v ! -1 9 v !
    BEGIN 7 v @ used? WHILE
        7 v @ act? 0= IF -1 EXIT THEN
        7 v @ token copied? IF -1 EXIT THEN
        7 v @ 1 + 7 v !
    REPEAT
    0 ;

: fill ( sector -- )                                \ of the dictionary: 0, 1, 2 ...
    DUP 9 v ! dsec REWRITE 3 v !
    BEGIN 7 v @ 64 / 9 v @ = WHILE
        next DUP -1 = IF DROP EXIT THEN
        ent 7 v @ out 64 PROGRAM
        7 v @ 1 + 7 v !
    REPEAT ;

\ A free entry is the end of the dictionary. While there are old sectors after this
\ one, its rest is filled with deleted entries
: pad ( -- )
    0x7E 6 v C!
    7 v @ BEGIN DUP 64 / 9 v @ = WHILE
        6 v OVER out 6 + 1 PROGRAM
        1 +
    REPEAT
    DROP ;

: sectors ( -- n )          0 BEGIN DUP 64 * used? WHILE 1 + REPEAT ;

: pack ( -- last )
    0 7 v ! 0 8 v !
    0 BEGIN
        DUP fill
        7 v @ OVER 1 + 64 * <                       \ ( sector last? )
        DUP IF OVER 1 + 10 v @ < IF pad THEN THEN
        finish
        DUP 0= IF SWAP 1 + SWAP THEN
    UNTIL ;

: cut ( last -- )                                   \ erases the sectors after it
    10 v @ BEGIN 1 - 2DUP < WHILE DUP dsec REWRITE DROP finish REPEAT DROP
    DUP 64 * DUP 7 v ! 8 v !                        \ and drops what pad has added
    fill finish ;

: clean-dict ( -- )
    garbage? IF
        sectors 10 v !
        pack DUP 1 + 10 v @ < IF cut ELSE DROP THEN
    THEN ;

: old-image? ( -- f )                               \ 14 direct sectors in DICT.SYS
    0 v @ 28 + be16 0x8000 AND 0= ;

: clean ( -- )
    UNUSED 64 < IF ." clean: 64 bytes of RAM wanted " EXIT THEN
    0 5 v !
    find-dict
    0 v @ 0= IF ." clean: no DICT.SYS " EXIT THEN
    old-image? IF ." clean: old image, use ffc -c " EXIT THEN
    clean-code clean-bits clean-dict
    ." sectors written: " 5 v @ . ;
