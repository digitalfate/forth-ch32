// init_file.c - parser of [0,1]INIT.SYS, common for vm and ffc:
//   \ comment
//   blink = [40,1]             name of a unit
//   once blink:init            run once at start
//   run  blink:main 16         run in a circle, 16 bytes of RAM for the unit
#include <string.h>
#include <strings.h>

#include "global.h"
#include "fs_dict.h"
#include "init_file.h"

#define MAX_WORDS       4                       // one more than a line may have
#define UIC_WORD_MAX    9                       // [255,255]

static int split(char *s, char *w[MAX_WORDS]) {
    int n = 0;

    while (n < MAX_WORDS) {
        while (*s == ' ') s++;
        if (!*s || *s == '\\') break;
        w[n++] = s;
        while (*s && *s != ' ') s++;
        if (*s) *s++ = '\0';
    }
    return n;
}

// Returns -1 if it is not a number or it is too big
static int32_t number(const char *s) {
    int32_t val = 0;

    do {
        if (*s < '0' || *s > '9') return -1;
        val = val * 10 + *s++ - '0';
        if (val > 0xFFFF) return -1;
    } while (*s);
    return val;
}

// A name must not look like a UIC
static int is_name(const char *s, uint32_t len) {
    uint32_t i;

    if (len == 0 || s[0] == '\\' || s[0] == '*' || (s[0] >= '0' && s[0] <= '9')) return 0;
    for (i = 0; i < len && s[i] != '[' && s[i] != ']' && s[i] != ':'; i++);

    return i == len;
}

static uint8_t parse(init_line_t *line) {
    char *w[MAX_WORDS];
    const char *p;
    int32_t val = 0;
    int n = split(line->text, w);

    if (n == 0) return INIT_NONE;
    line->name = w[0];
    if (n == 3 && strcmp(w[1], "=") == 0) {
        p = w[2];
        if (*p++ != '[' || (val = uic_parse(&p, ']')) < 0 || *p) return INIT_BAD;
        if (!is_name(w[0], (uint32_t)strlen(w[0]))) return INIT_BAD;
        line->uic = (uint16_t)val;
        return INIT_SYNONYM;
    }
    if (n < 2 || n > 3) return INIT_BAD;
    if (n == 3 && (val = number(w[2])) < 0) return INIT_BAD;
    line->name = w[1];
    line->size = (uint16_t)val;
    if (strcasecmp(w[0], "once") == 0) return INIT_ONCE;
    if (strcasecmp(w[0], "run") == 0) return INIT_RUN;
    return INIT_BAD;
}

int init_next(init_char_fn get, void *file, uint32_t *pos, init_line_t *line) {
    int c, n = 0, cut = 0;

    if (get(file, *pos) < 0) return 0;
    while ((c = get(file, *pos)) >= 0) {
        (*pos)++;
        if (c == '\n') break;
        if (n < INIT_LINE_MAX) line->text[n++] = (char)(c < ' ' ? ' ' : c);
        else if (c > ' ') cut = 1;
    }
    line->text[n] = '\0';
    line->number++;
    line->kind = parse(line);
    if (cut && line->kind != INIT_NONE) line->kind = INIT_BAD;
    return 1;
}

// The next word of the line, cut to size - 1 characters: a word that long is never right.
// Returns 0 at the end of the line and before a comment
static int next_word(init_char_fn get, void *file, uint32_t *pos, char *word, int size) {
    int c, n = 0;

    while ((c = get(file, *pos)) >= 0 && c != '\n' && c <= ' ') (*pos)++;
    if (c == '\\') return 0;
    for (; (c = get(file, *pos)) > ' '; (*pos)++)
        if (n < size - 1) word[n++] = (char)c;
    word[n] = '\0';

    return n;
}

// The file is compared as it goes, without init_line_t: the stack is deep here
int32_t init_synonym(init_char_fn get, void *file, const char *name, uint32_t len) {
    char word[UIC_WORD_MAX + 2];
    const char *p;
    uint32_t pos = 0, i;
    int32_t uic;
    int c;

    if (!is_name(name, len)) return -1;
    while (get(file, pos) >= 0) {
        while ((c = get(file, pos)) >= 0 && c != '\n' && c <= ' ') pos++;
        for (i = 0; i < len && get(file, pos) == (uint8_t)name[i]; i++) pos++;
        if (i == len && get(file, pos) <= ' '
            && next_word(get, file, &pos, word, sizeof(word)) && strcmp(word, "=") == 0
            && next_word(get, file, &pos, word, sizeof(word)) && word[0] == '[') {
            p = word + 1;
            uic = uic_parse(&p, ']');
            if (uic >= 0 && !*p && !next_word(get, file, &pos, word, sizeof(word))) return uic;
        }
        while ((c = get(file, pos)) >= 0) {     // the rest of the line
            pos++;
            if (c == '\n') break;
        }
    }
    return -1;
}
