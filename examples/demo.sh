#!/bin/sh
# demo.sh - two packages: a temperature and a serial number in the registers of a device.
# Usage: make && make vm0 && sh examples/demo.sh          a device of its own on the host
#        sh examples/demo.sh /dev/ttyUSB0:115200          a board, the units [20,1] and [20,2]
cd "$(dirname "$0")/.." || exit 1
TMP=$(mktemp -d) || exit 1
DAEMON=
trap '[ -z "$DAEMON" ] || kill $DAEMON 2> /dev/null; rm -rf "$TMP"' EXIT

die() {
    echo "demo.sh: $1"
    exit 1
}

make -s -C lib image IMAGE="$TMP/host.bin" > "$TMP/log" 2>&1 || { cat "$TMP/log"; die "no image"; }
cp "$TMP/host.bin" "$TMP/device.bin"
echo "version 1.0.0" > "$TMP/package.sys"
# name unit: examples/name.fs becomes $TMP/name.pkg
pack() {
    ./ffc -u "$2" -f "$TMP/host.bin" "examples/$1.fs" > "$TMP/log" 2>&1 \
        && ./ffc -u "$2" -f "$TMP/host.bin" -b "$TMP/words.bin" > "$TMP/log" 2>&1 \
        && ./ffs -p "$TMP/$1.pkg" "$TMP/package.sys" "$TMP/words.bin" "examples/$1.fs" > "$TMP/log" 2>&1 \
        || { cat "$TMP/log"; die "no package $1"; }
}

pack temp 20,1
pack serial 20,2

WHERE=$1
if [ -z "$WHERE" ]; then
    ./vm0 -l 0 -f "$TMP/device.bin" < /dev/null > /dev/null 2> "$TMP/net" &
    DAEMON=$!
    PORT=
    for i in 1 2 3 4 5 6 7 8 9 10; do
        PORT=$(sed -n 's/^Modbus TCP on .*:\([0-9]*\),.*/\1/p' "$TMP/net")
        [ -n "$PORT" ] && break
        sleep 0.2
    done
    [ -n "$PORT" ] || die "vm0 does not start"
    WHERE="127.0.0.1:$PORT"
fi

./fcl -c "$WHERE" load "$TMP/temp.pkg" 20,1 || die "load of temp.pkg"
./fcl -c "$WHERE" load "$TMP/serial.pkg" 20,2 || die "load of serial.pkg"
SN=$(./fcl -c "$WHERE" get 20,2) || die "no serial number"
echo "serial number $SN"
[ "$SN" = 4242 ] || die "it must be 4242"
for i in 1 2 3 4 5; do
    T=$(./fcl -c "$WHERE" get 20,1) || die "no temperature"
    echo "temperature $((T / 10)).$((T % 10))"
    [ "$T" -ge 215 ] && [ "$T" -le 278 ] || die "it must be 21.5 .. 27.8"
    sleep 1
done
echo "--- the serial number is read only"
./fcl -c "$WHERE" set 20,2 1 && die "it was written"
if [ -n "$DAEMON" ]; then
    ./fcl -c "$WHERE" bye
    wait $DAEMON
    DAEMON=
fi
echo "demo.sh: ok"
