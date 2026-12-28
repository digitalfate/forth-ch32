\ ram.fs - how much RAM the words really took. Unit [1,4], it is not in the image of make:
\   ./ffc -u 1,4 -f image.bin lib/ram.fs
\   ram                 peaks since the start of the VM, with the tasks from INIT.SYS
\   ram-fill name ram   only the word name
\
\ The VM fills all free RAM with 0xA5A5A5A5 at the start, RAM-FILL does it again. A cell with
\ another value was in use. Memory from ALLOT without a write is not seen. This word takes a few
\ cells of both stacks itself, so it does not use DO and >R.
\ The numbers are the offsets from vm_src/vm.h: 28 and 5116 are the cells before the areas,
\ 3068 and 5884 - their last cells.

: free? ( addr -- f )       @ 0xA5A5A5A5 = ;

\ Both go down from addr, not below bottom, and stop at a cell of the other kind
: skip-used ( bottom addr -- bottom addr2 )
    BEGIN 2DUP < IF DUP free? 0= ELSE 0 THEN WHILE 4 - REPEAT ;
: skip-free ( bottom addr -- bottom addr2 )
    BEGIN 2DUP < IF DUP free? ELSE 0 THEN WHILE 4 - REPEAT ;

\ Bytes taken from the top and from the bottom of an area, there are free cells between them
: peaks ( bottom top -- high low )
    2DUP skip-used 2DUP skip-free                   \ ( bottom top bottom a bottom b )
    SWAP DROP ROT DROP                              \ ( bottom top a b )
    ROT ROT -                                       \ ( bottom b high )
    ROT ROT SWAP - ;

: .free ( high low size -- )
    ROT ROT + - ." never used " . 10 EMIT ;

: ram ( -- )
    10 EMIT
    28 3068 peaks
    ." ALLOT: now " HERE 32 - . ." peak " DUP . ." loops and >R: peak " OVER .
    3040 .free
    5116 5884 peaks
    ." data: peak " DUP . ." returns: peak " OVER .
    768 .free ;
