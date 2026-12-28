// sectors.c - flash access with checks, the directory, allocation and erase of sectors.
//
// NOR flash: programming turns bits 1 into 0, only the erase of a sector gives 1 back.
// A deleted file loses one bit in its directory entry. Its sectors stay "used" in BITMAP.SYS
// until the free ones run out, then sweep() erases them. So a free sector is always clean
// for ffs and ffc. The last free sector is never given away: it is the scratch one.
//
// A sector at a fixed place (directory, BITMAP.SYS) is changed through the scratch sector,
// the step is written to the journal. After a power loss sectors_recover() goes on from it.
// Journal: [0,0]JOURNAL.SYS, its sectors are used in turn. It must be found when the
// directory is broken, so the number of its first sector is in the superblock. Before the
// last record of a sector is taken the next sector is erased, so a free record always exists.
// Only the last record may be open. Record, 8 bytes:
//   scratch (2), target (2), check (2), committed (1), state (1)
#include <string.h>

#include "vm_error.h"
#include "vm_messages.h"
#include "fs_boot.h"
#include "fs_format.h"
#include "fsw.h"
#include "sectors.h"

#define SB_JOURNAL      (PAGE_SIZE + 0x18)      // in the superblock, see check_superblock()
#define RECORD_SIZE     8U
#define RECORDS         (SECTOR_SIZE / RECORD_SIZE)
#define RECORD_CHECK    0x5A5AU
#define STATE_COPIED    0x0FU                   // the target is ready, the scratch is to be erased
#define STATE_DONE      0x00U

#define COPY_BYTES      32U                     // both are on the stack during a rewrite
#define ERASED_BYTES    32U
#define CHECK_BYTES     16U                     // the deepest buffer on the stack
#define COPY_TRIES      3
#define SWEEP_BYTES     64U                     // part of the bitmap in RAM: 512 sectors
#define SWEEP_MAX       64U                     // sectors at once, an erase takes about 50 ms

#define DIR_RESERVE     4U                      // ffs and ffc need free entries too
#define DIR_WORTH       8U                      // so many deleted entries are worth an erase

#define ACTIVE(flags)   (((flags) & 0x81) == 0x80)

static VM_LOCAL uint32_t         record;                 // journal record of the current rewrite
static VM_LOCAL uint32_t         turn;                   // its number in the journal
static VM_LOCAL uint16_t         scratch, target;        // its sectors
static VM_LOCAL const fs_entry_t *held;

#define REWRITE_OPEN    1
#define REWRITE_FAILED  2                       // the record is to be closed by journal_finish()
static VM_LOCAL uint8_t          rewriting;              // 0 = no open record

static void journal_finish(void);

///////////////////////////////////////////////////////////////////////////////
// Flash

void flash_rd(uint32_t addr, void *buf, size_t len) {

    if (flash_read_data(addr, buf, len) != 0) vm_error(ERR_FLASH_READ, addr);
}

void flash_prog(uint32_t addr, const void *buf, size_t len) {
    uint8_t check[CHECK_BYTES];
    const uint8_t *p = buf;
    size_t n, i, part;

    while (len) {
        n = PAGE_SIZE - (addr % PAGE_SIZE);     // page program must not wrap
        if (n > len) n = len;
        if (flash_program(addr, p, n) != 0) vm_error(ERR_FLASH_PROGRAM, addr);
        for (i = 0; i < n; i += part) {
            part = (n - i < CHECK_BYTES) ? n - i : CHECK_BYTES;
            flash_rd(addr + i, check, part);
            if (memcmp(check, p + i, part) != 0) vm_error(ERR_FLASH_VERIFY, addr);
        }
        addr += n;
        p += n;
        len -= n;
    }
}

