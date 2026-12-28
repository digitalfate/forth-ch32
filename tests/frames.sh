#!/bin/bash
# frames.sh port "frame in hex" "length of the answer" ... - sends frames of Modbus TCP to
# 127.0.0.1 one by one and prints the answers
port=$1
shift
exec 3<>"/dev/tcp/127.0.0.1/$port" || exit 1
while [ $# -gt 1 ]; do
    echo "> $1"
    printf "$(echo "$1" | sed 's/ *\([0-9a-f][0-9a-f]\)/\\x\1/g')" >&3
    timeout 5 dd bs=1 count="$2" <&3 2> /dev/null | od -An -v -tx1 -w32
    sleep 0.3
    shift 2
done
