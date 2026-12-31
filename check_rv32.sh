#!/bin/sh
# check_rv32.sh - runs the 32-bit code of the VM (rv32e, as on CH32V006) under qemu-riscv32.
# Every script goes to the VM of the host and to the rv32 one. The output, the exit code
# and the image after it must be the same.
# First: make all vm0 (make tests does it too). All output: rv32q/log.txt, rv32q/build.txt
cd "$(dirname "$0")" || exit 1

CC=riscv64-unknown-elf-gcc
CFLAGS="-march=rv32ec_zmmul -mabi=ilp32e -Os -g -Wall -ffunction-sections -fdata-sections"
CFLAGS="$CFLAGS --specs=picolibc.specs -Ilibffs -Ivm_src"
JOBS=${JOBS:-$(nproc)}
OUT=rv32q
TMP=$(mktemp -d) || exit 1
trap 'rm -rf "$TMP"' EXIT
start=$(date +%s)

for f in ./vm ./vm0 ./ffc ./ffs; do
    [ -x $f ] || { echo "no $f, run first: make all vm0"; exit 1; }
done
rm -rf $OUT
mkdir -p $OUT

# source variant options
compile() {
    name="$OUT/$2/$(basename "${1%.*}")"
    $CC $CFLAGS $3 -c "$1" -o "$name.o" > "$name.msg" 2>&1 \
        || echo "failed: $1" > "$name.failed"
}

