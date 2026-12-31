# Forth for CH32

A Forth system for small RISC-V microcontrollers of the CH32 family. The first target is
CH32V006 (62 KB of flash, 8 KB of RAM) with an external SPI flash W25Q. Compiled words,
their sources and all other files live in that flash; a small cache in RAM is enough to
run them. 8 KB of RAM is the minimum: chips with 6 KB are not supported.

The same virtual machine works on Linux with a flash image in a file, so everything can be
written and tested without a board.

Status: the VM, the tools and the tests work on Linux, and the 32-bit code of the VM works
under qemu. The firmware for the real chip (`hal_ch32.c`) runs on a CH32V006 with a W25Q32 on a
breadboard: the bootstrap, the console, packages and Modbus RTU work. The W25Q is read at
12 MHz without DMA; 24 MHz and DMA were not stable there and are only for experiments.

## Parts

| Program | What it does |
|---|---|
| `vm`  | the virtual machine with the REPL and the compiler |
| `vm0` | the same without the compiler, as it will be on CH32V006 |
| `ffc` | cross-compiler: Forth sources to a flash image; words for a package, disassembler |
| `ffs` | files of the flash image: list, write, read, delete; packages |
| `fcl` | client: the console of a VM through Modbus TCP or a serial port |

| Directory | Contents |
|---|---|
| `vm_src`  | the VM, REPL, tasks; `kernel_rv32.S` is the kernel in assembler for rv32 |
| `libffs`  | filesystem, dictionary, bytecode: common code of all programs |
| `ffc_src`, `ffs_src`, `fcl_src` | the host tools |
| `examples`| two registers without hardware: `temp.fs`, `serial.fs`, and `demo.sh`, which loads and reads them; `bench.sh` measures the speed of a board |
| `lib`     | the system in Forth: `system.fs`, `clean.fs`, `install.fs`, `remove.fs`, and the text of `HELP`; `ram.fs` is not in the image |
| `tests`   | test sources and the expected output |

## Build

Needed: gcc, GNU make, flex, bison.

```
make            # vm, ffc, ffs, fcl, and flash.bin if there is none
make vm0        # the VM without the compiler
make image      # a new flash.bin. The old one is lost, with all words and files in it
make clean      # flash.bin stays
```

## First steps

`./vm` starts the REPL with `flash.bin`.

```
NEW_UNIT [10,1]
: hello ." Hello" cr ;
hello
```

The same from a file inside the image. A line with a single dot ends the text:

```
NEW_UNIT [11,1]
write hello.fs
: hello ." Hello from a file" cr ;
.
load hello.fs
hello
see hello
```

`LOAD` replaces the old words of the file: all or nothing. After an error the old words
stay.

`HELP` lists all words, `HELP name` explains one of them, `WORDS` shows your words,
those of other units go by units: `[1,1]clean, keep, used?`. `BYE` or Ctrl-D exits, a chip
restarts after `BYE`, it asks first. A letter that is not US-ASCII is shown as `?`: check the
keyboard layout.

The text of `HELP` is not in the firmware, it is the file `[1,5]help.txt`, in the repository
`lib/help.txt`. It may be translated, in UTF-8: the first word of a line and the two signs before it
stay as they are. An image without the file works too, but `HELP` has nothing to show:
`./ffs -f flash.bin -u 1,5 -w lib/help.txt` adds it.

The same from the host:

```
./ffc -u 10,1 -f flash.bin hello.fs     # the file becomes the whole unit [10,1]
./vm -f flash.bin -e '[10,1]hello'      # run one word and exit
./ffc -f flash.bin -W                   # list the words
./ffc -f flash.bin -d '[10,1]hello'     # disassemble, -x decompiles
./ffs -f flash.bin                      # list the files
```

All options: `./vm -h`, `./ffc -h`, `./ffs -h`.

## Units

A unit is a group of words and files with a number `[group,user]`, both from 0 to 255.
The idea of naming directories and files this way is borrowed from Files-11, the file system
of DEC RSX-11 and VMS, where `[group,member]` is a UIC (User Identification Code) and a file
is `[group,member]NAME.TYP`.

