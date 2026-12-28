#ifndef FSW_H
#define FSW_H

#include <stdint.h>
#include <stddef.h>
#include "fs_dict.h"
#include "hal.h"                                // flash_read_data() and others

// Target-side writer of words. Errors are reported through vm_error().
void     fsw_init(void);
void     fsw_forget(void);                      // look for free places from the beginning
// src: name of the source file, "" = the console
uint16_t fsw_add_word(uint16_t uic, const char *name, uint8_t len, const char *src,
                      const uint8_t *code, uint16_t code_len);
// Places for several words, then the words themselves
void     fsw_series(void);                      // before them; fsw_forget() ends it
uint16_t fsw_reserve(uint8_t slots);            // returns the token
// raw: the entry of DICT.SYS, changed here
void     fsw_put_word(uint8_t *raw, const uint8_t *code, uint32_t code_len);
uint32_t fsw_dict_append(const fs_word_entry_t *entry);     // returns its index
void     fsw_dict_clear(uint32_t idx, uint8_t bits);        // 1 -> 0 in the flags of the entry

#endif /* FSW_H */
