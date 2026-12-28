// words.h - WORDS, SEE and HELP of the REPL
#ifndef WORDS_H
#define WORDS_H

void list_words(void);
void see_word(const char *name);
void print_name(const char *s, int len, int width);  // len characters, then spaces up to width
void help(const char *name);						// NULL: list of all built-in words

#endif /* WORDS_H */