- A word sees the words of its own unit and the words of page 0 (`lib/system.fs`).
- `[10,1]name` gives the token of a word of another unit, `EXECUTE` runs it.
- `name` typed in the REPL also runs `[1,*]name` if it is from the file `name.fs`: `clean` is the
  same as `[1,1]clean execute`. The words of the current unit, of page 0 and built-in ones go
  first. In definitions, files and `INIT.SYS` write the full name.
- A unit may have a name, see below. Then `blink:name` is the same as `[40,1]name`.
- `[*,*]` means words without a unit.
- `[0,0]` and `[0,1]` are for system files, `[1,1]` is `clean.fs`, `[1,2]` is `install.fs`,
  `[1,3]` is `remove.fs`, `[1,4]` is for `ram.fs`, `[1,5]` is `help.txt`.

Words of page 0 are compiled only into a new image (`ffc -S`, done by `make image`). They
cannot be changed later.

## The language

A subset of ANS Forth with some words of its own. A cell is 32 bits, true is -1. The code is
compiled to tokens and runs from the flash.

### Words

| Group | Words |
|---|---|
| Stack | `DUP DROP SWAP OVER ROT 2DUP >R R> R@` |
| Arithmetic | `+ - * / MOD /MOD 2* 2/` |
| Bits | `AND OR XOR INVERT LSHIFT RSHIFT` |
| Comparison | `= < > U< 0= 0>` |
| Memory | `@ ! C@ C! HERE ALLOT UNUSED` |
| Input and output | `. EMIT KEY KEY? ." S"` |
| Control flow | `IF ELSE THEN BEGIN UNTIL WHILE REPEAT EXIT` |
| Loops | `DO LOOP +LOOP I J LEAVE UNLOOP` |
| New words | `: ; CONSTANT CREATE , DOES>` |
| Other | `EXECUTE ABORT ' ['] \ (` |
| Page 0, written in Forth | `cr space spaces type 1+ 1- negate abs min max 0< <> nip tuck ?dup 2drop +! fill cmove` |
| Not standard | `MY MS@`, `REWRITE PROGRAM REWRITE-END REWRITE-WORDS`, `PKG-BEGIN PKG-TOKEN PKG-WORD PKG-END DELETE-FILES`, `VM-VERSION CHECKSUM`, `FILE-NEW FILE-ADD FILE-END FILE-DELETE SCRIPT`, `RAM-FILL`, `WS2812`, `SWIO! SWIO@`, `I2C`, `PIN-MODE PIN! PIN@` |

`PIN-MODE PIN! PIN@` are only in a VM built with `PINS`, see `vm_src/config.h`: a platform where
registers of the chip are not in the memory of Forth. `ffc` compiles them always, any other VM
stops at such a word with an error.

Words of the console, they cannot be compiled: `WORDS SEE HELP DEBUG .S BYE TASKS UNIT
NEW_UNIT FILES CAT WRITE DELETE LOAD FORGET`.

The letters of `FILES` are the flags of a file: `S` system, `B` binary or `T` text, `P` protected,
`F` Forth: every `.fs` file has it, `F` with `B` is compiled Forth.
A file is a text when all its bytes are US-ASCII, the VM and `ffs` see it while they write the file.
`CAT` shows only texts.

Built-in words may be typed in any case. All other names, those of page 0 too, must be typed
exactly: the words of page 0 are in lower case, `cr` and not `CR`.

### Numbers and strings

- Decimal `123`, `-5` and hexadecimal `0x1F`. There is no `BASE`, `.` prints signed decimal.
- Strings know `\n \r \t \e \" \\` and `\x1B` but not `\x00`, up to 253 characters.
- `S"` works only inside a definition. The string is in the flash, `type` prints it.

### Differences from the standard

- No `VARIABLE`, `VALUE`, `IMMEDIATE`, `POSTPONE`, `[`, `]`, `LITERAL`, `RECURSE`,
  `AGAIN`, `CASE`, `?DO`, `DEPTH`, `PICK`, `CELLS`, `ACCEPT`, `EVALUATE`,
  `CATCH`, `THROW`. No double-cell or floating point numbers.