int flash_erased(uint32_t addr, size_t len) {
    uint8_t buf[ERASED_BYTES];
    size_t i, n;

    while (len) {
        n = len < sizeof(buf) ? len : sizeof(buf);
        flash_rd(addr, buf, n);
        for (i = 0; i < n; i++)
            if (buf[i] != 0xFF) return 0;
        addr += n;
        len -= n;
    }
    return 1;
}

static NOINLINE int flash_same(uint32_t a, uint32_t b, size_t len) {
    uint8_t x[CHECK_BYTES], y[CHECK_BYTES];
    size_t n;

    while (len) {
        n = len < sizeof(x) ? len : sizeof(x);
        flash_rd(a, x, n);
        flash_rd(b, y, n);
        if (memcmp(x, y, n) != 0) return 0;
        a += n;
        b += n;
        len -= n;
    }
    return 1;
}

static void sector_clear(uint16_t sec) {
    uint32_t addr = (uint32_t)sec * SECTOR_SIZE;

    if (flash_erased(addr, SECTOR_SIZE)) return;
    if (flash_erase_sector(addr) != 0 || !flash_erased(addr, SECTOR_SIZE))
        vm_error(ERR_FLASH_ERASE, addr);
}

///////////////////////////////////////////////////////////////////////////////
// Directory: search

static uint32_t dir_entries(void) {

    return get_dir_sectors() * (SECTOR_SIZE / DIR_ENTRY_SIZE);
}

// By small parts: the stack is short, and most entries differ in the first two bytes
static int dir_is(uint32_t addr, uint16_t uic, const char *name) {
    uint8_t part[8];
    size_t len = strlen(name), n;

    flash_rd(addr + 30, part, 2);
    if (!ACTIVE(part[0]) || part[1] != len) return 0;
    flash_rd(addr, part, 2);
    if (bytesToUint16(part) != uic) return 0;
    for (addr += 32; len; addr += n, name += n, len -= n) {
        n = len < sizeof(part) ? len : sizeof(part);
        flash_rd(addr, part, n);
        if (memcmp(part, name, n) != 0) return 0;
    }
    return 1;
}

uint32_t dir_next(uint32_t *pos, uint16_t uic, const char *name, fs_entry_t *e) {
    uint32_t addr;

    while (*pos < dir_entries()) {
        addr = get_fs_base() + (*pos)++ * DIR_ENTRY_SIZE;
        if (!dir_is(addr, uic, name)) continue;
        if (e) {
            flash_rd(addr, e, DIR_ENTRY_SIZE);
            unpack_fs_entry((const uint8_t *)e, e); // in the same place
        }
        return addr;
    }
    return NO_ADDR;
}

uint32_t dir_find(uint16_t uic, const char *name, fs_entry_t *e) {
    uint32_t pos = 0;

    return dir_next(&pos, uic, name, e);
}

void dir_delete(uint32_t addr) {
    uint8_t flags;

    flash_rd(addr + 30, &flags, 1);
    flags &= (uint8_t)~FLAG_BIT_DELETED;
    flash_prog(addr + 30, &flags, 1);
}

///////////////////////////////////////////////////////////////////////////////
// BITMAP.SYS: bit 1 = free

static uint32_t data_start(void) {

    return get_fs_base() / SECTOR_SIZE + get_dir_sectors();
}

static uint32_t data_bits(void) {
    uint32_t bits = fs_flash_size() / SECTOR_SIZE - data_start();

    return bits > SECTOR_SIZE * 8 ? SECTOR_SIZE * 8 : bits;
}

// First sector of a system file, INVALID_SECTOR = no such file
static uint16_t first_sector(const char *name) {
    uint8_t raw[2];
    uint32_t addr = dir_find(UIC_SYSTEM, name, NULL);

    if (addr == NO_ADDR) return INVALID_SECTOR;
    flash_rd(addr + 2, raw, 2);
    return (uint16_t)bytesToUint16(raw);
}

