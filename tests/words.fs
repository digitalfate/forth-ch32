\ WORDS, SEE, HELP, DEBUG test. Needs t0.fs and t6.fs in the image
UNIT [*,*]
words
see nest
: hello ." Hi\n" 300 -5 70000 drop drop drop 3 0 do i . loop ;
see hello
CREATE tbl 10 , -1 , 1000000 ,
see tbl
: const CREATE , DOES> @ ;
42 const answer
see answer
see dup
see nosuchword                    \ error: nosuchword ?
help
help 2dup
help +loop
help tbl
help lit
help nosuchword                   \ error: nosuchword ?
: words 1 ;                       \ error: words is reserved
debug
: bad drop drop ;
bad                               \ error: SP STACK UNDERFLOW!
: many begin 1 >r 0 until ;
many                              \ error: UP STACK OVERFLOW!
debug off
1 2 + .                           \ 3
bad                               \ error: SP STACK UNDERFLOW!, found after the word
.s                                \ <0>
debug maybe                       \ error: use DEBUG ON or DEBUG OFF
debug on
hello                             \ Hi 0 1 2
answer .                          \ 42
