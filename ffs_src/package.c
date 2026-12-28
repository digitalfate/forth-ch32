// package.c - packages: files for one unit of a device in one file (ffs -p), a check of them
// (ffs -t). fcl load sends a package to a device, lib/install.fs unpacks it there.
//
// The file, numbers are big endian:
//   4  PKG2, 2 is the number of the format
//   4  length of all this, with the checksum
//   1  number of files, then for every file:
//      1  length of the name, the name
//      4  length of the data, the data
//   4  checksum of everything before it
//
// Three names are special:
//   package.sys  must be there and goes first: the version and what the package needs
//   words.bin    compiled words from ffc -b, they go to the dictionary, not to a file
//   install.sys  lines for the console, they run after everything else
//
// Lines of package.sys, a version is 0..127.0..255.0..65535:
//   version 1.2.0
//   needs vm 0.2.0
//   needs 30,3 1.0.4
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>

#include "global.h"
#include "ffs_messages.h"
#include "package.h"

#define PKG_MAGIC       "PKG2"
#define PKG_MAX         (MAX_FILE_SECTORS * SECTOR_SIZE)    // one file of the device without pointer tables
#define PKG_FIRST       9                                   // the first file
#define PKG_FILES_MAX   255
#define SUM_START       5381U
#define SUM_LEN         4
#define LINE_LEN        80

#define INFO_NAME       "package.sys"
#define WORDS_NAME      "words.bin"
#define SCRIPT_NAME     "install.sys"

static uint8_t  pkg[PKG_MAX + 1];
static uint32_t pkg_len;

static int bad(const char *name, const char *why) {

    fprintf(stderr, ERR_PACKAGE, name, why);
    return -1;
}

