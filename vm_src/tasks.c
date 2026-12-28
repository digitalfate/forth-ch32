// tasks.c - cooperative tasks from [0,1]INIT.SYS.
// Tasks share the stacks: every pass must end with the same stacks it began with.
// What a task has to remember is kept in the RAM of its unit, see MY
#include <stdio.h>
#include <string.h>

#include "global.h"
#include "vm.h"
#include "vm_error.h"
#include "vm_messages.h"
#include "stacks.h"
#include "fs_boot.h"
#include "init_file.h"
#include "source.h"
#include "units.h"
#include "tasks.h"
#include "files.h"
#include "sectors.h"
#include "load.h"
#include "words.h"
#include "hal.h"

#define MAX_TASKS       16
#define WORDS_KEPT      8                       // get and set of the registers in use
#define NO_TOKEN        0xFFFFU                 // the word is gone for good

#define TASK_ONCE       0                       // waits for its only pass
#define TASK_RUN        1
#define TASK_DONE       2
#define TASK_STOPPED    3                       // after an error

typedef struct {
    uint16_t    token;
    uint16_t    uic;
    uint16_t    ram;                            // VM address, common for the unit, 0 = none
    uint16_t    size;
    uint8_t     state;
    uint8_t     start;                          // TASK_ONCE or TASK_RUN
} task_t;

static VM_LOCAL task_t   tasks[MAX_TASKS];
static VM_LOCAL uint8_t  task_count;
static VM_LOCAL uint8_t  once_waits;                     // ONCE words must run before the others
static VM_LOCAL task_t   *volatile current;              // NULL: the REPL works
static VM_LOCAL struct {
    uint16_t    number;
    uint16_t    idx;                            // in the dictionary: the search takes 40 ms on the chip
} kept[WORDS_KEPT];                             // get is in an even place, set in an odd one
static VM_LOCAL uint8_t  kept_next;
static VM_LOCAL volatile uint32_t pass_ms;               // when its pass has begun

static void print_task(const task_t *t) {
    fs_word_entry_t e;
    char buf[UIC_TEXT_LEN];

    fs_dict_find(t->token, NULL, 0, &e);
    printf("%s", uic_text(t->uic, buf));
    print_name(e.name, e.name_len, 0);
}

static void stop_unit(uint16_t uic) {
    int i;

    for (i = 0; i < task_count; i++)
        if (tasks[i].uic == uic && tasks[i].state != TASK_DONE) tasks[i].state = TASK_STOPPED;
}

// One pass, 0 = error. r: the word is get or set of a register, else NULL
static int task_pass(task_t *t, mb_reg_t *r) {
    jmp_buf     env;
    jmp_buf     *outer = vm_abort;
    uint32_t    *sp = SP, *rp = RP, *up = UP, *low = SP_low;
    uint32_t    hp = HP, rewrite = sectors_rewrite();
    int         loading = load_active(), writing = file_is_open();

    if (setjmp(env)) {
        SP = sp;
        RP = rp;
        UP = up;
        SP_low = low;
        HP = hp;                                // give back what the failed pass took
        vm_abort = outer;
        current = NULL;
        vm_break = 0;
        vm_flash_changed();
        // What the console has begun goes on, only the work of this pass is dropped
        if (!rewrite || sectors_rewrite() != rewrite) sectors_abort();
        if (!loading) load_abort();
        if (!writing) file_abort();
        t->state = TASK_STOPPED;
        printf(r ? MSG_REG_STOPPED : MSG_TASK_STOPPED);
        print_task(t);
        putchar('\n');
        return 0;
    }
    vm_abort = &env;
    pass_ms = hal_ms();                         // before current: the tick looks at both
    current = t;
    SP_low = SP;                                // cells below belong to the REPL
    if (r && r->write) PUSH_SP(r->value);
    vm_exec_token(t->token);
    if (r && !r->write) r->value = (uint16_t)POP_SP();
    if (SP != sp || UP != up) vm_error(ERR_TASK_STACK, (int)(SP - sp), (int)(up - UP));

    SP_low = low;
    vm_abort = outer;
    current = NULL;
    return 1;
}

///////////////////////////////////////////////////////////////////////////////
// Start