- Data of `CREATE` is in the flash: `,` writes it while the word is being made, later it can
  only be read. `HERE` and `ALLOT` are about the RAM, not about this data.
- Variables are cells of the RAM: `MY` in a task, `HERE` and `ALLOT` elsewhere.
- `'` and `[']` take words of the same unit, words of page 0 and primitives. The token of a word
  of another unit is given by `[10,1]name`, without them. `'` does not work inside `: ;`.
- Tokens are not for storing: they change when the word is compiled again.
- A name can be defined only once in a unit. To change a word use `FORGET`, `LOAD` or
  `ffc -r`.
- `DO ... LOOP` always runs at least once. `LOOP` stops when the index is not below the limit,
  as signed numbers, so `0 0 DO` runs once.
- `DO` and `>R` use one stack, apart from the return addresses. `I` is the same as `R@`.
- `BEGIN` takes one `WHILE`.
- `KEY` waits up to 200 ms and gives 0 if there is no character.
- Division rounds toward zero. Division by zero is an error, not a crash.
- `@` and `!` need an address that is a multiple of 4.

### Limits

- A name has up to 24 characters.
- A word has up to 256 bytes of code.
- Calls at the end of a word become jumps, so tail recursion takes no stack.

### ffc and the REPL

Both make the same code, but `ffc` does not run anything:

| | REPL, `LOAD` | `ffc` |
|---|---|---|
| Outside of `: ;` | any code | only `number CONSTANT name` |
| `CREATE` outside of `: ;` | yes | no |
| Words defined later in the file | no | yes |
| Recursion by name | no | yes |

A word with `CREATE` inside can be compiled by `ffc`, but it works only in the REPL.

### Examples

```
: stars ( n -- )    0 DO 42 emit LOOP ;
5 stars

: const CREATE , DOES> @ ;
42 const answer
answer .

CREATE table 10 , 20 , 30 ,
table 4 + @ .                   \ 20

: times ( xt n -- ) 0 DO DUP EXECUTE LOOP DROP ;
: star 42 emit ;
' star 5 times
: line ['] star 20 times cr ;
line
```

## Tasks and INIT.SYS

The text file `[0,1]INIT.SYS` gives names to units and starts tasks:

```
\ a comment
blink = [40,1]
once blink:init               \ runs once at the start
run  blink:main 16            \ runs in a circle, the unit gets 16 bytes of RAM
```

Put it into an image with

```
./ffs -y -f flash.bin -u 0,1 -w INIT.SYS
```

or keep it in `lib/`, then `make image` takes it.

- Tasks are cooperative: a task word does one pass and returns.
- A pass must leave the stacks as they were. What has to be remembered is kept in the RAM
  of the unit, its address is given by `MY`.
- A task with an error is stopped, the others go on. `TASKS` shows them all.
- The REPL works together with the tasks. `./vm -i` does not start them.
- There can be up to 16 tasks.

## A board without the compiler

Words are compiled on the host. A package is one file with them and with any other files of the
unit: sources, data, firmware for another chip.

```
./ffc -u 20,1 -f flash.bin blink.fs                     # compile the unit
./ffc -u 20,1 -f flash.bin -b words.bin                 # its words, only for the device
./ffs -p blink.pkg package.sys words.bin blink.fs install.sys
./fcl load blink.pkg 20,1                               # send and install, see Modbus
```

| File | Contents |
|---|---|
| `package.sys` | must be there: the version of the package and what it needs |
| `words.bin` | words made by `ffc -b`; all old words of the unit are replaced |
| `install.sys` | lines that run at the end as if they were typed in the console of the unit |
| others | written to the unit as they are |

`package.sys`:

```
version 1.2.0
needs vm 0.2.0
needs 30,3 1.0.4
```

- A version is `major.minor.patch`: up to 127, 255 and 65535. As in Cargo, `needs` takes this
  version or a newer one with the same major number, for `0.x` with the same minor number too.
