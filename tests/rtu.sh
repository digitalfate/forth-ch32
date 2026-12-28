#!/bin/bash
# rtu.sh - fcl over a serial port, without a board. The same commands go over TCP to ./vm0 -l and
# over a pseudo terminal with Modbus RTU, see rtu_bridge.py. The output and the flash must be the
# same, also if some answers are spoiled or lost.
# Usage: make && make vm0 && bash tests/rtu.sh. Exit code 0 if all is right
cd "$(dirname "$0")/.." || exit 1
TMP=$(mktemp -d) || exit 1
DAEMON=
BRIDGE=
trap 'kill $DAEMON $BRIDGE 2> /dev/null; rm -rf "$TMP"' EXIT
BAD=0

die() {
    echo "rtu.sh: $1"
    exit 1
}

# commands of fcl, WHERE is the device
fcl() {
    echo "\$ fcl $*"
    timeout 120 ./fcl -c "$WHERE" "$@" 2>&1
    echo "[exit code $?]"
}

scenario() {
    fcl image "$TMP/base.bin"
    fcl get 77,1
    fcl set 77,1 5
    fcl get 77,1
    fcl set 77,1 -1
    fcl get 77,1
    fcl get 90,1
    fcl set 0,1 1
    fcl load "$TMP/reg.pkg" 70,1
    fcl set 70,1 1
    fcl get 70,1
    fcl term < "$TMP/term.in"
    fcl image "$TMP/base.bin"
    fcl get 77,1
    fcl get 70,1
    fcl -a 2 get 77,1
    fcl bye
}

# name how-often-an-answer-is-bad: the results are $TMP/name.out and $TMP/name.bin
play() {
    name=$1
    head -c 2097152 /dev/zero | tr '\0' '\377' > "$TMP/$name.bin"
    timeout 600 ./vm0 -l 0 -f "$TMP/$name.bin" < /dev/null > /dev/null 2> "$TMP/net.log" &
    DAEMON=$!
    PORT=
    for i in $(seq 100); do
        PORT=$(sed -n 's/^Modbus TCP on .*:\([0-9]*\),.*/\1/p' "$TMP/net.log")
        [ -n "$PORT" ] && break
        sleep 0.1
    done
    [ -n "$PORT" ] || die "vm0 does not start"
    WHERE="127.0.0.1:$PORT"
    if [ -n "$2" ]; then
        rm -f "$TMP/tty"
        python3 tests/rtu_bridge.py "$PORT" "$TMP/tty" "$2" &
        BRIDGE=$!
        for i in $(seq 100); do
            [ -e "$TMP/tty" ] && break
            sleep 0.1
        done
        [ -e "$TMP/tty" ] || die "rtu_bridge.py does not start"
        WHERE="$TMP/tty:9600"
    fi
    scenario > "$TMP/$name.out"
    wait $DAEMON
    echo "vm0 $?" >> "$TMP/$name.out"
    [ -z "$BRIDGE" ] || kill $BRIDGE
    BRIDGE=
    DAEMON=
}

compare() {
    if diff "$TMP/tcp.out" "$TMP/$1.out" && cmp "$TMP/tcp.bin" "$TMP/$1.bin"; then
        echo "$1: ok"
    else
        echo "$1: DIFFERENT"
        BAD=1
    fi
}

make -s -C lib image IMAGE="$TMP/base.bin" > "$TMP/make.log" 2>&1 || { cat "$TMP/make.log"; die "no image"; }
cp "$TMP/base.bin" "$TMP/host.bin"
mkdir "$TMP/init"
echo 'run [77,1]count 8' > "$TMP/init/INIT.SYS" # RAM for the unit
./ffc -u 77,1 -f "$TMP/base.bin" tests/reg.fs > "$TMP/make.log" 2>&1 || { cat "$TMP/make.log"; die "ffc"; }
./ffs -y -f "$TMP/base.bin" -u 0,1 -w "$TMP/init/INIT.SYS" > "$TMP/make.log" 2>&1 \
    || { cat "$TMP/make.log"; die "ffs"; }