# variant options: makes rv32q/vm<variant>
build() {
    mkdir -p "$OUT/$1"
    n=0
    for f in vm_src/*.c vm_src/*.S libffs/*.c; do
        case $f in
            vm_src/hal_qemu.c|vm_src/hal_printf.c) ;;
            vm_src/hal_*.c|vm_src/net_*.c|vm_src/vm_trace.c) continue ;;
            libffs/fs.c|libffs/fs_core.c|libffs/fs_misc.c) continue ;;
        esac
        compile "$f" "$1" "$2" &
        n=$((n + 1))
        [ $((n % JOBS)) -eq 0 ] && wait
    done
    wait
    cat "$OUT/$1"/*.msg >> $OUT/build.txt
    cat "$OUT/$1"/*.failed 2>/dev/null && return 1
    # the library is there for rv32emac, not for zmmul, qemu can run it
    $CC -march=rv32emac -mabi=ilp32e --specs=picolibc.specs -nostartfiles -static \
        -Wl,--gc-sections -T tests/qemu.ld "$OUT/$1"/*.o -o "$OUT/vm$1" >> $OUT/build.txt 2>&1
}

# 0 - no compiler, as on CH32V006, 1 - with it, c - with it and with the kernel in C.
# KERNEL=-DC_KERNEL sh check_rv32.sh: the kernel in C everywhere
for c in 0 1 c; do
    case $c in
        c) opts="-DCOMPILER=1 -DC_KERNEL" ;;
        *) opts="-DCOMPILER=$c $KERNEL" ;;
    esac
    if ! build $c "$opts"; then
        tail -n 20 $OUT/build.txt
        echo "check_rv32.sh: BUILD FAILED, see $OUT/build.txt"
        exit 1
    fi
done

# name compiler image input options: the same work for both VMs. Writes name.res
pair() {
    d="$TMP/$1"
    c=$2
    img=$3
    in=$4
    host=./vm
    [ "$c" = 0 ] && host=./vm0
    shift 4
    mkdir "$d"
    cp "$img" "$d/host.bin"
    cp "$img" "$d/rv32.bin"
    timeout 120 $host "$@" -f "$d/host.bin" < "$in" > "$d/host.out" 2>&1
    echo "[exit code $?]" >> "$d/host.out"
    timeout 120 qemu-riscv32 "$OUT/vm$c" -s "$d/stack" "$@" -f "$d/rv32.bin" < "$in" > "$d/rv32.out" 2>&1
    echo "[exit code $?]" >> "$d/rv32.out"
    {
        res=ok
        diff -a "$d/host.out" "$d/rv32.out" > "$d/diff" || res="OUTPUT DIFFERS"
        cmp -s "$d/host.bin" "$d/rv32.bin" || res="$res, IMAGE DIFFERS"
        echo "$res, C stack $(cat "$d/stack" 2>/dev/null)"
        head -n 30 "$d/diff"
    } > "$d.res"
    rm -rf "$d"
}

n=0
go() {
    pair "$@" &
    n=$((n + 1))
    [ $((n % JOBS)) -eq 0 ] && wait
}

{
    date
    make -C lib image IMAGE="$TMP/sys.bin"
    ./ffc -y -f "$TMP/t.bin" tests/t0.fs tests/t6.fs tests/t7.fs
    ./ffs -y -f "$TMP/t.bin" -u 1,5 -w lib/help.txt
    cp "$TMP/t.bin" "$TMP/ini.bin"
    ./ffs -y -f "$TMP/ini.bin" -u 0,1 -w tests/INIT.SYS

    # two versions of a unit as packages
    for v in 1 2; do
        cp "$TMP/sys.bin" "$TMP/dev.bin"
        {
            echo "NEW_UNIT [70,1]"
            echo ": const create , does> @ ;"
            echo "4$v const answer"
            [ $v = 2 ] && echo ": extra 5 0 do i . loop ;"
            echo ": show answer . ;"
        } > "$TMP/dev.in"
        ./vm -i -f "$TMP/dev.bin" < "$TMP/dev.in"
        mkdir -p "$TMP/v$v"
        echo "version $v.0.0" > "$TMP/v$v/package.sys"
        echo "show" > "$TMP/v$v/install.sys"
        ./ffc -u 70,1 -b "$TMP/v$v/words.bin" -f "$TMP/dev.bin"
        ./ffs -p "$TMP/v$v/app.pkg" "$TMP/v$v/package.sys" "$TMP/v$v/words.bin" "$TMP/dev.in" "$TMP/v$v/install.sys"
    done
    printf '70 1 [1,2]install execute\nUNIT [70,1]\nshow\n' > "$TMP/board.in"
    cp "$TMP/sys.bin" "$TMP/board.bin"
    ./ffs -y -f "$TMP/board.bin" -u 70,1 -w "$TMP/v1/app.pkg"
    cp "$TMP/board.bin" "$TMP/first.bin"
    ./vm0 -i -f "$TMP/board.bin" < "$TMP/board.in"
    ./ffs -y -f "$TMP/board.bin" -u 70,1 -w "$TMP/v2/app.pkg"
    printf 'UNIT [70,1]\nshow\n70 1 [1,2]install execute\nshow extra\n' > "$TMP/inst.in"
    printf '[1,1]clean execute\nshow\nwords\n' >> "$TMP/inst.in"

    # the kernel: every primitive with good, bad and missing arguments. Typed ones go
    # through vm_call(), so each has a word of its own
    echo "NEW_UNIT [71,1]" > "$TMP/k.def"
    echo "UNIT [71,1]" > "$TMP/k.run"
    i=0
    for op in + - '*' / MOD /MOD AND OR XOR = '<' '>' 'U<' LSHIFT RSHIFT SWAP OVER 2DUP; do
        i=$((i + 1))
        echo ": o$i $op ;" >> "$TMP/k.def"
        echo "o$i" >> "$TMP/k.run"
        echo "1 o$i" >> "$TMP/k.run"
        for v in "7 3" "3 7" "-7 3" "7 -3" "5 5" "-1 1" "-1 31" "-1 32" "0x80000000 1" \
            "1 0x80000000" "0x80000000 -1" "123456789 -987654321" "9 0"; do
            echo "$v o$i .s nosuch" >> "$TMP/k.run"
        done
    done
    for op in INVERT 0= '0>' '2*' 2/ DUP DROP ROT @ C@ ! C! '>R' EXECUTE 'R>' R@ UNLOOP; do
        i=$((i + 1))
        echo ": o$i $op ;" >> "$TMP/k.def"
        case $op in
            R@) continue ;;                     # it reads above UP, as it always did
        esac
        echo "o$i" >> "$TMP/k.run"
        for v in 0 1 -1 5 0x80000000 0x7FFFFFFF 5884 5888 99996 0x80002000 0x80002003 \
            0x30 200 3 0xFFFF 0x8001; do
            case $op in
                @|C@) case $v in 5|5884) continue ;; esac ;;    # the cache and RP, not the same every time
                '>R'|!|C!) continue ;;
            esac
            echo "$v o$i .s nosuch" >> "$TMP/k.run"
            echo "11 22 $v o$i .s nosuch" >> "$TMP/k.run"
        done
        echo "11 22 33 44 o$i .s nosuch" >> "$TMP/k.run"
    done
    cat tests/kernel.fs >> "$TMP/k.def"
    cat tests/kernel_run.fs >> "$TMP/k.run"
    cat "$TMP/k.def" "$TMP/k.run" > "$TMP/k.all"
    cp "$TMP/sys.bin" "$TMP/k.bin"
    ./vm -i -f "$TMP/k.bin" < "$TMP/k.def"
} > $OUT/log.txt 2>&1

# Every file of the tests is typed in the REPL. Some of them have errors in this image, that is
# fine: both VMs must say the same
for f in tests/*.fs; do
    b=$(basename "$f" .fs)
    go "repl1-$b" 1 "$TMP/t.bin" "$f" -i
    go "repl0-$b" 0 "$TMP/t.bin" "$f" -i
    go "sys1-$b" 1 "$TMP/sys.bin" "$f" -i
done
for f in lib/*.fs; do
    b=$(basename "$f" .fs)
    { echo "NEW_UNIT [90,1]"; cat "$f"; echo "words"; } > "$TMP/lib-$b.in"
    go "lib1-$b" 1 "$TMP/sys.bin" "$TMP/lib-$b.in" -i
done
{ echo "NEW_UNIT [90,1]"; cat lib/ram.fs; grep -v NEW_UNIT tests/ram.fs; } > "$TMP/ram.in"
go ram1-typed 1 "$TMP/sys.bin" "$TMP/ram.in" -i
for w in t6 t7; do
    go "word0-$w" 0 "$TMP/t.bin" /dev/null -e $w
    go "word1-$w" 1 "$TMP/t.bin" /dev/null -e $w
done
go kernel1-typed 1 "$TMP/sys.bin" "$TMP/k.all" -i
go kernel1-run 1 "$TMP/k.bin" "$TMP/k.run" -i
go kernel0-run 0 "$TMP/k.bin" "$TMP/k.run" -i
go boot0-tasks 0 "$TMP/ini.bin" tests/tasks.fs
go boot1-tasks 1 "$TMP/ini.bin" tests/tasks.fs
go boot1-files 1 "$TMP/ini.bin" tests/files.fs
go pkg0-first 0 "$TMP/first.bin" "$TMP/board.in" -i
go pkg0-install 0 "$TMP/board.bin" "$TMP/inst.in" -i
# power loss at the k-th change of the flash: the broken images must be the same too
for k in $(seq 1 60); do
    go "cut0-$k" 0 "$TMP/board.bin" "$TMP/inst.in" -i -k "$k"
done
wait

total=0
bad=0
for r in "$TMP"/*.res; do
    total=$((total + 1))
    name=$(basename "$r" .res)
    echo "--- $name: $(cat "$r")" >> $OUT/log.txt
    if ! head -n 1 "$r" | grep -q '^ok'; then
        bad=$((bad + 1))
        [ $bad -le 15 ] && echo "$name: $(head -n 1 "$r")"
    fi
done
for c in 0 1; do
    max=$(cat "$TMP"/*"$c"-*.res | sed -n 's/^.*C stack \([0-9][0-9]*\)$/\1/p' | sort -n | tail -n 1)
    echo "the deepest C stack, COMPILER=$c: $max bytes" | tee -a $OUT/log.txt
done
# The flash gives an error once: a message, and everything works after it
printf 'UNIT [71,1]\npages\npages\n1234 3087 + .\n' > "$TMP/bad.in"
for c in 1 c; do
    for k in 2 5 9 30; do
        total=$((total + 1))
        timeout 120 qemu-riscv32 "$OUT/vm$c" -i -r $k -f "$TMP/k.bin" < "$TMP/bad.in" > "$TMP/bad.out" 2>&1
        if [ "$(grep -a -c 'Flash read failed' "$TMP/bad.out")" != 1 ] \
            || ! grep -a -q '511 512 513' "$TMP/bad.out" || ! grep -a -q 4321 "$TMP/bad.out"; then
            bad=$((bad + 1))
            echo "bad read $k, vm$c: WRONG, see $OUT/log.txt"
            cat "$TMP/bad.out" >> $OUT/log.txt
        fi
    done
done
# New data in the flash must be seen by @ and C@ at once
for v in ./vm "qemu-riscv32 $OUT/vm1" "qemu-riscv32 $OUT/vmc"; do
    total=$((total + 1))
    cp "$TMP/k.bin" "$TMP/fresh.bin"
    timeout 120 $v -f "$TMP/fresh.bin" -e "[71,1]fresh" < /dev/null > "$TMP/fresh.out" 2>&1
    if ! grep -a -q '2222 1111 87' "$TMP/fresh.out"; then
        bad=$((bad + 1))
        echo "fresh data, $v: WRONG, see $OUT/log.txt"
        cat "$TMP/fresh.out" >> $OUT/log.txt
    fi
done
# Speed: only to compare the two kernels, qemu does not count cycles of the chip
bench() {
    t=$(date +%s%N)
    timeout 120 qemu-riscv32 "$OUT/vm$1" -f "$TMP/k.bin" -e "[71,1]$2" < /dev/null >> $OUT/log.txt 2>&1
    echo $((($(date +%s%N) - t) / 1000000))
}
for w in bench-loop bench-call bench-far bench-step bench-does bench-prim; do
    echo "$w: C $(bench c $w) ms, assembler $(bench 1 $w) ms" | tee -a $OUT/log.txt
done
echo "check_rv32.sh: $total runs, $bad differ, $(($(date +%s) - start)) s. See $OUT/log.txt" \
    | tee -a $OUT/log.txt
[ $bad = 0 ]
