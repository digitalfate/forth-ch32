// tasks.h - tasks from [0,1]INIT.SYS
#ifndef TASKS_H
#define TASKS_H

#include <stdint.h>

#include "init_file.h"
#include "source.h"

#define TASK_LIMIT_MS   5000                    // for one pass, then the board restarts

// Buffers for reading INIT.SYS: too big for the stack
typedef struct {
    source_t    file;
    init_line_t line;
} init_work_t;

void tasks_start(init_work_t *work);            // reads INIT.SYS and runs its ONCE words
int  tasks_run(void);                           // one pass of every task, 1 = one of them was stopped
int  tasks_register(void);                      // one request for a register, 1 = its word was stopped
void tasks_print(int n);                        // before n characters of a long text: they work
                                                // while it waits for the master
int  tasks_active(void);                        // is there anything to run?
void tasks_restart(uint16_t uic);               // new words of the unit: start its tasks again
void tasks_renew(uint16_t uic);                 // the same, ONCE words run at the next tasks_run()
void tasks_forget(void);                        // tokens of deleted words are reused from now on
int  task_uses(uint16_t token);                 // is it the word of a task?
int  task_running(void);                        // is a task running now?
int  task_hangs(void);                          // its pass is longer than TASK_LIMIT_MS
uint32_t task_ram(void);                        // for MY, 0 = none
void tasks_list(void);                          // TASKS

#endif /* TASKS_H */
