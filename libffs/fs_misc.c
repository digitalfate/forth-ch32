#include <stdint.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdio.h>
#include <ctype.h>
#include <errno.h>

#include "fs_misc.h"
#include "fs_messages.h"

int confirm_prompt(int force_yes, const char *fmt, ...) {
    int			ans;
    va_list		args;

    if (force_yes) return 1;

    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);

    ans = getchar();
    if (ans != '\n' && ans != EOF) {
        while (getchar() != '\n' && !feof(stdin));
    }
    return (tolower(ans) == 'y');
}

uint32_t parse_suffix_number(const char *str) {
    unsigned long long value;
    char        *end;
    int         shift = 0;

    if (!isdigit((unsigned char)str[0])) return 0;
    errno = 0;
    value = strtoull(str, &end, 0);
    if (errno || value > UINT32_MAX) return 0;

    if (*end && (str[0] != '0' || end == str + 1)) {    // only after a decimal number
        switch (tolower((unsigned char)*end++)) {
            case 'k': shift = 10; break;
            case 'm': shift = 20; break;
            case 'g': shift = 30; break;
            default: return 0;
        }
        value <<= shift;
    }
    return *end || value > UINT32_MAX ? 0 : (uint32_t)value;
}

uint32_t option_number(const char *str, int base) {
    unsigned long long value = 0;
    char *end = NULL;

    errno = 0;
    if (isxdigit((unsigned char)str[0])) value = strtoull(str, &end, base);
    if (!end || end == str || *end || errno || value > UINT32_MAX) {
        fprintf(stderr, MSG_NOT_NUMBER, str);
        exit(EXIT_FAILURE);
    }
    return (uint32_t)value;
}
