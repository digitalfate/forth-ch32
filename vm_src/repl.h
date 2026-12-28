#ifndef REPL_H
#define REPL_H

#include <stdint.h>

void repl_run(int with_tasks);                  // with_tasks: start those of INIT.SYS
char *repl_next_name(void);				// name from the current input line (CREATE)
void repl_script(uint16_t uic);                 // after this line run install.sys of the unit, then finish
int  name_eq_nocase(const char *a, const char *b);
const char *prim_name(uint8_t id);					// NULL if there is no such primitive

#endif /* REPL_H */
