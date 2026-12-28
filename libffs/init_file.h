// init_file.h - text file [0,1]INIT.SYS: names of units and tasks
#ifndef INIT_FILE_H
#define INIT_FILE_H

#include <stdint.h>

#define INIT_FILE_NAME      "INIT.SYS"          // its UIC is UIC_SYSTEM1
#define INIT_LINE_MAX       80

#define INIT_NONE           0                   // empty line or a comment
#define INIT_BAD            1
#define INIT_SYNONYM        2                   // blink = [40,1]
#define INIT_ONCE           3                   // once blink:init 16
#define INIT_RUN            4                   // run  blink:main 16

typedef struct {
    uint8_t     kind;
    uint16_t    number;                         // line number, the first one is 1
    uint16_t    uic;                            // INIT_SYNONYM
    uint16_t    size;                           // INIT_ONCE, INIT_RUN: bytes of RAM
    const char  *name;                          // synonym or word, points into text
    char        text[INIT_LINE_MAX + 1];
} init_line_t;

// Character of the file at pos, -1 after its end
typedef int (*init_char_fn)(void *file, uint32_t pos);

// Next line. Set *pos and line->number to 0 before the first call. Returns 0 at the end
int init_next(init_char_fn get, void *file, uint32_t *pos, init_line_t *line);

// UIC of a unit name, -1 = no such name
int32_t init_synonym(init_char_fn get, void *file, const char *name, uint32_t len);

#endif /* INIT_FILE_H */
