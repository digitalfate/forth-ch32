\ === VM Test 6: tail calls ===
\ Needs t0.fs. Works both in ffc and in the REPL.
\ Expected: 9 letters P, then OK

: one 1 ;
: two 2 ;
: pick2 ( f -- n ) if one else two then ;
: nest ( a b -- n ) if if one else two then else drop 3 then ;
: early ( f -- n ) if one exit then two ;
: only ( n f -- n ) if drop one then ;

: t6 ( -- )
    1 pick2 1 - assert0
    0 pick2 2 - assert0
    1 1 nest 1 - assert0
    0 1 nest 2 - assert0
    0 0 nest 3 - assert0
    1 early 1 - assert0
    0 early 2 - assert0
    5 1 only 1 - assert0
    5 0 only 5 - assert0
    ok cr ;
