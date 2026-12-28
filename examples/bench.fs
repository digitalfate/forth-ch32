\ bench.fs - speed of the VM on the chip, see bench.sh
\ Every line: milliseconds of the test and clocks of 48 MHz for one pass of its loop,
\ in the last two tests for one call.
\ The time of the empty loop is a part of all other tests.

: sq ( n -- n*n )       dup * ;
: ram ( -- addr )       here 3 + -4 and ;

: t-loop                100 0 do 1000 0 do loop loop ;
: t-drop                100 0 do 1000 0 do i drop loop loop ;
: t-add                 100 0 do 1000 0 do i 1 + drop loop loop ;
: t-if                  100 0 do 1000 0 do i if then loop loop ;
: t-call                100 0 do 1000 0 do i sq drop loop loop ;
: t-div                 100 0 do 1000 0 do i 7 / drop loop loop ;
: t-ram@                ram 100 0 do 1000 0 do dup @ drop loop loop drop ;
: t-ram!                ram 100 0 do 1000 0 do i over ! loop loop drop ;
: t-flash@              0x80000000 100 0 do 1000 0 do dup c@ drop loop loop drop ;

\ Every word takes more than a half of its page, so 12 words are 12 pages. The cache has 8.
: p1 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" 2drop ;
: p2 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" 2drop ;
: p3 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" 2drop ;
: p4 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" 2drop ;
: p5 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" 2drop ;
: p6 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" 2drop ;
: p7 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" 2drop ;
: p8 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" 2drop ;
: p9 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" 2drop ;
: p10 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" 2drop ;
: p11 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" 2drop ;
: p12 s" xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" 2drop ;

\ 12 calls in a pass: of one word, then of all of them
: t-near                200 0 do p1 p1 p1 p1 p1 p1 p1 p1 p1 p1 p1 p1 loop ;
: t-far                 200 0 do p1 p2 p3 p4 p5 p6 p7 p8 p9 p10 p11 p12 loop ;

: show ( n ms -- )      dup . ." ms, " 48000 * swap / . ." clocks" cr ;
: run ( n xt -- )       ms@ >r execute ms@ r> - show ;

: bench1
    cr
    ." empty loop:  " 100000 ['] t-loop run
    ." I DROP:      " 100000 ['] t-drop run
    ." I 1 + DROP:  " 100000 ['] t-add run
    ." I IF THEN:   " 100000 ['] t-if run
    ." I SQ DROP:   " 100000 ['] t-call run ;
: bench2
    ." I 7 / DROP:  " 100000 ['] t-div run
    ." RAM @:       " 100000 ['] t-ram@ run
    ." RAM !:       " 100000 ['] t-ram! run
    ." flash C@:    " 100000 ['] t-flash@ run
    ." 1 page:      " 2400 ['] t-near run
    ." 12 pages:    " 2400 ['] t-far run ;
: bench                 bench1 bench2 ;
