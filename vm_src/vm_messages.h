// vm_messages.h - diagnostic texts of the VM
#ifndef VM_MESSAGES_H
#define VM_MESSAGES_H

// Command line
#define MSG_USAGE \
    "Usage:\n" \
    "  %s [-h] [-i] [-e word] [-f image.bin] [-l port] [-a address] [-u uuid]\n" \
    "     [-j] [-k n]\n"
#define MSG_HELP \
    MSG_USAGE \
    "\n" \
    "  -f image.bin   flash image, flash.bin by default\n" \
    "  -e word        run this word and exit; [10,1]main - of a unit\n" \
    "  -i             do not start the tasks from [0,1]INIT.SYS\n" \
    "  -l port        Modbus TCP device instead of the terminal, see ./fcl -h. Only for this\n" \
    "                 computer, for all: -l 0.0.0.0:port - there is no password\n" \
    "  -a address     Modbus address, 1 by default\n" \
    "  -u uuid        UUID of this device for fcl scan, 16 hex digits, 0 by default\n" \
    "  -j             the jumper of a board is closed: fcl service off works\n" \
    "  -k n           test: power loss at the n-th change of the flash\n" \
    "  -h             this text\n" \
    "\n" \
    "Without -e: start the tasks and the REPL, type HELP there\n" \
    "Images are made by ffc: ./ffc -f image.bin file.fs ...\n"

// Socket of the host
#define MSG_NET_START           "Modbus TCP on %s:%d, address %d\n"
#define ERR_NET_WHERE           "-l %s: port or ip:port\n"
#define ERR_NET_START           "-l %s: %s\n"
#define ERR_NET_UUID            "-u %s: 16 hex digits\n"
#define ERR_NET_ADDRESS         "-a %s: the address is 1..%d\n"

// REPL: words and input
#define ERR_UNKNOWN_WORD        "%s ?"
#define ERR_NO_COMPILER         "%s: no compiler here, build the words with ffc"
#define ERR_COMPILE_ONLY        "%s is compile-only"
#define ERR_TICK_UNIT           "%s gives the token itself, without '"
#define ERR_TICK_IN_DEF         "use ['] inside : ;"
#define ERR_BAD_HEX_ESCAPE      "bad \\x escape"
#ifdef TEXT_CONSOLE                             // a chip
#define MSG_GREETING            "Forth REPL. HELP for help, BYE restarts the device.\n"
#else
#define MSG_GREETING            "Forth REPL. HELP for help, BYE or Ctrl-D to exit.\n"
#endif
#define MSG_REBOOT              "reboot? y/n "
#define MSG_NO_REBOOT           "no\nCtrl-D leaves the console\n"
#define ERR_NUMBER_BIG          "the number does not fit in 32 bits"
#define ERR_ZERO_ESCAPE         "\\x00 cannot be in a string"
#define ERR_BAD_ESCAPE          "unknown escape in string"
#define ERR_NO_QUOTE            "unterminated string"
#define ERR_NAME_EXPECTED       "name expected"
#define ERR_NAME_TOO_LONG       "%s: name is longer than %d"
#define ERR_NAME_INVALID        "%s: invalid word name"
#define ERR_NAME_RESERVED       "%s is reserved"
#define ERR_NAME_PRIMITIVE      "%s is a primitive"
#define ERR_NAME_EXISTS         "%s: word already exists"
#define ERR_CREATE_NOT_REPL     "CREATE works only in the REPL"
#define ERR_NESTED_COLON        ": inside a definition"
#define ERR_SEMI_NO_COLON       "; without :"
#define ERR_DEBUG_ARG           "use DEBUG ON or DEBUG OFF"
#define MSG_DEBUG_STATE         "stack checks: %s "

// Units
#define ERR_OTHER_UNIT          "%s ? There is %s%s, run it with EXECUTE"
#define ERR_BAD_UNIT_REF        "%s: a word of a unit is written as [10,1]name"
#define ERR_BAD_UNIT            "%s: a unit is written as [10,1]"
#define ERR_UNIT_EXPECTED       "NEW_UNIT needs a unit: NEW_UNIT [10,1]"
#define ERR_UNIT_RESERVED       "%s cannot be a unit"
#define ERR_UNIT_EXISTS         "%s already exists, use UNIT %s"
#define ERR_NO_UNIT             "there is no unit %s, use NEW_UNIT %s"
#define ERR_UNIT_FIRST          "%s: choose a unit first, NEW_UNIT [10,1] or UNIT [10,1]"
#define ERR_NO_WORD_IN_UNIT     "%s%s: no such word"
#define MSG_UNIT_CURRENT        "%s%s "
#define MSG_UNIT_READ_ONLY      ", not chosen: no new words"

