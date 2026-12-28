\ temp.fs - the register [20,1], number 5121: a temperature in tenths of a degree.
\ There is no sensor, it goes from 21.5 to 27.8 and back in about two minutes. See demo.sh

: wave ( -- n )     MS@ 10 RSHIFT 127 AND DUP 63 > IF 127 SWAP - THEN ;     \ 0..63
: get ( -- x )      215 wave + ;
