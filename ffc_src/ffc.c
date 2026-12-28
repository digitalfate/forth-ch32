#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>

#include "global.h"
#include "fs.h"
#include "fs_dict.h"
#include "fs_misc.h"
#include "fc_messages.h"
#include "compile.h"
#include "decode.h"

int main(int argc, char* argv[]) {
    int			i, had_dict, opt, result = 0, large_file = 0, list_words = 0, force_yes = 0;
    int			use_copy, delete_unit = 0;
    int32_t		uic;
    int			m, mode_disasm = 0, mode_decomp = 0;
    int			decode_opts = DECODE_OPT_PRETTY | DECODE_OPT_WARN;
    uint32_t	fs_offset;
    char		*system_file = NULL, *imagename = NULL, *workname = NULL, *compact_name = NULL;
    char		*package_name = NULL;
    fs_image_t	img;
    fs_dict_ctx_t dict;
    decode_ctx_t dc;

    fs_image_init(&img);

    // Parse command-line options
    while ((opt = getopt(argc, argv, "b:c:dD:xf:hl:rS:s:u:Wy")) != -1) {
        switch (opt) {
            case 'c':
                compact_name = optarg;
                break;
            case 'f':
                imagename = strdup(optarg);
                break;
            case 'h':
                printf(MSG_HELP, argv[0], argv[0], argv[0], argv[0], argv[0]);
                return EXIT_SUCCESS;
            case 'l':
                // Align user-specified filesystem offset upward to the nearest sector boundary
                fs_offset = option_number(optarg, 16);
                img.fs_offset = ((fs_offset + SECTOR_SIZE - 1) / SECTOR_SIZE) * SECTOR_SIZE;
                break;
            case 'b':
                package_name = optarg;
                break;
            case 'r':
                replace_words = 1;
                break;
            case 's':
                img.flash_size = parse_suffix_number(optarg);
                break;
            case 'S':
                system_file = strdup(optarg);
                break;
            case 'D':
            case 'u':
                uic = parse_uic(optarg);
                if (uic < 0 || uic == UIC_UNASSIGNED || uic == UIC_SYSTEM || uic == UIC_SYSTEM1) {
                    fprintf(stderr, ERR_BAD_UIC, optarg);
                    return EXIT_FAILURE;
                }
                if (unit_uic != UIC_UNASSIGNED) {
                    fprintf(stderr, ERR_UNIT_MODE);
                    return EXIT_FAILURE;
                }
                unit_uic = (uint16_t)uic;
                if (opt == 'D') delete_unit = 1;
                break;
            case 'W':
                list_words = 1;
                break;
            case 'd':
                mode_disasm = 1;
                break;
            case 'x':
                mode_decomp = 1;
                break;
            case 'y':
                force_yes = 1;
                break;
            default:
                fprintf(stderr, MSG_USAGE, argv[0], argv[0], argv[0], argv[0], argv[0]);
                return EXIT_FAILURE;
        }
    }
    img.dir_sectors = FS_DIR_SECTORS(img.flash_size, img.fs_offset);

    // Validate options
    if (replace_words && (list_words || mode_disasm || mode_decomp || system_file)) {
        fprintf(stderr, ERR_REPLACE_MODE);
        return EXIT_FAILURE;
    }
    if (unit_uic != UIC_UNASSIGNED && (replace_words || list_words || mode_disasm || mode_decomp
        || system_file || (delete_unit && optind < argc))) {
        fprintf(stderr, ERR_UNIT_MODE);
        return EXIT_FAILURE;
    }
    use_copy = !list_words && !mode_disasm && !mode_decomp;

    if (compact_name) {
        if (replace_words || unit_uic != UIC_UNASSIGNED || list_words || mode_disasm || mode_decomp
            || system_file || package_name || optind < argc) {
            fprintf(stderr, ERR_COMPACT_MODE);
            return EXIT_FAILURE;
        }
        result = compact_image(imagename ? imagename : "flash.bin", compact_name, force_yes);
        free(imagename);
        return result == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    if (package_name) {
        if (unit_uic == UIC_UNASSIGNED || delete_unit || list_words || mode_disasm || mode_decomp
            || system_file || replace_words || optind < argc) {
            fprintf(stderr, ERR_PKG_MODE);
            return EXIT_FAILURE;
        }
        result = package_unit(imagename ? imagename : "flash.bin", package_name);
        free(imagename);
        return result == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    // Ensure a Forth source file is provided unless running in word-listing mode (-W)
    if (!list_words && !mode_disasm && !mode_decomp) {
        if (optind >= argc && !system_file && !delete_unit) {
            fprintf(stderr, ERR_NO_MODE);
            fprintf(stderr, MSG_USAGE, argv[0], argv[0], argv[0], argv[0], argv[0]);
            return EXIT_FAILURE;
        }
    } else {
        if (system_file) {
            free(system_file);
            fprintf(stderr, ERR_MODE_CONFLICT);
            return EXIT_FAILURE;
        }
    }

    if (!imagename) imagename = strdup("flash.bin");
    // fs_mount() would create it
    if ((!use_copy || delete_unit) && access(imagename, F_OK) != 0) {
        perror(imagename);
        free(imagename);
        return EXIT_FAILURE;
    }
    // A copy is changed: after an error the image is the same as before
    if (use_copy && (workname = work_image_open(imagename)) == NULL) return EXIT_FAILURE;
    if (fs_mount(&img, workname ? workname : imagename, force_yes)) {
        free(imagename);
        return EXIT_FAILURE;
    } else {
        large_file = (img.flash_size >= 1024 * 1024);
        printf(MSG_OPENED, img.flash_size / (large_file ? (1024.0f * 1024.0f) : 1024.0f),
            large_file ? 'M' : 'K', imagename);
    }

    // Open or lazily create the [0,1]DICT.SYS dictionary file
    had_dict = (fs_find_file(&img, UIC_DICT, DICT_FILENAME, DICT_FILENAME_LEN) >= 0);
    if (list_words && !had_dict) {
        printf("Directory empty.\n");
        fs_close(&img);
        free(imagename);
        return EXIT_SUCCESS;
    }
    if (fs_dict_open(&dict, &img) < 0) {
        fprintf(stderr, ERR_DICT_OPEN, DICT_FILENAME);
        return EXIT_FAILURE;
    }
    // Handle -W flag: print all registered Forth words and exit
    if (list_words) {
        fs_dict_list(&dict, NULL);
        fs_close(&img);
        free(imagename);
        return EXIT_SUCCESS;
    }
    // Handle -x and -d flags
    if (mode_disasm || mode_decomp) {
        if (decode_open(&dc, &dict) < 0) {
            fprintf(stderr, ERR_DECODE_OPEN);
            return EXIT_FAILURE;
        }
        m = mode_disasm ? DECODE_DISASM : DECODE_DECOMPILE;

        if (optind < argc) {
            for (i = optind; i < argc; i++)
                if (decode_by_name(&dc, argv[i], m, decode_opts, 80) < 0)
                    fprintf(stderr, ERR_WORD_NOT_FOUND, argv[i]);
        } else {
            decode_all(&dc, m, decode_opts, 80);
        }
        decode_close(&dc);
        fs_close(&img); free(imagename);
        return EXIT_SUCCESS;
    }
    printf("=== Forth Flash Compiler (ffc) ===\n");
    printf("[SYS] Target flash file : %s\n", imagename);
    printf("[SYS] Token storage     : 0x%X (bitmap: 0x%X)\n", img.tok_storage, img.tok_bitmap);
    printf("[SYS] Filesystem offset : 0x%X\n\n", img.fs_offset);

    // The old content of the unit goes away first
    if (unit_uic != UIC_UNASSIGNED && unit_begin(&dict, force_yes) == 0 && delete_unit) {
        fprintf(stderr, ERR_UNIT_EMPTY);
        result = 1;
    }
    // Compile file by file until error
    if (system_file) result = compile_file(system_file, &dict, 1);
    for (i = optind; i < argc && result == 0; i++) {
        result = compile_file(argv[i], &dict, 0);
        if (result == 0 && unit_uic != UIC_UNASSIGNED) result = unit_add_source(&dict, argv[i]);
    }
    if (result == 0 && unit_uic != UIC_UNASSIGNED) result = unit_finish(&dict);

    if (fs_sync(&img) < 0) {
        fprintf(stderr, ERR_FS_SYNC);
        result = 1;
    }
    if (fs_close(&img) != 0) {
        perror(PEMSG_CLOSE_FAIL);
        result = 1;
    }
    if (use_copy && (result != 0 || work_image_commit() < 0)) {
        fprintf(stderr, ERR_REPLACE_FAILED, imagename);
        result = 1;
    }
    if (system_file) free(system_file);
    free(imagename);

    return result == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