- Refused before anything is changed: a damaged package, a version of the VM or of a unit that
  does not fit, a package older than the installed one (`fcl load -F` allows it), another page 0
  than in the image the words were made from.
- The package itself is written to the unit first, then it is unpacked. At the end `package.sys`
  gets the new version and the package is deleted. While it is in the unit, it is not installed
  completely: after a power loss or an error in `install.sys` load it once more or type
  `20 1 install`. So `install.sys` must be good for a second run. The words are either all old
  or all new.
- Files of the unit that are not in the package stay, only an old `install.sys` is deleted.
- Bytes `0xFF` at the very end of a file are lost: they are the same as erased flash.
- A package has up to 56 KB. `./ffs -t blink.pkg` checks it and shows what is inside, its format
  is in `ffs_src/package.c`.
- Without a connection: `./ffs -f flash.bin -u 20,1 -w blink.pkg` puts it into the image, then
  `20 1 install`. A unit must have exactly one `.pkg` file.
- `20 1 remove` deletes the unit: all its words and files.

### A package with a firmware for CH32V003

A board with this VM writes the program of a CH32V003 next to it, WCH-LinkE is not needed. The
wire is PD3 of CH32V006 to PD1 of CH32V003, with 4.7 kOhm to 3.3 V.

```
sh examples/v003.sh swio                    # swio.pkg: the programmer, once for a board
./fcl load swio.pkg 30,3
sh examples/v003.sh blink.bin 40,1 1.0.0    # v003.pkg: up to 16 KB, its unit and version
./fcl load v003.pkg 40,1
```

- The file stays in the unit as `v003.bin`. `40 1 [30,3]flash execute` compares it with the chip,
  writes only the pages of 64 bytes that differ, reads them again and starts the program.
- After an error or a power loss do the same once more: it goes on with the pages that are left.
- The program must not use PD1, else the chip answers only right after its power is switched on.

## CH32V006

