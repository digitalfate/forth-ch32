\ === SNAKE GAME ===
\ SRAM map:
\ 0x400: dx(0), dy(1), len(2), fx(3), fy(4), dead(5)
\ 0x410: sx[0..63], 0x20000450: sy[0..63]

: main ( -- )
    1 mem c!  0 mem 1 + c!							\ dx=1, dy=0
    3 mem 2 + c!									\ len=3
    10 mem 3 + c!  8 mem 4 + c!						\ food=(10, 8)
    0 mem 5 + c!									\ dead=0
    5 0 sx!  8 0 sy!								\ head=(5, 8)
    4 1 sx!  8 1 sy!
    3 2 sx!  8 2 sy!
    ." \e[2J"										\ clear screen
    begin
        draw
        input
        step
        mem 5 + c@
    until
    ." GAME OVER!\n" ;

: mem 0x400 ;

\ Read / write segment i coordinates:
: sx@ ( i -- x ) mem 16 + + c@ ;
: sy@ ( i -- y ) mem 80 + + c@ ;
: sx! ( x i -- ) mem 16 + + c! ;
: sy! ( y i -- ) mem 80 + + c! ;

\ Signed byte fetch: c@ returns 0..255, convert to -128..127
: sc@ ( addr -- n )
    c@ dup 127 > if 256 - then ;

\ Handle WASD + Q keys:
: input ( -- )
    key
    dup 119 = if   0 mem c!  -1 mem 1 + c! then		\ 'w' -> up
    dup 115 = if   0 mem c!   1 mem 1 + c! then		\ 's' -> down
    dup  97 = if  -1 mem c!   0 mem 1 + c! then		\ 'a' -> left
    dup 100 = if   1 mem c!   0 mem 1 + c! then		\ 'd' -> right
        113 = if   1 mem 5 + c! then ;				\ 'q' -> quit

\ Check if cell (x y) has snake body segment; returns 1 if hit, 0 otherwise:
: hit? ( x y -- flag )
    0 mem 6 + c!									\ hitflag = 0
    mem 2 + c@ 0 do
        over i sx@ = if
            dup i sy@ = if
                1 mem 6 + c!						\ hitflag = 1
            then
        then
    loop
    drop drop mem 6 + c@ ;

\ Helper: single-value range check (0..15 inclusive)
: out-of-range? ( v -- flag )
    dup 0 < swap 15 > or ;

\ Both coordinates within 0..15?
: wall? ( nx ny -- flag )
    out-of-range? swap out-of-range? or ;

\ Move snake, check walls/self/food:
: step ( -- )
    \ 1. Shift tail segments from len-1 down to 1:
    mem 2 + c@ 1 - begin
        dup 0 > while
        dup 1 - sx@ over sx!
        dup 1 - sy@ over sy!
        1 -
    repeat drop

    \ 2. Compute new head (nx ny):
    0 sx@ mem sc@ +									\ nx = sx[0] + dx
    0 sy@ mem 1 + sc@ +								\ ny = sy[0] + dy

    \ 3. Wall collision (x or y outside 0..15):
    over over wall? if
        1 mem 5 + c! drop drop exit
    then

    \ 4. Self collision:
    over over hit? if
        1 mem 5 + c! drop drop exit
    then

    \ 5. Store new head:
    dup 0 sy! over 0 sx!

    \ 6. Food check (nx == fx and ny == fy):
    mem 4 + c@ = swap mem 3 + c@ = and if
        mem 2 + c@ 1 + dup 60 < if mem 2 + c! else drop then
        \ Spawn next food pseudo-randomly using head + len:
        0 sx@ 7 + mem 2 + c@ + 15 and mem 3 + c!
        0 sy@ 5 + mem 2 + c@ + 15 and mem 4 + c!
    then ;

\ Render 16x16 board with ANSI escape sequences:
: draw ( -- )
    ." \e[H+----------------+\n"
    16 0 do
        ." |"
        16 0 do
            i j hit? if
                ." @"
            else
                i mem 3 + c@ = j mem 4 + c@ = and if
                    ." *"
                else
                    ."  "
                then
            then
        loop
        ." |\n"
    loop
    ." +----------------+\n" ;

