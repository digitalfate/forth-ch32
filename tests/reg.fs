\ reg.fs - a unit with a register, see check.sh

: count ( -- )      4 MY + DUP @ 1+ SWAP ! ;    \ a task in the same RAM
: get ( -- x )      MY @ ;
: set ( x -- )      DUP 1000 = IF 0 / THEN MY ! ;
