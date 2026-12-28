// fs_messages.h - diagnostic texts of libffs
#ifndef FS_MESSAGES_H
#define FS_MESSAGES_H

#define MSG_NEW_FL_IMG			"New flash image created (size: 0x%x)\n"
#define MSG_PROMPT_INV_SB		"Warning: Invalid superblock. Initialize new superblock? [y/N]: "
#define	MSG_ABORTED				"Aborted by user.\n"
#define MSG_BITMAP_ERROR		"Error: Corrupted or missing BITMAP.SYS\n"
#define MSG_NO_FREE_DIR			"Error: No free directory slot or sector for BITMAP.SYS rotation\n"
#define MSG_FILE_NOT_FOUND		"Error: File '%s' not found\n"
#define MSG_FILE_PROTECTED		"Warning: Unable to remove protected file '%s'\n"
#define MSG_FILE_OVERWRITE      "Warning: Unable to overwrite protected file '%s'\n"
#define MSG_HOST_OPEN_FAIL      "Error: Failed to open host file '%s': %s\n"
#define MSG_HOST_WRITE_FAIL     "Error: Failed to write host file '%s': %s\n"
#define MSG_NO_SPACE            "Error: Not enough free space or directory slots for '%s'\n"
#define MSG_SKIP_DIR			"Warning: Skipping directory or special file '%s'\n"
#define MSG_INV_FNAME_LEN		"Error: Invalid filename length '%s'\n"
#define MSG_INV_FILE_SPEC		"Error: Invalid file specification '%s'\n"
#define MSG_OVERWRITE_PROMPT    "Warning: File '%s' already exists. Overwrite? [y/N]: "
#define MSG_TRUNC_PROMPT        "Warning: Filename '%s' is too long, use '%s' instead? [y/N]: "
#define MSG_COPY_FAIL           "Error: Failed to copy '%.*s': no free space or a broken sector chain\n"
#define MSG_CORR_IND_CHAIN		"Warning: corrupted indirect chain at page %u of '%s'\n"
#define MSG_INVLAID_SB			"Warning: Invalid superblock at page %u. Initialize new superblock? [y/N]: "
#define MSG_NO_VERSION          "Error: The image has no version in its superblock, "
#define MSG_OTHER_VERSION       "Error: The image has version %u.%u.%u, "
#define MSG_NEEDS_VERSION       "%u.%u.%u is needed. Make a new image\n"
#define MSG_NOT_NUMBER          "Error: '%s' is not a number\n"
#define MSG_BAD_LAYOUT          "Error: Impossible layout of the image: words at 0x%x, files at 0x%x, " \
                                "%u directory sectors, flash size 0x%x\n"
#define MSG_TRUNCATED_IMG       "Error: Flash image is truncated (expected %u bytes, got %ld bytes)\n"
#define MSG_WRITE_FAIL			"Fatal: Write failed (disk full or I/O error): %s\n"
#define MSG_READ_FAIL			"Fatal: Read failed: %s\n"
#define MSG_UNEXP_END			"Fatal: Unexpected end of file\n"
#define MSG_SEEK_FAIL			"Fatal: Seek failed: %s\n"
#define MSG_INV_FP				"Fatal: File stream not set\n"
#define MSG_MEM_ALLOC_ERR		"Fatal: Failed to allocate directory buffer: %s\n"
#define MSG_NO_FS_READ          "WARNING: fs_read callback is not initialized!\n"

#endif // FS_MESSAGES_H
