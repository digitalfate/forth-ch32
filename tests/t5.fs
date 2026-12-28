\ === VM Test 5: +LOOP LEAVE UNLOOP, shifts, U< 2DUP 0> CONSTANT ===
\ Needs t0.fs. Works both in ffc and in the REPL:
\ ./ffc -f n1.bin tests/t0.fs tests/t5.fs && ./vm -f n1.bin -e t5
\ ./ffc -f n2.bin tests/t0.fs && (cat tests/t5.fs; echo t5) | ./vm -i -f n2.bin
\ Expected: NEW: and 15 letters P, then OK

7 CONSTANT seven

: test-ploop ( -- )
    0 10 0 do i + 3 +loop 18 - assert0
    0 0 10 do i + -5 +loop 15 - assert0 ;

: test-leave ( -- )
    0 10 0 do i 4 = if leave then i + loop 6 - assert0
    0 2 0 do 5 0 do i 2 = if leave then 1 + loop loop 4 - assert0 ;

: find3 ( -- n )
    10 0 do i 3 = if i unloop exit then loop 99 ;

: test-unloop ( -- )
    find3 3 - assert0 ;

: test-shift ( -- )
    1 4 lshift 16 - assert0
    -1 28 rshift 15 - assert0
    5 2* 10 - assert0
    -7 2/ 4 + assert0 ;

: test-compare ( -- )
    1 -1 u< 1 + assert0
    -1 1 u< assert0
    5 0 > 1 + assert0
    -5 0> assert0 ;

: test-misc ( -- )
    3 4 2dup + + + 14 - assert0
    seven 7 - assert0 ;

: t5 ( -- )
    ." NEW: "
    test-ploop
    test-leave
    test-unloop
    test-shift
    test-compare
    test-misc
    ok cr ;
