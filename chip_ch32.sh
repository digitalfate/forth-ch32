#!/bin/sh
# chip_ch32.sh - the firmware for CH32V006 with W25Q, see vm_src/hal_ch32.c
# First, next to this directory: git clone https://github.com/cnlohr/ch32fun
#   sh chip_ch32.sh                    Modbus RTU, address 1, 115200
#   ADDRESS=5 BAUD=9600 sh chip_ch32.sh
#                                      the address is only for a chip that did not get another
#                                      one from fcl address
#   TEXT=1 sh chip_ch32.sh             text console for a terminal program, no Modbus
#   HEARTBEAT=0 sh chip_ch32.sh        no LED, PC0 is free
#   SPI=24 sh chip_ch32.sh             clock of the W25Q in MHz: 24, 12, 6, 3; 12 without it,
#                                      24 reads wrong bytes on a breadboard
#   DMA=1 sh chip_ch32.sh              W25Q through DMA, only for experiments: not stable yet
#   sh chip_ch32.sh flash              builds and writes it with WCH-LinkE
# The results go to rv32c/: vm.bin, vm.elf, log.txt, size.txt, ram.txt, vm.lst, *.su
cd "$(dirname "$0")" || exit 1

CH32FUN=${CH32FUN:-../ch32fun}
CC=riscv64-unknown-elf-gcc
ARCH="-march=rv32ec_zmmul -mabi=ilp32e"
CHIP="-DCH32V00x=1 -DCH32V006=1"
CFLAGS="$ARCH $CHIP -Os -g -Wall -ffunction-sections -fdata-sections -fstack-usage"
CFLAGS="$CFLAGS -msmall-data-limit=0"           # .srodata of ch32fun.ld takes RAM
CFLAGS="$CFLAGS --specs=picolibc.specs -Ilibffs -Ivm_src -I$CH32FUN/ch32fun -DCOMPILER=0"
CFLAGS="$CFLAGS -DMB_ADDRESS=${ADDRESS:-1} -DBAUD=${BAUD:-115200}"
CFLAGS="$CFLAGS -DHEARTBEAT=${HEARTBEAT:-1} -DTEXT_CONSOLE=${TEXT:-0}"
CFLAGS="$CFLAGS -DSPI_MHZ=${SPI:-12}"
[ "${DMA:-0}" = 0 ] || CFLAGS="$CFLAGS -DDMA_MIN=16"
RAM=8192
JOBS=${JOBS:-$(nproc)}
OUT=rv32c

if [ ! -f "$CH32FUN/ch32fun/ch32fun.c" ]; then
    echo "no ch32fun in $CH32FUN: git clone https://github.com/cnlohr/ch32fun $CH32FUN"
    exit 1
fi
rm -rf $OUT
mkdir -p $OUT
{
    $CC --version
    echo "$CFLAGS"
    git -C "$CH32FUN" log -1 --format='ch32fun %h %ad' 2>&1
} > $OUT/log.txt

fail() {
    echo "failed: $1, see $OUT/log.txt"
    grep -E 'error|undefined|overflowed|truncated' $OUT/log.txt | head -n 20
    exit 1
}

# One file. Its messages wait in a file of their own
compile() {
    name="$OUT/$(basename "${1%.*}")"
    echo "=== $1" > "$name.msg"
    $CC $CFLAGS -c "$1" -o "$name.o" >> "$name.msg" 2>&1 || echo "$1" > "$name.failed"
}

n=0
for f in vm_src/*.c vm_src/*.S libffs/*.c "$CH32FUN/ch32fun/ch32fun.c"; do
    case $f in
        vm_src/hal_ch32.c|vm_src/hal_printf.c) ;;
        vm_src/hal_*.c|vm_src/net_*.c|vm_src/vm_trace.c) continue ;;
        libffs/fs.c|libffs/fs_core.c|libffs/fs_misc.c) continue ;;      # only for ffs and ffc
    esac
    compile "$f" &
    n=$((n + 1))
    [ $((n % JOBS)) -eq 0 ] && wait
done
wait
cat $OUT/*.msg >> $OUT/log.txt
rm -f $OUT/*.msg
bad=$(cat $OUT/*.failed 2>/dev/null)
[ -z "$bad" ] || fail "$bad"

# Division for a chip without it: the library for rv32e has no M
LIBGCC=$($CC -march=rv32e -mabi=ilp32e -print-libgcc-file-name)
echo "=== link with $LIBGCC" >> $OUT/log.txt
$CC -E -P -x c -DTARGET_MCU=CH32V006 -DMCU_PACKAGE=1 -DTARGET_MCU_LD=7 \
    "$CH32FUN/ch32fun/ch32fun.ld" > $OUT/chip.ld 2>> $OUT/log.txt || fail "chip.ld"
$CC $ARCH -nostdlib -nostartfiles -static -Wl,--gc-sections -Wl,-Map,$OUT/vm.map \
    -T $OUT/chip.ld $OUT/*.o "$LIBGCC" -o $OUT/vm.elf >> $OUT/log.txt 2>&1 || fail "link"
riscv64-unknown-elf-objcopy -O binary $OUT/vm.elf $OUT/vm.bin || fail "vm.bin"
# The last two pages of 256 bytes keep the Modbus address, see hal_ch32.c
[ "$(wc -c < $OUT/vm.bin)" -le $((62 * 1024 - 512)) ] || fail "vm.bin is too long"
# The guard of the C stack begins after life, see stack_start() in hal_ch32.c
riscv64-unknown-elf-nm -n -S $OUT/vm.elf | grep -i ' [bds] ' | awk 'NF == 4 { last = $4 } END { exit last != "life" }' \
    || fail "life is not the last variable"
riscv64-unknown-elf-size $OUT/vm.elf | tee $OUT/size.txt
riscv64-unknown-elf-nm -n -S $OUT/vm.elf | grep -i ' [bds] ' > $OUT/ram.txt
riscv64-unknown-elf-objdump -d $OUT/vm.elf > $OUT/vm.lst
used=$(awk 'NR == 2 { print $2 + $3 }' $OUT/size.txt)
echo "left for the C stack: $((RAM - used)) bytes" | tee -a $OUT/size.txt
echo "chip_ch32.sh: done, $OUT/vm.bin has $(wc -c < $OUT/vm.bin) bytes"

if [ "$1" = flash ]; then
    make -C "$CH32FUN/minichlink" >> $OUT/log.txt 2>&1
    "$CH32FUN/minichlink/minichlink" -w $OUT/vm.bin flash -b || exit 1
fi
