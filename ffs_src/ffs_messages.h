// ffs_messages.h - diagnostic texts of ffs
#ifndef FFS_MESSAGES_H
#define FFS_MESSAGES_H

#define MSG_EXP_ARG				"Expected argument after options\n"
#define MSG_OPT_MIX_ERR			"Error: Options -w, -r, -i, -d, -p, -t are mutually exclusive\n"
#define MSG_NO_FILE_MODE		"Error: Unexpected file '%s' without mode option (-w|-r|-i|-d|-p|-t)\n"
#define MSG_OPENED				"Opened %g %cB flash image: %s\n"
#define MSG_IMAGE_SMALL			"Flash %g KB too small\n"
#define MSG_UNKNOWN_FLAG		"Error: Unknown flag '%c' (valid: b,t,s,p,f)\n"
#define	MSG_DIR_SECT_EXCEEDS	"Warning: DIR_SECTORS=%u exceeds safe max %u for %uKB image; "\
                                "using %u anyway (from superblock or -e)\n"
#define PEMSG_CLOSE_FAIL		"Failed to flush and close output file"
#define MSG_USAGE1				"Usage: %s [-h] [-y] [-f image] [-l offset] [-s size] [-e sectors]\n"
#define MSG_USAGE2				"       [-u grp,usr] [-a flags] [-O dir] [{-w|-r|-i|-d} <file>...]\n" \
                                "       %s -p new.pkg package.sys <file>...\n" \
                                "       %s -t <package>...\n"
#define MSG_HELP \
    "\nFlash File System (ffs) image management utility.\n\n" \
    "Options:\n" \
    "  -h              Show this help message and exit\n" \
    "  -y              Assume 'yes' to all prompts (force overwrite / init)\n" \
    "  -f <image>      Flash image file name (default: flash.bin)\n" \
    "  -l <offset>     Filesystem start offset in hex (default: 0x42000)\n" \
    "  -s <size>       Flash image size, supports K/M suffixes (default: 2M).\n" \
    "                  Without a command it creates the image\n" \
    "  -e <sectors>    Directory table size in 4KB sectors (default: 8 for 2M,\n" \
    "                  32 for 8M)\n" \
    "  -u <grp,usr>    Default UIC [group,user] for writing files (default: [*,*])\n" \
    "  -a <flags>      File attributes for writing: b=binary, t=text, s=system,\n" \
    "                  p=protected, f=forth (default: b for a file that is not US-ASCII)\n" \
    "  -O <dir>        Host output directory for extracted files (-r)\n\n" \
    "Commands:\n" \
    "  -w <file>...    Write host file(s) into the Flash image\n" \
    "  -r <file>...    Read (extract) file(s) from the Flash image\n" \
    "  -i <file>...    Show file details\n" \
    "  -d <file>...    Delete file(s) from the Flash image\n" \
    "  -p <new.pkg> package.sys <file>...\n" \
    "                  Pack files for one unit of a device, see README.md. package.sys has the\n" \
    "                  version, words.bin is made by ffc -b, install.sys runs after all\n" \
    "  -t <package>... Check packages and show what is inside\n\n" \
    "Notes:\n" \
    "  - Files may be prefixed with [grp,usr] (e.g. [1,5]app.fth) to override UIC.\n" \
    "  - File size is tracked with 256-byte page granularity; trailing or all-0xFF\n" \
    "    pages are treated as erased Flash space and excluded from the reported size.\n\n"
#define ERR_PACKAGE             "Error: %s: %s\n"
#define ERR_PKG_INFO            "Error: package.sys, line %u: version 1.2.0 goes first, then needs vm 0.2.0, needs 30,3 1.0.4\n"
#define MSG_PACKAGE             "%s: %u file(s), %u bytes\n"
#define ERR_INVALID_UIC         "Error: Invalid UIC '%s'\n"

#endif // FFS_MESSAGES_H
