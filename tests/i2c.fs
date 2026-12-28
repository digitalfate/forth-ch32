\ The host has no chips: 1 1 1, then two errors of the memory
HERE 0 0 57 I2C .
HERE 1 6 0x68 I2C .
HERE 2 0 0x3C I2C . .s
0x10000 1 0 57 I2C
HERE 1 0xFFFFFF 57 I2C
.s
[31,1]scan execute
0x0F 0x18 [31,1]reg@ execute
5 0x0F 0x18 [31,1]reg! execute
.s
[31,2]now execute
[31,2]temp execute
2026 12 28 5 30 0 [31,2]time-set execute
.s