static uint32_t map_addr(void) {
    uint16_t sec = first_sector(BITMAP_FILENAME);

    if (sec == INVALID_SECTOR) vm_error(ERR_NO_BITMAP);
    return (uint32_t)sec * SECTOR_SIZE;
}

// Free sector number skip = 0, 1, 2 ..., not taken.
// *count (may be NULL) = number of free ones, up to limit > skip
static uint16_t find_free(uint32_t skip, uint32_t limit, uint32_t *count) {
    uint32_t map = map_addr(), bits = data_bits(), bit, n = 0;
    uint16_t sec = INVALID_SECTOR;
    uint8_t m = 0;

    for (bit = 0; bit < bits && n < limit; bit++) {
        if ((bit & 7) == 0) flash_rd(map + bit / 8, &m, 1);
        if (!(m & (1U << (bit & 7)))) continue;
        if (n++ == skip) sec = (uint16_t)(data_start() + bit);
    }
    if (count) *count = n;
    return sec;
}

uint16_t sector_alloc(void) {
    uint32_t bit, addr, count;
    uint16_t sec, dirty;
    uint8_t m;

    if (rewriting) journal_finish();            // or it could erase this sector later
    sec = find_free(0, 2, &count);
    if (count < 2) vm_error(ERR_FS_FULL);
    bit = sec - data_start();

    addr = map_addr() + bit / 8;
    flash_rd(addr, &m, 1);
    m &= (uint8_t)~(1U << (bit & 7));
    flash_prog(addr, &m, 1);
    dirty = first_sector(DIRTYMAP_FILENAME);    // made by ffs or ffc
    if (dirty != INVALID_SECTOR) {
        addr = (uint32_t)dirty * SECTOR_SIZE + bit / 8;
        flash_rd(addr, &m, 1);
        m &= (uint8_t)~(1U << (bit & 7));
        flash_prog(addr, &m, 1);
    }
    sector_clear(sec);
    return sec;
}

///////////////////////////////////////////////////////////////////////////////
// Journal

static uint32_t journal_addr(void) {
    uint8_t b[4];
    uint32_t sec;

    flash_rd(SB_JOURNAL, b, sizeof(b));
    sec = bytesToUint32(b);
    return sec == 0xFFFFFFFFU ? NO_ADDR : sec * SECTOR_SIZE;
}

// Which of its sectors works now, used[] = number of records in them. It is not full, or
// the next one is still empty. If there are two not full ones, the erase of the second one
// was interrupted
static uint32_t journal_active(uint32_t base, uint32_t used[JOURNAL_SECTORS]) {
    uint32_t s, prev, next;

    for (s = 0; s < JOURNAL_SECTORS; s++)
        for (used[s] = RECORDS; used[s]; used[s]--)
            if (!flash_erased(base + s * SECTOR_SIZE + (used[s] - 1) * RECORD_SIZE, RECORD_SIZE)) break;

    for (s = 0; s < JOURNAL_SECTORS; s++) {
        prev = used[(s + JOURNAL_SECTORS - 1) % JOURNAL_SECTORS];
        next = used[(s + 1) % JOURNAL_SECTORS];
        if (used[s] == 0) continue;
        if (used[s] == RECORDS && next != 0) continue;
        if (used[s] != RECORDS && prev != 0 && prev != RECORDS) continue;
        return s;
    }
    return 0;                                   // no records yet
}

// All records must be closed. Sets record and turn to a free one
static void journal_place(void) {
    uint32_t base = journal_addr(), used[JOURNAL_SECTORS], s;

    if (base == NO_ADDR) vm_error(ERR_NO_JOURNAL);
    s = journal_active(base, used);
    if (used[s] == RECORDS) {
        s = (s + 1) % JOURNAL_SECTORS;          // it is empty, see journal_active()
    }
    if (used[s] == RECORDS - 1)
        sector_clear((uint16_t)(base / SECTOR_SIZE + (s + 1) % JOURNAL_SECTORS));
    turn = s * RECORDS + used[s];
    record = base + turn * RECORD_SIZE;
}