// Functions of the start are NOINLINE: their buffers must not stay on the stack
// while the once-tasks work
static NOINLINE int set_word(const char *name, task_t *t) {
    fs_word_entry_t e;
    const char *bare = name;

    if (!word_lookup(&bare, &e)) return 0;
    t->token = e.token_id;
    t->uic = e.src_uic;
    return 1;
}

// The error is printed here
static NOINLINE int find_word(const char *name, task_t *t) {
    jmp_buf env;

    if (setjmp(env)) {
        vm_abort = NULL;
        return 0;
    }
    vm_abort = &env;
    if (!set_word(name, t)) word_unknown(name);
    vm_abort = NULL;
    return 1;
}

static void add_task(const init_line_t *line) {
    task_t *t = &tasks[task_count];

    if (task_count == MAX_TASKS) {
        printf(MSG_INIT_TOO_MANY, line->number, MAX_TASKS);
        return;
    }
    if (!find_word(line->name, t)) {
        printf(MSG_INIT_SKIPPED, line->number);
        return;
    }
    t->ram = 0;
    t->size = line->size;
    t->start = (line->kind == INIT_ONCE) ? TASK_ONCE : TASK_RUN;
    t->state = t->start;
    task_count++;
}

// The buffers are not here: find_word() opens the same file again for names of units
static NOINLINE void read_init(init_work_t *work) {
    init_line_t *line = &work->line;
    uint32_t pos = 0;

    if (!source_open(&work->file, UIC_SYSTEM1, INIT_FILE_NAME)) return;
    line->number = 0;
    while (init_next(source_char, &work->file, &pos, line)) {
        if (line->kind == INIT_BAD) printf(MSG_INIT_BAD, line->number);
        else if (line->kind == INIT_ONCE || line->kind == INIT_RUN) add_task(line);
    }
}

// One block for a unit: the biggest of the sizes in its lines
static NOINLINE void give_ram(uint16_t uic) {
    uint32_t size = 0, ram = 0;
    char buf[UIC_TEXT_LEN];
    int i;

    for (i = 0; i < task_count; i++)
        if (tasks[i].uic == uic && tasks[i].size > size) size = tasks[i].size;
    if (size == 0) return;

    size = (size + 3U) & ~3U;
    HP = (HP + 3U) & ~3U;
    if (size > HEAP_FREE()) {
        printf(MSG_INIT_NO_RAM, uic_text(uic, buf), (unsigned)size, (unsigned)HEAP_FREE());
        stop_unit(uic);
        size = 0;
    } else {
        ram = HP;
        memset((void *)(MEM_BASE + ram), 0, size);
        HP += size;
    }
    for (i = 0; i < task_count; i++) {
        if (tasks[i].uic != uic) continue;
        tasks[i].ram = (uint16_t)ram;
        tasks[i].size = (uint16_t)size;
    }
}

// Returns 1 if one of them was stopped
static NOINLINE int run_once(void) {
    int i, stopped = 0;

    for (i = 0; i < task_count; i++) {
        if (tasks[i].state != TASK_ONCE) continue;
        if (task_pass(&tasks[i], NULL)) {
            tasks[i].state = TASK_DONE;
        } else {
            stop_unit(tasks[i].uic);            // the unit is not ready to work
            stopped = 1;
        }
    }
    once_waits = 0;
    HP_low = HP;                                // the REPL cannot give this memory back
    return stopped;
}

void tasks_start(init_work_t *work) {
    int i, j;

    read_init(work);
    for (i = 0; i < task_count; i++) {
        for (j = 0; tasks[j].uic != tasks[i].uic; j++);
        if (j == i) give_ram(tasks[i].uic);     // the first line of the unit
    }
    run_once();
}

// The old word is deleted, but its entry is still in the dictionary
static NOINLINE int new_word(task_t *t) {
    fs_word_entry_t e;
    char name[MAX_WORD_NAME_LEN + 1] = "";
    uint32_t idx;

    for (idx = 0; t->token != NO_TOKEN && idx < 0x8000U && fs_dict_get(idx, &e) == 0; idx++) {
        if (IS_WORD_FREE(e.flags)) break;
        if (e.token_id != t->token || IS_WORD_SMUDGED(e.flags)) continue;
        memcpy(name, e.name, e.name_len);
        name[e.name_len] = '\0';
    }
    if (!word_find(t->uic, name, &e)) {
        printf(MSG_TASK_NO_WORD, name);
        return 0;
    }
    t->token = e.token_id;
    return 1;
}

