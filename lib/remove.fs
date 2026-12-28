\ remove.fs - deletes a unit: all its words, then all its files. Unit [1,3]:
\   ./ffc -u 1,3 -f image.bin lib/remove.fs
\   20 1 [1,3]remove execute, or just 20 1 remove
\
\ An empty package replaces the words, so a power loss leaves all of them or none. If some
\ files stay, remove the unit once more.

: remove ( group user -- )
    SWAP 8 LSHIFT OR
    DUP 0x101 - 3 U< IF DROP ." this unit is a part of the system " EXIT THEN
    DUP PKG-BEGIN PKG-END
    DELETE-FILES . ." file(s) deleted " ;
