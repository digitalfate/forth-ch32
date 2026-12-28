#!/bin/sh
# tests/cache.sh - how many pages of the cache are worth their RAM. Builds the VM of the host with
# 4 .. 10 pages and a counter, and runs 1000 rounds of tests/model.fs. First: make
# The first number of every line must be the same. Changes nothing in the project
cd "$(dirname "$0")/.." || exit 1

TMP=$(mktemp -d) || exit 1
trap 'rm -rf "$TMP"' EXIT
[ -x ./vm ] && [ -f libffs/libffs.a ] || { echo "run first: make"; exit 1; }

make -C lib image IMAGE="$TMP/sys.bin" > "$TMP/log" 2>&1 || { cat "$TMP/log"; exit 1; }
./vm -i -f "$TMP/sys.bin" < tests/model.fs > "$TMP/log" 2>&1
if grep -a -q 'VM Error' "$TMP/log"; then
    grep -a -B 2 'VM Error' "$TMP/log"
    exit 1
fi
./ffc -f "$TMP/sys.bin" -W | grep -E '\[8[0-3],1\]|Total' > "$TMP/words"
echo "words of the model: $(grep -c '\[8[0-3],1\]' "$TMP/words"), in pages:" \
    "$(grep '\[8[0-3],1\]' "$TMP/words" | grep -o '0x8[0-9A-F]*' | cut -c 3-5 | sort -u | wc -l)+ (by 16 slots)"

SRC=$(ls vm_src/*.c | grep -v '/hal_')
for n in 4 5 6 7 8 9 10; do
    gcc -O2 -w -no-pie -Ilibffs -Ivm_src -DCOMPILER=1 -DCACHE_STAT -DCACHEPAGESNUM="$n" \
        $SRC vm_src/hal_linux.c libffs/libffs.a -pthread -o "$TMP/vm$n" || exit 1
    echo "$n pages: $(timeout 120 "$TMP/vm$n" -f "$TMP/sys.bin" -e '[83,1]model' < /dev/null 2>&1 | tail -n 1)"
done
