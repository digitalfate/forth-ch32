\ Tasks work while these lines are typed
tasks
5 7
.s                                \ <2> 5 7
. .                               \ 7 5
vianame                           \ show
blink:show execute                \ show
my                                \ error: no RAM in this unit
nosuch:show                       \ error: no such unit name
UNIT nosuch                       \ error: no such unit name
UNIT blink
my .                              \ 32
my @ 101 > .                      \ -1, main works
my 4 + @ 1 > .                    \ -1, second works
my 8 + @ .                        \ 0
-4 ALLOT                          \ error: this RAM is of the tasks
16 ALLOT -16 ALLOT here .         \ 52
: twice blink:show execute show ;
twice                             \ show show
: a:b 1 ;                         \ error: invalid word name
: slow
  my @ ;                          \ tasks work here too
slow my @ = .                     \ -1: a word is not interrupted by tasks
ms@ ms@ swap - 1000 > .           \ 0
drop                              \ error: SP STACK UNDERFLOW!
help tasks
help my
unit
tasks
