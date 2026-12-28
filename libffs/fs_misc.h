#ifndef _FS_MISC_H_
#define _FS_MISC_H_

int confirm_prompt(int force_yes, const char *fmt, ...);

/* Parse "10", "0x10", "010", "2M", "12M", "1G" (K/M/G only on decimal).
   0: it is not a number or it does not fit */
uint32_t parse_suffix_number(const char *str);

/* Number of an option, exits with a message if it is not one. base as for strtoull() */
uint32_t option_number(const char *str, int base);

#endif /* _FS_MISC_H_ */
