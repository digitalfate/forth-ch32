#!/bin/sh
# size_rv32.sh - builds the VM for CH32V006 without the platform and the C library,
# to see how much flash and RAM it takes. Nothing here can be run.
# COMPILER=1 sh size_rv32.sh - the same with the compiler, as on CH32V103
# The results go to rv32/: log.txt, size.txt, ram.txt, vm.lst, *.su (stack of functions)
cd "$(dirname "$0")" || exit 1

CC=riscv64-unknown-elf-gcc
CFLAGS="-march=rv32ec_zmmul -mabi=ilp32e -Os -g -Wall -ffunction-sections -fdata-sections"
CFLAGS="$CFLAGS -fstack-usage --specs=picolibc.specs -Ilibffs -Ivm_src"
COMPILER=${COMPILER:-0}
CFLAGS="$CFLAGS -DCOMPILER=$COMPILER"
JOBS=${JOBS:-$(nproc)}
OUT=rv32
failed=0

rm -rf $OUT
mkdir -p $OUT
$CC --version > $OUT/log.txt
echo "COMPILER=$COMPILER" | tee -a $OUT/log.txt

# One file. Its messages wait in a file of their own
compile() {
    name="$OUT/$(basename "${1%.*}")"
    echo "=== $1" > "$name.msg"
    $CC $CFLAGS -c "$1" -o "$name.o" >> "$name.msg" 2>&1 || echo "failed: $1" > "$name.failed"
}

n=0
for f in vm_src/*.c vm_src/*.S libffs/*.c; do
    case $f in
        vm_src/hal_*.c|vm_src/net_*.c|vm_src/vm_trace.c) continue ;;
        libffs/fs.c|libffs/fs_core.c|libffs/fs_misc.c) continue ;;      # only for ffs and ffc
    esac
    compile "$f" &
    n=$((n + 1))
    [ $((n % JOBS)) -eq 0 ] && wait
done
wait
cat $OUT/*.msg >> $OUT/log.txt
cat $OUT/*.failed 2>/dev/null && failed=1
rm -f $OUT/*.msg

echo "=== link" >> $OUT/log.txt
if ! $CC -march=rv32ec_zmmul -mabi=ilp32e -nostdlib -Wl,--gc-sections -Wl,-e,vm_start \
    -Wl,-u,vm_break_request -Wl,-u,mb_request -Wl,-u,mb_reset -Wl,-u,mb_answer -Wl,-u,mb_late \
    -Wl,-u,mb_waits -Wl,-u,mb_take -Wl,-u,mb_done -Wl,-u,term_put -Wl,-u,term_get \
    -Wl,--unresolved-symbols=ignore-all \
    -Wl,-Map,$OUT/vm.map $OUT/*.o -o $OUT/vm.elf >> $OUT/log.txt 2>&1; then
    echo "failed: link"
    failed=1
else
    riscv64-unknown-elf-size $OUT/vm.elf | tee $OUT/size.txt
    riscv64-unknown-elf-nm -S --size-sort -r $OUT/vm.elf | grep -i ' [bds] ' > $OUT/ram.txt
    riscv64-unknown-elf-objdump -d $OUT/vm.elf > $OUT/vm.lst
fi
[ $failed = 0 ] && echo "size_rv32.sh: done, see $OUT/"
exit $failed
