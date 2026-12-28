\ clean.fs in the REPL while the tasks work
UNIT blink
[1,1]clean execute
twice2 answer .                   \ show show show 43
tasks
load i40.fs more.fs               \ 9 new, 9 old
twice2 answer .                   \ show show show 43
[1,1]clean execute
twice2 answer .                   \ show show show 43
my @ 100 > .                      \ -1, main works
: small 1 ;                       \ goes to a gap
small .                           \ 1
see twice2
66 REWRITE                        \ error: the directory
0 REWRITE                         \ error: no words there
here 0x80002000 1 PROGRAM         \ error: REWRITE first
REWRITE-END                       \ error: REWRITE first
2 REWRITE 4096 + here swap 1 PROGRAM    \ error: not in the sector
REWRITE-END                       \ error: REWRITE first, the error has cancelled it
2 REWRITE drop REWRITE-WORDS      \ error: the live words are not there
1 REWRITE drop REWRITE-WORDS      \ error: their bits are not there
: later 2 ;
later . small .                   \ 2 1
[1,1]clean execute
later . small . twice2            \ 2 1 show show show
write bad.fs
2 REWRITE
.
load bad.fs                       \ error: REWRITE does not work in a file
help REWRITE
.s                                \ <0>
