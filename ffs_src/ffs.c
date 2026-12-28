#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>

#include "global.h"
#include "fs_misc.h"
#include "fs.h"
#include "ffs_messages.h"
#include "package.h"


int main(int argc, char* argv[]) {
    const char	*c, *out_dir = NULL;
    char		*imagename = NULL;
    const char	*package_name = NULL;
    int			i, u, opt;
    int			large_file = 0, rc = EXIT_SUCCESS, dirty = 0, force_yes = 0, mode = 0, own_dir = 0, own_size = 0;
    int8_t		default_flags = FLAGS_FILE_NORMAL;
    uint16_t	default_uic = UIC_UNASSIGNED;
    uint32_t	fs_offset, max_dir_sectors;
    fs_image_t	img;

    fs_image_init(&img);

    while ((opt = getopt(argc, argv, "a:de:f:hil:O:p:rtu:ws:y")) != -1) {
        switch (opt) {
            case 'd':
            case 'i':
            case 'p':
            case 'r':
            case 't':
            case 'w':
                if (mode != 0) {
                    fprintf(stderr, MSG_OPT_MIX_ERR);
                    return EXIT_FAILURE;
                }
                mode = opt;
                if (opt == 'p') package_name = optarg;
                break;
            case 'a':
                for (c = optarg; *c; c++) {
                    switch (tolower((unsigned char)*c)) {
                        case 'b': ENTRY_SET_BINARY(default_flags); break;
                        case 't': ENTRY_SET_TEXT(default_flags);   break;
                        case 's': ENTRY_SET_SYSTEM(default_flags); break;
                        case 'p': ENTRY_PROTECT(default_flags);    break;
                        case 'f': ENTRY_SET_FORTH(default_flags);  break;
                        default:
                            fprintf(stderr, MSG_UNKNOWN_FLAG, *c);
                            return EXIT_FAILURE;
                    }
                }
                break;
            case 'e':
                img.dir_sectors = option_number(optarg, 0);
                own_dir = 1;
                break;
            case 'f':
                imagename = strdup(optarg);
                break;
            case 'h':
                printf(MSG_USAGE1, argv[0]);
                printf(MSG_USAGE2, argv[0], argv[0]);
                printf(MSG_HELP);
                return rc;
            case 'l':
                fs_offset = option_number(optarg, 16);
                img.fs_offset = ((fs_offset + SECTOR_SIZE - 1)		// Align up to the next 4KB sector
                    / SECTOR_SIZE) * SECTOR_SIZE;						// boundary to protect threaded code before FS
                break;
            case 'O':
                out_dir = optarg;
                break;
            case 's':
                img.flash_size = parse_suffix_number(optarg);
                own_size = 1;
                break;
            case 'y':
                force_yes = 1;
                break;
            case 'u':
                u = parse_uic(optarg);
                if (u < 0) {
                    fprintf(stderr, ERR_INVALID_UIC, optarg);
                    return EXIT_FAILURE;
                }
                default_uic = (uint16_t)u;
                break;
            default: /* '?' */
                fprintf(stderr, MSG_USAGE1, argv[0]);
                fprintf(stderr, MSG_USAGE2, argv[0], argv[0]);
                return EXIT_FAILURE;
        }
    }

    // proceed checks on input data
    if (mode) {
        if (optind >= argc) {
            fprintf(stderr, MSG_EXP_ARG);
            fprintf(stderr, MSG_USAGE1, argv[0]);
            fprintf(stderr, MSG_USAGE2, argv[0], argv[0]);
            return EXIT_FAILURE;
        }
    } else if (optind < argc) {
        fprintf(stderr, MSG_NO_FILE_MODE, argv[optind]);
        return EXIT_FAILURE;
    }
    // Packages need no image
    if (mode == 'p') return pack_files(package_name, argv + optind, argc - optind) < 0 ? EXIT_FAILURE : EXIT_SUCCESS;
    if (mode == 't') {
        for (i = optind; i < argc; i++)
            if (show_package(argv[i]) < 0) rc = EXIT_FAILURE;
        return rc;
    }
    if (!imagename) imagename = strdup("flash.bin");

    // fs_mount() would create it: only for -w, or for -s without a command
    if (mode ? mode != 'w' : !own_size) {
        if (access(imagename, F_OK) != 0) {
            perror(imagename);
            return EXIT_FAILURE;
        }
    }

    if (!own_dir) img.dir_sectors = FS_DIR_SECTORS(img.flash_size, img.fs_offset);
    if (img.flash_size <= img.fs_offset + (img.dir_sectors + 1 + JOURNAL_SECTORS) * SECTOR_SIZE) {
        fprintf(stderr, MSG_IMAGE_SMALL, img.flash_size / 1024.0f);
        return EXIT_FAILURE;
    }
    
    // Some sanity checks on the size of the directory data storage
    max_dir_sectors = MAX_DIR_SECTORS(img.flash_size, img.fs_offset);
    if (img.dir_sectors < 2) img.dir_sectors = 2;
    if (img.dir_sectors > max_dir_sectors) {
//		Warn only; no adjustments
        fprintf(stderr, MSG_DIR_SECT_EXCEEDS, img.dir_sectors, max_dir_sectors,
            img.flash_size/1024, img.dir_sectors);
    }

    if (fs_mount(&img, imagename, force_yes)) {
        free(imagename);
        return EXIT_FAILURE;
    } else {
        large_file = (img.flash_size >= 1024 * 1024);
        printf(MSG_OPENED, img.flash_size / (large_file ? (1024.0f * 1024.0f) : 1024.0f),
            large_file ? 'M' : 'K', imagename);
    }
    if (mode == 0) {
        fs_list_dir(&img);
    } else {
        for (i = optind; i < argc; i++) switch (mode) {
            case 'i':
                if (fs_file_info(&img, argv[i]) < 0) rc = EXIT_FAILURE;
                break;
            case 'd':
                if (fs_file_remove(&img, argv[i]) == 0) dirty = 1;
                else rc = EXIT_FAILURE;
                break;
            case 'r':
                if (fs_file_read(&img, argv[i], out_dir, force_yes) < 0)
                    rc = EXIT_FAILURE;
                break;
            case 'w':
                if (fs_file_write(&img, argv[i], default_uic, default_flags, force_yes) != 0) {
                    rc = EXIT_FAILURE;
                }
                dirty = 1;
                break;
        }
    }
    if (dirty && fs_sync(&img) < 0) rc = EXIT_FAILURE;
    if (fs_close(&img) != 0) {
        perror(PEMSG_CLOSE_FAIL);
        return EXIT_FAILURE;
    }
    free(imagename);

    return rc;
}
