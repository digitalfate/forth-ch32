#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ctype.h>

#include "global.h"
#include "fs_misc.h"
#include "fs_core.h"
#include "fs_format.h"
#include "fs_messages.h"


// Flush directory table and allocation bitmaps from RAM to the Flash image
int fs_sync(fs_image_t *img) {

    int			idx, new_idx;
    uint16_t	old_sec, new_sec;
    uint32_t	p, base_idx, j, bitmap_start_page, total_dir_pages;
    uint32_t	dirty_start_page;
    page_t		page;

    if ((idx = fs_find_bitmap_slot(img)) < 0) {
        fprintf(stderr, MSG_BITMAP_ERROR);
        return -1;
    }

    if (img->bitmap_rotate) {
        if (fs_ensure_dirty_map(img) < 0) {
            fprintf(stderr, MSG_NO_FREE_DIR);
            return -1;
        }
        new_idx = fs_find_free_slot(img);
        new_sec = fs_alloc_sector(img);
        if (new_idx < 0 || new_sec == INVALID_SECTOR) {
            fprintf(stderr, MSG_NO_FREE_DIR);
            return -1;
        }
        old_sec = img->dir[idx].sectors[0];
        fs_free_sector(img, old_sec);

        img->dir[idx].flags &= ~FLAG_BIT_DELETED;		// Invalidate old slot in-place (no sector erase required)

        memset(&img->dir[new_idx], 0xFF, sizeof(fs_entry_t));
        img->dir[new_idx].dir_id = UIC_SYSTEM;
        img->dir[new_idx].flags = FLAGS_FILE_SYSTEM;
        img->dir[new_idx].name_len = BITMAP_FILENAME_LEN;
        memcpy(img->dir[new_idx].name, BITMAP_FILENAME, BITMAP_FILENAME_LEN);
        img->dir[new_idx].sectors[0] = new_sec;

        idx = new_idx;
        img->bitmap_rotate = 0;
    }

    // Write the directory table
    total_dir_pages = img->dir_sectors * PAGES_PER_SECTOR;
    for (p = 0; p < total_dir_pages; p++) {
        base_idx = p * ENTRIES_PER_PAGE;
        for (j = 0; j < ENTRIES_PER_PAGE; j++) {
            pack_fs_entry(&img->dir[base_idx + j], &page.data[j * DIR_ENTRY_SIZE]);
        }
        page_write(img->fp, img->fs_offset / PAGE_SIZE + p, &page);
    }

    // Write the allocation bitmap sector
    bitmap_start_page = SECTOR_TO_PAGE(img->dir[idx].sectors[0]);
    for (p = 0; p < PAGES_PER_SECTOR; p++) {
        memcpy(page.data, &img->bitmap[p * PAGE_SIZE], PAGE_SIZE);
        page_write(img->fp, bitmap_start_page + p, &page);
    }

    // Write DIRTY.MAP in-place if active (only 1 -> 0 bit transitions occur during normal ops)
    if (img->dirty_sector != 0) {
        dirty_start_page = SECTOR_TO_PAGE(img->dirty_sector);
        for (p = 0; p < PAGES_PER_SECTOR; p++) {
            memcpy(page.data, &img->dirty_map[p * PAGE_SIZE], PAGE_SIZE);
            page_write(img->fp, dirty_start_page + p, &page);
        }
    }

    fflush(img->fp);
    return 0;
}

