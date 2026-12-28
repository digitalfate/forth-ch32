// units.h - current unit of the REPL and lookup of words in units
#ifndef UNITS_H
#define UNITS_H

#include <stdint.h>
#include "fs_dict.h"

uint16_t unit_current(void);                    // UIC_UNASSIGNED = [*,*]
int  unit_chosen(void);                         // was there UNIT or NEW_UNIT?
void unit_set(uint16_t uic);                    // only for install.sys, without checks
void unit_switch(const char *arg, int is_new);  // UNIT and NEW_UNIT, arg may be NULL

// Splits "[10,1]name" or "blink:name": moves *w to the name. Returns 0 if there is no prefix
int  unit_ref(const char **w, uint16_t *uic);

// All return 1 if the word is found
int  word_find(uint16_t uic, const char *name, fs_word_entry_t *e);     // only in this unit
#define NO_INDEX    0xFFFFU
int  word_again(uint16_t *idx, uint16_t uic, const char *name, fs_word_entry_t *e);
                                                // the same, faster: idx is where it was before
int  word_visible(const char *name, fs_word_entry_t *e);                // current unit, then page 0
int  word_any(const char *name, fs_word_entry_t *e);                    // in any unit
int  word_command(const char *name, fs_word_entry_t *e);                // "clean" of [1,*]clean.fs
int  word_lookup(const char **w, fs_word_entry_t *e);                   // "name" or "[10,1]name"

void word_unknown(const char *w);               // raises the error, tells about other units

#endif /* UNITS_H */
