#!/bin/sh
# bench.sh - speed of the VM on a board. The unit [31,1] is written and deleted at the end.
# Usage: sh examples/bench.sh /dev/ttyUSB0:115200
cd "$(dirname "$0")/.." || exit 1
[ -n "$1" ] || { echo "Usage: sh examples/bench.sh /dev/ttyUSB0:115200"; exit 1; }
WHERE=$1
TMP=$(mktemp -d) || exit 1
trap 'rm -rf "$TMP"' EXIT

die() {
    echo "bench.sh: $1"
    exit 1
}

make -s -C lib image IMAGE="$TMP/host.bin" > "$TMP/log" 2>&1 || { cat "$TMP/log"; die "no image"; }
echo "version 1.0.0" > "$TMP/package.sys"
./ffc -u 31,1 -f "$TMP/host.bin" examples/bench.fs > "$TMP/log" 2>&1 \
    && ./ffc -u 31,1 -f "$TMP/host.bin" -b "$TMP/words.bin" > "$TMP/log" 2>&1 \
    && ./ffs -p "$TMP/bench.pkg" "$TMP/package.sys" "$TMP/words.bin" > "$TMP/log" 2>&1 \
    || { cat "$TMP/log"; die "no package"; }

./fcl -c "$WHERE" load "$TMP/bench.pkg" 31,1 || die "load of bench.pkg"
echo '[31,1]bench execute' | ./fcl -c "$WHERE" term
./fcl -c "$WHERE" remove 31,1