// Open an image or create a new one with the layout given in 'img', see fs_image_init().
// After an error the image is closed.
int fs_mount(fs_image_t *img, char *name, int force_yes) {
    int			fd, ans;
    int			sb_valid;

    // Image handling
    if (access(name, F_OK) != 0) {
        img->journal = fs_data_start(img);
        if (!fs_layout_ok(img)) return -1;
    }
    if (safe_open(name, &fd)) {						// return 1 if image just created
        fill_with_ff(fd, name, img->flash_size);
        printf(MSG_NEW_FL_IMG, img->flash_size);
        force_yes = 1;
    }
    img->fp = fdopen(fd, "r+");						// open file by its descriptor
    if (img->fp == NULL) {
        perror(name);
        close(fd);
        return -1;
    }
    // Check superblock FIRST:
    //  - existing image: reads the layout from disk
    //  - new image:      writes the current layout to disk
    // In both cases dir_sectors is now the value the dir buffer must match.
    sb_valid = check_superblock(img, 1, force_yes);

    if (fs_data_init(img) < 0) {					// Prefill fs initialization data
        fs_close(img);
        return -1;
    }
    if (sb_valid) {
        if (fs_load(img) < 0) {
            // In case of unclean fs_load exit try to fix it
            if (!force_yes) {
                printf(MSG_PROMPT_INV_SB);
                ans = getchar();
                if (ans != '\n' && ans != EOF)
                    while (getchar() != '\n' && !feof(stdin));
                if (tolower(ans) != 'y') {
                    fprintf(stderr, MSG_ABORTED);
                    fs_close(img);
                    return -1;
                }
            }
            if (fs_data_init(img) < 0) {
                fs_close(img);
                return -1;
            }
            fs_journal_erase(img);
            if (fs_sync(img) < 0) {
                fs_close(img);
                return -1;
            }
        }
    } else {
        fs_journal_erase(img);
        if (fs_sync(img) < 0) {
            fs_close(img);
            return -1;
        }
        printf("create new structure\n");
    }
    return 0;
}

void fs_list_dir(const fs_image_t *img) {
                     
    uint32_t	active_files = 0, deleted_slots = 0, free_slots = 0;
    uint32_t	b, i, data_secs, total_file_secs, free_secs = 0, clean_secs = 0, ind_secs = 0;

    uint32_t	entries = img->dir_sectors * 64;
    uint32_t	avail_bits = fs_data_sectors(img);
    char		uic_str[12], flg[5];

    for (b = 0; b < avail_bits; b++) {
        if (BIT_TEST(img->bitmap, b)) {
            free_secs++;
            if (img->dirty_sector == 0 || BIT_TEST(img->dirty_map, b)) clean_secs++;
        }
    }
    for (i = 0; i < entries; i++) {
        if (IS_ENTRY_FREE(img->dir[i].flags)) free_slots++;
        else if (IS_ENTRY_DELETED(img->dir[i].flags)) deleted_slots++;
        else active_files++;
    }

    printf("\nFilesystem layout:\n");
    printf("  FS Offset   : 0x%06X (sector %u)\n", img->fs_offset, img->fs_offset / SECTOR_SIZE);
    printf("  Dir Sectors : %u (%u/%u slots used, %u deleted)\n",
           img->dir_sectors, active_files + deleted_slots, entries, deleted_slots);
    printf("  Data Space  : %u / %u sectors free (%u clean, %u dirty)\n\n",
           free_secs, avail_bits, clean_secs, free_secs - clean_secs);

    printf("%-5s %-9s %-32s %-7s %-8s %s\n", "Slot", "UIC", "Filename", "Flags", "Sectors", "Size");
    printf("-----------------------------------------------------------------------------\n");

    for (i = 0; i < entries; i++) {
        if (!IS_ENTRY_ACTIVE(img->dir[i].flags)) continue;

        if (img->dir[i].dir_id == UIC_UNASSIGNED)
            snprintf(uic_str, sizeof(uic_str), "[*,*]");
        else
            snprintf(uic_str, sizeof(uic_str), "[%u,%u]",
                     GET_UIC_GROUP(img->dir[i].dir_id), GET_UIC_USER(img->dir[i].dir_id));

        flg[0] = IS_ENTRY_SYSTEM(img->dir[i].flags) ? 'S' : '-';
        flg[1] = ((img->dir[i].flags & FLAG_BIT_BINARY) == 0) ? 'B' : 'T';
        flg[2] = IS_ENTRY_PROTECTED(img->dir[i].flags) ? 'P' : '-';
        flg[3] = IS_ENTRY_FORTH(img->dir[i].flags) ? 'F' : '-';
        flg[4] = '\0';

        data_secs = fs_count_file_sectors(img, &img->dir[i], &ind_secs);
        total_file_secs = data_secs + ind_secs;

        printf("%-5u %-9s %-32.*s %-7s %-8u %u B\n",
               i, uic_str, img->dir[i].name_len, img->dir[i].name, flg,
               total_file_secs, data_secs * SECTOR_SIZE);
    }
    printf("\n");
}