#define ERR_NO_SYNONYM          "%s: there is no such unit name in INIT.SYS"

// Files
#define ERR_FILE_EXPECTED       "file name expected"
#define ERR_NO_FILE             "%s: no such file in this unit"
#define ERR_FILE_NAME_LONG      "%s: file name is longer than %d"
#define ERR_FILE_SYSTEM         "%s%s: this file cannot be changed"
#define ERR_FILE_PROTECTED      "%s is protected"
#define ERR_FILE_BINARY         "%s is not a text"
#define ERR_FILE_TOO_BIG        "the file is longer than 56 KB"
#define ERR_LAST_IN_LINE        "%s must be the last in the line"
#define ERR_NOT_IN_FILE         "%s does not work in a file"
#define MSG_WRITE_HINT          "\nType the text. A line with . ends it, Ctrl-C cancels\n"
#define MSG_FILE_SIZE           " %6u  "
#define MSG_FILES_FREE          "\n%u KB free"

// LOAD and FORGET
#define MSG_CONSOLE             "the console"
#define MSG_CALLER              " from %s calls "
#define ERR_LOAD_CALLERS        "LOAD these files together, FORGET the words from the console"
#define ERR_LOAD_OPEN           "; is missing"
#define ERR_LOAD_COMMENT        ") is missing"
#define ERR_LOAD_LONG_LINE      "the line is too long"
#define MSG_LOADED              "%u new word(s), %u old one(s) deleted "
#define MSG_LOAD_FAILED         "%s, line %u. The old words stay\n"
#define MSG_LOAD_RECOVERED      "The last LOAD was interrupted, the old words stay\n"
#define ERR_FORGET_SYSTEM       "%s is a system word"
#define ERR_FORGET_TASK         "%s is a task from INIT.SYS"
#define ERR_FORGET_CALLERS      "%s is in use"

// Packages
#define SCRIPT_NAME             "install.sys"
#define SCRIPT_END              "[1,2]finish execute"   // gets the unit, see lib/install.fs
#define ERR_NO_FILE_NEW         "FILE-NEW first"
#define ERR_NO_PACKAGE          "PKG-BEGIN first"
#define ERR_PKG_WORD            "PKG-WORD, PKG-TOKEN: wrong size, token or name"

// Tasks
#define ERR_TASK_STACK          "a task must leave the stacks as they were, now SP %d, UP %d"
#define ERR_NO_TASK_RAM         "MY: INIT.SYS gives no RAM to this unit"
#define MSG_TASK_STOPPED        "Task is stopped: "
#define MSG_TASK_HANGS          "\nA task hangs, the VM ends\n"
#define MSG_REG_STOPPED         "Error in the word of a register: "
#define MSG_INIT_BAD            "INIT.SYS, line %u: expected  name = [g,u]  or  once|run word [bytes]\n"
#define MSG_INIT_SKIPPED        "INIT.SYS, line %u is skipped\n"
#define MSG_INIT_TOO_MANY       "INIT.SYS, line %u is skipped: more than %d tasks\n"
#define MSG_INIT_NO_RAM         "INIT.SYS: unit %s wants %u bytes of RAM, %u free. Its tasks are stopped\n"
#define MSG_TASK_NO_WORD        "\nTask is stopped: there is no %s now"
#define MSG_NO_TASKS            "no tasks"
#define MSG_TASK_RAM            ", RAM %u, %u bytes"

// REPL: WORDS, SEE, HELP
#define MSG_WORDS_TOTAL         "\n%u word(s). HELP lists the built-in ones"
#define MSG_HELP_HINT           "\n\nHELP name - about one word, WORDS - your words, SEE name - source of your word"
#define MSG_NO_HELP             "\nno help.txt in [1,5], see lib/help.txt"
#define MSG_HELP_USER           "\n%s is your word, try SEE %s"
#define MSG_HELP_INTERNAL       "\n%s is an internal primitive"
#define MSG_NO_SOURCE           "no source available"

