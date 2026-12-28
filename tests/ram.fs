\ ram.fs test: the peaks of the stacks and of the ALLOT area. The first line is RAM-FILL, so
\ nothing before it matters
NEW_UNIT [75,1]
RAM-FILL
ram
: loops 3 0 DO 3 0 DO 3 0 DO LOOP LOOP LOOP ;
loops ram                         \ loops and >R: more
RAM-FILL ram                      \ as in the beginning
HERE 100 + 7 SWAP ! ram           \ ALLOT: now 0 peak 104
100 ALLOT ram                     \ ALLOT: now 100
-100 ALLOT RAM-FILL ram           \ ALLOT: now 0 peak 0
: numbers 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30 ;
numbers ram                       \ data: at least 120