// Print detailed metadata, size statistics, and sector allocation map for a file
int fs_file_info(const fs_image_t *img, const char *filename) {
    uint32_t	used_pages, data_secs = 0, ind_secs = 0;
    uint16_t	s, phys;
    const fs_entry_t *entry;
    int			slot, i;

    slot = fs_find_file_any(img, filename);

    if (slot < 0) {
        fprintf(stderr, MSG_FILE_NOT_FOUND, filename);
        return -1;
    }
    entry = &img->dir[slot];
    used_pages = fs_count_file_pages(img, entry, &data_secs, &ind_secs);

    printf("\nFile details:\n");
    printf("  Slot Index  : %d\n", slot);
    if (entry->dir_id == UIC_UNASSIGNED)
        printf("  Directory   : [*,*] (Unassigned / 0xFFFF)\n");
    else
        printf("  Directory   : [%u,%u] (0x%04X)\n",
               GET_UIC_GROUP(entry->dir_id), GET_UIC_USER(entry->dir_id), entry->dir_id);

    printf("  Filename    : %.*s\n", entry->name_len, entry->name);
    printf("  Flags       : 0x%02X [%s, %s, %s%s]\n",
           (uint8_t)entry->flags,
           IS_ENTRY_SYSTEM(entry->flags) ? "System" : "User",
           ((entry->flags & FLAG_BIT_BINARY) == 0) ? "Binary" : "Text",
           IS_ENTRY_PROTECTED(entry->flags) ? "Protected" : "Writable",
           IS_ENTRY_FORTH(entry->flags) ? ", Forth" : "");
    printf("  Used Size   : %u B (%u pages)\n", used_pages * PAGE_SIZE, used_pages);
    printf("  Allocated   : %u B (%u data sectors, %u indirect sectors)\n",
           (data_secs + ind_secs) * SECTOR_SIZE, data_secs, ind_secs);

    printf("  Sector Slots:\n");
    for (i = 0; i < MAX_FILE_SECTORS; i++) {
        s = entry->sectors[i];
        if (s == INVALID_SECTOR) continue;

        if (IS_INDIRECT_SECTOR(s)) {
            phys = GET_PHYSICAL_SECTOR(s);
            if (ind_secs > 1) {
                printf("    [%2d] Indirect -> Sector %u (0x%06X) (+%u chained)\n",
                       i, phys, phys * SECTOR_SIZE, ind_secs - 1);
            } else {
                printf("    [%2d] Indirect -> Sector %u (0x%06X)\n",
                       i, phys, phys * SECTOR_SIZE);
            }
        } else {
            printf("    [%2d] Direct   -> Sector %u (0x%06X)\n",
                   i, s, s * SECTOR_SIZE);
        }
    }
    printf("\n");
    return 0;
}

