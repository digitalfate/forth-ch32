\ Files, LOAD and FORGET. Tasks from INIT.SYS work at the same time
files
write note.txt                    \ error: choose a unit first
load i40.fs                       \ error: choose a unit first
UNIT blink
cat nosuch.fs                     \ error: no such file
cat i40.fs
cat [41,1]i41.fs
: con show ;
load i40.fs                       \ error: con from the console calls show
forget con
forget twice                      \ it calls show too, see tasks.fs
load i40.fs                       \ 7 new, 7 old; the tasks start again
my @ 100 > .                      \ -1
tasks
write more.fs                     \ a comment is possible here
\ more words
: twice2 show show ;              ( a comment
   of two lines )
: const create , does> @ ;
42 const answer
.
cat more.fs
twice2                            \ error: twice2 ?
load more.fs                      \ 3 new, 0 old
twice2 answer .                   \ show show 42
see twice2
see answer
load i40.fs                       \ error: twice2 from more.fs calls show
load i40.fs more.fs               \ 10 new, 10 old
twice2 answer .                   \ show show 42
load more.fs i40.fs               \ error: show is not known yet, line 2
twice2 answer .                   \ show show 42
write more.fs
: twice2 show show show ;
: answer 43 ;
: broken nosuch ;
.
load more.fs                      \ error: nosuch, line 3
twice2 answer .                   \ show show 42
broken                            \ error: broken ?
write more.fs
: twice2 show show show ;
: open
  1
.
load more.fs                      \ error: ; is missing
write more.fs
: twice2 show show show ;
UNIT [*,*]
.
load more.fs                      \ error: UNIT does not work in a file, line 2
write more.fs
: twice2 show show show ;
: answer 43 ;
.
load more.fs                      \ 2 new, 3 old
twice2 answer .                   \ show show show 43
7 const x                         \ error: const ?
forget show                       \ error: in use
forget main                       \ error: a task
forget nosuch                     \ error: nosuch ?
write gone.fs
: here2 1 ;
.
delete gone.fs
cat gone.fs                       \ error: no such file
delete gone.fs                    \ error: no such file
write [0,1]DICT.SYS               \ error: cannot be changed
delete [0,0]BITMAP.SYS            \ error: cannot be changed
write a.fs b.fs                   \ error: must be the last in the line
write                             \ error
write [0,1]INIT.SYS
blink = [40,1]
once blink:init
run  blink:main 16
.
: load 1 ;                        \ error: reserved
help load
words
files
.s                                \ <0>
