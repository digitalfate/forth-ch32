\ Duplicate names test, needs an image without these words:
\ ./vm -i < tests/dup.fs
UNIT [*,*]
: dup1 1 ;
: dup1 2 ;                        \ error: dup1 already exists
dup1 .                            \ 1
CREATE dup1                       \ error: dup1 already exists
CREATE dup2 5 ,
CREATE dup2 6 ,                   \ error: dup2 already exists
dup2 @ .                          \ 5
CREATE dup3 7 , : dup3 8 ;        \ error: dup3 already exists
dup3 @ .                          \ 7
: Swap 9 ;                        \ error: Swap is a primitive
1 2 SWAP . .                      \ 1 2