The firmware needs `riscv64-unknown-elf-gcc` with picolibc and
[ch32fun](https://github.com/cnlohr/ch32fun), cloned next to this directory:

```
sh chip_ch32.sh                     # rv32c/vm.bin: Modbus RTU, address 1, 115200, 8N1
ADDRESS=5 BAUD=9600 sh chip_ch32.sh
HEARTBEAT=0 sh chip_ch32.sh         # no LED, PC0 is free
SPI=24 sh chip_ch32.sh              # clock of the W25Q in MHz: 24, 12, 6, 3; the default is 12
DMA=1 sh chip_ch32.sh               # W25Q through DMA, only for experiments
TEXT=1 sh chip_ch32.sh              # plain text console, see below
sh chip_ch32.sh flash               # builds and writes it with WCH-LinkE
```

Pins of CH32V006F8P6 (TSSOP20), the options are in `vm_src/board_ch32.h`:

| Pin | Name | Goes to |
|---|---|---|
| 14 | PC4 | W25Q pin 1, CS, and 10 kOhm to 3.3 V |
| 15 | PC5 | W25Q pin 6, CLK |
| 16 | PC6 | W25Q pin 5, DI |
| 17 | PC7 | W25Q pin 2, DO |
| 2  | PD5 | TX: DI of the RS485 driver |
| 3  | PD6 | RX: RO of the RS485 driver |
| 1  | PD4 | DE and /RE of the RS485 driver, high = sends |
| 8  | PD0 | jumper to the ground: closed at power-on = the bootstrap |
| 11 | PC1 | SDA of I2C and 4.7 kOhm to 3.3 V, see `examples/i2c.fs`, `examples/rtc.fs` |
| 12 | PC2 | SCL of I2C and 4.7 kOhm to 3.3 V |
| 13 | PC3 | DI of a chain of WS2812 through 330 Ohm, see `examples/garland.fs`, `examples/leds.fs` |
| 20 | PD3 | SWIO (PD1) of another chip, CH32V003, and 4.7 kOhm to 3.3 V, see `examples/swio.fs` |
| 10 | PC0 | LED with a resistor of 1 kOhm to 3.3 V, low = on |
| 18 | PD1 | SWIO of WCH-LinkE |
| 9  | VDD | 3.3 V, and 0.1 uF to the ground |
| 7  | VSS | ground |

Pins 3, 7 and 8 of the W25Q go to 3.3 V, pin 4 to the ground, with 0.1 uF between 8 and 4.
Without RS485 connect TX and RX to an USB adapter of 3.3 V, DE stays free.

RS485: DE and /RE together, 10 kOhm from them to the ground, 4.7 kOhm from RX to 3.3 V. A driver of
3.3 V connects directly. A driver of 5 V, ADM485 for example, needs a Schottky diode between RO and
RX, the cathode at RO. 120 Ohm between A and B only at the two ends of the line. All the grounds
are common. No answer at all: exchange A and B, adapters name them differently.

### Addresses

The firmware is the same for all the boards, and every new one has address 1. Connect them all to
the line, find them and give each its own address:

```
./fcl -c /dev/ttyUSB0 scan                          # UUIDs of the chips and addresses
./fcl -c /dev/ttyUSB0 address 2b7dabcd9367bc1d 2    # by UUID, equal addresses do no harm
./fcl -c /dev/ttyUSB0 -a 2 address 5                # by the old address, if only one board has it
```

- The new address works at once. It is in the last 512 bytes of the flash of the chip: an image of
  the W25Q does not change it, a power loss during the change leaves the old one.
- `fcl` refuses an address that another board has. A board that is switched off is not seen.
- `scan` asks for the UUID bit by bit, some seconds for a board. Over Modbus TCP
  the gateway must know these requests: they go to address 248, see `MB_NODE` in `vm_src/modbus.h`.
- `ADDRESS=2 sh chip_ch32.sh` gives another first address, for chips without a stored one.

A new board has an empty W25Q, so it waits for an image:

```
./fcl -c /dev/ttyUSB0 image flash.bin       # /dev/ttyUSB0:9600 for another speed
./fcl -c /dev/ttyUSB0 term
```

The LED flashes once a second when the VM works, 4 times a second in the bootstrap. Light all the
time: a word has been working for more than 2 seconds. Two flashes once a second: the tasks are
off, see below. Half a second on, half a second off: `fcl term` is open, so among several boards
you see the one you talk to.

### When something hangs

The board restarts by itself, nobody has to come to it:

- One pass of a task, of `get` or of `set` is longer than 5 seconds. Words typed in the console
  have no limit, Ctrl-C or `fcl bye` stops them.
- The VM, a wait inside a word in C, or the interrupts do not work: the watchdog of the chip
  restarts it after 3 to 6 seconds.
- A wrong address in `@` or `!` of the chip, or an error outside the console.
- The stack of C is full, before it reaches the memory of the VM.

After 3 failures one after another the board starts without `INIT.SYS`: the console, registers and
packages work, so the bad unit can be replaced. After 6 it starts the bootstrap. A minute of work
without a failure, `fcl bye`, a new image or power-on begin the count again. `fcl version` shows
why the board has started:

```
vm 0.2.3
image 0.2.0
start: a task hangs, failures since power-on: 3
the tasks are off after several failures, bye starts them
C stack: 420 bytes were never used
```

The VM of the host has no watchdog. If a task hangs, it ends with exit code 4.

### In service

When the program is ready and the board goes to its place, lock it. After that `version` says
`node is locked and in operation`:

```
./fcl -c /dev/ttyUSB0 -a 2 service on      # shows the key, asda-sdfs-gbkf-dkgf-wejd
./fcl -c /dev/ttyUSB0 -a 2 -k asda-sdfs-gbkf-dkgf-wejd term       # or FCL_KEY=asda-...
```

- Without the key these still work: registers, `version`, `scan` and `bye`. The console, packages,
  `image` and a new address need the key, so remote support is still possible.
- `fcl` makes a new random key each time and shows it once. It does not store the key: write it
  down.
- The key goes over the line only once, in `service on`: do it at your desk. Later the board sends
  a number, new each time, and `fcl` answers with its code, Chaskey-12.
- The board keeps the key next to the address, in the flash of the chip. Power-off or another
  W25Q does not end it.
- `service off`, a lost key or another key: somebody must come to the board. Close the jumper,
  switch the power on, `fcl -a 2 service off`, remove the jumper, `fcl -a 2 bye`. With the jumper
  closed the board is in the bootstrap, so it takes a new image without the key.
- After 3 or 6 failures one after another the board waits for the key or the jumper, see above, and
  every 10 minutes it restarts by itself and tries the tasks again.
- While `fcl` with the key works, others on the same line can use the board too. It closes when
  `fcl` ends, or after 10 seconds of silence.
- Registers have no password: whoever has the line can read and set them. A programmer and
  a reader of the W25Q work as before.

With `TEXT=1` the console is plain text for any terminal program. There are no registers and no
bootstrap then: the W25Q must get the image from a programmer.

## Modbus

Boards hang on RS485 as Modbus devices, on a serial port of the host or behind a gateway from
Modbus TCP. The VM of the host can work as such a device, together with its gateway:

```
./vm -l 1502 -a 1 -f flash.bin &    # port, Modbus address
./fcl -a 1 term                     # -c host:port, 127.0.0.1:1502 by default
./fcl term < script.txt
./fcl load blink.pkg 20,1           # write and install, see above
./fcl remove 20,1                   # delete the unit
./fcl version                       # of the VM and of the image of the flash
./fcl set 20,1 5                    # write the register of the unit
./fcl get 20,1                      # read it
./fcl image flash.bin               # a new image of the whole flash
./fcl address 5                     # a new address, here until the VM ends
./fcl -a 1 bye                      # restart of the device, here the VM ends
```

- Ctrl-D leaves the console, the VM goes on. Ctrl-C stops a word. `BYE` ends the
  VM or restarts the device. It asks `reboot? y/n`, but not in a file: there it is the last line.
  Ctrl-L shows the prompt and the typed line again, `term` sends it at the start.
  A turning sign `|/-\` after the line: a word works and prints nothing.
- `load` and `remove` type commands in the same console: it must be free, and a line that was
  not finished there is lost. The package is `app.pkg` on the device. Exit code 1 is an error.
- One console at a time. Without a client the last 128 characters of the output are kept.
- There is no password: whoever can connect can do everything. The VM listens only on
  `127.0.0.1`, unless an address is given: `-l 0.0.0.0:1502`.
- The console is function 65 of Modbus, a file is written by function 67, see `vm_src/modbus.h`.
- Function 3, registers 0 and 1: the version of the VM, 2 and 3: of the image, `0xFFFF` = none.
- Registers 4 to 6: the reason of the last start, failures since power-on, 1 = the tasks are off.
  Register 7: bytes of the C stack never used since the start.
  Register 8: 0, 1 = in service, 2 = the same with the jumper closed, 3 = opened by the key.
  All these registers answer even while a word hangs.
- Function 69 is for the key of a board in service. Exception code `0x11`: the key is needed,
  `0x12`: it is wrong.
- Register 0: function 6 with the value `0xB007` does the same as `BYE`, but works even if
  a word hangs. `fcl bye` does it.

### Registers

Every unit may be a register of 16 bits. Its number is the number of the unit: `[20,1]` is
`20 * 256 + 1` = 5121. The unit needs only the words

```
: get ( -- x ) MY @ ;            \ function 3, one register at a time
: set ( x -- ) MY ! ;            \ function 6, x is 0..65535
```

`examples/demo.sh` makes two such packages, loads them into a device and reads them: a temperature
in `[20,1]` and a serial number in `[20,2]`. Both are invented.

- `MY` is the RAM of the unit, a line in `INIT.SYS` gives it. The tasks of the unit see the
  same RAM.
- The words work between the passes of the tasks, as one more task, and must be short too.
- Error 2: there is no such word. Error 4: the word has stopped with an error, its text is in
  the console. Error 6: the VM was busy for half a second, ask again; `fcl` does it for
  3 seconds.
- A word that hangs is stopped by Ctrl-C pressed twice, as a task.

### Bootstrap

A device without a good image in its flash waits for one:

```
./fcl image flash.bin
```

- The same command works while the VM runs, even if a word hangs: the device restarts into the
  bootstrap first. All its words and files are replaced.
- The device reads the size of its W25Q first: 2, 4, 8 or 16 MB. Another chip is refused
  and nothing is erased.
- The usual image of 2 MB is good for all of them. fcl writes the real size into the
  superblock and makes the directory bigger, one entry for each sector: 8 sectors for 2 MB,
  32 for 8 MB. The files move after it. The whole flash is erased, not only the place of
  the image.
- Only the pages that are not blank are sent, each one is checked after the write.
- The superblock has the version of the layout. An image with another version is refused by all
  the programs, and a device with it waits for a new image.
- The superblock is erased first and written last. After a power loss or a lost connection
  the device waits for an image again.
- A jumper on the board, closed at power-on, starts the bootstrap too, whatever is in the flash.
- The host does the same: `./vm -l 1502 -f blank.bin`, the file must exist, its size
  is the size of the flash.

## Cleaning

Deleted words keep their place in the flash until

```
clean
```

It rewrites the sectors that have dead words. Tokens do not change and a power loss is safe:
a sector is replaced through a journal. Before that the dictionary is read once more: if a live
word would be lost, `clean` stops with an error and the old sector stays.
`./ffc -f flash.bin -c new.bin` makes a compact copy on the host.

## Memory

Flash image, 2 MB by default:

| Offset | Contents |
|---|---|
| `0x00100` | superblock |
| `0x01000` | bitmap of tokens: where words begin |
| `0x02000` | code of the words, 256 KB, 1024 pages of 32 slots by 8 bytes |
| `0x42000` | filesystem: directory, journal, dictionary, files |

RAM of the VM, 5888 bytes; the other 2304 are for C, its stack included. Addresses start from 0:

| Offset | Contents |
|---|---|
| 0    | entry bits of the cached pages |
| 32   | `ALLOT` area, grows up |
| 3068 | stack of loops and `>R`, grows down towards the `ALLOT` area |
| 3072 | cache of the code, 8 pages of 256 bytes |
| 5120 | data stack, grows up |
| 5884 | return stack, grows down towards the data stack; they share 768 bytes |

`lib/ram.fs` shows how much of it was really used: `ram` - since the start,
`ram-fill name ram` - by the word `name`. Put it in an image with
`./ffc -u 1,4 -f image.bin lib/ram.fs`.

`@` and `C@` also read the flash: its offset plus `0x80000000`. All other addresses of `@`,
`C@`, `!` and `C!` go to `hal_mem()` of the platform: the RAM and the registers of the chip.
On Linux there are only 64 bytes for tests at `0x40000000`.

## Tests

Do not change the sources while they run.

```
make tests              # everything on the host, compared with tests/check.expected
make && make vm0 && bash tests/rtu.sh   # fcl over a serial port, without a board
sh tests/cache.sh       # how many pages of the cache a model of a device needs, after make
sh size_rv32.sh         # flash, RAM and stack of the VM for CH32V006
sh check_rv32.sh        # the rv32 code under qemu against the host, after make tests
```

The last two need `riscv64-unknown-elf-gcc` with picolibc, `check_rv32.sh` also
`qemu-riscv32`. If `make tests` shows a difference and the new output is right:
`cp check.out tests/check.expected`.

## Porting

All that depends on the platform is in `vm_src/hal.h`: read, program and erase of the flash,
addresses of the chip, the console, milliseconds, Ctrl-C. The examples are `hal_linux.c`,
`hal_qemu.c` and `hal_ch32.c`. `hal_printf.c` is a small `printf()` for the last two.

Build options:

- `COMPILER=0` leaves out the compiler.
- `C_KERNEL` takes the kernel in C on rv32 too, instead of the assembler one.

## Rules of the sources

- US-ASCII only, comments in English.
- 4 spaces, tabs only in Makefiles.
- C variables are declared at the beginning of a function.
- Buffers on the stack are small: RAM is worth more than flash.

## Use of AI

Parts of the code, the tests and this README were written with the help of AI.

## License

MIT, see [LICENSE](LICENSE).
