\ === Comprehensive VM Test (Linear Forth without branches) ===

\ 1. Output helper words (uses EMIT)
: cr		10 emit ;
: space		32 emit ;
: ok		79 emit 75 emit space ;      \ prints "OK "
: fail		69 emit 82 emit 82 emit cr ; \ prints "ERR\n"

\ Helper: prints 'P' (ASCII 80) if top of stack == 0, else prints another char
\ Formula: 80 + (val != 0) -> 80 ('P') on pass, 81 ('Q') on fail
: assert0 ( n -- )
    0= 1 + 80 + emit space ;
