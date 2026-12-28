\ CREATE / DOES> test: ./vm -i < tests/create.fs
UNIT [*,*]
: const CREATE , DOES> @ ;
42 const answer
answer .                          \ 42
: use answer 1 + ; use .          \ 43
CREATE tbl 10 , 20 , -1 ,
tbl @ . tbl 4 + @ . tbl 8 + @ .   \ 10 20 -1
: after 7 ; after . tbl 8 + @ .    \ 7 -1
: pair CREATE SWAP , , DOES> DUP @ SWAP 4 + @ ;
100 5 pair leda
leda . .                          \ 5 100
tbl C@ .                          \ 10
: sq DUP * ;
: mksq CREATE , DOES> @ sq ;      \ tail call after DOES>
5 mksq five five .                \ 25
: mkconst const ;                 \ tail call of a word with CREATE
77 mkconst lucky lucky .          \ 77
.s                                \ <0>