// Compiler
#define MSG_DISCARDED           "(%s discarded) "
#define ERR_DEF_OVER_LIMIT      "%s: definition longer than %d bytes"
#define ERR_STRING_TOO_LONG     "string is too long"
#define ERR_COMMA_NO_CREATE     ", without CREATE (the word is closed after its first use)"
#define ERR_TOO_MUCH_DATA       "%s: too much data"
#define ERR_DOES_NO_CREATE      "DOES> without CREATE"
#define ERR_NESTING             "control structures nested too deeply"
#define ERR_DEF_TOO_LONG        "%s: definition is too long"
#define ERR_LEAVE_NO_DO         "LEAVE without DO"
#define ERR_UNBALANCED          "unbalanced %s"
#define ERR_UNBALANCED_DEF      "%s: unbalanced control structure"

// Execution and memory
#define ERR_BAD_ENTRY           "Token 0x%04X is not a valid entry point (page %u, slot %u)"
#define ERR_PAGE_OVERFLOW       "\n[VM ERROR] page overflow detected at index %d\n"
#define ERR_BAD_TOKEN           "Invalid execution token: 0x%04X"
#define ERR_ABORT               "Stopped by ABORT"
#define ERR_INTERRUPTED         "Interrupted"
#define ERR_UNDEFINED_PRIM      "Undefined primitive"
#define ERR_DIVISION            "Division by zero or overflow"
#define ERR_ALLOT               "ALLOT: %u bytes wanted, %u free"
#define ERR_ALLOT_BACK          "ALLOT: %u bytes given back, only %u taken"
#define ERR_PIN                 "Pin %u: no such pin or mode, or it is not for programs"
#define ERR_MEMORY              "Memory out of bounds: 0x%08X"
#define ERR_UNALIGNED           "Unaligned access at 0x%08X"
#define ERR_STACK_UNDERFLOW     "%s STACK UNDERFLOW!"
#define ERR_STACK_OVERFLOW      "%s STACK OVERFLOW!"

// Flash and filesystem
#define ERR_FLASH_READ          "Flash read failed at 0x%08X"
#define ERR_FLASH_PROGRAM       "Flash program failed at 0x%08X"
#define ERR_FLASH_VERIFY        "Flash verify failed at 0x%08X"
#define ERR_NO_BITMAP           "BITMAP.SYS not found"
#define ERR_FS_FULL             "Filesystem full"
#define ERR_FLASH_ERASE         "Flash erase failed at 0x%08X"
#define ERR_NO_JOURNAL          "Old image without JOURNAL.SYS, make a new one: ffc -c"
#define ERR_REWRITE_SECTOR      "REWRITE: sector %u is not for words"
#define ERR_NO_REWRITE          "REWRITE first"
#define ERR_WORDS_LOST          "REWRITE-WORDS: sector %u would lose live words, the old content stays"
#define ERR_PROGRAM_PLACE       "PROGRAM: 0x%06X in flash is not in the sector from REWRITE"
#define ERR_DIR_FULL            "Directory full"
#define ERR_NO_DICT             "DICT.SYS not found"
#define ERR_DICT_EXTEND         "DICT.SYS extension failed"
#define ERR_DICT_FULL           "Dictionary full"
#define ERR_TOKENS_FULL         "Token storage full"

// Startup
#define MSG_POWER_LOSS          "\nPower loss\n"
#define MSG_TASKS_OFF           "\nToo many failures, INIT.SYS is not used. BYE starts it again\n"
#define MSG_BOOTSTRAP           "\nBootstrap: waits for an image, fcl image flash.bin\n"
#define ERR_IMAGE_VERSION       "The image of the flash has another version, make a new one"
#define ERR_SUPERBLOCK          "Incorrect superblock (flash erased?)"
#define ERR_NO_STARTUP_WORD     "startup word %s not found\n"
#define ERR_STARTUP_UNIT        "startup word %s not found, there is %s%s\n"
#define ERR_READ_SYS_PAGE       "Read to system_cache page failed\n"
#define ERR_READ_BITMAP         "Read words bitmap failed\n"
#define MSG_EXECUTE_WORD        "Execute word %s 0x%X\n"

// Hardware access log
#define MSG_ACC_PERIPH		"[VM HW LOG] Access to Peripherals at 0x%08X\n"
#define MSG_ACC_CPERIPH		"[VM HW LOG] Access to Core Peripherals at 0x%08X\n"
#define ERR_ACC_VIO			"[VM ERROR] HardFault! Memory access violation at 0x%08X\n"

#endif // VM_MESSAGES_H
