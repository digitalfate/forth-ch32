#!/bin/sh
# v003.sh - a package with a firmware for CH32V003, the board writes it, see examples/swio.fs.
# The unit [30,3] of the board must have swio.fs, it is a package too: sh examples/v003.sh swio
# Usage: sh examples/v003.sh swio                      makes swio.pkg, for [30,3]
#        sh examples/v003.sh blink.bin 40,1 1.0.0      makes v003.pkg, for the unit [40,1]
#        OUT=/tmp sh examples/v003.sh ...              the packages go there
# Then:  ./fcl -c /dev/ttyUSB0 load swio.pkg 30,3
#        ./fcl -c /dev/ttyUSB0 load v003.pkg 40,1
cd "$(dirname "$0")/.." || exit 1
TMP=$(mktemp -d) || exit 1
OUT=${OUT:-.}
trap 'rm -rf "$TMP"' EXIT

die() {
    echo "v003.sh: $1"
    exit 1
}

run() {
    "$@" > "$TMP/log" 2>&1 || { cat "$TMP/log"; die "failed: $1"; }
}

if [ "$1" = swio ]; then
    run make -s -C lib image IMAGE="$TMP/host.bin"
    run ./ffc -u 30,3 -f "$TMP/host.bin" examples/swio.fs
    run ./ffc -u 30,3 -f "$TMP/host.bin" -b "$TMP/words.bin"
    printf 'version 1.1.0\nneeds vm 0.2.0\n' > "$TMP/package.sys"
    run ./ffs -p "$OUT/swio.pkg" "$TMP/package.sys" "$TMP/words.bin" examples/swio.fs
    echo "$OUT/swio.pkg for [30,3]"
    exit 0
fi

[ $# = 3 ] || die "usage: sh examples/v003.sh firmware.bin group,user version"
[ -f "$1" ] || die "no file $1"
[ "$(wc -c < "$1")" -le 16384 ] || die "$1 is longer than 16 KB"
cp "$1" "$TMP/v003.bin"
printf 'version %s\nneeds 30,3 1.1.0\n' "$3" > "$TMP/package.sys"
echo "${2%,*} ${2#*,} [30,3]flash execute" > "$TMP/install.sys"
run ./ffs -p "$OUT/v003.pkg" "$TMP/package.sys" "$TMP/v003.bin" "$TMP/install.sys"
echo "$OUT/v003.pkg for [$2]"
