#!/bin/sh
# Build everything and run the tests. All output goes to check.log
# Usage: make tests, or sh check.sh
# The output of the tests must be the same as in tests/check.expected, else exit code 1.
# It is in check.out. If the new output is right: cp check.out tests/check.expected
# It works on all cores, JOBS=1 make tests - on one.
# Only temporary images are used. make creates flash.bin if there is none.

cd "$(dirname "$0")" || exit 1
LC_ALL=C                                       # same order of names on every machine
export LC_ALL
LOG=check.log
TMP=$(mktemp -d) || exit 1
trap 'rm -rf "$TMP"' EXIT
JOBS=${JOBS:-$(nproc)}
WORK="$TMP/.work"                               # not seen in ls
mkdir "$WORK"

# Title of a section, the time is for the table at the end
section() {
    echo "=== $1"
    echo "$(date +%s) $1" >> "$WORK/times"
}

# Sections that took 2 seconds or more
time_table() {
    awk '
        NR > 1 && $1 - t > 1 { printf "%5d s  %s\n", $1 - t, name }
        NR == 1 { first = $1 }
        { t = $1; name = $0; sub(/^[0-9]+ /, "", name) }
        END { printf "%5d s  total, %s jobs\n", t - first, jobs }' jobs="$JOBS" "$WORK/times"
}

run() {
    echo
    echo "\$ $*"
    timeout 60 "$@" < /dev/null
    echo "[exit code $?]"
}

repl() {
    echo
    echo "\$ ./vm -i -f $1 < $2"
    timeout 60 ./vm -i -f "$1" < "$2"
    echo "[exit code $?]"
}

repl0() {
    echo
    echo "\$ ./vm0 -i -f $1 < $2"
    timeout 60 ./vm0 -i -f "$1" < "$2"
    echo "[exit code $?]"
}

boot() {
    echo
    echo "\$ ./vm -f $1 < $2"
    timeout 60 ./vm -f "$1" < "$2"
    echo "[exit code $?]"
}

# program image options: a VM behind a socket, PORT is its port, DAEMON its pid.
# VMOPT= - with the tasks
VMOPT=-i
daemon() {
    prog=$1
    img=$2
    shift 2
    : > "$TMP/net.log"
    timeout 120 "$prog" $VMOPT -l 0 -f "$img" "$@" < /dev/null > /dev/null 2> "$TMP/net.log" &
    DAEMON=$!
    PORT=
    for i in $(seq 100); do
        PORT=$(sed -n 's/^Modbus TCP on .*:\([0-9]*\),.*/\1/p' "$TMP/net.log")
        [ -n "$PORT" ] && break
        sleep 0.1
    done
}

# input options
client() {
    in=$1
    shift
    echo
    echo "\$ ./fcl $* term < $in"
    timeout 60 ./fcl -c "127.0.0.1:$PORT" "$@" term < "$in"
    echo "[exit code $?]"
}

# keys: a person at fcl term, a key or a line every half a second. No screen codes and no \r
human() {
    echo
    echo "\$ ./fcl term, keys: $*"
    {
        sleep 1
        for keys in "$@"; do
            # shellcheck disable=SC2059
            printf "$keys"
            sleep 0.5
        done
    } | timeout 60 script -qec "./fcl -c 127.0.0.1:$PORT term" /dev/null | tr -d '\r' \
        | sed 's/\x1b\[[0-9;?]*[A-Za-z]//g'
    echo
}

# arguments of fcl
fcl() {
    echo
    echo "\$ ./fcl $*"
    timeout 60 ./fcl -c "127.0.0.1:$PORT" "$@"
    echo "[exit code $?]"
}

# versions from to: input for vm, writes cnt.txt many times
versions() {
    echo "UNIT [60,1]"
    for i in $(seq "$1" "$2"); do
        echo "write cnt.txt"
        echo "version $i"
        echo "."
    done
}

# Records of JOURNAL.SYS as numbers, one in a line: scratch, target, check, committed, state.
# Its first sector is in the superblock
journal() {
    sec=$(od -An -v -tu1 -j280 -N4 "$1" | awk '{ print ($3 * 256 + $4) * 4096 }')
    od -An -v -tu1 -w8 -j"$sec" -N16384 "$1" | awk '$8 != 255 { print $1 * 256 + $2, $3 * 256 + $4 }'
}

# How many times was the directory rewritten? It lies before BITMAP.SYS
dir_cleans() {
    journal "$1" | awk '
        { n[$2]++; if ($2 > max) max = $2 }
        END { for (t in n) if (t + 0 < max) sum += n[t]; print sum + 0 }'
}

# image [directory]: is keep.txt in the image still the same?
same_keep() {
    dir=${2:-$TMP/out}
    rm -f "$dir/keep.txt"
    mkdir -p "$dir"
    ./ffs -y -f "$1" -O "$dir" -r '[60,1]keep.txt' > /dev/null 2>&1
    head -c "$(wc -c < "$TMP/keep.txt")" "$dir/keep.txt" 2>/dev/null | cmp -s - "$TMP/keep.txt"
}

# $TMP/bad.fs has an error: ffc must not change the image err1.bin
refused() {
    echo
    cat "$TMP/bad.fs"
    cp "$TMP/err1.bin" "$TMP/err2.bin"
    run ./ffc -f "$TMP/err2.bin" "$TMP/bad.fs"
    cmp "$TMP/err1.bin" "$TMP/err2.bin" && echo "the image is the same"
}

# Words with their tokens
word_list() {
    ./ffc -f "$1" -W | grep '^0x' | sort
}

# Page 0 with its entry bits, byte by byte
page0() {
    od -An -v -tx1 -j4096 -N4 "$1"
    od -An -v -tx1 -j8192 -N256 "$1"
}

# How many times was this sector rewritten?
rewrites() {
    journal "$1" | awk -v t="$2" '$2 == t { n++ } END { print n + 0 }'
}

# STEP=7 - every 7th change only
# WORDS=file - at the end the words must be the same as in this file
# PAGE0=file - the same for page 0
# VM=./vm0 - the VM without the compiler
STEP=1
WORDS=
PAGE0=
VM=./vm

# directory change image input after text: one power loss. The directory gets
# code - the exit code of vm, bad - what is wrong, if it is
cut_one() {
    rm -rf "$1"
    mkdir "$1"
    cp "$3" "$1/cut.bin"
    timeout 60 $VM -i -k "$2" -f "$1/cut.bin" < "$4" > "$1/out1" 2>&1
    echo $? > "$1/code"
    timeout 60 $VM -i -f "$1/cut.bin" < "$5" > "$1/out2" 2>&1
    if [ $? -ne 0 ] || grep -q 'VM Error' "$1/out2" || ! grep -q "$6" "$1/out2" \
        || ! same_keep "$1/cut.bin" "$1/keep" \
        || { [ -n "$WORDS" ] && ! word_list "$1/cut.bin" | cmp -s - "$WORDS"; } \
        || { [ -n "$PAGE0" ] && ! page0 "$1/cut.bin" | cmp -s - "$PAGE0"; }; then
        { echo "FAILED at change $2:"; tail -n 5 "$1/out1"; cat "$1/out2"; } > "$1/bad"
    fi
}

# cuts max image input after text: power loss at the 1st, 2nd, ... change of the flash.
# Then vm starts again with the input 'after', it must print 'text' and no errors
cuts() {
    n=0
    failed=0
    code=3
    while [ $code -eq 3 ] && [ $n -lt "$1" ]; do
        # JOBS changes at once, then their results in the order of changes
        count=0
        next=$n
        while [ $count -lt "$JOBS" ] && [ $next -lt "$1" ]; do
            count=$((count + 1))
            next=$((next + STEP))
            cut_one "$WORK/$count" $next "$2" "$3" "$4" "$5" &
        done
        wait
        i=0
        while [ $code -eq 3 ] && [ $i -lt $count ]; do
            i=$((i + 1))
            n=$((n + STEP))
            code=$(cat "$WORK/$i/code")
            if [ -f "$WORK/$i/bad" ]; then
                failed=$((failed + 1))
                [ $failed -le 3 ] && cat "$WORK/$i/bad"
            fi
        done
    done
    echo "changes: $n, the last exit code $code (must be 0), failed: $failed (must be 0)"
}

# version answer: the unit [70,1] on the host with CREATE and DOES>, then its package
host_unit() {
    cp "$TMP/n33.bin" "$TMP/host.bin"
    {
        echo "NEW_UNIT [70,1]"
        [ "$1" = 2 ] && echo ": extra 5 0 do i . loop ;"
        echo ": const create , does> @ ;"
        echo "$2 const answer"
        echo "create tab $1 , -1 ,"
        echo ": long .\" a long string takes several slots of the page, so other words go after it\" ;"
        echo ": sq dup * ;"
        echo ": show .\" ver-$1 \" answer . tab @ . tab 4 + @ . 3 sq . space ;"
        [ "$1" = 2 ] && echo ": more long extra show ;"
    } > "$TMP/host.in"
    repl "$TMP/host.bin" "$TMP/host.in"
    if [ "$1" = 2 ]; then
        cp "$TMP/host.in" "$TMP/pack/answer.fs"
        echo "show" > "$TMP/pack/install.sys"
        pack "$TMP/v2.pkg" 70,1 "$TMP/host.bin" "version 2.0.0" "$TMP/pack/answer.fs" "$TMP/pack/install.sys"
    else
        pack "$TMP/v1.pkg" 70,1 "$TMP/host.bin" "version 1.0.0"
    fi
}

# package unit image lines-of-package.sys [files]: the words of the unit and the files
pack() {
    package=$1
    printf '%b\n' "$4" > "$TMP/pack/package.sys"
    rm -f "$TMP/pack/words.bin"
    run ./ffc -u "$2" -b "$TMP/pack/words.bin" -f "$3"
    shift 4
    run ./ffs -p "$package" "$TMP/pack/package.sys" "$TMP/pack/words.bin" "$@"
}

# image unit file [name]: puts a package into the unit
place() {
    cp "$3" "$TMP/pack/${4:-app.pkg}"
    run ./ffs -y -f "$1" -u "$2" -w "$TMP/pack/${4:-app.pkg}"
}