static void state_set(uint8_t state) {

    flash_prog(record + 7, &state, 1);
}

static NOINLINE void copy_sector(uint32_t from, uint32_t to) {
    uint8_t buf[COPY_BYTES];
    uint32_t i;

    for (i = 0; i < SECTOR_SIZE; i += sizeof(buf)) {
        flash_rd(from + i, buf, sizeof(buf));
        flash_prog(to + i, buf, sizeof(buf));
    }
}

// The scratch is erased after it, so both are read once more. After an error the record stays
// open and journal_finish() does the copy again
static void copy_back(void) {
    uint32_t from = (uint32_t)scratch * SECTOR_SIZE;
    uint32_t to = (uint32_t)target * SECTOR_SIZE;
    int i;

    for (i = 0; i < COPY_TRIES; i++) {
        sector_clear(target);
        copy_sector(from, to);
        if (flash_same(from, to, SECTOR_SIZE)) return;
    }
    vm_error(ERR_FLASH_VERIFY, to);
}

static void rewrite_finish(void) {

    state_set(STATE_COPIED);
    sector_clear(scratch);
    state_set(STATE_DONE);
}

// Returns the address of the scratch sector: write the new content of sector sec there
static NOINLINE uint32_t rewrite_begin(uint16_t sec) {
    uint8_t r[6];
    uint16_t check;
    uint32_t count;

    if (rewriting) journal_finish();
    journal_place();

    find_free(0, data_bits(), &count);          // all free sectors wear equally
    if (count == 0) vm_error(ERR_FS_FULL);
    scratch = find_free(turn % count, count, NULL);
    target = sec;
    check = (uint16_t)(scratch ^ target ^ RECORD_CHECK);
    r[0] = (uint8_t)(scratch >> 8);
    r[1] = (uint8_t)scratch;
    r[2] = (uint8_t)(target >> 8);
    r[3] = (uint8_t)target;
    r[4] = (uint8_t)(check >> 8);
    r[5] = (uint8_t)check;
    rewriting = REWRITE_OPEN;
    flash_prog(record, r, sizeof(r));
    sector_clear(scratch);
    return (uint32_t)scratch * SECTOR_SIZE;
}

static void rewrite_end(void) {
    uint8_t committed = 0;

    flash_prog(record + 6, &committed, 1);
    copy_back();
    rewrite_finish();
    rewriting = 0;
}

// Closes the record: a committed rewrite is done to the end, another one is dropped
static void journal_finish(void) {
    uint8_t r[RECORD_SIZE];
    uint32_t base = journal_addr(), used[JOURNAL_SECTORS], s;

    rewriting = 0;
    if (base == NO_ADDR) return;
    s = journal_active(base, used);
    if (used[s] == 0) return;

    record = base + (s * RECORDS + used[s] - 1) * RECORD_SIZE;
    flash_rd(record, r, sizeof(r));
    if (r[7] == STATE_DONE) return;

    scratch = (uint16_t)bytesToUint16(r);
    target = (uint16_t)bytesToUint16(r + 2);
    if ((uint16_t)(scratch ^ target ^ RECORD_CHECK) != bytesToUint16(r + 4)) {
        state_set(STATE_DONE);                  // the record is torn, nothing was touched yet
        return;
    }
    if (r[6] != 0xFF && r[7] == 0xFF) copy_back();
    rewrite_finish();
}

void sectors_recover(void) {

    held = NULL;
    journal_finish();
}

uint32_t sectors_rewrite(void) {

    return rewriting == REWRITE_OPEN ? record : 0;
}

void sectors_abort(void) {

    if (rewriting) rewriting = REWRITE_FAILED;
}

///////////////////////////////////////////////////////////////////////////////
// REWRITE: only for sectors with words