echo ': get 1234 ; : set DROP ;' > "$TMP/get.fs"
./ffc -u 70,1 -f "$TMP/host.bin" "$TMP/get.fs" > "$TMP/make.log" 2>&1 || { cat "$TMP/make.log"; die "ffc"; }
echo 'version 1.0.0' > "$TMP/package.sys"
echo '7 .' > "$TMP/install.sys"
./ffc -u 70,1 -b "$TMP/words.bin" -f "$TMP/host.bin" > "$TMP/make.log" 2>&1 \
    && ./ffs -p "$TMP/reg.pkg" "$TMP/package.sys" "$TMP/words.bin" README.md "$TMP/install.sys" > "$TMP/make.log" 2>&1 \
    || { cat "$TMP/make.log"; die "no package"; }
for i in $(seq 40); do
    echo "$i 1000 $i + 2000 $i + 3000 $i + 4000 $i + 5000 $i + 6000 $i + .s drop drop drop drop drop drop drop"
done > "$TMP/term.in"

play tcp
cat "$TMP/tcp.out"
for i in 5 65535 1234; do
    grep -qx "$i" "$TMP/tcp.out" || { echo "tcp: no $i"; BAD=1; }
done
play rtu 0
compare rtu
play noise 10
compare noise

echo "--- a line of 5 boards, 3 of them have address 1, two UUIDs differ only in the last bit"
PORTS=
LINE=
for i in "2b7dabcd9367bc1d 1" "2b7dabcd9367bc1c 1" "ffffffffffffffff 1" "0000000000000000 2" "8000000000000001 247"; do
    cp "$TMP/base.bin" "$TMP/line.bin"
    : > "$TMP/net.log"
    timeout 600 ./vm0 -l 0 -a "${i#* }" -u "${i% *}" -f "$TMP/line.bin" < /dev/null > /dev/null 2> "$TMP/net.log" &
    LINE="$LINE $!"
    PORT=
    for k in $(seq 100); do
        PORT=$(sed -n 's/^Modbus TCP on .*:\([0-9]*\),.*/\1/p' "$TMP/net.log")
        [ -n "$PORT" ] && break
        sleep 0.1
    done
    [ -n "$PORT" ] || die "vm0 does not start"
    PORTS="$PORTS,$PORT"
done
rm -f "$TMP/tty"
python3 tests/rtu_bridge.py "${PORTS#,}" "$TMP/tty" &
BRIDGE=$!
for i in $(seq 100); do
    [ -e "$TMP/tty" ] && break
    sleep 0.1
done
WHERE="$TMP/tty"
{
    fcl scan
    fcl address 9                               # three answer at once
    fcl address 2b7dabcd9367bc1c 2              # used
    fcl address 2b7dabcd9367bc1c 1              # used by two
    fcl address 2b7dabcd9367bc1c 3
    fcl address ffffffffffffffff 4
    fcl address 5
    fcl -a 5 address 5
    fcl address 1234567812345678 6              # nobody
    fcl address 12 6
    fcl address 248
    fcl -a 3 get 77,1
    fcl scan
} > "$TMP/line.out"
kill $BRIDGE $LINE
BRIDGE=
cat "$TMP/line.out"
cat > "$TMP/line.good" << 'END'
0000000000000000  address 2
2b7dabcd9367bc1c  address 3
2b7dabcd9367bc1d  address 5
8000000000000001  address 247
ffffffffffffffff  address 4
5 board(s)
[exit code 0]
END
tail -n 7 "$TMP/line.out" | diff - "$TMP/line.good" || BAD=1
[ "$(grep -c 'exit code 0' "$TMP/line.out")" = 7 ] || { echo "line: DIFFERENT"; BAD=1; }

echo "--- wrong ports: exit code 1"
WHERE=/dev/null fcl get 1,1
WHERE=/dev/none fcl get 1,1
WHERE=/dev/null:1000 fcl get 1,1
[ $BAD -eq 0 ] && echo "rtu.sh: ok" || echo "rtu.sh: FAILED"
exit $BAD
