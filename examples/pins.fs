\ pins.fs - a pin by its number. It needs a VM with PINS, see vm_src/config.h

: output ( pin -- )     3 SWAP PIN-MODE ;
: button ( pin -- )     1 SWAP PIN-MODE ;       \ to ground, with a pull-up
: pressed? ( pin -- f ) PIN@ 0= ;

\ The other level, one time
: blink ( pin -- )      DUP output DUP PIN@ 0= SWAP PIN! ;