static int in_dict(uint32_t sec) {
    fs_entry_t e;
    uint32_t i, page;

    if (dir_find(UIC_DICT, DICT_FILENAME, &e) == NO_ADDR) return 0;
    for (i = 0; (page = fs_resolve_page(&e, i)) != 0; i += PAGES_PER_SECTOR)
        if (page / PAGES_PER_SECTOR == sec) return 1;
    return 0;
}

uint32_t sector_rewrite(uint32_t sec) {

    if ((sec < get_tok_bitmap_base() / SECTOR_SIZE || sec >= get_fs_base() / SECTOR_SIZE)
        && !in_dict(sec)) vm_error(ERR_REWRITE_SECTOR, (unsigned)sec);
    return rewrite_begin((uint16_t)sec);
}

void sector_put(uint32_t addr, const void *buf, size_t len) {

    if (rewriting != REWRITE_OPEN) vm_error(ERR_NO_REWRITE);
    if (addr / SECTOR_SIZE != scratch || (addr + len - 1) / SECTOR_SIZE != scratch)
        vm_error(ERR_PROGRAM_PLACE, (unsigned)addr);
    flash_prog(addr, buf, len);
}

// REWRITE-WORDS. The new content was made from what the flash has given, and one wrong bit there
// can drop a live word. So all is read again and compared with the old sector

static uint32_t bits_at(uint32_t addr) {
    uint8_t b[4];

    flash_rd(addr, b, sizeof(b));
    return bytesToUint32(b);
}

// A word with this token: its bit and its code, if they are in the target. shift: to the new ones
static int word_kept(uint32_t token, uint32_t shift) {
    uint32_t page = (token & 0x7FFF) / SLOTS_PER_PAGE, slot = token % SLOTS_PER_PAGE, next = slot + 1;
    uint32_t map = get_tok_bitmap_base() + page * 4;
    uint32_t code = get_tok_storage_base() + page * PAGE_SIZE + slot * (PAGE_SIZE / SLOTS_PER_PAGE);
    uint32_t bits;

    if (!(token & 0x8000)) return 1;            // page 0, it goes as a whole
    bits = bits_at(map);
    if ((bits >> slot) & 1U) return 1;          // it has no code
    if (map / SECTOR_SIZE == target) return !((bits_at(map + shift) >> slot) & 1U);
    if (code / SECTOR_SIZE != target) return 1;
    while (next < SLOTS_PER_PAGE && ((bits >> next) & 1U)) next++;
    return flash_same(code, code + shift, (next - slot) * (PAGE_SIZE / SLOTS_PER_PAGE));
}

static int entry_in(uint32_t entry, uint32_t sec) {
    uint32_t addr = sec * SECTOR_SIZE, end = addr + SECTOR_SIZE;

    for (; addr < end; addr += WORD_ENTRY_SIZE)
        if (flash_same(entry, addr, 2) && flash_same(entry, addr, WORD_ENTRY_SIZE)) return 1;
    return 0;
}

// An entry of the target may move to another sector of the dictionary
static int entry_kept(uint32_t entry) {
    uint32_t i, page;

    if (entry_in(entry, scratch)) return 1;
    for (i = 0; (page = fs_dict_page(i)) != 0; i += PAGES_PER_SECTOR)
        if (page / PAGES_PER_SECTOR != target && entry_in(entry, page / PAGES_PER_SECTOR)) return 1;
    return 0;
}

