// load.h - replacing the words of source files (LOAD) and deleting a word (FORGET)
#ifndef LOAD_H
#define LOAD_H

#include <stdint.h>
#include "fs_dict.h"
#include "source.h"

int  load_active(void);                         // is LOAD working now?
const char *load_name(void);                    // file being compiled, "" = the console

void load_add(const char *name);                // one more file of the current unit
void load_check(void);                          // error if other words call the old ones
int  load_next(source_t *s);                    // opens the next file, 0 = no more
void load_end(int ok);                          // 1: drop the old words, 0: drop the new ones
void load_unit(uint16_t unit);                  // new words of the whole unit, see package.c
uint16_t load_uic(void);                        // the unit that gets the new words
void load_reset(void);                          // forget the state in RAM only
void load_recover(void);                        // after a power loss
void load_abort(void);                          // the same after an error

// Is it a word that is being replaced? idx - its number in the dictionary
int  load_is_old(uint32_t idx, const fs_word_entry_t *e);

void forget_word(const char *name);

#endif /* LOAD_H */
