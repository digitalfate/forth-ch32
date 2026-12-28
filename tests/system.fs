\ System words of page 0, see lib/system.fs. Needs an image made by: make image
5 1+ . 5 1- .                     \ 6 4
7 negate . -7 abs . 7 abs .       \ -7 7 7
1 2 <> . 3 3 <> .                 \ -1 0
-1 0< . 0 0< .                    \ -1 0
3 8 min . 8 3 min . -3 2 min .    \ 3 3 -3
3 8 max . 8 3 max . -3 2 max .    \ 8 8 2
1 2 nip .                         \ 2
1 2 tuck . . .                    \ 2 1 2
0 ?dup . 4 ?dup . .               \ 0 4 4
1 2 3 2drop .                     \ 1
65 emit 3 spaces 66 emit space 0 spaces 67 emit    \ A   B C
.s                                \ <0>
NEW_UNIT [50,1]
HERE CONSTANT buf 16 ALLOT
buf 16 42 fill buf 3 type         \ ***
buf 15 + c@ . buf 0 type          \ 42
: put s" copy" buf swap cmove ;
put buf 5 type                    \ copy*
5 buf ! 3 buf +! buf @ .          \ 8
: hello s" Hello" type cr ;
hello                             \ Hello
see hello
: six 5 1+ ;
six .                             \ 6
UNIT [*,*]
forget cr                         \ error: a system word
.s                                \ <0>