int fs_file_remove(fs_image_t *img, char *filename) {

    fs_entry_t	*entry;
    int			slot = fs_find_file_any(img, filename);

    if (slot < 0) {
        fprintf(stderr, MSG_FILE_NOT_FOUND, filename);
        return -1;
    }
    entry = &img->dir[slot];

    if (IS_ENTRY_PROTECTED(entry->flags)) {
        fprintf(stderr, MSG_FILE_PROTECTED, filename);
        return -1;
    }
    
    // DIRTY.MAP must exist BEFORE we clear bitmap bits, otherwise the freed
    // sectors are considered "clean" by fs_alloc_sector and get reused
    // without physical erase: silent corruption on subsequent writes.
    if (fs_ensure_dirty_map(img) < 0) {
        fprintf(stderr, MSG_NO_FREE_DIR);
        return -1;
    }
    ENTRY_DELETE(entry->flags);
    fs_free_entry_sectors(img, entry);

    return 0;
}

int fs_file_read(const fs_image_t *img, const char *filespec, const char *out_dir, int resp) {
    int			slot = fs_find_file_any(img, filespec);
    uint32_t	p, flash_page, used_pages;
    char		host_path[POSIX_FILENAME_LEN];
    const char	*host_name;
    const fs_entry_t *entry;
    FILE		*out;
    page_t		page;

    if (slot < 0) {
        fprintf(stderr, MSG_FILE_NOT_FOUND, filespec);
        return -1;
    }
    host_name = filespec;
    parse_filename(&host_name);						// Skip [grp,usr] prefix if present

    if (out_dir && out_dir[0] != '\0') {
        snprintf(host_path, sizeof(host_path), "%s/%s", out_dir, host_name);
    } else {
        snprintf(host_path, sizeof(host_path), "%s", host_name);
    }

    // Check if host file exists
    if (access(host_path, F_OK) == 0 &&
        !confirm_prompt(resp, MSG_OVERWRITE_PROMPT, host_path)) {

        fprintf(stderr, MSG_ABORTED);
        return -1;
    }
    out = fopen(host_path, "wb");
    if (!out) {
        fprintf(stderr, MSG_HOST_OPEN_FAIL, host_path, strerror(errno));
        return -1;
    }
    entry = &img->dir[slot];
    used_pages = fs_count_file_pages(img, entry, NULL, NULL);

    for (p = 0; p < used_pages; p++) {
        flash_page = file_get_flash_page(img, entry, p);
        if (flash_page == 0) {
            fprintf(stderr, MSG_CORR_IND_CHAIN, p, filespec);
            fclose(out);
            return -1;
        }
        page_read(img->fp, flash_page, &page);
        if (fwrite(page.data, 1, PAGE_SIZE, out) != PAGE_SIZE) {
            fprintf(stderr, MSG_HOST_WRITE_FAIL, host_path, strerror(errno));
            fclose(out);
            return -1;
        }
    }
    
    if (fclose(out) != 0) {
        fprintf(stderr, MSG_HOST_WRITE_FAIL, host_path, strerror(errno));
        return -1;
    }
    printf("Extracted '%.*s' -> '%s' (%u bytes)\n",
        entry->name_len, entry->name, host_path, used_pages * PAGE_SIZE);
    return 0;
}

