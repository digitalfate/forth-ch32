// fcl_messages.h - diagnostic texts of fcl
#ifndef FCL_MESSAGES_H
#define FCL_MESSAGES_H

// Command line. DEFAULT_HOST, DEFAULT_PORT and PKG_NAME are in fcl.c
#define MSG_USAGE \
    "Usage:\n" \
    "  %s [-h] [-c host[:port] | -c /dev/tty...[:baud]] [-a address] [-k key]\n" \
    "      command\n" \
    "  commands: term, version, load [-F] file.pkg g,u, remove g,u, get g,u,\n" \
    "            set g,u value, image flash.bin, scan, address [uuid] n, service on|off,\n" \
    "            bye\n"
#define MSG_HELP \
    MSG_USAGE \
    "\n" \
    "  -c host:port   ./vm -l port or a gateway, " DEFAULT_HOST ":" DEFAULT_PORT " by default\n" \
    "  -c /dev/ttyUSB0:9600   a board on a serial port, Modbus RTU, 8N1, 115200 by default\n" \
    "  -a address     Modbus address of the device, 1 by default\n" \
    "  -h             this text\n" \
    "\n" \
    "  term           the console of the device. Ctrl-D or Ctrl-] leaves it, the device goes\n" \
    "                 on. The input may be a file: fcl term < file.txt\n" \
    "  version        shows the versions of the VM and of the image of the flash\n" \
    "  load           sends a package made by ffs -p and installs it as the unit [g,u]:\n" \
    "                 fcl load blink.pkg 20,1. The file on the device is " PKG_NAME ".\n" \
    "                 -F: also over a newer version\n" \
    "  remove         deletes the unit with all its words and files: fcl remove 20,1\n" \
    "  get            reads the register of the unit [g,u], its word get ( -- x ) works: fcl get 20,1\n" \
    "  set            writes it, the word is set ( x -- ): fcl set 20,1 5. 16 bits\n" \
    "  image          a new image of the whole flash, all that was on the device is lost. It works\n" \
    "                 with an empty flash too. After an error repeat it. The image may be\n" \
    "                 smaller than the flash: its size and directory are changed to fit\n" \
    "  scan           finds all the boards on the line: UUID and address. It works with\n" \
    "                 equal addresses too\n" \
    "  address        gives the device a new address, it stays without power: fcl -a 1 address 5.\n" \
    "                 If several boards have the same one, name the board by its UUID, see scan:\n" \
    "                 fcl address 2b7dabcd9367bc1d 5\n" \
    "  service        on: from now on, also without power, only registers, version, scan and bye\n" \
    "                 work without the key. fcl makes a new key and shows it, only once: keep it,\n" \
    "                 then fcl -k asda-sdfs-gbkf-dkgf-wejd term. off, or another key: only after\n" \
    "                 a start of the board with its jumper closed\n" \
    "  bye            restart of the device, ./vm ends. It is the same as BYE in the console,\n" \
    "                 but works even if a word hangs\n"

// Common
#define ERR_FORMAT              "[FCL ERROR] %s: %s\n"
#define ERR_CLOSED              "the connection is closed"
#define ERR_CLOSED_REPEAT       "the connection is closed, repeat the command"
#define ERR_ANSWER              "wrong answer"
#define ERR_NO_ANSWER           "no answer"
#define MSG_ADDRESS             "address %u"

// Command line
#define ERR_SPEED               "the speed is 9600, 19200, 38400, 57600, 115200 or 230400"
#define ERR_ADDRESS             "the address is 1..247"
#define ERR_UNIT                "a unit is written as 20,1"
#define ERR_VALUE               "the value is -32768..65535"

#define ERR_ON_OFF              "on or off"
#define ERR_UUID                "a UUID has 16 hex digits, see fcl scan"

// Search and addresses
#define ERR_SCAN_NOISE          "somebody answers, but his UUID cannot be read"
#define ERR_ADDRESS_USED        "another device has this address"
#define MSG_BOARD               "%s  address %d\n"
#define MSG_BOARDS              "%d board(s)\n"
#define MSG_SAME_ADDRESS        "%d boards have address %d: fcl address UUID n\n"

