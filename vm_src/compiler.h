#ifndef COMPILER_H
#define COMPILER_H

#include <stdint.h>
#include "config.h"

#if COMPILER

int  compiling(void);
void compile_abort(void);
void create_commit(void);									// write a pending CREATEd word
void create_commit_if(const char *w);
void compile_begin(const char *name);						// :
void compile_end(void);										// ;
int  compile_keyword(const char *w);						// IF ... LOOP, returns 1 if handled
void compile_literal(uint32_t value);
void compile_token(uint16_t token);
void compile_find(uint16_t uic, const char *nm);            // [10,1]name
void compile_tick(uint16_t token);                          // ['] name
void compile_string(int print, const char *s, int len);		// ." or S"

#else

// Words come from the host only
static inline int  compiling(void) { return 0; }
static inline void compile_abort(void) { }
static inline void create_commit(void) { }
static inline void create_commit_if(const char *w) { (void)w; }
static inline void compile_string(int print, const char *s, int len) { (void)print; (void)s; (void)len; }

#endif

#endif /* COMPILER_H */
