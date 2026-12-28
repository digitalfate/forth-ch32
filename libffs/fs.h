#ifndef _FS_H_
#define _FS_H_

#include "fs_image.h"

// functions from fs_core.c
void		safe_fseek(FILE *fp, long offset, int whence);
void		safe_fread(void *ptr, size_t size, size_t count, FILE *fp);
void		safe_fwrite(const void *ptr, size_t size, size_t count, FILE *fp);
int			fs_find_file(const fs_image_t *img, uint16_t dir_id, const char *name, uint8_t len);
int32_t		parse_filename(const char **arg);
int32_t		parse_uic(const char *arg);

// main api
int			fs_mount(fs_image_t *img, char *name, int force_yes);
int			fs_sync(fs_image_t *img);
void		fs_list_dir(const fs_image_t *img);
int			fs_file_info(const fs_image_t *img, const char *filename);
int			fs_file_remove(fs_image_t *img, char *filename);
int			fs_file_read(const fs_image_t *img, const char *filespec, const char *out_dir, int resp);
int			fs_file_write(fs_image_t *img, const char *fname, uint16_t default_uic,
                int8_t default_flags, int resp);

// Copy a file between two opened images. After an error the sectors taken in 'dst'
// stay occupied, so the new image has to be thrown away.
int         fs_file_copy(fs_image_t *dst, const fs_image_t *src, const fs_entry_t *file);

#endif /* _FS_H_ */
