#ifndef _FC_MESSAGES_H_
#define _FC_MESSAGES_H_

#define MSG_USAGE \
    "Usage:\n" \
    "  %s [-h] [-y] [-f image.bin] [-l fs_offset] [-s size] (-W | -D grp,usr)\n" \
    "  %s [-h] [-y] [-f image.bin] [-l fs_offset] [-s size] [-r | -u grp,usr | -S sys_file] file.f ...\n" \
    "  %s [-h] [-f image.bin] [-l fs_offset] (-x|-d) [word ...]\n" \
    "  %s [-h] [-y] [-f image.bin] -c new.bin\n" \
    "  %s [-h] [-f image.bin] -u grp,usr -b words.bin\n"

#define MSG_HELP \
    MSG_USAGE \
    "\nModes:\n" \
    "  -W              List the words of the image (cannot be used with input files or -S)\n" \
    "  file.f ...      Compile/process one or more input files\n" \
    "  -d [word ...]   Disassemble specified words (or all if omitted)\n" \
    "  -x [word ...]   Decompile specified words (or all if omitted)\n" \
    "                  [grp,usr]word - only the word of this unit\n" \
    "  -c new.bin      Make a compact copy of the image: without deleted words and\n" \
    "                  files, words are packed again and get new tokens\n" \
    "  -b words.bin    Compiled words of the unit -u for a board without the compiler,\n" \
    "                  ffs -p makes a package with them. The image is only read\n" \
    "\nOptions:\n" \
    "  -h              Show this help message and exit\n" \
    "  -y              Assume 'yes' to all prompts\n" \
    "  -f image.bin    Target binary image file\n" \
    "  -l fs_offset    Filesystem offset\n" \
    "  -r              Replace existing words: callers are switched to the new\n" \
    "                  version, the old one is erased (not for -S)\n" \
    "  -u grp,usr      The files become the whole content of this UIC: its old words\n" \
    "                  and files are removed, the sources are stored in the image\n" \
    "  -D grp,usr      Delete all words and files of this UIC\n" \
    "  -S sys_file     Compile the words into page 0, visible in all units (new image only)\n" \
    "  -s size         Target size\n"

// Error messages
#define ERR_MODE_CONFLICT		"Error: Option -W cannot be combined with -S or input files.\n"
#define ERR_NO_MODE				"Error: Specify -W, -d, -x, or at least one input file.\n"

#define MSG_OPENED				"Opened %g %cB flash image: %s\n"
#define MSG_WNAME_LONG			"[FFC WARN] Word name truncated to: '%s'\n"
#define MSG_UNIT_OVERFLOW \
    "[FFC ERROR] File %s:\n" \
    "            token %0X in word %s exceeds single unit (%u-byte) capacity.\n" \
    "            Please move remaining definitions into another source file.\n"
#define PEMSG_SRC_OPEN_FAIL		"[FFC ERROR] Failed to open source file"
#define PEMSG_CLOSE_FAIL		"Failed to flush and close output file"