static int words_kept(void) {
    uint32_t shift = ((uint32_t)scratch - target) * SECTOR_SIZE;    // may wrap around
    uint32_t map = get_tok_bitmap_base(), code = get_tok_storage_base();
    uint32_t i, k, page, addr;
    uint8_t head[8];

    for (i = 0; (page = fs_dict_page(i)) != 0; i++)
        for (k = 0; k < WORDS_PER_PAGE; k++) {
            addr = page * PAGE_SIZE + k * WORD_ENTRY_SIZE;
            flash_rd(addr, head, sizeof(head));
            if (!ACTIVE(head[6])) continue;
            if (page / PAGES_PER_SECTOR == target ? !entry_kept(addr)
                : !word_kept(bytesToUint16(head), shift)) return 0;
        }
    if (i == 0) vm_error(ERR_NO_DICT);

    if (code / SECTOR_SIZE == target && !flash_same(code, code + shift, PAGE_SIZE)) return 0;
    if (map / SECTOR_SIZE != target) return 1;
    if (!flash_same(map, map + shift, 4)) return 0;
    for (i = 4; i < TOK_BITMAP_LEN; i += 4)     // and no new words
        if (bits_at(map + i) & ~bits_at(map + i + shift)) return 0;
    return 1;
}

void sector_check_words(void) {

    if (rewriting != REWRITE_OPEN) vm_error(ERR_NO_REWRITE);
    if (!words_kept()) vm_error(ERR_WORDS_LOST, (unsigned)target);
}

void sector_rewrite_end(void) {

    if (rewriting != REWRITE_OPEN) vm_error(ERR_NO_REWRITE);
    rewrite_end();
}

///////////////////////////////////////////////////////////////////////////////
// Sectors of deleted files

void sectors_hold(const fs_entry_t *e) {

    held = e;
}

static void mark(uint8_t *used, uint32_t from, uint16_t sec) {
    uint32_t bit = sec - data_start() - from;   // wraps around for sectors before 'from'

    if (bit < SWEEP_BYTES * 8) BIT_SET(used, bit);
}

// One of the sector numbers of a directory entry
static void mark_slot(uint8_t *used, uint32_t from, uint16_t next) {
    uint8_t ptr[16];
    uint32_t k, table, tables = 0;
    uint16_t sec;

    if (next == INVALID_SECTOR) return;
    if (!IS_INDIRECT_SECTOR(next)) {
        mark(used, from, next);
        return;
    }
    for (; next != INVALID_SECTOR && tables < IND_CHAIN_MAX; tables++) {    // chain of tables
        mark(used, from, GET_PHYSICAL_SECTOR(next));
        table = (uint32_t)GET_PHYSICAL_SECTOR(next) * SECTOR_SIZE;
        for (k = 0; k < PTRS_PER_INDIRECT_SEC; k++) {
            if (k * 2 % sizeof(ptr) == 0) flash_rd(table + k * 2, ptr, sizeof(ptr));
            sec = (uint16_t)bytesToUint16(&ptr[k * 2 % sizeof(ptr)]);
            if (k == INDIRECT_NEXT_IDX) next = sec;
            else if (sec != INVALID_SECTOR) mark(used, from, sec);
        }
    }
}

// Sectors that are used in the bitmap but belong to no file. Returns their number.
// base = address of the bitmap. In map[] sectors of files are marked too, so 0 = garbage.
// copy != 0: erase up to SWEEP_MAX of them and write the new bitmap to this address
static NOINLINE uint32_t sweep(uint32_t base, uint32_t copy) {
    uint8_t map[SWEEP_BYTES], b[2];
    uint32_t bits = data_bits(), count = 0;
    uint32_t from, i, k, addr;

    for (from = 0; from < SECTOR_SIZE * 8; from += SWEEP_BYTES * 8) {
        if (!copy && from >= bits) break;
        flash_rd(base + from / 8, map, sizeof(map));
        if (from < bits) {
            for (i = 0; i < dir_entries(); i++) {
                addr = get_fs_base() + i * DIR_ENTRY_SIZE;
                flash_rd(addr + 30, b, 1);
                if (!ACTIVE(b[0])) continue;
                for (k = 0; k < MAX_FILE_SECTORS; k++) {
                    flash_rd(addr + 2 + k * 2, b, 2);
                    mark_slot(map, from, (uint16_t)bytesToUint16(b));
                }
            }
            for (k = 0; held && k < MAX_FILE_SECTORS; k++) mark_slot(map, from, held->sectors[k]);

            for (i = 0; i < SWEEP_BYTES * 8; i++) {
                if (from + i >= bits || (copy && count == SWEEP_MAX)) {
                    BIT_SET(map, i);            // not now
                    continue;
                }
                if (BIT_TEST(map, i)) continue;
                count++;
                if (copy) sector_clear((uint16_t)(data_start() + from + i));
            }
            for (i = 0; copy && i < SWEEP_BYTES; i++) {     // the old bitmap and the garbage
                flash_rd(base + from / 8 + i, b, 1);
                map[i] = (uint8_t)(b[0] | ~map[i]);
            }
        }
        if (copy) flash_prog(copy + from / 8, map, sizeof(map));
    }
    return count;
}