///////////////////////////////////////////////////////////////////////////////
int fs_file_write(fs_image_t *img, const char *fname, uint16_t default_uic,
    int8_t default_flags, int resp) {

    int			old_slot, slot;
    uint16_t	next_ind, displaced_sec, first_ind, uic;
    uint16_t	new_sec      = INVALID_SECTOR;
    uint16_t	cur_data_sec = INVALID_SECTOR;
    uint16_t	cur_ind_sec  = INVALID_SECTOR;
    uint32_t	sec_idx, page_in_sec, page_idx = 0, cached_ind_flash_page = 0;
    uint32_t	flash_page, byte_off, target_ind_page, ind_ptr_idx  = 0;
    const char	*base, *path = fname;
    size_t		nread, len, i;
    FILE		*in;
    page_t		page, ind_page;
    struct		stat st;
    fs_entry_t	entry;
    char		target_name[MAX_FILENAME_LEN + 1];
    int32_t		parsed_uic = parse_filename(&path);

    if (parsed_uic == -2) {
        fprintf(stderr, MSG_INV_FILE_SPEC, fname);
        return -1;
    }
    uic = (parsed_uic >= 0) ? (uint16_t)parsed_uic : default_uic;

    // Extract base filename (strip host directory path)
    base = strrchr(path, '/');
    base = base ? (base + 1) : path;
    len = strlen(base);

    if (len == 0) {
        fprintf(stderr, MSG_INV_FNAME_LEN, base);
        return -1;
    }
    if (stat(path, &st) != 0) {
        fprintf(stderr, MSG_HOST_OPEN_FAIL, path, strerror(errno));
        return -1;
    }
    if (!S_ISREG(st.st_mode)) {
        fprintf(stderr, MSG_SKIP_DIR, path);
        return -1;
    }
    in = fopen(path, "rb");
    if (!in) {
        fprintf(stderr, MSG_HOST_OPEN_FAIL, path, strerror(errno));
        return -1;
    }
    if (len > MAX_FILENAME_LEN) {
        memcpy(target_name, base, MAX_FILENAME_LEN);
        target_name[MAX_FILENAME_LEN] = '\0';
        len = MAX_FILENAME_LEN;

        if (!confirm_prompt(resp, MSG_TRUNC_PROMPT, base, target_name)) {
            fprintf(stderr, MSG_ABORTED);
            fclose(in);
            return -1;
        }
    } else {
        memcpy(target_name, base, len + 1);
    }
    // Check if file already exists in this UIC
    old_slot = fs_find_file(img, uic, target_name, (uint8_t)len);
    if (old_slot >= 0) {
        if (IS_ENTRY_PROTECTED(img->dir[old_slot].flags)) {
            fprintf(stderr, MSG_FILE_OVERWRITE, target_name);
            fclose(in);
            return -1;
        }
        if (!confirm_prompt(resp, MSG_OVERWRITE_PROMPT, target_name)) {
            fprintf(stderr, MSG_ABORTED);
            fclose(in);
            return -1;
        }
    }

    // DIRTY.MAP takes a free slot too, so it is made before the slot of the file is chosen
    if (old_slot >= 0 && fs_ensure_dirty_map(img) < 0) {
        fprintf(stderr, MSG_NO_SPACE, target_name);
        fclose(in);
        return -1;
    }
    slot = fs_find_free_slot(img);
    if (slot < 0) {
        fprintf(stderr, MSG_NO_SPACE, target_name);
        fclose(in);
        return -1;
    }
    // Reserve 1 directory slot for lazy DIRTY.MAP creation if it doesn't exist yet
    if (old_slot < 0 && img->dirty_sector == 0 && fs_count_free_slots(img) <= 1) {
        fprintf(stderr, MSG_NO_SPACE, target_name);
        fclose(in);
        return -1;
    }

    memset(&entry, 0xFF, sizeof(entry));
    entry.dir_id = uic;
    entry.flags = default_flags;
    if (is_forth_name(target_name, len)) ENTRY_SET_FORTH(entry.flags);
    entry.name_len = (uint8_t)len;
    memcpy(entry.name, target_name , len);

    while (1) {
        memset(page.data, 0xFF, PAGE_SIZE);			// Keep unused tail of partial page as 0xFF
        nread = fread(page.data, 1, PAGE_SIZE, in);
        if (nread == 0) break;
        for (i = 0; i < nread; i++)
            if (!IS_TEXT_BYTE(page.data[i])) ENTRY_SET_BINARY(entry.flags);

        sec_idx = page_idx / PAGES_PER_SECTOR;
        page_in_sec = page_idx % PAGES_PER_SECTOR;

        if (page_in_sec == 0) {
            new_sec = fs_alloc_sector(img);
            if (new_sec == INVALID_SECTOR) goto err_no_space;

            if (cur_ind_sec == INVALID_SECTOR && sec_idx < MAX_FILE_SECTORS) {
                // Fits within the 14 direct sector slots (<= 56 KB)
                entry.sectors[sec_idx] = new_sec;
            } else {
                if (cur_ind_sec == INVALID_SECTOR) {
                    // Exceeded 56 KB: allocate the first indirect sector in slot
                    first_ind = alloc_indirect_sector(img);
                    if (first_ind == INVALID_SECTOR) goto err_no_space;

                    // Move the 14th direct sector from slot into slot 0 of the indirect page cache
                    displaced_sec = entry.sectors[MAX_FILE_SECTORS - 1];
                    entry.sectors[MAX_FILE_SECTORS - 1] = first_ind | INDIRECT_SECTOR_FLAG;

                    cur_ind_sec = first_ind;
                    memset(ind_page.data, 0xFF, PAGE_SIZE);
                    cached_ind_flash_page = SECTOR_TO_PAGE(cur_ind_sec);

                    ind_page.data[0] = (displaced_sec >> 8) & 0xFF;
                    ind_page.data[1] =  displaced_sec       & 0xFF;
                    ind_ptr_idx = 1;
                } else if (ind_ptr_idx >= DATA_PTRS_PER_IND_SEC) {
                    // Current indirect sector is full (2047 data pointers): chain a new one via slot 2047
                    next_ind = alloc_indirect_sector(img);
                    if (next_ind == INVALID_SECTOR) goto err_no_space;

                    ind_page.data[PAGE_SIZE - 2] = (next_ind >> 8) & 0xFF;
                    ind_page.data[PAGE_SIZE - 1] =  next_ind       & 0xFF;
                    page_write(img->fp, cached_ind_flash_page, &ind_page);

                    cur_ind_sec = next_ind;
                    ind_ptr_idx = 0;
                    memset(ind_page.data, 0xFF, PAGE_SIZE);
                    cached_ind_flash_page = SECTOR_TO_PAGE(cur_ind_sec);
                }

                // Flush current indirect page if we crossed a 128-pointer (256B page) boundary
                target_ind_page = SECTOR_TO_PAGE(cur_ind_sec) + (ind_ptr_idx >> 7);
                if (target_ind_page != cached_ind_flash_page) {
                    page_write(img->fp, cached_ind_flash_page, &ind_page);
                    memset(ind_page.data, 0xFF, PAGE_SIZE);
                    cached_ind_flash_page = target_ind_page;
                }

                byte_off = (ind_ptr_idx & 0x7FU) * 2;
                ind_page.data[byte_off]     = (new_sec >> 8) & 0xFF;
                ind_page.data[byte_off + 1] =  new_sec       & 0xFF;
                ind_ptr_idx++;
            }
            cur_data_sec = new_sec;
            new_sec = INVALID_SECTOR;				// Ownership transferred to entry/ind_page
        }
        flash_page = SECTOR_TO_PAGE(cur_data_sec) + page_in_sec;
        page_write(img->fp, flash_page, &page);
        page_idx++;
    }
    // Flush the final partial indirect page to Flash
    if (cached_ind_flash_page != 0) {
        page_write(img->fp, cached_ind_flash_page, &ind_page);
    }
    fclose(in);

    // Commit: invalidate old version (if overwriting) and activate the new directory entry
    if (old_slot >= 0) {
        ENTRY_DELETE(img->dir[old_slot].flags);
        fs_free_entry_sectors(img, &img->dir[old_slot]);
    }
    img->dir[slot] = entry;
    printf("Written '%s' (%u pages)\n", target_name, page_idx);

    return 0;

err_no_space:
    // Flush pending indirect pointers before rollback so fs_free_entry_sectors sees all allocated blocks
    if (cached_ind_flash_page != 0) {
        page_write(img->fp, cached_ind_flash_page, &ind_page);
    }
    
    // If DIRTY.MAP is absent, creating it now is always possible: the write
    // path reserved 1 free dir slot AND fs_alloc_sector's Pass 1 reserves
    // 1 free sector when dirty_sector == 0. After creation, the sectors
    // we're about to free get correctly marked dirty.
    if (img->dirty_sector == 0) {
        if (fs_ensure_dirty_map(img) < 0) {
            /* Something is very wrong (0 free slots or 0 free sectors in
               a fresh image). Leak rather than corrupt. */
            fprintf(stderr, MSG_NO_SPACE, target_name);
            fclose(in);
            return -1;
        }
    }
    if (new_sec != INVALID_SECTOR) {
        fs_free_sector(img, new_sec);
    }
    fprintf(stderr, MSG_NO_SPACE, target_name);
    fs_free_entry_sectors(img, &entry);
    fclose(in);

    return -1;
}

