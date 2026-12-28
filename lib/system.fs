\ system.fs - words of token page 0. They are visible in every unit, a call takes 1 byte.
\ Compiled by ffc -S into a new image only, see Makefile: all of them must be in this file.
\ The page has 32 slots of 8 bytes, 25 are taken.

: cr ( -- )                     10 emit ;
: space ( -- )                  32 emit ;

: 1+ ( n -- n+1 )               1 + ;
: 1- ( n -- n-1 )               1 - ;
: negate ( n -- -n )            0 swap - ;
: 0< ( n -- f )                 0 < ;
: <> ( a b -- f )               = 0= ;
: abs ( n -- u )                dup 0< if negate then ;
: min ( a b -- n )              2dup > if swap then drop ;
: max ( a b -- n )              2dup < if swap then drop ;

: nip ( a b -- b )              swap drop ;
: tuck ( a b -- b a b )         swap over ;
: ?dup ( n -- n n | 0 )         dup if dup then ;
: 2drop ( a b -- )              drop drop ;

: +! ( n addr -- )              dup @ rot + swap ! ;

: spaces ( n -- )
    begin dup 0> while space 1- repeat drop ;

: type ( addr len -- )
    begin dup while over c@ emit 1- swap 1+ swap repeat 2drop ;

: fill ( addr len char -- )
    swap begin dup while
        1- >r 2dup swap c! swap 1+ swap r>
    repeat 2drop drop ;

: cmove ( from to len -- )
    begin dup while
        1- >r over c@ over c! 1+ swap 1+ swap r>
    repeat 2drop drop ;
