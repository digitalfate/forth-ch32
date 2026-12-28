\ HERE ALLOT UNUSED test: ./vm -i < tests/allot.fs
UNIT [*,*]
HERE . UNUSED .                   \ 32 3040
100 ALLOT HERE . UNUSED .         \ 132 2940
-100 ALLOT HERE . UNUSED .        \ 32 3040
-1 ALLOT                          \ error: nothing to give back
6000 ALLOT                        \ error: too much
HERE .                            \ 32
: leak 48 ALLOT 1 0 / ;
leak                              \ error: division, the buffer is given back
HERE .                            \ 32
HERE CONSTANT buf 48 ALLOT
7 buf C! buf C@ .                 \ 7
leak                              \ error: division, buf stays
HERE . buf C@ .                   \ 80 7
-48 ALLOT HERE .                  \ 32
: deep UNUSED ALLOT 1 >R R> DROP ;
deep                              \ error: UP STACK OVERFLOW
HERE .                            \ 32
ws-demo                           \ 3040 232 3040
.s                                \ <0>
help allot