// Compiler diagnostics
#define ERR_DICT_OPEN           "[FFC ERROR] Failed to open or create %s\n"
#define ERR_DECODE_OPEN         "[FFC ERROR] decode_open failed\n"
#define ERR_WORD_NOT_FOUND      "not found: %s\n"
#define ERR_FS_SYNC             "[FFC ERROR] Failed to sync initial FS metadata\n"
#define ERR_NO_MEMORY           "[FFC ERROR] Memory allocation failed\n"
#define ERR_EMIT_INTERNAL       "Internal error in emit_bytes_loc()\n"
#define ERR_PAGES_OVERFLOW      "[FFC ERROR] Number of pages overflow. Only 1015 pages allowed\n"
#define ERR_SYS_PAGE_OVERFLOW   "[FFC ERROR] System page overflow at word '%s'\n"
#define ERR_LAYOUT_NO_MEMORY    "[FFC ERROR] Out of memory at commit_words_layout()\n"
#define ERR_UNIT_FLUSH          "[FFC ERROR] Internal error in unit_flush\n"
#define ERR_UNDEFINED_WORD      "[FFC ERROR] Undefined word '%s' in '%s'\n"
#define ERR_DICT_APPEND         "[FFC ERROR] Dictionary append failed\n"
#define ERR_SYNTAX              "\n[FFC ERROR] Compilation failed due to syntax errors.\n"
#define ERR_NO_WORDS            "[FFC ERROR] No words defined in source\n"
#define ERR_FLUSH_UNIT          "\n[FFC ERROR] Failed to flush final unit to flash.\n"
#define ERR_FLUSH_DICT          "\n[FFC ERROR] Failed to flush dictionary to flash.\n"
#define ERR_REPLACE_MODE        "Error: Option -r works only with input files, without -S, -W, -d and -x.\n"
#define ERR_SYS_PAGE_USED       "[FFC ERROR] The image already has system words, -S needs a new image\n"
#define ERR_REPLACE_SYSTEM      "[FFC ERROR] Word %s is on the system page and cannot be replaced\n"
#define ERR_REPLACE_DOES        "[FFC ERROR] %.*s needs DOES> in the word that created it\n"
#define ERR_REPLACE_FAILED      "[FFC ERROR] Image %s is not changed\n"
#define ERR_OTHER_UNIT          "            There is %s%s, call it as %s%s EXECUTE\n"
#define ERR_BAD_UNIT_REF        "[FFC ERROR] %s: a word of a unit is written as [grp,usr]name\n"
#define ERR_NO_SYNONYM          "[FFC ERROR] %s: there is no such unit name in [0,1]INIT.SYS of the image\n"
#define ERR_NAME_IS_REF         "[FFC ERROR] %s cannot be a name, it looks like [grp,usr]name\n"
#define ERR_NAME_RESERVED       "[FFC ERROR] %s is reserved\n"
#define ERR_TICK_IN_DEF         "[FFC ERROR] Word %s: use ['] inside : ;\n"
#define ERR_TICK_UNIT           "[FFC ERROR] %s gives the token itself, without [']\n"
#define ERR_TICK_PRIMITIVE      "[FFC ERROR] ['] %s: this primitive has no token for EXECUTE\n"
#define MSG_UNIT_NO_SOURCE      "[FFC] %s%.*s was added in the REPL, there is no source\n"
#define MSG_UNIT_LOSE_WORDS     "Warning: %u word(s) without source will be lost. Continue? [y/N]: "
#define ERR_BAD_UIC             "Error: UIC '%s' cannot be a unit\n"
#define ERR_UNIT_MODE           "Error: Options -u and -D work alone; -u needs input files, -D takes none.\n"
#define ERR_UNIT_EMPTY          "[FFC ERROR] The unit has no words and no files\n"
#define ERR_UNIT_FILE_DELETE    "[FFC ERROR] Cannot delete file %.*s of the unit\n"
#define ERR_UNIT_NAME_LONG      "[FFC ERROR] File name %s is longer than %u\n"
#define ERR_UNIT_SAME_NAME      "[FFC ERROR] File %s is already in the unit\n"
#define ERR_LOST_CALL           "[FFC ERROR] %.*s still uses %.*s, which is gone\n"
#define MSG_UNIT_REMOVED        "[FFC] Unit [%u,%u]: %u old word(s), %u old file(s) removed\n"
#define ERR_DICT_DELETE         "[FFC ERROR] Failed to delete %.*s from the dictionary\n"
#define ERR_DO_NESTING          "[FFC ERROR] Too many nested DO or LEAVE in '%s'\n"
#define ERR_LEAVE_NO_DO         "[FFC ERROR] LEAVE without DO in '%s'\n"
#define ERR_COMPACT_MODE        "Error: Option -c works alone, only with -f and -y.\n"
#define MSG_COMPACT_OVERWRITE   "Warning: Image '%s' already exists. Overwrite? [y/N]: "
#define ERR_COMPACT_ABORTED     "Aborted by user.\n"
#define ERR_COMPACT_NO_CODE     "[FFC ERROR] Word %.*s has no code\n"
#define ERR_COMPACT_CALL        "[FFC ERROR] Word %.*s calls token 0x%04X, which is not in the dictionary\n"
#define ERR_COMPACT_FAILED      "[FFC ERROR] Image %s is not written\n"
#define MSG_COMPACT_WORDS       "[FFC] Words: %u, token pages %u -> %u, dictionary records %u -> %u\n"
#define MSG_COMPACT_FILES       "[FFC] Files: %u, free sectors %u -> %u\n"
#define MSG_COMPACT_DONE        "[FFC SUCCESS] Compact image: %s\n"
#define ERR_PKG_MODE            "Error: Option -b needs -u and works only with -f, without input files.\n"
#define ERR_PKG_NO_WORDS        "[FFC ERROR] There are no words in the unit %s\n"
#define ERR_PKG_CALL            "[FFC ERROR] Word %.*s calls token 0x%04X, which is not in this unit\n"
#define ERR_PKG_BIG             "[FFC ERROR] The words take more than %u bytes\n"
#define MSG_PKG_DONE            "[FFC SUCCESS] %s, unit %s: %u word(s), %u bytes of code, %u bytes in the file\n"
#define MSG_RELINKED            "[FFC] %.*s: %d call(s) relinked\n"
#define MSG_REPLACED            "[FFC] %.*s replaced: 0x%04X -> 0x%04X\n"
#define ERR_IS_PRIMITIVE        "[FFC ERROR] Word %s is a primitive\n"
#define ERR_EXISTS_IN_DIR       "[FFC ERROR] Word %s already exists in the directory\n"
#define ERR_EXISTS_IN_UNIT      "[FFC ERROR] Word %s already exists in this unit\n"
#define ERR_WORD_NAME_LENGTH    "[FFC ERROR] Invalid word name length: %zu (max %u)\n"
#define ERR_STRING_TOO_LONG     "String literal exceeds 255 characters"
#define ERR_UPPER_ESCAPE        "Unknown uppercase escape sequence in string"
#define ERR_LOWER_HEX           "Use lowercase \\x for hex escape"
#define ERR_ZERO_ESCAPE         "\\x00 cannot be in a string"
#define ERR_UNKNOWN_ESCAPE      "Unknown escape sequence in string"
#define ERR_UNTERMINATED_STRING "Unterminated string literal"
#define ERR_UNTERMINATED_LINE   "Unterminated string on line"
#define ERR_UNKNOWN_CHAR        "Unknown character encountered"
#define ERR_NUMBER_BIG          "The number does not fit in 32 bits"
#define ERR_PARSE               "Compiler Error: %s at token '%s' on line %d\n"

#endif /* _FC_MESSAGES_H_ */
