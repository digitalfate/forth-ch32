\ Unit [10,1], version 1. This comment has : uval 99 ; in it
: uval ( -- n ) 1 ;
: uold 5 ;
7 CONSTANT useven
: utext ( -- )
    ." a ; b "        \ a quoted semicolon
    uval . ;