void sectors_need(uint32_t n) {
    uint32_t count, base;

    find_free(0, n + 1, &count);
    if (count > n) return;
    base = map_addr();
    if (sweep(base, 0)) {
        sweep(base, rewrite_begin((uint16_t)(base / SECTOR_SIZE)));
        rewrite_end();
        find_free(0, n + 1, &count);
    }
    if (count <= n) vm_error(ERR_FS_FULL);
}

uint32_t sectors_free(void) {
    uint32_t count;

    find_free(0, data_bits(), &count);
    count += sweep(map_addr(), 0);
    return count ? count - 1 : 0;               // without the scratch one
}

///////////////////////////////////////////////////////////////////////////////
// Directory: new entries

// Only active entries stay, at the same places
static void dir_clean(uint32_t sec_addr) {
    uint8_t raw[DIR_ENTRY_SIZE];
    uint32_t copy = rewrite_begin((uint16_t)(sec_addr / SECTOR_SIZE));
    uint32_t i;

    for (i = 0; i < SECTOR_SIZE; i += DIR_ENTRY_SIZE) {
        flash_rd(sec_addr + i, raw, sizeof(raw));
        if (ACTIVE(raw[30])) flash_prog(copy + i, raw, sizeof(raw));
    }
    rewrite_end();
}

// First free entry or NO_ADDR. *count = number of free entries, up to DIR_RESERVE,
// *best = the sector with the most garbage, *garbage = how many entries it has
static uint32_t dir_look(uint32_t *count, uint32_t *best, uint32_t *garbage) {
    uint32_t i, addr, free_addr = NO_ADDR, n = 0;
    uint8_t flags;

    *count = 0;
    *best = NO_ADDR;
    *garbage = 0;
    for (i = 0; i < dir_entries() && *count < DIR_RESERVE; i++) {
        addr = get_fs_base() + i * DIR_ENTRY_SIZE;
        if (addr % SECTOR_SIZE == 0) n = 0;
        if (flash_erased(addr, DIR_ENTRY_SIZE)) {
            if ((*count)++ == 0) free_addr = addr;
            continue;
        }
        flash_rd(addr + 30, &flags, 1);
        if (ACTIVE(flags)) continue;
        if (++n > *garbage) {
            *garbage = n;
            *best = addr - addr % SECTOR_SIZE;
        }
    }
    return free_addr;
}

uint32_t dir_add(const fs_entry_t *e) {
    uint8_t raw[DIR_ENTRY_SIZE], flags;
    uint32_t addr, count, best, garbage;

    addr = dir_look(&count, &best, &garbage);
    if (count < DIR_RESERVE && garbage >= (count ? DIR_WORTH : 1U)) {
        dir_clean(best);
        addr = dir_look(&count, &best, &garbage);
    }
    if (addr == NO_ADDR) vm_error(ERR_DIR_FULL);

    pack_fs_entry(e, raw);
    flags = raw[30];
    raw[30] = 0xFF;                             // flags go last: a torn entry stays inactive
    flash_prog(addr, raw, sizeof(raw));
    flash_prog(addr + 30, &flags, 1);
    return addr;
}