///////////////////////////////////////////////////////////////////////////////
static void write_ptr_table(const fs_image_t *img, uint16_t sec, const uint8_t table[SECTOR_SIZE]) {
    uint32_t    p;
    page_t      page;

    for (p = 0; p < PAGES_PER_SECTOR; p++) {
        memcpy(page.data, &table[p * PAGE_SIZE], PAGE_SIZE);
        page_write(img->fp, SECTOR_TO_PAGE(sec) + p, &page);
    }
}

// The layout is the same as in fs_file_write(): up to 14 direct sectors,
// a longer file has 13 direct ones and a chain of pointer tables.
int fs_file_copy(fs_image_t *dst, const fs_image_t *src, const fs_entry_t *file) {
    uint32_t    sectors = fs_count_file_sectors(src, file, NULL);
    uint32_t    direct = (sectors <= MAX_FILE_SECTORS) ? sectors : MAX_FILE_SECTORS - 1;
    uint32_t    s, p, from, idx = 0;
    uint16_t    sec, next, table_sec = INVALID_SECTOR;
    uint8_t     table[SECTOR_SIZE];
    int         slot = fs_find_free_slot(dst);
    fs_entry_t  entry = *file;
    page_t      page;

    if (slot < 0) goto failed;
    memset(table, 0xFF, sizeof(table));
    for (s = 0; s < MAX_FILE_SECTORS; s++) entry.sectors[s] = INVALID_SECTOR;

    for (s = 0; s < sectors; s++) {
        from = file_get_flash_page(src, file, s * PAGES_PER_SECTOR);
        if (from == 0 || (sec = fs_alloc_sector(dst)) == INVALID_SECTOR) goto failed;
        for (p = 0; p < PAGES_PER_SECTOR; p++) {
            page_read(src->fp, from + p, &page);
            page_write(dst->fp, SECTOR_TO_PAGE(sec) + p, &page);
        }
        if (s < direct) {
            entry.sectors[s] = sec;
            continue;
        }
        idx = (s - direct) % DATA_PTRS_PER_IND_SEC;
        if (idx == 0) {                                 // the next pointer table
            if ((next = alloc_indirect_sector(dst)) == INVALID_SECTOR) goto failed;
            if (table_sec == INVALID_SECTOR) {
                entry.sectors[direct] = next | INDIRECT_SECTOR_FLAG;
            } else {
                table[SECTOR_SIZE - 2] = (uint8_t)(next >> 8);
                table[SECTOR_SIZE - 1] = (uint8_t)next;
                write_ptr_table(dst, table_sec, table);
            }
            memset(table, 0xFF, sizeof(table));
            table_sec = next;
        }
        table[idx * 2]     = (uint8_t)(sec >> 8);
        table[idx * 2 + 1] = (uint8_t)sec;
    }
    if (table_sec != INVALID_SECTOR) write_ptr_table(dst, table_sec, table);
    dst->dir[slot] = entry;
    return 0;

failed:
    fprintf(stderr, MSG_COPY_FAIL, file->name_len, file->name);
    return -1;
}
