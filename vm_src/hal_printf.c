// hal_printf.c - printf(), vprintf() and snprintf() for the chip, instead of the ones of the
// C library. Characters go out one by one: no buffer for a number and no division, so it takes
// little of the C stack. Also in the qemu build, where its text is compared with the host.
//
// Knows only what the messages of the VM have: %s %d %u %X, a width and 0 before it for numbers,
// as %6u and %08X. The numbers are of 32 bits. Prints ? and the character for anything else
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    char *s;                                    // the next character goes here
    size_t left;                                // with the 0 at the end
} text_t;

static const uint32_t powers[] = {
    1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000, 1000000000
};

#define DEC_DIGITS          10
#define HEX_DIGITS          8

// t is NULL: to the console
static void put(text_t *t, char c) {

    if (t == NULL) {
        putchar((unsigned char)c);
        return;
    }
    if (t->left > 1) {
        *t->s++ = c;
        *t->s = 0;
        t->left--;
    }
}

static void put_number(text_t *t, uint32_t x, char type, int width, char fill) {
    int n = 1, minus = 0;
    char c;

    if (type == 'd' && (int32_t)x < 0) {
        minus = 1;
        x = 0U - x;
    }
    if (type == 'X') while (n < HEX_DIGITS && x >> (4 * n)) n++;
    else while (n < DEC_DIGITS && x >= powers[n]) n++;

    if (minus && fill == '0') put(t, '-');
    for (width -= n + minus; width > 0; width--) put(t, fill);
    if (minus && fill != '0') put(t, '-');

    while (n-- > 0) {
        c = '0';
        if (type == 'X') {
            c += (x >> (4 * n)) & 0x0F;
            if (c > '9') c += 'A' - '9' - 1;
        } else {
            while (x >= powers[n]) {
                x -= powers[n];
                c++;
            }
        }
        put(t, c);
    }
}

static void format(text_t *t, const char *fmt, va_list args) {
    const char *s;
    int width;
    char c, fill;

    while ((c = *fmt++) != 0) {
        if (c != '%') {
            put(t, c);
            continue;
        }
        fill = ' ';
        width = 0;
        c = *fmt++;
        if (c == '0') fill = '0';
        while (c >= '0' && c <= '9') {
            width = width * 10 + c - '0';
            c = *fmt++;
        }
        if (c == 0) return;
        if (c == 's') {
            for (s = va_arg(args, const char *); *s; s++) put(t, *s);
        } else if (c == 'd' || c == 'u' || c == 'X') {
            put_number(t, va_arg(args, uint32_t), c, width, fill);
        } else {
            if (c != '%') put(t, '?');
            put(t, c);
        }
    }
}

// Nobody needs the length, it is always 0
int vprintf(const char *fmt, va_list args) {

    format(NULL, fmt, args);

    return 0;
}

int printf(const char *fmt, ...) {
    va_list args;

    va_start(args, fmt);
    format(NULL, fmt, args);
    va_end(args);

    return 0;
}

// Returns the length of the text in buf, also when it was cut
int snprintf(char *buf, size_t size, const char *fmt, ...) {
    text_t t;
    va_list args;

    if (size == 0) return 0;
    t.s = buf;
    t.left = size;
    *buf = 0;
    va_start(args, fmt);
    format(&t, fmt, args);
    va_end(args);

    return (int)(t.s - buf);
}
