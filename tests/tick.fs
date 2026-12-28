\ ' and ['] give tokens of words. Commands of [1,*] have short names
NEW_UNIT [73,1]
: red ." red " ;
: green ." green " ;
: lamp ( flag -- ) IF ['] red ELSE ['] green THEN EXECUTE ;
1 lamp 0 lamp
: times ( xt n -- ) 0 DO DUP EXECUTE LOOP DROP ;
' red 3 times
: test ['] red 2 times ;
test
\ the token before the end of a word is not a call
: tail ['] green ;
tail EXECUTE
\ primitives, words of page 0, data
: apply ( a b xt -- ) EXECUTE . ;
3 4 ' + apply 3 4 ' * apply
: sum ['] + apply ;
3 4 sum
: greater 0 ['] > . . ;
greater
' cr EXECUTE
: line ['] cr EXECUTE ;
line
CREATE data 5 ,
' data EXECUTE @ .
\ errors
'
' nosuch
' if
' >r
' [1,1]clean
: bad ' red ;
: bad ['] nosuch ;
: bad ['] r@ ;
: bad ['] [1,1]clean ;
: bad [']
['] red
: ' 1 ;
: ['] 1 ;
CREATE '
see [']
help '
help [']
.s
\ a word is in use while its token is somewhere
forget red
forget tail
\ after LOAD the tokens are new
write t.fs
: blue ." blue-1 " ;
: show-blue ['] blue EXECUTE ;
.
load t.fs
show-blue
load t.fs
show-blue
write u.fs
: use-blue ['] blue EXECUTE ;
.
load u.fs
use-blue
load t.fs
load t.fs u.fs
use-blue
\ short names: only typed, the own word goes first
clean
1 lamp 0 lamp use-blue
: twice clean clean ;
write c.fs
clean
.
load c.fs
: clean ." own " ;
clean
forget clean
clean
keep
find-dict
' clean
1 lamp
