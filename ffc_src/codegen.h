#ifndef _CODEGEN_H_
#define _CODEGEN_H_

// Forward declarations for functions you will implement in your C backbone
void start_new_word(const char* name);
void end_new_word();
void compile_token_by_name(const char* name);
void compile_tick(const char *name);                // ['] name
void compile_literal(uint32_t value);

// Functions for generating branches
uint32_t get_here();								// Returns the current address (index) in bytecode
void compile_branch(uint32_t target);				// Unconditional branch (JMP)
void compile_0branch(uint32_t target);				// Branch if top of stack is 0 (JZ)
void patch_branch(uint32_t branch_addr, uint32_t target); // Writes target into the cell following the branch instruction

// Loop functions
void compile_do();
void compile_loop(uint32_t target);
void compile_plus_loop(uint32_t target);
void compile_leave(void);

// Strings
void compile_dot_quote(const char *str);
void compile_s_quote(const char *str);

#endif /* _CODEGEN_H_ */