static uint32_t get_number(const uint8_t *p) {

    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void put_number(uint8_t *p, uint32_t n) {

    p[0] = (uint8_t)(n >> 24);
    p[1] = (uint8_t)(n >> 16);
    p[2] = (uint8_t)(n >> 8);
    p[3] = (uint8_t)n;
}

// The same as in ffc -b
static uint32_t checksum(const uint8_t *p, uint32_t len) {
    uint32_t sum = SUM_START;

    while (len-- > 0) sum = (sum * 33U) ^ *p++;
    return sum;
}

static const char *base_name(const char *path) {
    const char *slash = strrchr(path, '/');

    return slash ? slash + 1 : path;
}

///////////////////////////////////////////////////////////////////////////////
// package.sys

static int get_version(const char *s) {
    unsigned major, minor, patch;
    int n = 0;

    if (sscanf(s, "%3u.%3u.%5u%n", &major, &minor, &patch, &n) != 3 || s[n]) return 0;
    return *s != '+' && *s != '-' && major <= 127 && minor <= 255 && patch <= 65535;
}

static int get_unit(const char *s) {
    unsigned group, user;
    int n = 0;

    if (sscanf(s, "%3u,%3u%n", &group, &user, &n) != 2 || s[n]) return 0;
    return *s != '+' && *s != '-' && group <= 255 && user <= 255;
}

static int check_line(char *line, int first) {
    char *word = strtok(line, " \t\r"), *who, *version;

    if (!word) return !first;
    if (first != (strcmp(word, "version") == 0)) return 0;
    if (!first) {
        who = strtok(NULL, " \t\r");
        if (strcmp(word, "needs") != 0 || !who || (strcmp(who, "vm") != 0 && !get_unit(who))) return 0;
    }
    version = strtok(NULL, " \t\r");
    return version && get_version(version) && !strtok(NULL, " \t\r");
}

// The version must be in the first line. The device relies on this check
static int check_info(const uint8_t *text, uint32_t len) {
    char line[LINE_LEN + 1];
    uint32_t i, n = 0, number = 1;

    for (i = 0; i <= len; i++) {
        if (i < len && text[i] != '\n') {
            if (n == LINE_LEN || text[i] == 0 || text[i] > 126) break;
            line[n++] = (char)text[i];
            continue;
        }
        line[n] = '\0';
        if (!check_line(line, number == 1)) break;
        n = 0;
        number++;
    }
    if (i > len) return 0;
    fprintf(stderr, ERR_PKG_INFO, (unsigned)number);
    return -1;
}

///////////////////////////////////////////////////////////////////////////////
// Check

static int check_words(const uint8_t *data, uint32_t len) {

    if (len <= 2 + SUM_LEN || ((uint32_t)data[0] << 8 | data[1]) != len) return -1;
    return checksum(data, len - SUM_LEN) == get_number(data + len - SUM_LEN) ? 0 : -1;
}

static int is_named(const uint8_t *file, const char *name) {

    return file[0] == strlen(name) && memcmp(file + 1, name, file[0]) == 0;
}

// Of the package in pkg
static int check_package(const char *name) {
    const uint8_t *file = pkg + PKG_FIRST, *other, *data;
    uint32_t left, len;
    int i, k;

    if (pkg_len > PKG_MAX) return bad(name, "it is longer than 56 KB");
    if (pkg_len < PKG_FIRST + SUM_LEN || memcmp(pkg, PKG_MAGIC, 4) != 0)
        return bad(name, "it is not a package " PKG_MAGIC);
    if (get_number(pkg + 4) != pkg_len || checksum(pkg, pkg_len - SUM_LEN) != get_number(pkg + pkg_len - SUM_LEN))
        return bad(name, "it is damaged");
    left = pkg_len - PKG_FIRST - SUM_LEN;
    if (pkg[8] == 0 || !is_named(file, INFO_NAME)) return bad(name, INFO_NAME " must be the first file");
    for (i = 0; i < pkg[8]; i++) {
        if (left < 1 || file[0] == 0 || file[0] >= MAX_FILENAME_LEN || left < 5U + file[0])
            return bad(name, "wrong name of a file");
        data = file + 5 + file[0];
        len = get_number(data - 4);
        if (len > left - 5U - file[0]) return bad(name, "wrong length of a file");
        for (other = pkg + PKG_FIRST, k = 0; k < i; k++) {
            if (other[0] == file[0] && memcmp(other + 1, file + 1, file[0]) == 0)
                return bad(name, "two files have the same name");
            other += 5U + other[0] + get_number(other + 1 + other[0]);
        }
        if (i == 0 && check_info(data, len) < 0) return -1;
        if (is_named(file, WORDS_NAME) && check_words(data, len) < 0)
            return bad(name, WORDS_NAME " is not from ffc -b");
        left -= 5U + file[0] + len;
        file = data + len;
    }
    return left ? bad(name, "extra bytes at the end") : 0;
}

static void list_package(const char *name) {
    const uint8_t *file = pkg + PKG_FIRST;
    uint32_t len;
    int i;

    printf(MSG_PACKAGE, name, pkg[8], (unsigned)pkg_len);
    for (i = 0; i < pkg[8]; i++) {
        len = get_number(file + 1 + file[0]);
        printf("  %-31.*s %6u\n", file[0], (const char *)file + 1, (unsigned)len);
        file += 5U + file[0] + len;
    }
    file = pkg + PKG_FIRST;
    len = get_number(file + 1 + file[0]);
    file += 5U + file[0];
    printf("%.*s%s", (int)len, (const char *)file, len && file[len - 1] == '\n' ? "" : "\n");
}

int show_package(const char *name) {
    FILE *f = fopen(name, "rb");

    if (!f) return bad(name, strerror(errno));
    pkg_len = (uint32_t)fread(pkg, 1, sizeof(pkg), f);
    fclose(f);
    if (check_package(name) < 0) return -1;
    list_package(name);
    return 0;
}

///////////////////////////////////////////////////////////////////////////////
// Pack

static int add_file(const char *path) {
    const char *name = base_name(path);
    size_t len = strlen(name), n;
    FILE *f;

    if (len == 0 || len >= MAX_FILENAME_LEN) return bad(path, "the name must be 1..31 characters");
    if (len > 4 && strcmp(name + len - 4, ".pkg") == 0) return bad(path, "a package inside a package");
    if (pkg_len + 5 + len > PKG_MAX) return bad(path, "the package is longer than 56 KB");
    f = fopen(path, "rb");
    if (!f) return bad(path, strerror(errno));
    pkg[pkg_len] = (uint8_t)len;
    memcpy(pkg + pkg_len + 1, name, len);
    pkg_len += 5U + (uint32_t)len;
    n = fread(pkg + pkg_len, 1, sizeof(pkg) - pkg_len, f);
    if (ferror(f)) {
        fclose(f);
        return bad(path, "it cannot be read");
    }
    fclose(f);
    put_number(pkg + pkg_len - 4, (uint32_t)n);
    pkg_len += (uint32_t)n;
    pkg[8]++;
    return pkg_len > PKG_MAX - SUM_LEN ? bad(path, "the package is longer than 56 KB") : 0;
}

int pack_files(const char *name, char **files, int count) {
    FILE *f;
    int i, info = -1, failed;

    for (i = 0; i < count; i++)
        if (strcmp(base_name(files[i]), INFO_NAME) == 0) info = i;
    if (info < 0) return bad(name, "there is no " INFO_NAME " with the version");
    if (count > PKG_FILES_MAX) return bad(name, "more than 255 files");
    memcpy(pkg, PKG_MAGIC, 4);
    pkg[8] = 0;
    pkg_len = PKG_FIRST;
    if (add_file(files[info]) < 0) return -1;
    for (i = 0; i < count; i++)
        if (i != info && add_file(files[i]) < 0) return -1;
    put_number(pkg + 4, pkg_len + SUM_LEN);
    put_number(pkg + pkg_len, checksum(pkg, pkg_len));
    pkg_len += SUM_LEN;
    if (check_package(name) < 0) return -1;

    f = fopen(name, "wb");
    if (!f) return bad(name, strerror(errno));
    failed = fwrite(pkg, 1, pkg_len, f) != pkg_len;
    if (fclose(f) != 0) failed = 1;
    if (failed) {
        remove(name);
        return bad(name, "it cannot be written");
    }
    list_package(name);
    return 0;
}