void tasks_renew(uint16_t uic) {
    int i;

    for (i = 0; i < task_count; i++) {
        if (tasks[i].uic != uic) continue;
        if (tasks[i].ram) memset((void *)(MEM_BASE + tasks[i].ram), 0, tasks[i].size);
        tasks[i].state = new_word(&tasks[i]) ? tasks[i].start : TASK_STOPPED;
        once_waits = 1;
    }
}

void tasks_restart(uint16_t uic) {

    tasks_renew(uic);
    run_once();
}

///////////////////////////////////////////////////////////////////////////////
// Work

void tasks_forget(void) {
    fs_word_entry_t e;
    int i;

    for (i = 0; i < task_count; i++) {
        if (fs_dict_find(tasks[i].token, NULL, 0, &e) != 0) continue;   // 0 = not found
        tasks[i].token = NO_TOKEN;
        tasks[i].state = TASK_STOPPED;
    }
}

int task_uses(uint16_t token) {
    int i;

    for (i = 0; i < task_count; i++)
        if (tasks[i].token == token) return 1;
    return 0;
}

int tasks_run(void) {
    int i, stopped = 0;

    if (once_waits) stopped = run_once();
    for (i = 0; i < task_count; i++)
        if (tasks[i].state == TASK_RUN && !task_pass(&tasks[i], NULL)) stopped = 1;
    return stopped;
}

// The idx of this word, or a place for it. The oldest one is lost
static uint16_t *keep_word(uint16_t number, int write) {
    int i;

    for (i = write; i < WORDS_KEPT; i += 2)
        if (kept[i].number == number) return &kept[i].idx;
    i = kept_next * 2 + write;
    kept_next = (uint8_t)((kept_next + 1) % (WORDS_KEPT / 2));
    kept[i].number = number;
    kept[i].idx = NO_INDEX;

    return &kept[i].idx;
}

static NOINLINE int register_word(const mb_reg_t *r, task_t *t) {
    fs_word_entry_t e;
    int i;

    if (!word_again(keep_word(r->number, r->write != 0), r->number, r->write ? "set" : "get", &e)) return 0;
    t->token = e.token_id;
    t->uic = r->number;
    t->ram = 0;
    for (i = 0; i < task_count; i++)
        if (tasks[i].uic == t->uic) t->ram = tasks[i].ram;
    return 1;
}

// The word works as one pass of a task and has the RAM of its unit
int tasks_register(void) {
    mb_reg_t r;
    task_t t;

    if (!hal_reg_take(&r)) return 0;
    if (r.file) return file_request();
    if (!register_word(&r, &t)) {
        hal_reg_done(MB_BAD_ADDRESS, 0);
        return 0;
    }
    if (!task_pass(&t, &r)) {
        hal_reg_done(MB_FAILED, 0);
        return 1;
    }
    hal_reg_done(0, r.value);

    return 0;
}

void tasks_print(int n) {

    if (current) return;                        // a task prints, the others wait for it
    while (!hal_room(n)) {
        if (vm_break) {
            vm_break = 0;
            vm_error(ERR_INTERRUPTED);
        }
        tasks_run();
        tasks_register();
        hal_idle(1);
    }
}

int tasks_active(void) {
    int i;

    for (i = 0; i < task_count; i++)
        if (tasks[i].state == TASK_RUN) return 1;
    return 0;
}

int task_running(void) {

    return current != NULL;
}

// Maybe from an interrupt. Words of the console have no limit
int task_hangs(void) {

    return current && hal_ms() - pass_ms > TASK_LIMIT_MS;
}

// A task has the RAM of its unit, the REPL has the RAM of the current unit
uint32_t task_ram(void) {
    int i;

    if (current) return current->ram;
    for (i = 0; i < task_count; i++)
        if (tasks[i].uic == unit_current()) return tasks[i].ram;
    return 0;
}

void tasks_list(void) {
    static const char * const names[] = { "once", "run", "done", "stopped" };
    int i;

    if (task_count == 0) printf(MSG_NO_TASKS);
    for (i = 0; i < task_count; i++) {
        printf("\n  ");
        print_name(names[tasks[i].state], (int)strlen(names[tasks[i].state]), 9);
        print_task(&tasks[i]);
        if (tasks[i].ram) printf(MSG_TASK_RAM, tasks[i].ram, tasks[i].size);
    }
}
