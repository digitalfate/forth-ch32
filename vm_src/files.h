// files.h - files of the filesystem: FILES, CAT, DELETE and writing of a new one
#ifndef FILES_H
#define FILES_H

#include <stdint.h>

// name: "a.fs" of the current unit, "[10,1]a.fs" or "blink:a.fs"
void files_list(void);
void file_cat(const char *name);
void file_delete(const char *name);
// The primitive DELETE-FILES is here too, see prims_def.h

// A new file replaces the old one only in file_end(). One file at a time, up to 56 KB
void file_begin(const char *name);
void file_put(const char *s, uint32_t len);
void file_end(void);
void file_abort(void);
void file_new(uint16_t uic, const char *name);  // file_begin() for any unit
void file_remove(uint16_t uic, const char *name);   // there may be no such file
int  file_is_open(void);                        // between file_begin() and file_end()
int  file_request(void);                        // MB_FILE of the master, 1 = it printed an error

#endif /* FILES_H */
