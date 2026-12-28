\ Addresses outside the RAM of the VM: 64 bytes of the test platform at 0x40000000
NEW_UNIT [72,1]
: put ( x addr -- ) ! ;
: get ( addr -- x ) @ ;
: putc ( c addr -- ) C! ;
: getc ( addr -- c ) C@ ;
0x12345678 0x40000000 !
0x40000000 @ . 0x40000001 C@ .
0xAB 0x4000003F C!
0x4000003F C@ . 0x4000003C @ .
-1 0x40000010 put
0x40000010 get .
5 0x40000012 putc
0x40000012 getc . 0x40000010 @ .
\ errors: not aligned, outside, the flash is only for reading
1 0x40000002 !
0x40000040 @
0x3FFFFFFF getc
1 0x40000040 putc
1 0x80000100 !
1 0x80000100 put
0x40000000 get .