// Connection
#define ERR_NO_CONNECTION       "no connection"
#define ERR_NOT_MODBUS          "not Modbus TCP"
#define ERR_ANSWER_CUT          "it is cut"

// Exception codes of Modbus, see vm_src/modbus.h
#define ERR_FLASH_SMALL         "the flash is smaller than the image"
#define ERR_FLASH_SIZE          "the flash must have 2, 4, 8 or 16 MB"
#define ERR_FLASH_DATA          "the flash does not keep the data"
#define ERR_FUNCTION            "the device does not know this function"
#define ERR_REGISTER            "there is no such register"
#define ERR_REQUEST             "the device does not understand the request"
#define ERR_REGISTER_WORD       "the word of the register has an error, see fcl term"
#define ERR_BUSY                "the device is busy, a word works there"
#define ERR_NO_DEVICE           "nobody has this address"
#define ERR_LOCKED \
    "node is locked and in operation, give its key: -k"
#define ERR_LOCKED_ID \
    "node is locked and in operation, give its address too: -a, not its UUID"
#define ERR_BAD_KEY             "this is not the key of the board"
#define ERR_KEY \
    "a key is 5 groups of 4 letters or digits, as asda-sdfs-gbkf-dkgf-wejd"
#define ERR_IN_SERVICE \
    "node is in operation already. Another key: service off first, with its jumper"
#define ERR_JUMPER \
    "only after a start of the board with its jumper closed"
#define ERR_OLD_VM              "the VM of the board is too old for it, 0.1.8 is needed"
#define ERR_REFUSED             "the device refused"

// Console
#define MSG_LEAVE               "Ctrl-D leaves the console\n"
#define MSG_CLOSED              "\nThe connection is closed\n"
#define ERR_CONSOLE_BUSY        "the console is busy"
#define ERR_CONSOLE_WORD \
    "a word works there. Ctrl-C in fcl term stops it, fcl bye restarts the device"

// Packages
#define ERR_PKG_LONG            "it is longer than 56 KB"
#define ERR_NOT_PKG             "it is not a package, make it with ffs -p"
#define ERR_PKG_DAMAGED         "the package is damaged"
#define ERR_NOT_WRITTEN         "the file is not written, repeat the command"

// Image of the flash
#define ERR_NOT_IMAGE           "it is not an image of the flash"
#define ERR_IMAGE_VERSION       "the image has another version, make a new one"
#define ERR_IMAGE_SIZE          "the size of the file is not the size of the image"
#define ERR_SUPERBLOCK          "the superblock of the image is broken"
#define ERR_NOT_FINISHED        "the image is not finished, start ./vm with it first"
#define ERR_DIRECTORY           "the directory of the image is broken"
#define MSG_IMAGE_DONE \
    "%s: %d page(s) written, %u MB of flash, %u directory sectors, the device starts\n"

// Version and the last start
#define MSG_NO_VERSION          "%s none\n"
#define MSG_VERSION             "%s %d.%d.%d\n"
#define MSG_START               "start: %s, failures since power-on: %d\n"
#define MSG_STACK               "C stack: %d bytes were never used\n"
#define MSG_STACK_UNKNOWN       "C stack: not measured\n"
#define MSG_TASKS_OFF           "the tasks are off after several failures, bye starts them\n"
// In the order of HAL_START_ in vm_src/hal.h, from HAL_START_POWER
#define START_REASONS \
    "power", "reset pin", "command", "watchdog", "a task hangs", "wrong address", "error", \
    "the C stack was full", "a new try after several failures"
#define MSG_SERVICE             "node is locked and in operation: only registers, version, scan and bye without the key\n"
#define MSG_SERVICE_JUMPER      "node is in operation, but the jumper is closed: no key is needed, service off works\n"
#define MSG_SERVICE_OPEN        "node is in operation, unlocked by the key now\n"
#define MSG_KEY                 "key: %s\n"
#define MSG_SERVICE_ON \
    "address %u is locked and in operation. Write the key down: without it only the jumper opens the board\n"
#define MSG_SERVICE_OFF \
    "address %u is unlocked and not in operation any more. Remove the jumper, then fcl bye\n"

#endif /* FCL_MESSAGES_H */
