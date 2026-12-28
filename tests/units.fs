\ Units in the REPL. Needs t0.fs, u4.fs and version 2 of the unit [10,1]
outer                             \ 12
: early 1 ;                       \ error: choose a unit first
unit
UNIT [20,1]                       \ error: there is no unit [20,1]
UNIT [20,x]                       \ error: a unit is written as [10,1]
\ error: NEW_UNIT needs a unit
NEW_UNIT
NEW_UNIT [0,1]                    \ error: cannot be a unit
NEW_UNIT [10,1]                   \ error: already exists
NEW_UNIT 20,1
unit
: const create , does> @ ;
42 const answer
answer .                          \ 42
: main answer 1 + . ;
main                              \ 43
: outer 7 ;                       \ the same name as in [*,*]
outer .                           \ 7
: outer 8 ;                       \ error: word already exists
usum                              \ error: there is [10,1]usum
: bad usum ;                      \ error: there is [10,1]usum
[10,1]usum execute .              \ 12
: far [10,1]usum execute . ;
far                               \ 12
[10,1]nosuch                      \ error: [10,1]nosuch ?
[10,x]usum                        \ error: a word of a unit is written as [10,1]name
: [20,1]x ;                       \ error: invalid word name
: late [20,1]nosuch execute ;
late                              \ error: no such word
words
see [10,1]usum
see far
help [20,1]main
help new_unit
create tail 5 ,
UNIT [*,*]
[20,1]tail execute @ .            \ 5
main                              \ error: there is [20,1]main
outer                             \ 12
[20,1]outer execute .             \ 7
: main 5 . ;                      \ the same name in another unit
main                              \ 5
[20,1]main execute                \ 43
UNIT [20,1]
main                              \ 43
.s                                \ <0>