tests() {
    mkdir "$TMP/pack"
    section "t5: compiled by ffc"
    run ./ffc -y -f "$TMP/n1.bin" tests/t0.fs tests/t5.fs
    run ./vm -f "$TMP/n1.bin" -e t5

    section "t5: compiled by the REPL"
    run ./ffc -y -f "$TMP/n2.bin" tests/t0.fs
    { echo "UNIT [*,*]"; cat tests/t5.fs; echo t5; } > "$TMP/t5.in"
    repl "$TMP/n2.bin" "$TMP/t5.in"

    section "t6, t7: tail calls, compiled by ffc"
    run ./ffc -y -f "$TMP/n5.bin" tests/t0.fs tests/t6.fs tests/t7.fs
    run ./vm -f "$TMP/n5.bin" -e t6
    run ./vm -f "$TMP/n5.bin" -e t7
    run ./ffc -f "$TMP/n5.bin" -x
    run ./ffc -f "$TMP/n5.bin" -d

    section "t6: compiled by the REPL"
    run ./ffc -y -f "$TMP/n6.bin" tests/t0.fs
    { echo "UNIT [*,*]"; cat tests/t6.fs; echo t6; } > "$TMP/t6.in"
    repl "$TMP/n6.bin" "$TMP/t6.in"
    run ./ffc -f "$TMP/n6.bin" -x
    run ./ffc -f "$TMP/n6.bin" -d

    section "replace: rcall must print 1, then 4"
    run ./ffc -y -f "$TMP/n3.bin" tests/t0.fs tests/rep1.fs
    run ./vm -f "$TMP/n3.bin" -e rcall
    echo "--- without -r: must be refused"
    run ./ffc -f "$TMP/n3.bin" tests/rep2.fs
    echo "--- with -r"
    run ./ffc -r -f "$TMP/n3.bin" tests/rep2.fs
    run ./vm -f "$TMP/n3.bin" -e rcall
    echo "--- rtail calls rval with JUMP: 4"
    echo "rtail ." > "$TMP/rt.in"
    repl "$TMP/n3.bin" "$TMP/rt.in"
    run ./ffc -f "$TMP/n3.bin" -x
    run ./ffc -f "$TMP/n3.bin" -d

    section "WORDS, SEE, HELP, DEBUG"
    run ./vm -h
    run ./ffc -y -f "$TMP/n7.bin" tests/t0.fs tests/t6.fs
    echo "--- the text of HELP is a file of the image, there is none yet"
    printf 'help\nhelp dup\nhelp nosuchword\nsee dup\n' > "$TMP/help.in"
    repl "$TMP/n7.bin" "$TMP/help.in"
    run ./ffs -y -f "$TMP/n7.bin" -u 1,5 -w lib/help.txt
    repl "$TMP/n7.bin" tests/words.fs
    echo "--- two letters of UTF-8: ?? is an unknown word. One letter and a backspace: 3"
    printf '\320\277\321\200\n\320\277\1773 .\n' > "$TMP/utf.in"
    repl "$TMP/n7.bin" "$TMP/utf.in"

    section "units: outer must print 8, then 12"
    run ./ffc -y -f "$TMP/n8.bin" tests/t0.fs
    run ./ffc -u 10,1 -f "$TMP/n8.bin" tests/u1.fs tests/u2.fs
    run ./ffc -f "$TMP/n8.bin" tests/u4.fs
    repl "$TMP/n8.bin" tests/see.fs
    run ./ffs -f "$TMP/n8.bin"
    cp "$TMP/n8.bin" "$TMP/n9.bin"
    cp "$TMP/n8.bin" "$TMP/n16.bin"
    echo "--- -r does not touch units: uval of [*,*] is one more word, outer prints 8"
    run ./ffc -r -f "$TMP/n16.bin" tests/u3.fs
    run ./ffc -f "$TMP/n16.bin" -x uval
    run ./ffc -f "$TMP/n16.bin" -x '[10,1]uval' '[10,1]nosuch'
    run ./vm -f "$TMP/n16.bin" -e outer
    echo "--- version 2"
    run ./ffc -u '[10,1]' -f "$TMP/n8.bin" tests/u3.fs tests/u2.fs
    echo "--- utext is unknown now"
    repl "$TMP/n8.bin" tests/see.fs
    run ./ffs -f "$TMP/n8.bin"
    run ./ffc -f "$TMP/n8.bin" -W
    run ./ffc -f "$TMP/n8.bin" -d
    echo "--- the unit is gone: outer stops with an error"
    cp "$TMP/n8.bin" "$TMP/n16.bin"
    run ./ffc -D 10,1 -f "$TMP/n16.bin"
    run ./vm -f "$TMP/n16.bin" -e outer
    echo "--- a direct call of another unit: must be refused"
    run ./ffc -f "$TMP/n8.bin" tests/u6.fs
    echo "--- uold is gone: outer prints 12, useold stops with an error"
    run ./ffc -f "$TMP/n9.bin" tests/u5.fs
    run ./ffc -u 10,1 -f "$TMP/n9.bin" tests/u3.fs tests/u2.fs
    run ./vm -f "$TMP/n9.bin" -e outer
    run ./vm -f "$TMP/n9.bin" -e useold
    echo "--- delete a unit: only the words of t0.fs stay"
    run ./ffc -y -f "$TMP/n10.bin" tests/t0.fs
    run ./ffc -u 10,1 -f "$TMP/n10.bin" tests/u1.fs tests/u2.fs
    run ./ffc -D 10,1 -f "$TMP/n10.bin"
    run ./ffc -f "$TMP/n10.bin" -W
    run ./ffs -f "$TMP/n10.bin"
    echo "--- wrong UIC"
    run ./ffc -u 0,1 -f "$TMP/n10.bin" tests/u1.fs

    section "units in the REPL"
    cp "$TMP/n8.bin" "$TMP/n17.bin"
    repl "$TMP/n17.bin" tests/units.fs
    echo "--- 43, then 5, then an error"
    run ./vm -f "$TMP/n17.bin" -e '[20,1]main'
    run ./vm -f "$TMP/n17.bin" -e main
    run ./vm -f "$TMP/n17.bin" -e far
    echo "--- unit [30,1] has its own uval: 112"
    run ./ffc -u 30,1 -f "$TMP/n17.bin" tests/u7.fs
    run ./vm -f "$TMP/n17.bin" -e '[30,1]main'
    run ./ffc -f "$TMP/n17.bin" -W
    run ./ffc -f "$TMP/n17.bin" -x main far
    run ./ffc -f "$TMP/n17.bin" -d '[20,1]far'
    echo "--- compact copy: 43 and 112"
    run ./ffc -c "$TMP/n18.bin" -f "$TMP/n17.bin"
    run ./vm -f "$TMP/n18.bin" -e '[20,1]main'
    run ./vm -f "$TMP/n18.bin" -e '[30,1]main'
    echo "--- words without source: must ask and change nothing, then -y"
    run ./ffc -D 20,1 -f "$TMP/n17.bin"
    run ./vm -f "$TMP/n17.bin" -e '[20,1]main'
    run ./ffc -y -D 20,1 -f "$TMP/n17.bin"
    run ./vm -f "$TMP/n17.bin" -e '[20,1]main'

    section "INIT.SYS and tasks"
    run ./ffc -y -f "$TMP/n19.bin" tests/t0.fs
    echo "--- no INIT.SYS: only the prompt; blink is unknown to ffc"
    echo "tasks" > "$TMP/tasks.in"
    boot "$TMP/n19.bin" "$TMP/tasks.in"
    run ./ffc -f "$TMP/n19.bin" tests/i5.fs
    for u in 40 41 42 43; do
        run ./ffc -u $u,1 -f "$TMP/n19.bin" tests/i$u.fs
    done
    cp "$TMP/n19.bin" "$TMP/n20.bin"
    run ./ffs -y -f "$TMP/n19.bin" -u 0,1 -w tests/INIT.SYS
    run ./ffc -f "$TMP/n19.bin" tests/i5.fs
    run ./ffc -f "$TMP/n19.bin" -x vianame
    boot "$TMP/n19.bin" tests/tasks.fs
    echo "--- an error of a task does not touch what the console has begun: REWRITE-END is right"
    echo ': late MY @ 0= IF MS@ MY ! THEN MS@ MY @ - 1500 > IF 1 0 / . THEN ;' > "$TMP/late.fs"
    echo 'run [5,1]late 4' > "$TMP/INIT.SYS"
    run ./ffc -u 5,1 -f "$TMP/late.bin" "$TMP/late.fs"
    run ./ffs -y -f "$TMP/late.bin" -u 0,1 -w "$TMP/INIT.SYS"
    { echo '20 REWRITE'; sleep 3; echo 'REWRITE-END 5 .'; } | ./vm -f "$TMP/late.bin"
    echo "--- -i: no tasks; -e: only this word"
    repl "$TMP/n19.bin" "$TMP/tasks.in"
    run ./vm -f "$TMP/n19.bin" -e blink:show
    echo "--- compact copy has INIT.SYS too"
    run ./ffc -c "$TMP/n21.bin" -f "$TMP/n19.bin"
    boot "$TMP/n21.bin" "$TMP/tasks.in"
    echo "--- a hung task: the second Ctrl-C stops it, the other one works"
    cp tests/hung.sys "$TMP/INIT.SYS"
    run ./ffs -y -f "$TMP/n20.bin" -u 0,1 -w "$TMP/INIT.SYS"
    { sleep 3; echo tasks; echo "UNIT [40,1]"; echo "my @ 1 > ."; } | ./vm -f "$TMP/n20.bin" &
    pid=$!
    sleep 1
    kill -INT $pid
    sleep 1
    kill -INT $pid
    sleep 2
    kill -9 $pid 2>/dev/null                    # only if it still hangs
    wait $pid
    echo "[exit code $?]"
    echo "--- nobody stops it: the VM ends after 5 seconds"
    sleep 20 | ./vm -f "$TMP/n20.bin" &
    pid=$!
    wait $pid
    echo "[exit code $?]"

    section "files, LOAD and FORGET"
    cp "$TMP/n19.bin" "$TMP/n22.bin"
    boot "$TMP/n22.bin" tests/files.fs
    echo "--- the same words after a restart"
    boot "$TMP/n22.bin" tests/files2.fs
    run ./ffs -f "$TMP/n22.bin"
    run ./ffc -f "$TMP/n22.bin" -W
    run ./ffc -c "$TMP/n23.bin" -f "$TMP/n22.bin"
    boot "$TMP/n23.bin" tests/files2.fs

    section "small image: 200 versions of a file, erase of sectors and of the directory"
    seq 1 2000 > "$TMP/keep.txt"
    run ./ffs -y -f "$TMP/n24.bin" -s 356k -e 2
    run ./ffc -y -f "$TMP/n24.bin" tests/t0.fs
    run ./ffs -f "$TMP/n24.bin" -u 60,1 -w "$TMP/keep.txt"
    versions 1 200 > "$TMP/versions.in"
    { cat "$TMP/versions.in"; echo "cat cnt.txt"; echo files; } > "$TMP/n24.in"
    timeout 60 ./vm -i -f "$TMP/n24.bin" < "$TMP/n24.in" > "$TMP/n24.out" 2>&1
    echo "[exit code $?]"
    grep -c 'VM Error' "$TMP/n24.out"
    tail -n 12 "$TMP/n24.out"
    run ./ffs -f "$TMP/n24.bin"
    same_keep "$TMP/n24.bin" && echo "keep.txt is the same"

    section "power loss at every change of the flash"
    # 12 versions erase the sectors of deleted files. Find such 12 that clean the directory too
    versions 201 212 > "$TMP/cut.in"
    i=0
    while [ $i -lt 20 ]; do
        i=$((i + 1))
        cp "$TMP/n24.bin" "$TMP/n25.bin"
        timeout 60 ./vm -i -f "$TMP/n25.bin" < "$TMP/cut.in" > /dev/null 2>&1
        [ "$(dir_cleans "$TMP/n25.bin")" -gt "$(dir_cleans "$TMP/n24.bin")" ] && break
        mv "$TMP/n25.bin" "$TMP/n24.bin"
    done
    echo "directory cleanings: $(dir_cleans "$TMP/n24.bin"), after 12 more versions: $(dir_cleans "$TMP/n25.bin")"
    printf 'UNIT [60,1]\nwrite cnt.txt\nafter\n.\ncat cnt.txt\n' > "$TMP/after.in"
    cuts 1500 "$TMP/n24.bin" "$TMP/cut.in" "$TMP/after.in" '^after'
    echo "--- the same during LOAD: one of the versions must work"
    { echo "NEW_UNIT [61,1]"; echo "write v.fs"; echo ': ver ." ver-1 " ;'; echo ": two ver ver ;"; echo "."; echo "load v.fs"
      echo "write v.fs"; echo ': ver ." ver-2 " ;'; echo ": two ver ver ;"; echo "."; } > "$TMP/v.in"
    repl "$TMP/n24.bin" "$TMP/v.in"
    printf 'UNIT [61,1]\nload v.fs\n' > "$TMP/cut.in"
    printf 'UNIT [61,1]\ntwo\nload v.fs\ntwo\n' > "$TMP/after.in"
    cuts 200 "$TMP/n24.bin" "$TMP/cut.in" "$TMP/after.in" 'two ver-\([12]\) ver-\1 '

    section "clean.fs: space of deleted words"
    cp "$TMP/n22.bin" "$TMP/n26.bin"
    run ./ffs -f "$TMP/n26.bin" -u 60,1 -w "$TMP/keep.txt"
    run ./ffc -u 1,1 -f "$TMP/n26.bin" lib/clean.fs
    word_list "$TMP/n26.bin" > "$TMP/words.txt"
    cp "$TMP/n26.bin" "$TMP/n27.bin"
    ./ffc -f "$TMP/n27.bin" -W | grep Dictionary
    boot "$TMP/n27.bin" tests/clean.fs
    echo "--- after clean: the same tokens, no deleted entries"
    cp "$TMP/n26.bin" "$TMP/n28.bin"
    run ./vm -f "$TMP/n28.bin" -e '[1,1]clean'
    ./ffc -f "$TMP/n28.bin" -W | grep -E 'Dictionary|Total'
    word_list "$TMP/n28.bin" | cmp - "$TMP/words.txt" && echo "the words are the same"
    echo "--- once more: 0 sectors"
    run ./vm -f "$TMP/n28.bin" -e '[1,1]clean'
    echo "--- 60 times LOAD, clean after every 20"
    echo "UNIT blink" > "$TMP/load60.in"
    for i in $(seq 1 60); do
        echo "load i40.fs more.fs"
        [ $((i % 20)) -eq 0 ] && echo "[1,1]clean execute"
    done >> "$TMP/load60.in"
    echo "twice2 answer ." >> "$TMP/load60.in"
    timeout 60 ./vm -i -f "$TMP/n28.bin" < "$TMP/load60.in" > "$TMP/load60.out" 2>&1
    echo "[exit code $?]"
    grep -E 'VM Error|sectors written|answer' "$TMP/load60.out"
    ./ffc -f "$TMP/n28.bin" -W | tail -n +2
    run ./ffc -f "$TMP/n28.bin" -d '[40,1]twice2' '[1,1]pack'
    echo "--- ffc and vm add words to the cleaned image: 1, then show show show 43"
    echo ": added 1 . ;" > "$TMP/added.fs"
    run ./ffc -f "$TMP/n28.bin" "$TMP/added.fs"
    printf 'added\nUNIT blink\ntwice2 answer .\n: more 2 . ; more added\n' > "$TMP/added.in"
    repl "$TMP/n28.bin" "$TMP/added.in"
    run ./ffc -c "$TMP/n29.bin" -f "$TMP/n28.bin"
    run ./vm -f "$TMP/n29.bin" -e '[1,1]clean'
    echo "--- power loss during clean"
    echo "[1,1]clean execute" > "$TMP/cut.in"
    printf 'UNIT blink\ntwice2 answer .\n[1,1]clean execute\ntwice2 answer .\n' > "$TMP/after.in"
    STEP=7
    WORDS="$TMP/words.txt"
    cuts 6000 "$TMP/n26.bin" "$TMP/cut.in" "$TMP/after.in" 'show show show 43'
    STEP=1
    WORDS=

    section "JOURNAL.SYS: 2 * 1100 rewrites, it has 2048 records"
    run ./ffc -y -f "$TMP/n30.bin" tests/t0.fs
    run ./ffs -f "$TMP/n30.bin" -u 60,1 -w "$TMP/keep.txt"
    echo ": turns 0 DO 1 REWRITE 0x80001000 SWAP 4096 PROGRAM REWRITE-END LOOP ;" > "$TMP/turns.fs"
    run ./ffc -f "$TMP/n30.bin" "$TMP/turns.fs"
    word_list "$TMP/n30.bin" > "$TMP/words.txt"
    cp "$TMP/n30.bin" "$TMP/n31.bin"
    printf '1100 turns\n50 5 + .\n' > "$TMP/turns.in"
    repl "$TMP/n31.bin" "$TMP/turns.in"
    repl "$TMP/n31.bin" "$TMP/turns.in"
    echo "records: $(journal "$TMP/n31.bin" | wc -l) (must be 1688), scratch sectors: $(journal "$TMP/n31.bin" | cut -d' ' -f1 | sort -u | wc -l)"
    word_list "$TMP/n31.bin" | cmp - "$TMP/words.txt" && echo "the words are the same"
    same_keep "$TMP/n31.bin" && echo "keep.txt is the same"
    run ./ffs -f "$TMP/n31.bin"
    echo "--- power loss when the journal goes to the next sector, then from the last to the first"
    for s in 508 1536; do
        printf '%s turns\n' $s > "$TMP/turns.in"
        timeout 60 ./vm -i -f "$TMP/n30.bin" < "$TMP/turns.in" > /dev/null 2>&1
        echo "[exit code $?], records: $(journal "$TMP/n30.bin" | wc -l)"
        echo "6 turns" > "$TMP/cut.in"
        printf '2 turns\n50 5 + .\n' > "$TMP/after.in"
        STEP=5
        WORDS="$TMP/words.txt"
        cuts 2000 "$TMP/n30.bin" "$TMP/cut.in" "$TMP/after.in" '55 '
        STEP=1
        WORDS=
    done

    section "make image: words of page 0 and the unit [1,1]"
    run make image IMAGE="$TMP/n32.bin"
    run ./ffs -f "$TMP/n32.bin"
    run ./ffc -f "$TMP/n32.bin" -d cr type
    run ./ffc -c "$TMP/n33.bin" -f "$TMP/n32.bin"
    repl "$TMP/n32.bin" tests/system.fs
    echo "--- the same in the compact copy"
    repl "$TMP/n33.bin" tests/system.fs
    echo "--- after clean: Hello, 6, then 12 from ffc"
    run ./vm -f "$TMP/n32.bin" -e '[1,1]clean'
    printf 'UNIT [50,1]\nhello six .\n' > "$TMP/sys.in"
    repl "$TMP/n32.bin" "$TMP/sys.in"
    printf ': twelve 11 1+ ;\n: show twelve . cr ;\n' > "$TMP/sys.fs"
    run ./ffc -u 51,1 -f "$TMP/n32.bin" "$TMP/sys.fs"
    run ./vm -f "$TMP/n32.bin" -e '[51,1]show'

    echo "--- ffc -S for the second time: an error, the image is not changed"
    cp "$TMP/n32.bin" "$TMP/n35.bin"
    echo ": newsys 1 . ;" > "$TMP/newsys.fs"
    run ./ffc -y -f "$TMP/n35.bin" -S "$TMP/newsys.fs"
    cmp "$TMP/n32.bin" "$TMP/n35.bin" && echo "the image is the same"

    section "clean.fs: dead words in the sector of page 0"
    run ./ffs -f "$TMP/n32.bin" -u 60,1 -w "$TMP/keep.txt"
    cat > "$TMP/dead.in" << 'EOF'
UNIT [50,1]
: all 1 2 tuck . . . -7 abs . 3 8 max . s" Hi" type 2 spaces 5 1- . ;
forget hello
forget six
all
EOF
    repl "$TMP/n32.bin" "$TMP/dead.in"
    word_list "$TMP/n32.bin" > "$TMP/words.txt"
    page0 "$TMP/n32.bin" > "$TMP/page0.txt"
    cp "$TMP/n32.bin" "$TMP/n34.bin"
    echo "rewrites before: code $(rewrites "$TMP/n34.bin" 2), bits $(rewrites "$TMP/n34.bin" 1) (must be 0, 0)"
    run ./vm -f "$TMP/n34.bin" -e '[1,1]clean'
    echo "rewrites after: code $(rewrites "$TMP/n34.bin" 2), bits $(rewrites "$TMP/n34.bin" 1) (must be 1, 1)"
    page0 "$TMP/n34.bin" | cmp - "$TMP/page0.txt" && echo "page 0 is the same"
    word_list "$TMP/n34.bin" | cmp - "$TMP/words.txt" && echo "the words are the same"
    same_keep "$TMP/n34.bin" && echo "keep.txt is the same"
    echo "--- once more: 0 sectors, then 2 1 2 7 8 Hi  4"
    run ./vm -f "$TMP/n34.bin" -e '[1,1]clean'
    printf 'UNIT [50,1]\nall\n' > "$TMP/sys.in"
    repl "$TMP/n34.bin" "$TMP/sys.in"
    echo "--- power loss during this clean"
    echo "[1,1]clean execute" > "$TMP/cut.in"
    printf 'UNIT [50,1]\nall\n[1,1]clean execute\nall 99 .\n' > "$TMP/after.in"
    STEP=3
    WORDS="$TMP/words.txt"
    PAGE0="$TMP/page0.txt"
    cuts 3000 "$TMP/n32.bin" "$TMP/cut.in" "$TMP/after.in" 'all 99 \. 2 1 2 7 8 Hi  4 99 '
    STEP=1
    WORDS=
    PAGE0=

    section "I2C, there are no chips on the host"
    run ./ffc -y -f "$TMP/i2c.bin" -S lib/system.fs
    run ./ffc -f "$TMP/i2c.bin" -u 31,1 examples/i2c.fs
    run ./ffc -f "$TMP/i2c.bin" -u 31,2 examples/rtc.fs
    repl "$TMP/i2c.bin" tests/i2c.fs

    section "PIN-MODE PIN! PIN@: only for other platforms, the VM of the host stops at them"
    run ./ffc -y -f "$TMP/pins.bin" -S lib/system.fs
    run ./ffc -f "$TMP/pins.bin" examples/pins.fs
    run ./ffc -f "$TMP/pins.bin" -x blink
    repl "$TMP/pins.bin" tests/pins.fs

    section "HERE ALLOT UNUSED: ws-demo must print 3040 232 3040"
    run ./ffc -y -f "$TMP/n11.bin" tests/t0.fs tests/ws2812.fs
    run ./vm -f "$TMP/n11.bin" -e ws-demo
    repl "$TMP/n11.bin" tests/allot.fs
    run ./ffc -f "$TMP/n11.bin" -x ws-demo

    section "create.fs and dup.fs"
    run ./ffc -y -f "$TMP/n4.bin" tests/t0.fs
    repl "$TMP/n4.bin" tests/create.fs
    repl "$TMP/n4.bin" tests/dup.fs
    run ./ffc -f "$TMP/n4.bin" -d

    section "compact copy: units, erased words, long files"
    seq 1 12000 > "$TMP/big.txt"
    head -c 57344 "$TMP/big.txt" > "$TMP/mid.txt"
    run ./ffs -f "$TMP/n8.bin" -u 10,2 -w "$TMP/big.txt" "$TMP/mid.txt"
    run ./ffc -c "$TMP/n12.bin" -f "$TMP/n8.bin"
    run ./ffs -f "$TMP/n8.bin"
    run ./ffs -f "$TMP/n12.bin"
    run ./ffc -f "$TMP/n12.bin" -W
    run ./ffc -f "$TMP/n12.bin" -d
    echo "--- the same as before: outer prints 12"
    repl "$TMP/n12.bin" tests/see.fs
    echo "--- the files must be equal: exit code 0"
    mkdir "$TMP/a" "$TMP/b"
    run ./ffs -y -f "$TMP/n8.bin" -O "$TMP/a" -r big.txt mid.txt u2.fs u3.fs
    run ./ffs -y -f "$TMP/n12.bin" -O "$TMP/b" -r big.txt mid.txt u2.fs u3.fs
    run diff -r "$TMP/a" "$TMP/b"
    echo "--- compacting twice changes nothing: exit code 0"
    run ./ffc -c "$TMP/n13.bin" -f "$TMP/n12.bin"
    run cmp "$TMP/n12.bin" "$TMP/n13.bin"
    echo "--- the new image can be changed: 12 12, then unit [10,1] again"
    { echo "UNIT [*,*]"; echo ": again outer outer ; again"; } > "$TMP/again.in"
    repl "$TMP/n12.bin" "$TMP/again.in"
    run ./ffc -u 10,1 -f "$TMP/n12.bin" tests/u3.fs tests/u2.fs
    run ./vm -f "$TMP/n12.bin" -e again

    section "compact copy: CREATE and DOES>"
    run ./ffc -c "$TMP/n14.bin" -f "$TMP/n4.bin"
    repl "$TMP/n14.bin" tests/compact.fs
    run ./ffc -f "$TMP/n14.bin" -d
    echo "--- n14.bin exists: must be refused"
    run ./ffc -c "$TMP/n14.bin" -f "$TMP/n4.bin"
    echo "--- into itself"
    run ./ffc -y -c "$TMP/n4.bin" -f "$TMP/n4.bin"
    repl "$TMP/n4.bin" tests/compact.fs
    echo "--- wrong options, no image: exit code 1"
    run ./ffc -c "$TMP/n15.bin" -W
    run ./ffc -c "$TMP/n15.bin" -f "$TMP/none.bin"
    run ls "$TMP"

    section "VM without the compiler, as on CH32V006: words of ffc work, no new ones"
    run ./ffc -y -f "$TMP/m1.bin" tests/t0.fs tests/t6.fs tests/t7.fs
    run ./vm0 -f "$TMP/m1.bin" -e t6
    run ./vm0 -f "$TMP/m1.bin" -e t7
    echo "--- CREATEd words of the image work too"
    cp "$TMP/n14.bin" "$TMP/m2.bin"
    repl0 "$TMP/m2.bin" tests/compact.fs
    echo "--- all of these are refused, then 3"
    run ./ffs -y -f "$TMP/m1.bin" -u 1,5 -w lib/help.txt
    repl0 "$TMP/m1.bin" tests/nocomp.fs

    section "package of a unit: words with CREATE and DOES> from the REPL"
    cp "$TMP/n18.bin" "$TMP/m3.bin"
    run ./ffc -u 20,1 -b "$TMP/u20.bin" -f "$TMP/m3.bin"
    od -An -v -tx1z -w16 "$TMP/u20.bin"
    cmp "$TMP/m3.bin" "$TMP/n18.bin" && echo "the image is not changed"
    echo "--- other tokens in the image, the same package"
    run ./ffc -c "$TMP/m4.bin" -f "$TMP/n17.bin"
    run ./ffc -u 30,1 -b "$TMP/u30a.bin" -f "$TMP/n17.bin"
    run ./ffc -u 30,1 -b "$TMP/u30b.bin" -f "$TMP/m4.bin"
    cmp "$TMP/u30a.bin" "$TMP/u30b.bin" && echo "the words are the same"
    word_list "$TMP/n17.bin" | grep '30,1'
    word_list "$TMP/m4.bin" | grep '30,1'
    run ./ffc -u 1,1 -b "$TMP/u1.bin" -f "$TMP/n32.bin"
    echo "--- no such unit, no -u, no image: exit code 1"
    run ./ffc -u 77,1 -b "$TMP/bad.bin" -f "$TMP/m3.bin"
    run ./ffc -b "$TMP/bad.bin" -f "$TMP/m3.bin"
    run ./ffc -u 20,1 -b "$TMP/bad.bin" -f "$TMP/none.bin"
    ls "$TMP/bad.bin" "$TMP/none.bin" 2>/dev/null

    section "ffs -p: a package of files"
    echo "version 1.0.0" > "$TMP/pack/package.sys"
    echo "hello" > "$TMP/pack/a.txt"
    run ./ffs -p "$TMP/files.pkg" "$TMP/pack/a.txt" "$TMP/pack/package.sys"
    od -An -v -tx1z -w16 "$TMP/files.pkg"
    run ./ffs -t "$TMP/files.pkg"
    echo "--- wrong packages: exit code 1, no file"
    run ./ffs -p "$TMP/bad.pkg" "$TMP/pack/a.txt"
    run ./ffs -p "$TMP/bad.pkg" "$TMP/pack/package.sys" "$TMP/pack/a.txt" "$TMP/pack/a.txt"
    run ./ffs -p "$TMP/bad.pkg" "$TMP/pack/package.sys" "$TMP/files.pkg"
    run ./ffs -p "$TMP/bad.pkg" "$TMP/pack/package.sys" "$TMP/none.bin"
    cp "$TMP/pack/a.txt" "$TMP/pack/words.bin"
    run ./ffs -p "$TMP/bad.pkg" "$TMP/pack/package.sys" "$TMP/pack/words.bin"
    for s in "" "1.0.0" "version 1.0" "version 1.0.0.0" "version 256.0.0" "version 0.0.65536" "version a.b.c" \
        "version 1.0.0\nneeds 1.0.0" "version 1.0.0\nneeds vm" "version 1.0.0\nneeds 300,1 1.0.0" \
        "version 1.0.0\nneeds vm 1.0.0 x" "version 1.0.0\nother"; do
        printf '%b\n' "$s" > "$TMP/pack/package.sys"
        printf '%b\n' "$s"
        run ./ffs -p "$TMP/bad.pkg" "$TMP/pack/package.sys"
    done
    ls "$TMP/bad.pkg" 2>/dev/null
    sed 's/hello/hellO/' "$TMP/files.pkg" > "$TMP/bad.pkg"
    run ./ffs -t "$TMP/bad.pkg"
    rm "$TMP/bad.pkg"

    section "install.fs on the VM without the compiler: ver-1 42, then ver-2 43"
    host_unit 1 42
    host_unit 2 43
    cp "$TMP/n32.bin" "$TMP/b1.bin"
    place "$TMP/b1.bin" 70,1 "$TMP/v1.pkg"
    printf '70 1 [1,2]install execute\nUNIT [70,1]\nshow\nwords\nfiles\n' > "$TMP/board.in"
    repl0 "$TMP/b1.bin" "$TMP/board.in"
    place "$TMP/b1.bin" 70,1 "$TMP/v2.pkg"
    cp "$TMP/b1.bin" "$TMP/b2.bin"
    printf 'UNIT [70,1]\nshow\n70 1 [1,2]install execute\nshow more\n.s\n' > "$TMP/board.in"
    printf '[1,1]clean execute\nshow more\nwords\n70 1 [1,2]install execute\nshow\nfiles\n' >> "$TMP/board.in"
    repl0 "$TMP/b2.bin" "$TMP/board.in"
    run ./ffc -f "$TMP/b2.bin" -W
    run ./ffc -u 70,1 -b "$TMP/back.bin" -f "$TMP/b2.bin"
    cmp "$TMP/back.bin" "$TMP/pack/words.bin" && echo "the words are the same as in the package"
    mkdir "$TMP/back"
    run ./ffs -f "$TMP/b2.bin" -O "$TMP/back" -r '[70,1]answer.fs'
    find "$TMP/back" -name answer.fs -exec cmp -n 292 {} "$TMP/pack/answer.fs" \; -exec echo "the source is the same" \;

    echo "--- wrong packages: the old words stay, show must print ver-1"
    { head -c 100 "$TMP/v2.pkg"; printf 'X'; tail -c +102 "$TMP/v2.pkg"; } > "$TMP/broken.pkg"
    pack "$TMP/u20.pkg" 20,1 "$TMP/m3.bin" "version 1.0.0"
    printf 'PKG1 old' > "$TMP/old.pkg"
    echo "some text" > "$TMP/text.pkg"
    cp "$TMP/b1.bin" "$TMP/b3.bin"
    printf '70 1 [1,2]install execute\n[70,1]show execute\n' > "$TMP/board.in"
    for s in broken u20 old text; do
        place "$TMP/b3.bin" 70,1 "$TMP/$s.pkg"
        repl0 "$TMP/b3.bin" "$TMP/board.in"
    done
    place "$TMP/b3.bin" 70,1 "$TMP/v2.pkg" b.PKG
    { cat "$TMP/board.in"; echo "80 1 [1,2]install execute"; echo "0 1 [1,2]install execute"; } > "$TMP/more.in"
    repl0 "$TMP/b3.bin" "$TMP/more.in"
    echo "--- errors of the primitives: after them old words stay"
    printf 'UNIT [70,1]\n1 pkg-token\npkg-end\n1 pkg-begin\n0x4601 pkg-begin 40 pkg-token\nshow\n' > "$TMP/board.in"
    printf '0x4601 pkg-begin 2 pkg-token . here here 5 pkg-word\nshow\n.s\n' >> "$TMP/board.in"
    repl0 "$TMP/b3.bin" "$TMP/board.in"

    echo "--- install.fs replaces itself, then works again"
    pack "$TMP/self.pkg" 1,2 "$TMP/n32.bin" "version 1.0.0"
    { echo "UNIT [1,2]"; echo "1 2 install"; echo "1 2 install"; echo "[1,1]clean execute"
      echo "70 1 install"; echo "UNIT [70,1]"; echo "show"; } > "$TMP/board.in"
    cp "$TMP/b1.bin" "$TMP/b4.bin"
    place "$TMP/b4.bin" 1,2 "$TMP/self.pkg"
    repl0 "$TMP/b4.bin" "$TMP/board.in"

    echo "--- a task from INIT.SYS: ver-1 at the start, ver-2 after install and clean"
    mkdir "$TMP/ini"
    echo "once [70,1]show" > "$TMP/ini/INIT.SYS"
    cp "$TMP/b1.bin" "$TMP/b5.bin"
    run ./ffs -y -f "$TMP/b5.bin" -u 0,1 -w "$TMP/ini/INIT.SYS"
    printf '70 1 [1,2]install execute [1,1]clean execute\ntasks\n' > "$TMP/board.in"
    echo "\$ ./vm0 -f $TMP/b5.bin < $TMP/board.in"
    timeout 60 ./vm0 -f "$TMP/b5.bin" < "$TMP/board.in"
    echo "[exit code $?]"

    echo "--- power loss during install"
    echo "70 1 [1,2]install execute" > "$TMP/cut.in"
    printf 'UNIT [70,1]\nshow\n70 1 [1,2]install execute\nshow 99 .\n' > "$TMP/after.in"
    VM=./vm0
    cuts 400 "$TMP/b1.bin" "$TMP/cut.in" "$TMP/after.in" 'show 99 \. ver-2 43 2 -1 9  99 '
    VM=./vm

    section "remove.fs: ver-1, then the unit is gone and may be made again"
    cp "$TMP/b1.bin" "$TMP/b6.bin"
    cat > "$TMP/board.in" << 'EOF'
UNIT [70,1]
show
70 1 remove
.s
show
UNIT [1,1]
NEW_UNIT [70,1]
70 1 remove
1 1 remove
1 3 remove
0 1 remove
300 1 remove
files
clean
EOF
    repl0 "$TMP/b6.bin" "$TMP/board.in"
    echo "--- power loss during remove"
    echo "70 1 [1,3]remove execute" > "$TMP/cut.in"
    printf '70 1 [1,3]remove execute\nNEW_UNIT [70,1]\n55 .\n' > "$TMP/after.in"
    VM=./vm0
    cuts 100 "$TMP/b1.bin" "$TMP/cut.in" "$TMP/after.in" '55 \. 55 '
    VM=./vm

    section "the word of a task is deleted, its token goes to another word"
    cp "$TMP/b1.bin" "$TMP/forget.bin"
    printf '[1,1]clean execute\nNEW_UNIT [80,1]\n: old ." old " ;\n' > "$TMP/forget.in"
    repl "$TMP/forget.bin" "$TMP/forget.in"
    token=$(word_list "$TMP/forget.bin" | grep '80,1' | cut -c1-6)
    mkdir "$TMP/ini2"
    echo "once [80,1]old" > "$TMP/ini2/INIT.SYS"
    run ./ffs -f "$TMP/forget.bin" -u 0,1 -w "$TMP/ini2/INIT.SYS"
    printf '80 1 [1,3]remove execute\n[1,1]clean execute\n' > "$TMP/forget.in"
    printf 'NEW_UNIT [81,1]\n: fresh ." new " ;\ntasks\n' >> "$TMP/forget.in"
    echo "--- TASKS must not show fresh"
    boot "$TMP/forget.bin" "$TMP/forget.in"
    [ "$token" = "$(word_list "$TMP/forget.bin" | grep '81,1' | cut -c1-6)" ] && echo "the same token"

    section "version of the image in the superblock"
    cp "$TMP/b1.bin" "$TMP/ver.bin"
    for s in '000\002\000\001' '000\003\000\000' '000\001\377\377' '001\000\000\000' '377\377\377\377'; do
        printf "\\$s" | dd of="$TMP/ver.bin" bs=1 seek=284 conv=notrunc 2> /dev/null
        od -An -tx1 -j 284 -N 4 "$TMP/ver.bin"
        run ./ffs -f "$TMP/ver.bin" -i '[70,1]package.sys'
        run ./vm0 -f "$TMP/ver.bin" -e twelve
        run ./fcl -c 127.0.0.1:1 image "$TMP/ver.bin"
    done
    echo "--- the VM waits for an image: vm, image none"
    VMOPT=
    daemon ./vm0 "$TMP/ver.bin"
    fcl version
    fcl image "$TMP/b1.bin"
    for i in 1 2 3 4 5 6 7 8 9 10; do           # it starts
        ./fcl -c "127.0.0.1:$PORT" version | grep -q none || break
        sleep 0.2
    done
    fcl version
    fcl bye
    wait $DAEMON
    VMOPT=-i

    section "memory of the chip"
    cp "$TMP/b1.bin" "$TMP/mem.bin"
    repl "$TMP/mem.bin" tests/memory.fs

    section "ram.fs: peaks of the stacks and of ALLOT"
    cp "$TMP/b1.bin" "$TMP/ram.bin"
    run ./ffc -u 1,4 -f "$TMP/ram.bin" lib/ram.fs
    repl "$TMP/ram.bin" tests/ram.fs

    section "short names of commands, ' and [']"
    cp "$TMP/b1.bin" "$TMP/tick.bin"
    repl "$TMP/tick.bin" tests/tick.fs
    echo "--- 70 1 install from another unit: ver-1, ver-2"
    printf 'UNIT [70,1]\nshow\nUNIT [73,1]\n70 1 install\nUNIT [70,1]\nshow\n' > "$TMP/tick.in"
    repl "$TMP/tick.bin" "$TMP/tick.in"
    echo "--- the VM without the compiler: green, red, 7, two errors, clean works"
    cat > "$TMP/tick.in" << 'EOF'
UNIT [73,1]
0 lamp
' red execute
3 4 ' + execute .
['] red
: x ;
clean
1 lamp
EOF
    repl0 "$TMP/tick.bin" "$TMP/tick.in"

    echo "--- compiled by ffc, some words are defined later: red green 7 red"
    run ./ffc -u 74,1 -f "$TMP/tick.bin" tests/tick_ffc.fs
    run ./vm -f "$TMP/tick.bin" -e '[74,1]go'
    run ./ffc -f "$TMP/tick.bin" -d '[74,1]lamp' '[74,1]sum' '[74,1]last-one'
    run ./ffc -f "$TMP/tick.bin" -x '[74,1]lamp' '[74,1]sum' '[74,1]last-one'
    echo "--- a compact copy has other tokens, the same result"
    run ./ffc -c "$TMP/tick2.bin" -f "$TMP/tick.bin"
    run ./vm -f "$TMP/tick2.bin" -e '[74,1]go'
    run ./vm -f "$TMP/tick2.bin" -e '[73,1]test'
    echo "--- ffc -r: the new red everywhere, RED green 7 RED"
    cp "$TMP/b1.bin" "$TMP/tick3.bin"
    run ./ffc -f "$TMP/tick3.bin" tests/tick_ffc.fs
    echo ': red ." a new and longer RED " ;' > "$TMP/red.fs"
    run ./ffc -r -f "$TMP/tick3.bin" "$TMP/red.fs"
    run ./vm -f "$TMP/tick3.bin" -e go
    echo "--- as a package: red green 7 red"
    pack "$TMP/tick.pkg" 74,1 "$TMP/tick.bin" "version 1.0.0"
    cp "$TMP/b1.bin" "$TMP/tick4.bin"
    place "$TMP/tick4.bin" 74,1 "$TMP/tick.pkg"
    printf '74 1 install\nUNIT [74,1]\ngo\n' > "$TMP/tick.in"
    repl0 "$TMP/tick4.bin" "$TMP/tick.in"
    echo "--- errors of ffc: exit code 1"
    for s in ": x ['] r@ ;" ": x ' dup ;" ": x ['] [1,1]clean ;" ": ' 1 ;" ": x ['] nosuch ;" ": x ['] ;"; do
        echo "$s" > "$TMP/bad.fs"
        echo "$s"
        run ./ffc -y -f "$TMP/tick5.bin" "$TMP/bad.fs"
    done

    section "errors in the text for ffc: exit code 1, the image is not changed"
    run ./ffc -y -f "$TMP/err1.bin" tests/t0.fs
    printf ': x ." abc\n;\n' > "$TMP/bad.fs"
    refused
    printf ': x ." %0300d" ;\n' 0 > "$TMP/bad.fs"
    refused
    for s in ': x ." a\q" ;' ': x 1 ) ;' ': x 4294967296 ;' ': x -2147483649 ;' \
        ': x 0x123456789 ;' ': x nosuch ;' ': x ." a\x00b" ;'; do
        printf '%s\n' "$s" > "$TMP/bad.fs"
        refused
    done
    echo "--- the biggest numbers: -1 -2147483648 -1"
    echo ": big 4294967295 -2147483648 0xFFFFFFFF . . . ;" > "$TMP/bignum.fs"
    run ./ffc -f "$TMP/err1.bin" "$TMP/bignum.fs"
    run ./vm -f "$TMP/err1.bin" -e big
    echo "--- the same in the console: errors for 4294967296, -2147483649, 0x100000000 and \\x00"
    printf '%s\n' '4294967295 -2147483648 0xFFFFFFFF . . .' '4294967296' '-2147483649' '0x100000000' \
        'NEW_UNIT [75,1]' ': x ." a\x00b" ;' > "$TMP/bignum.in"
    repl "$TMP/err1.bin" "$TMP/bignum.in"

    section "an image that is missing or damaged"
    echo "--- only ffs -w, ffs -s and the compiler make a new one"
    for s in "ffs -r a.txt" "ffs -i a.txt" "ffs -d a.txt" "ffs" "ffc -W" "ffc -d" "ffc -x"; do
        # shellcheck disable=SC2086
        run ./${s%% *} -f "$TMP/none.bin" $(echo "$s " | cut -d' ' -f2-)
    done
    run ./ffc -D 5,1 -f "$TMP/none.bin"
    ls "$TMP/none.bin"
    echo "--- wrong numbers"
    run ./ffs -f "$TMP/none.bin" -s 300x -e 2
    run ./ffs -f "$TMP/none.bin" -s 356k -e 2x
    run ./ffs -f "$TMP/none.bin" -s 356k -e 100
    run ./ffc -f "$TMP/none.bin" -l zz tests/t5.fs
    ls "$TMP/none.bin"
    echo "--- every field of the superblock: ffs, ffc and vm must refuse, not fall"
    for pos in 260 264 268 272 276 280; do
        for s in '\000\000\000\003' '\177\377\000\000' '\003\000\000\000'; do
            cp "$TMP/err1.bin" "$TMP/sb.bin"
            # shellcheck disable=SC2059
            printf "$s" | dd of="$TMP/sb.bin" bs=1 seek=$pos conv=notrunc 2> /dev/null
            ./ffs -f "$TMP/sb.bin" > /dev/null 2>&1 < /dev/null
            printf '%s' "$pos: $?"
            ./ffc -f "$TMP/sb.bin" -W > /dev/null 2>&1 < /dev/null
            printf '%s' " $?"
            ./vm -i -f "$TMP/sb.bin" > /dev/null 2>&1 < /dev/null
            echo " $?"
        done
    done

    section "the VM through a socket"
    for f in tick kernel words units; do
        cp "$TMP/b1.bin" "$TMP/net1.bin"
        cp "$TMP/b1.bin" "$TMP/net2.bin"
        { cat tests/$f.fs; echo; echo "bye"; } > "$TMP/net.in"
        timeout 60 ./vm -i -f "$TMP/net1.bin" < "$TMP/net.in" > "$TMP/net1.out" 2>&1
        daemon ./vm "$TMP/net2.bin"
        timeout 60 ./fcl -c "127.0.0.1:$PORT" term < "$TMP/net.in" > "$TMP/net2.out" 2>&1
        echo "$f.fs: fcl $?"
        wait $DAEMON
        echo "$f.fs: vm $?"
        cmp "$TMP/net1.out" "$TMP/net2.out" && cmp "$TMP/net1.bin" "$TMP/net2.bin" \
            && echo "$f.fs: the same output and the same image"
    done

    echo "--- the VM stays when the client goes away: 1 2, then 3 more"
    cp "$TMP/b1.bin" "$TMP/net3.bin"
    daemon ./vm "$TMP/net3.bin"
    printf 'NEW_UNIT [75,1]\n: hang BEGIN 0 UNTIL ;\n1 2\n' > "$TMP/net.in"
    client "$TMP/net.in"
    printf '3 .s\n. . .\n' > "$TMP/net.in"
    client "$TMP/net.in"
    echo "--- Ctrl-C stops a word"
    { echo "hang"; sleep 1; printf '\003 5 .\n'; } | timeout 60 ./fcl -c "127.0.0.1:$PORT" term
    echo "[exit code $?]"
    echo "--- a wrong address: exit code 1"
    client "$TMP/net.in" -a 2
    echo "--- key 7: the same number again gives the same answer. Then errors 01, 03, 03, 02"
    run bash tests/frames.sh "$PORT" \
        "00 01 00 00 00 04 01 41 01 00" 12 \
        "00 02 00 00 00 05 01 41 02 c8 37" 12 \
        "00 03 00 00 00 05 01 41 02 c8 37" 12 \
        "00 04 00 00 00 04 01 41 01 c9" 13 \
        "00 05 00 00 00 04 01 41 01 c9" 13 \
        "00 06 00 00 00 06 01 04 00 00 00 01" 9 \
        "00 07 00 00 00 04 01 41 05 ca" 9 \
        "00 08 00 00 00 06 01 06 00 00 00 01" 9 \
        "00 09 00 00 00 06 01 06 46 01 b0 07" 9 | sed "s/frames.sh $PORT/frames.sh PORT/"
    printf '\n.s bye\n' > "$TMP/net.in"
    client "$TMP/net.in"
    wait $DAEMON
    echo "vm $?"
    echo "--- fcl bye while a word hangs: 124, 0, vm 0"
    daemon ./vm "$TMP/net3.bin"
    printf 'UNIT [75,1]\nhang\n' | timeout 2 ./fcl -c "127.0.0.1:$PORT" term
    echo "[exit code $?]"
    echo
    echo "--- load to a busy console: exit code 1"
    fcl load "$TMP/v1.pkg" 70,1
    fcl bye
    wait $DAEMON
    echo "vm $?"
    echo "--- bye of a person asks, bye of a file does not: no, no, yes, vm 0"
    cp "$TMP/b1.bin" "$TMP/net5.bin"
    daemon ./vm "$TMP/net5.bin"
    human 'bye\r' n '1 2 .s\r' 'bye\r' '\r' '.s\r' '\004'
    echo ". . 3 ." > "$TMP/net.in"
    client "$TMP/net.in"
    human 'bye\r' y
    wait $DAEMON
    echo "vm $?"
    echo "--- bye in the middle of a file: exit code 1"
    daemon ./vm "$TMP/net5.bin"
    { echo "1 ."; echo "bye"; yes "2 ." | head -n 2000; } > "$TMP/net.in"
    client "$TMP/net.in" > "$TMP/net5.out" 2>&1
    tail -n 1 "$TMP/net5.out"
    wait $DAEMON
    echo "vm $?"
    echo "--- a fifth client when four are silent: refused at once, after 10 s it gets a place"
    daemon ./vm "$TMP/net5.bin"
    { sleep 14; } | bash -c 'for i in 1 2 3 4; do eval "exec 1$i<>/dev/tcp/127.0.0.1/$0"; done; cat' "$PORT" &
    silent=$!
    sleep 1
    fcl version
    sleep 11
    fcl version
    fcl bye
    wait $silent
    wait $DAEMON
    echo "vm $?"
    echo "--- nobody listens: exit code 1"
    client "$TMP/net.in"

    echo "--- a package through the socket to the VM without the compiler: red green 7 red"
    cp "$TMP/b1.bin" "$TMP/net4.bin"
    daemon ./vm0 "$TMP/net4.bin" -a 5
    fcl -a 5 load "$TMP/tick.pkg" 74,1
    echo "--- a new address: 6, then 5 again. scan over TCP, as through a gateway"
    fcl -a 5 address 6
    fcl -a 5 version
    fcl address 0000000000000000 5
    fcl address 1000000000000000 6
    fcl -a 5 scan
    printf 'UNIT [74,1]\ngo\nbye\n' > "$TMP/net.in"
    client "$TMP/net.in" -a 5
    wait $DAEMON
    echo "vm0 $?"
    echo "--- wrong options"
    run ./vm -l abc -f "$TMP/net4.bin"
    run ./vm -l 0 -a 300 -f "$TMP/net4.bin"

    section "fcl load and remove, the VM without the compiler"
    cp "$TMP/b1.bin" "$TMP/net5.bin"
    daemon ./vm0 "$TMP/net5.bin"
    echo "show" > "$TMP/show.in"
    printf 'UNIT [70,1]\nshow\n' > "$TMP/net.in"
    client "$TMP/net.in"
    echo "--- ver-2, a line that is not finished does not matter"
    printf '1 2 drop dr' > "$TMP/net.in"
    client "$TMP/net.in"
    fcl load "$TMP/v2.pkg" 70,1
    client "$TMP/show.in"
    echo "--- WRITE that is not finished"
    printf 'write app.pkg\nabc\n' > "$TMP/net.in"
    client "$TMP/net.in"
    fcl load "$TMP/v2.pkg" '[70,1]'
    client "$TMP/show.in"
    echo "--- wrong packages and units: exit code 1, the words stay"
    fcl load "$TMP/broken.pkg" 70,1
    fcl load "$TMP/u20.pkg" 70,1
    fcl load tests/t0.fs 70,1
    fcl load "$TMP/none.pkg" 70,1
    fcl load "$TMP/v2.pkg" 70.1
    fcl load "$TMP/v2.pkg" 0,1
    fcl load "$TMP/v2.pkg" 256,1
    client "$TMP/show.in"
    echo "--- a new unit, then without it"
    fcl load "$TMP/tick.pkg" 74,1
    printf 'UNIT [74,1]\ngo\n' > "$TMP/net.in"
    client "$TMP/net.in"
    fcl remove 74,1
    fcl remove 74,1
    client "$TMP/net.in"
    fcl remove 1,2
    fcl remove 0,1
    fcl load
    fcl remove
    printf 'files\nbye\n' > "$TMP/net.in"
    client "$TMP/net.in"
    wait $DAEMON
    echo "vm0 $?"

    section "versions, install.sys and files of a package, the VM without the compiler"
    cp "$TMP/b1.bin" "$TMP/net8.bin"
    od -An -v -tx1 -N 8000 "$TMP/b1.bin" | head -c 20000 > "$TMP/pack/big.txt"
    printf '1 2 + .\n\\ a comment\nshow\n' > "$TMP/pack/install.sys"
    pack "$TMP/p120.pkg" 70,1 "$TMP/host.bin" "version 2.2.0\nneeds vm 0.2.0\nneeds 70,1 1.0.0" \
        "$TMP/pack/big.txt" "$TMP/pack/install.sys"
    pack "$TMP/p119.pkg" 70,1 "$TMP/host.bin" "version 2.1.65535"
    pack "$TMP/vm2.pkg" 70,1 "$TMP/host.bin" "version 3.0.0\nneeds vm 0.3.0"
    pack "$TMP/vm1.pkg" 70,1 "$TMP/host.bin" "version 3.0.0\nneeds vm 0.2.9"
    pack "$TMP/major.pkg" 70,1 "$TMP/host.bin" "version 3.0.0\nneeds 70,1 1.0.0"
    pack "$TMP/minor.pkg" 70,1 "$TMP/host.bin" "version 3.0.0\nneeds 70,1 2.2.1"
    pack "$TMP/none80.pkg" 70,1 "$TMP/host.bin" "version 3.0.0\nneeds vm 0.2.0\nneeds 80,1 1.0.0"
    pack "$TMP/good.pkg" 70,1 "$TMP/host.bin" "version 2.10.3\nneeds 70,1 2.1.9"
    printf '5 .\nnosuch\n6 .\n' > "$TMP/pack/install.sys"
    pack "$TMP/error.pkg" 70,1 "$TMP/host.bin" "version 4.0.0" "$TMP/pack/install.sys"
    printf 'write x\n' > "$TMP/pack/install.sys"
    pack "$TMP/write.pkg" 70,1 "$TMP/host.bin" "version 4.0.0" "$TMP/pack/install.sys"
    printf '6 .\n' > "$TMP/pack/install.sys"
    pack "$TMP/fixed.pkg" 70,1 "$TMP/host.bin" "version 4.0.0" "$TMP/pack/install.sys"
    daemon ./vm0 "$TMP/net8.bin"
    fcl version
    echo "--- needs [70,1] 1.0.0: the first one is good, now its version is 2.2.0"
    fcl load "$TMP/v1.pkg" 70,1
    fcl load "$TMP/p120.pkg" 70,1
    echo "--- refused: older, VM twice, other major version, too small, no such unit"
    for s in p119 vm2 vm1 major minor none80; do fcl load "$TMP/$s.pkg" 70,1; done
    echo "--- good: 2.10.3 is newer than 2.2.0, then -F: 2.1.65535"
    fcl load "$TMP/good.pkg" 70,1
    fcl load "$TMP/p119.pkg" 70,1
    fcl load -F "$TMP/p119.pkg" 70,1
    printf 'UNIT [70,1]\nfiles\ncat app.pkg\n' > "$TMP/net.in"
    client "$TMP/net.in"
    echo "--- errors in install.sys: the package stays, the version is old, then a good one"
    fcl load "$TMP/error.pkg" 70,1
    fcl load "$TMP/write.pkg" 70,1
    client "$TMP/net.in"
    fcl load "$TMP/fixed.pkg" 70,1
    client "$TMP/net.in"
    echo "--- frames of a file: twice each. Write before start, wrong place, no name, unit 0, wrong length"
    run bash tests/frames.sh "$PORT" \
        "00 01 00 00 00 0b 01 43 01 00 00 00 00 41 42 43 44" 9 \
        "00 02 00 00 00 0e 01 43 00 00 00 00 00 5b 37 30 2c 31 5d 78" 10 \
        "00 03 00 00 00 0e 01 43 00 00 00 00 00 5b 37 30 2c 31 5d 78" 10 \
        "00 04 00 00 00 0b 01 43 01 00 00 00 00 41 42 43 44" 10 \
        "00 05 00 00 00 0b 01 43 01 00 00 00 00 41 42 43 44" 10 \
        "00 06 00 00 00 0b 01 43 01 00 00 00 08 41 42 43 44" 9 \
        "00 07 00 00 00 07 01 43 02 00 00 00 05" 9 \
        "00 08 00 00 00 07 01 43 02 00 00 00 04" 10 \
        "00 09 00 00 00 07 01 43 02 00 00 00 04" 10 \
        "00 0a 00 00 00 0d 01 43 00 00 00 00 00 5b 37 30 2c 31 5d" 9 \
        "00 0b 00 00 00 0d 01 43 00 00 00 00 00 5b 30 2c 31 5d 78" 9 | sed "s/frames.sh $PORT/frames.sh PORT/"
    client "$TMP/net.in"
    fcl bye
    wait $DAEMON
    echo "vm0 $?"
    mkdir "$TMP/back8"
    run ./ffs -f "$TMP/net8.bin" -O "$TMP/back8" -r '[70,1]big.txt' '[70,1]x'
    find "$TMP/back8" -name big.txt -exec cmp -n 20000 {} "$TMP/pack/big.txt" \; -exec echo "big.txt is the same" \;
    find "$TMP/back8" -name x -exec od -An -c {} \;

    section "registers: get and set of a unit, the VM without the compiler"
    cp "$TMP/b1.bin" "$TMP/net6.bin"
    run ./ffc -u 77,1 -f "$TMP/net6.bin" tests/reg.fs
    echo ': get BEGIN 0 UNTIL ;' > "$TMP/hang.fs"
    run ./ffc -u 78,1 -f "$TMP/net6.bin" "$TMP/hang.fs"
    echo ': get ; : set DUP ;' > "$TMP/wrong.fs"
    run ./ffc -u 79,1 -f "$TMP/net6.bin" "$TMP/wrong.fs"
    mkdir "$TMP/reg"
    echo 'run [77,1]count 8' > "$TMP/reg/INIT.SYS"
    run ./ffs -y -f "$TMP/net6.bin" -u 0,1 -w "$TMP/reg/INIT.SYS"
    VMOPT=
    daemon ./vm0 "$TMP/net6.bin"
    VMOPT=-i
    echo "--- 0, 5, 65535"
    fcl get 77,1
    fcl set 77,1 5
    fcl get '[77,1]'
    fcl set 77,1 -1
    fcl get 77,1
    echo "--- an error in set: the old value stays, the console shows it"
    fcl set 77,1 1000
    fcl get 77,1
    echo ".s" > "$TMP/net.in"
    client "$TMP/net.in"
    echo "--- no such words, closed units, wrong values: exit code 1"
    fcl get 70,1
    fcl get 90,1
    fcl set 78,1 1
    fcl get 0,0
    fcl set 0,0 1
    fcl set 0,1 1
    fcl get 255,255
    fcl set 77,1 65536
    fcl set 77,1 abc
    fcl set 77,1
    echo "--- wrong stack: exit code 1"
    fcl get 79,1
    fcl set 79,1 1
    client "$TMP/net.in"
    echo "--- frames: value 7 and its read, then errors 03, 03"
    run bash tests/frames.sh "$PORT" \
        "00 01 00 00 00 06 01 06 4d 01 00 07" 12 \
        "00 02 00 00 00 06 01 03 4d 01 00 01" 11 \
        "00 03 00 00 00 06 01 03 4d 01 00 02" 9 \
        "00 04 00 00 00 05 01 03 4d 01 00" 9 | sed "s/frames.sh $PORT/frames.sh PORT/"
    echo "--- the console prints a long file, the register answers meanwhile"
    run python3 tests/print.py "$PORT" | sed "s/print.py $PORT/print.py PORT/"
    echo "--- get hangs: busy, Ctrl-C twice helps, then 7"
    fcl get 78,1
    { printf '\003'; sleep 1; printf '\003'; sleep 1; echo "5 ."; } | timeout 60 ./fcl -c "127.0.0.1:$PORT" term
    fcl get 77,1
    echo "--- a word of the console hangs: busy, then 7"
    echo '[78,1]get execute' | timeout 2 ./fcl -c "127.0.0.1:$PORT" term
    echo "[exit code $?]"
    fcl get 77,1
    { printf '\003'; sleep 1; echo "6 ."; } | timeout 60 ./fcl -c "127.0.0.1:$PORT" term
    fcl get 77,1
    echo "--- a line that is not finished stays: 1 2, get, 3 .s"
    printf '1 2 ' > "$TMP/net.in"
    client "$TMP/net.in"
    fcl get 77,1
    printf '3 .s\n' > "$TMP/net.in"
    client "$TMP/net.in"
    fcl bye
    wait $DAEMON
    echo "vm0 $?"

    section "examples: a temperature and a serial number in registers"
    run sh examples/demo.sh | sed 's/^temperature [0-9.]*$/temperature/'

    section "examples: a firmware for CH32V003, there is no chip"
    head -c 700 examples/swio.fs > "$TMP/v003.txt"
    run env OUT="$TMP" sh examples/v003.sh swio
    run env OUT="$TMP" sh examples/v003.sh "$TMP/v003.txt" 40,1 1.0.0
    run ./ffs -t "$TMP/v003.pkg"
    make -s -C lib image IMAGE="$TMP/v003.img" > /dev/null 2>&1
    VMOPT=
    daemon ./vm0 "$TMP/v003.img"
    fcl load "$TMP/v003.pkg" 40,1
    fcl load "$TMP/swio.pkg" 30,3
    fcl load "$TMP/v003.pkg" 40,1
    fcl bye
    wait $DAEMON

    section "bootstrap: fcl image to a blank flash, the VM without the compiler"
    blank="$TMP/blank.bin"
    head -c 2097152 /dev/zero | tr '\0' '\377' > "$blank"
    cp "$blank" "$TMP/net7.bin"
    VMOPT=
    daemon ./vm0 "$TMP/net7.bin"
    echo "1 2 .s" > "$TMP/net.in"
    client "$TMP/net.in"
    echo "--- no registers, wrong files: exit code 1"
    fcl get 77,1
    fcl image tests/reg.fs
    fcl image "$TMP/none.bin"
    fcl image "$blank"
    head -c 1000000 "$TMP/net6.bin" > "$TMP/cut.bin"
    fcl image "$TMP/cut.bin"
    echo "--- frames: write before start 03, start with sizes 0 and 32 MB 03, 02, function 42 without data 03"
    run bash tests/frames.sh "$PORT" \
        "00 01 00 00 00 08 01 42 02 00 00 10 00 55" 9 \
        "00 02 00 00 00 07 01 42 00 00 00 00 00" 9 \
        "00 03 00 00 00 07 01 42 00 02 00 00 00" 9 \
        "00 04 00 00 00 02 01 42" 9 | sed "s/frames.sh $PORT/frames.sh PORT/"
    echo "--- the image, then 0"
    fcl image "$TMP/net6.bin"
    fcl get 77,1
    cmp "$TMP/net6.bin" "$TMP/net7.bin" && echo "the image is the same"
    echo "--- once more while a word hangs: 124, the image, 0 and not 5"
    fcl set 77,1 5
    echo '[78,1]get execute' | timeout 2 ./fcl -c "127.0.0.1:$PORT" term
    echo "[exit code $?]"
    fcl image "$TMP/net6.bin"
    fcl get 77,1
    fcl bye
    wait $DAEMON
    echo "vm0 $?"

    echo "--- power loss at the change number 1, 2, 3, 20: exit code 1, vm0 3, then the bootstrap again"
    for k in 1 2 3 20; do
        cp "$TMP/net6.bin" "$TMP/net7.bin"
        daemon ./vm0 "$TMP/net7.bin" -k $k
        fcl image "$TMP/net6.bin"
        wait $DAEMON
        echo "$k: vm0 $?"
        daemon ./vm0 "$TMP/net7.bin"
        client "$TMP/net.in"
        fcl image "$TMP/net6.bin"
        fcl get 77,1
        fcl bye
        wait $DAEMON
        cmp "$TMP/net6.bin" "$TMP/net7.bin" && echo "$k: the image is the same"
    done

    echo "--- in service without the key: registers, version, scan and bye work, the rest is refused"
    cp "$TMP/net6.bin" "$TMP/net7.bin"
    daemon ./vm0 "$TMP/net7.bin"
    fcl service yes
    fcl -k asda-sdfs-gbkf-dkgf version
    fcl service on > "$TMP/key.txt"
    key=$(sed -n 's/^key: //p' "$TMP/key.txt")
    sed "s/$key/KEY/" "$TMP/key.txt"
    echo "$key" | grep -cE '^[2-9a-z]{4}(-[2-9a-z]{4}){4}$'
    fcl version
    fcl set 77,1 5
    fcl get 77,1
    fcl scan
    client "$TMP/net.in"
    fcl load "$TMP/tick.pkg" 74,1
    fcl remove 77,1
    fcl image "$TMP/net6.bin"
    fcl address 9
    fcl address 0000000000000000 9
    fcl set 0,0 0xB008
    fcl service off
    echo "--- a wrong key, and a code without a number: C5 12"
    fcl -k asda-sdfs-gbkf-dkgf-weje get 77,1
    fcl -k asda-sdfs-gbkf-dkgf-weje remove 77,1
    run bash tests/frames.sh $PORT "00 01 00 00 00 0b 01 45 01 00 00 00 00 00 00 00 00" 9 \
        | sed "s/frames.sh $PORT/frames.sh PORT/"
    echo "--- with the key everything works, but not off and not another key"
    fcl -k $key load "$TMP/tick.pkg" 74,1 2>&1 | sed "s/$key/KEY/"
    big=$(echo "$key" | tr a-z A-Z)
    fcl -k "$big" remove 74,1 2>&1 | sed "s/$big/KEY/"
    fcl -k $key address 0000000000000000 9 2>&1 | sed "s/$key/KEY/"
    fcl -k $key address 9 2>&1 | sed "s/$key/KEY/"
    fcl -a 9 -k $key address 1 2>&1 | sed "s/$key/KEY/"
    fcl -k $key service off 2>&1 | sed "s/$key/KEY/"
    fcl service on
    fcl version
    echo "--- the client is gone without a word: 10 s later the board is closed"
    { sleep 3; } | ./fcl -c "127.0.0.1:$PORT" -k $key term > /dev/null 2>&1 &
    lost=$!
    sleep 1
    kill -9 $lost
    fcl version
    sleep 11
    fcl version
    echo "--- the image too, the bootstrap asks for the key once more"
    fcl -k $key image "$TMP/net6.bin" 2>&1 | sed "s/$key/KEY/"
    echo "1 2 + ." | FCL_KEY=$key ./fcl -c "127.0.0.1:$PORT" term
    fcl version
    fcl bye
    wait $DAEMON
    echo "vm0 $?"
    echo "--- with the jumper no key is needed, and it goes out of service"
    daemon ./vm0 "$TMP/net7.bin" -j
    fcl service on | sed "s/^key: .*/key: KEY/"
    fcl version
    fcl address 9
    fcl -a 9 service off
    fcl -a 9 version
    fcl -a 9 bye
    wait $DAEMON
    echo "vm0 $?"

    echo "--- an image of 8 MB, as the whole W25Q64: 3"
    run make image SIZE=8M IMAGE="$TMP/big.bin"
    cp "$blank" "$TMP/net7.bin"
    daemon ./vm0 "$TMP/net7.bin"
    echo "--- it does not fit into 2 MB: exit code 1"
    fcl image "$TMP/big.bin"
    kill $DAEMON
    wait $DAEMON 2>/dev/null
    head -c 8388608 /dev/zero > "$TMP/net7.bin"
    daemon ./vm0 "$TMP/net7.bin"
    fcl image "$TMP/big.bin"
    printf '1 2 + .\nbye\n' > "$TMP/net.in"
    client "$TMP/net.in"
    wait $DAEMON
    echo "vm0 $?"
    cmp "$TMP/big.bin" "$TMP/net7.bin" && echo "the image is the same"

    echo "--- a flash of 3 and 32 MB: exit code 1, not changed"
    for k in 3 32; do
        head -c $((k * 1048576)) /dev/zero > "$TMP/net7.bin"
        cp "$TMP/net7.bin" "$TMP/net8.bin"
        daemon ./vm0 "$TMP/net7.bin"
        fcl image "$TMP/net6.bin"
        kill $DAEMON
        wait $DAEMON 2>/dev/null
        cmp "$TMP/net7.bin" "$TMP/net8.bin" && echo "$k MB: not changed"
    done

    echo "--- a broken image for a bigger flash: exit code 1, the device goes on with the old one: 3"
    # the first sector number of the first file is 0
    cp "$TMP/net6.bin" "$TMP/bad.bin"
    printf '\0\0' | dd of="$TMP/bad.bin" bs=1 seek=$((0x42002)) conv=notrunc 2>/dev/null
    cp "$TMP/big.bin" "$TMP/net7.bin"
    daemon ./vm0 "$TMP/net7.bin"
    fcl image "$TMP/bad.bin"
    client "$TMP/net.in"
    wait $DAEMON
    echo "vm0 $?"
    cmp "$TMP/big.bin" "$TMP/net7.bin" && echo "the image is the same"

    echo "--- the image of 2 MB with a file of 27 sectors, the flash is full of 0: 3, the files are the same"
    seq 20000 > "$TMP/seq.txt"
    cp "$TMP/net6.bin" "$TMP/net8.bin"
    run ./ffs -f "$TMP/net8.bin" -u 60,1 -w "$TMP/seq.txt"
    rm -rf "$TMP/r1"
    mkdir -p "$TMP/r1"
    ./ffs -y -f "$TMP/net8.bin" -O "$TMP/r1" -r '[60,1]seq.txt' '[0,1]DICT.SYS' '[0,1]INIT.SYS' > /dev/null
    versions 1 5 > "$TMP/v.txt"
    echo "bye" >> "$TMP/v.txt"
    for k in 4 8 16; do
        head -c $((k * 1048576)) /dev/zero > "$TMP/net7.bin"
        daemon ./vm0 "$TMP/net7.bin"
        fcl image "$TMP/net8.bin"
        client "$TMP/net.in"
        wait $DAEMON
        echo "$k MB: vm0 $?"
        ./ffs -f "$TMP/net7.bin" | grep -E '^Opened|Dir Sectors|Data Space|\.SYS|seq'
        rm -rf "$TMP/r2"
        mkdir -p "$TMP/r2"
        ./ffs -y -f "$TMP/net7.bin" -O "$TMP/r2" -r '[60,1]seq.txt' '[0,1]DICT.SYS' '[0,1]INIT.SYS' > /dev/null
        diff -r "$TMP/r1" "$TMP/r2" && ls "$TMP/r2" | wc -l
        echo "--- the VM writes files there, then clean: version 5, the big file is the same"
        timeout 60 ./vm -i -f "$TMP/net7.bin" < "$TMP/v.txt" > /dev/null
        ./vm -f "$TMP/net7.bin" -e '[1,1]clean' < /dev/null
        echo
        ./ffs -y -f "$TMP/net7.bin" -O "$TMP/r2" -r '[60,1]cnt.txt' '[60,1]seq.txt' > /dev/null
        tr -d '\377' < "$TMP/r2/cnt.txt"
        cmp "$TMP/r1/seq.txt" "$TMP/r2/seq.txt" && echo "seq.txt is the same"
    done
    VMOPT=-i
}

# All files of the project are US-ASCII
bad=$(find . -name build -prune -o -type f \( -name '*.[chly]' -o -name '*.fs' -o -name '*.sh' \
    -o -name '*.py' -o -name '*.sys' -o -name '*.SYS' -o -name '*.expected' -o -name Makefile \) \
    -exec env LC_ALL=C grep -anH '[^[:print:][:space:][:cntrl:]]' {} +)
if [ -n "$bad" ]; then
    echo "$bad" | head -n 40
    echo "check.sh: FAILED, not US-ASCII characters"
    exit 1
fi

{
    date
    section "build"
    if make clean && make -O -j"$JOBS" all vm0; then
        tests
    else
        echo "BUILD FAILED"
    fi
    section "end"
} > "$LOG" 2>&1

grep -nE '^[^ ]+:[0-9]+:([0-9]+:)? (error|warning):' "$LOG"
if grep -n '^BUILD FAILED' "$LOG"; then
    echo "See $LOG"
    exit 1
fi

# Without the build, messages of make and the name of the temporary directory
sed -n '/^=== t5: compiled by ffc/,$p' "$LOG" | sed "s#$TMP#TMP#g" \
    | grep -avE '^(make(\[[0-9]+\])?:|make -C|cp |rm )' > check.out
time_table | tee -a "$LOG"           # after check.out: the time is always different
if diff tests/check.expected check.out > "$TMP/check.diff"; then
    echo "check.sh: all tests passed"
else
    head -n 40 "$TMP/check.diff"
    echo "check.sh: FAILED, $(grep -c '^[<>]' "$TMP/check.diff") lines differ: < expected, > now. See $LOG"
    exit 1
fi
