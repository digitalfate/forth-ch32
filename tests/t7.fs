\ === VM Test 7: deep tail recursion, ffc only (the REPL has no forward references) ===
\ Needs t0.fs. Without tail calls the return stack overflows.
\ Expected: 3 letters P, then OK

: down ( n -- 0 ) dup if 1 - down then ;
: even? ( n -- f ) dup if 1 - odd? else drop 1 then ;
: odd? ( n -- f ) dup if 1 - even? else drop 0 then ;

: t7 ( -- )
    10000 down assert0
    1001 even? assert0
    1000 even? 1 - assert0
    ok cr ;
