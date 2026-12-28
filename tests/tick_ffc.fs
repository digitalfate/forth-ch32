\ ['] compiled by ffc: red and green are defined later
: lamp ( flag -- ) IF ['] red ELSE ['] green THEN EXECUTE ;
: sum ( a b -- ) ['] + EXECUTE . ;
: last-one ( -- xt ) ['] red ;
: red ." red " ;
: green ." green " ;
: go 1 lamp 0 lamp 3 4 sum last-one EXECUTE ['] cr EXECUTE ;
