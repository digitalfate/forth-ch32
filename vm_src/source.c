// source.c - text files of the filesystem: sources of words and INIT.SYS
#include <string.h>

#include "vm_error.h"
#include "vm_messages.h"
#include "fsw.h"
#include "source.h"

int source_open(source_t *s, uint16_t uic, const char *name) {

    s->block = 0xFFFFFFFFU;
    return fs_find_entry(uic, name, (uint8_t)strlen(name), &s->file) == 0;
}

int source_char(void *source, uint32_t pos) {
    source_t *s = source;
    uint32_t flash_page, addr;
    uint8_t c;

    if (pos / SOURCE_BYTES != s->block) {
        flash_page = fs_resolve_page(&s->file, pos / PAGE_SIZE);
        if (flash_page == 0) return -1;
        addr = flash_page * PAGE_SIZE + pos % PAGE_SIZE / SOURCE_BYTES * SOURCE_BYTES;
        if (flash_read_data(addr, s->buf, SOURCE_BYTES) != 0) vm_error(ERR_FLASH_READ, (unsigned)addr);
        s->block = pos / SOURCE_BYTES;
    }
    c = s->buf[pos % SOURCE_BYTES];
    return (c == 0xFF || c == 0) ? -1 : c;
}
