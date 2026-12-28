/* decode.c - Forth bytecode decoder for the custom threaded VM.
 *
 * Reads bytecode from the raw image, disassembles or reconstructs structured
 * Forth source (if/else/then, begin..until, begin..while..repeat, do..loop).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>

#include "global.h"
#include "fs.h"
#include "fs_core.h"
#include "fs_dict.h"
#include "fs_misc.h"
#include "fs_format.h"
#include "prims.h"
#include "decode.h"
#include "fc_messages.h"

// Every byte of a string may become \xNN
#define ESCAPED_MAX 1032
#define ITEM_MAX    (ESCAPED_MAX + 16)

#define DODOES_HDR	4		/* (DODOES), does-token (hi, lo), does-IP */

typedef enum {
    OP_CALL, OP_PRIM, OP_LIT, OP_LITNEG, OP_LIT16, OP_LIT32,
    OP_DOT_QUOTE, OP_S_QUOTE, OP_BRANCH, OP_0BRANCH, OP_LOOP, OP_JUMP,
    OP_FIND, OP_TICK, OP_UNKNOWN
} op_kind_t;

typedef struct {
    uint32_t file_addr;
    uint16_t size;
    op_kind_t kind;
    uint8_t	 prim_id;
    uint32_t lit_u;
    int32_t	 lit_s;
    char	 str[256];
    int		 str_len;
    uint16_t token;
    char	 call_name[64];
    uint32_t branch_target;
    int		 branch_idx;		 /* index in insn array, or -1 */
} decode_insn_t;

typedef struct {
    decode_insn_t *data;
    int			   count, cap;
    uint32_t	   start, end;
    int			   ok_tail;
} insn_list_t;

/* ====== small helpers ====== */

static void no_memory(void) {

    fprintf(stderr, ERR_NO_MEMORY);
    exit(EXIT_FAILURE);
}

static const char *prim_name(uint8_t id) {
    size_t i;

    for (i = 0; i < sizeof(g_prims) / sizeof(g_prims[0]); i++)
        if (g_prims[i].id == id) return g_prims[i].name;
    return NULL;
}

static void escape_str(const char *in, int len, char *out, size_t outsz) {
    size_t o = 0;
    uint8_t c;
    int i;

    for (i = 0; (i < len) && ((o + 4) < outsz); i++) {
        c = (uint8_t)in[i];

        switch (c) {
            case 0x1B:
                out[o++] = '\\';
                out[o++] = 'e';
                break;
            case '\n':
                out[o++] = '\\';
                out[o++] = 'n';
                break;
            case '\r':
                out[o++] = '\\';
                out[o++] = 'r';
                break;
            case '\t':
                out[o++] = '\\';
                out[o++] = 't';
                break;
            case '\\':
                out[o++] = '\\';
                out[o++] = '\\';
                break;
            case '"':
                out[o++] = '\\';
                out[o++] = '"';
                break;
            default :
                if (c >= 32 && c < 127) out[o++] = c;
                else o += (size_t)snprintf(out + o, outsz - o, "\\x%02x", c);
        }
    }
    out[o] = 0;
}

static uint32_t word_file_addr(const fs_word_entry_t *e, uint32_t tok_storage) {
    uint16_t page = (e->storage_ref >> 5) & 0x3FF;
    uint16_t slot = e->storage_ref & 0x1F;

    return tok_storage + ((uint32_t)page << 8) + ((uint32_t)slot << 3);
}

/* Upper bound of a word: the next word in the same page or the page end */
static uint32_t word_limit(const decode_ctx_t *dc, uint32_t start) {
    uint32_t i, oa, end = ((start / PAGE_SIZE) + 1) * PAGE_SIZE;
    const fs_word_entry_t *o;

    for (i = 0; i < dc->n_entries; i++) {
        o = &dc->entries[i];
        if (!IS_WORD_ACTIVE(o->flags) || IS_WORD_PRIMITIVE(o->flags)) continue;
        oa = word_file_addr(o, dc->tok_storage);
        if (oa > start && oa < end) end = oa;
    }
    return end;
}

/* ====== CREATEd words ====== */

/* Layout: header, 32-bit little-endian cells, closing 0, then 0xFF padding.
 * Returns the number of cells or -1 if this is not a CREATEd word. */
static int created_cells(const decode_ctx_t *dc, uint32_t start) {
    uint32_t end = word_limit(dc, start);
    uint32_t data = start + DODOES_HDR;

    if (end > dc->image_size || dc->image[start] != BC_DODOES) return -1;
    while (end > start && dc->image[end - 1] == 0xFF) end--;
    if (end <= data || dc->image[end - 1] != 0 || (end - 1 - data) % 4 != 0) return -1;

    return (int)((end - 1 - data) / 4);
}

static uint32_t created_cell(const decode_ctx_t *dc, uint32_t addr) {
    const uint8_t *p = dc->image + addr;

    return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Where the code after DOES> is: "word +0xIP". Returns 0 if there is no DOES> */
static int created_does(const decode_ctx_t *dc, uint32_t start, char *out, size_t outsz) {
    const uint8_t *p = dc->image + start;
    uint16_t tok = ((uint16_t)p[1] << 8) | p[2];
    uint32_t idx = tok & 0x7FFF;
    const fs_word_entry_t *e;

    if (tok == 0xFFFF) return 0;
    e = (idx < dc->tok_map_size) ? dc->tok_map[idx] : NULL;
    if (e) snprintf(out, outsz, "%.*s +0x%02x", e->name_len, e->name, p[3]);
    else   snprintf(out, outsz, "p%u.s%u +0x%02x", (unsigned)(idx >> 5), (unsigned)(idx & 0x1F), p[3]);

    return 1;
}

/* ====== instruction model ====== */

static void insn_list_push(insn_list_t *l, const decode_insn_t *ins) {
    int nc;

    if (l->count >= l->cap) {
        nc = l->cap ? l->cap * 2 : 32;
        l->data = (decode_insn_t *)realloc(l->data, (size_t)nc * sizeof(decode_insn_t));
        if (!l->data) no_memory();
        l->cap = nc;
    }
    l->data[l->count++] = *ins;
}

static void insn_list_free(insn_list_t *l) {

    free(l->data);
    memset(l, 0, sizeof(*l));
}

#define ISET(v, k, s) 	do { (v)->kind = k; (v)->size = s; } while(0)
static int decode_at(const decode_ctx_t *dc, uint32_t pc, uint32_t word_start,
    decode_insn_t *out) {
    uint8_t b0;
    uint16_t tok, p, s;
    uint32_t idx;
    const fs_word_entry_t *e;
    const char *n;
    char unit[UIC_TEXT_LEN];
    int i, len;

    if (pc >= dc->image_size) return -1;
    memset(out, 0, sizeof(*out));
    out->file_addr = pc;
    out->branch_idx = -1;

    b0 = dc->image[pc];

    if (b0 < 0x20) {								/* sys-slot: page 0, socket b0 */
        ISET(out, OP_CALL, 1);
        out->token = b0;
        idx = b0;							/* page 0 << 5 | slot */
        e = (idx < dc->tok_map_size) ? dc->tok_map[idx] : NULL;
        if (e) snprintf(out->call_name, sizeof(out->call_name), "%.*s", e->name_len, e->name);
        else   snprintf(out->call_name, sizeof(out->call_name), "p0.s%u", b0);
        return 0;
    }

    if (b0 < 0x80) {
        if (b0 == BC_JUMP) {	/* tail call: the call token follows */
            if (decode_at(dc, pc + 1, word_start, out) < 0 || out->kind != OP_CALL) return -1;
            ISET(out, OP_JUMP, (uint8_t)(out->size + 1));
            out->file_addr = pc;
            return 0;
        }
        if (b0 == BC_TICK) {              /* the token is a number here, not a call */
            if (decode_at(dc, pc + 1, word_start, out) < 0) return -1;
            if (out->kind == OP_PRIM) {
                n = prim_name(out->prim_id);
                snprintf(out->call_name, sizeof(out->call_name), "%s", n ? n : "???");
            } else if (out->kind != OP_CALL) {
                return -1;
            }
            ISET(out, OP_TICK, (uint8_t)(out->size + 1));
            out->file_addr = pc;
            return 0;
        }
        out->prim_id = b0;
        if (b0 == BC_FIND) {              /* UIC (hi, lo), length, name */
            if (pc + 3 >= dc->image_size) return -1;
            len = dc->image[pc + 3];
            if (len > MAX_WORD_NAME_LEN || pc + 4 + len > dc->image_size) return -1;
            uic_text((uint16_t)((dc->image[pc + 1] << 8) | dc->image[pc + 2]), unit);
            snprintf(out->call_name, sizeof(out->call_name), "%s%.*s", unit, len,
                (const char *)dc->image + pc + 4);
            ISET(out, OP_FIND, (uint8_t)(4 + len));
            return 0;
        }
        if (b0 == BC_LIT) {
            if (pc+1 >= dc->image_size) return -1;
            ISET(out, OP_LIT, 2);
            out->lit_u = dc->image[pc+1];
            return 0;
        }
        if (b0 == BC_LITNEG) {
            if (pc+1 >= dc->image_size) return -1;
            ISET(out, OP_LITNEG, 2);
            out->lit_s = (int8_t)dc->image[pc+1];
            return 0;
        }
        if (b0 == BC_LIT16) {
            if (pc+2 >= dc->image_size) return -1;
            ISET(out, OP_LIT16, 3);
            out->lit_u = ((uint32_t)dc->image[pc+1] << 8) | dc->image[pc+2];
            return 0;
        }
        if (b0 == BC_LIT32) {
            if (pc+4 >= dc->image_size) return -1;
            ISET(out, OP_LIT32, 5);
            out->lit_u = ((uint32_t)dc->image[pc+1] << 24)
                | ((uint32_t)dc->image[pc+2] << 16)
                | ((uint32_t)dc->image[pc+3] << 8)
                | dc->image[pc+4];
            return 0;
        }
        if (b0 == BC_DOT_QUOTE) {	/* ." ..." - null-terminated */
            i = pc + 1;
            len = 0;
            while (i < (int)dc->image_size && dc->image[i] != 0 && len < 255)
                out->str[len++] = dc->image[i++];
            if (i >= (int)dc->image_size || dc->image[i] != 0) return -1;
            ISET(out, OP_DOT_QUOTE, (uint8_t)(i + 1 - pc));
            out->str_len = len;
            out->str[len] = 0;
            return 0;
        }
        if (b0 == BC_S_QUOTE) {	/* S" - length-prefixed */
            if (pc+1 >= dc->image_size) return -1;
            len = dc->image[pc+1];
            if (pc+2+len > dc->image_size || len > 255) return -1;
            memcpy(out->str, dc->image + pc + 2, (size_t)len);
            ISET(out, OP_S_QUOTE, (uint8_t)(2 + len));
            out->str[len] = 0;
            out->str_len = len;
            return 0;
        }
        if (b0 == BC_LEAVE) {
            if (pc+1 >= dc->image_size) return -1;
            ISET(out, OP_PRIM, 2);
            return 0;
        }
        if (b0 == BC_LOOP || b0 == BC_0BRANCH || b0 == BC_BRANCH || b0 == BC_PLUS_LOOP) {
            if (pc+1 >= dc->image_size) return -1;
            ISET(out,(b0 == BC_LOOP || b0 == BC_PLUS_LOOP) ? OP_LOOP : (b0 == BC_0BRANCH) ? OP_0BRANCH : OP_BRANCH, 2);
            out->branch_target = word_start + dc->image[pc+1];
            return 0;
        }
        out->kind = OP_PRIM; out->size = 1; return 0;
    }

    /* 2-byte token: 1ppppppppppsssss */
    if (pc + 1 >= dc->image_size) return -1;
    tok = ((uint16_t)b0 << 8) | dc->image[pc+1];
    p = (tok >> 5) & 0x3FF;
    s = tok & 0x1F;
    out->kind = OP_CALL; out->size = 2; out->token = tok;
    idx = ((uint32_t)p << 5) | s;
    e = (idx < dc->tok_map_size) ? dc->tok_map[idx] : NULL;
    if (e) {
        snprintf(out->call_name, sizeof(out->call_name), "%.*s", e->name_len, e->name);
    } else {
        snprintf(out->call_name, sizeof(out->call_name), "p%u.s%u", p, s);
    }
    return 0;
}

static int decode_word_raw(const decode_ctx_t *dc, const fs_word_entry_t *e, insn_list_t *out) {
    int i, j;
    uint32_t start, page_end, end, pc;
    decode_insn_t ins, *cur;

    memset(out, 0, sizeof(*out));
    start = word_file_addr(e, dc->tok_storage);
    page_end = ((start / PAGE_SIZE) + 1) * PAGE_SIZE;
    end = word_limit(dc, start);
    out->start = start;

    pc = start;
    while (pc < end) {
        if (dc->image[pc] == 0xFF) break;
        if (decode_at(dc, pc, start, &ins) < 0) {
            memset(&ins, 0, sizeof(ins));
            ins.file_addr = pc;
            ins.size = 1;
            ins.kind = OP_UNKNOWN; ins.branch_idx = -1;
            insn_list_push(out, &ins);
            pc++; break;
        }
        insn_list_push(out, &ins);
        pc += ins.size;
    }
    out->end = pc;

    out->ok_tail = (out->count == 0)
        || out->data[out->count-1].kind == OP_JUMP
        || (out->data[out->count-1].kind == OP_PRIM
            && out->data[out->count-1].prim_id == BC_EXIT)
        || (pc < page_end && dc->image[pc] == 0xFF);

    for (i = 0; i < out->count; i++) {
        cur = &out->data[i];
        if (cur->kind != OP_BRANCH
            && cur->kind != OP_0BRANCH
            && cur->kind != OP_LOOP) continue;
        for (j = 0; j < out->count; j++) {
            if (out->data[j].file_addr == cur->branch_target) {
                cur->branch_idx = j;
                break;
            }
        }
    }
    return 0;
}

/* ====== disassembler ====== */

static void dump_raw(const decode_ctx_t *dc, uint32_t start, uint32_t end) {
    uint32_t a, j, cnt;
    uint8_t c;

    printf("\n");
    for (a = start; a < end; a += 16) {
        cnt = (end - a < 16) ? (end - a) : 16;
        printf("   %08x	 ", a);
        for (j = 0; j < cnt; j++) printf("%02x ", dc->image[a + j]);
        for (j = cnt; j < 16; j++) printf("	 ");
        printf(" |");
        for (j = 0; j < cnt; j++) {
            c = dc->image[a + j];
            putchar((c >= 32 && c < 127) ? c : '.');
        }
        printf("|\n");
    }
}

static void disasm_created(const decode_ctx_t *dc, const fs_word_entry_t *e, int cells, int opts) {
    uint32_t start = word_file_addr(e, dc->tok_storage);
    uint32_t end = start + DODOES_HDR + (uint32_t)cells * 4 + 1;
    uint32_t a, val;
    const uint8_t *p = dc->image + start;
    char does[80];

    printf(">> %.*s	  @ file 0x%06x (page %u, slot %u, tok 0x%04x)	 %u bytes, %d cells\n",
           e->name_len, e->name, start, (e->storage_ref >> 5) & 0x3FF, e->storage_ref & 0x1F,
           e->token_id, end - start, cells);
    if (!created_does(dc, start, does, sizeof(does)))
        snprintf(does, sizeof(does), "no DOES>");
    printf("   +%04x  %06x	%02x %02x %02x %02x     (DODOES)  ; %s\n",
           0, start, p[0], p[1], p[2], p[3], does);
    for (a = start + DODOES_HDR; a + 4 < end; a += 4) {
        p = dc->image + a;
        val = created_cell(dc, a);
        printf("   +%04x  %06x	%02x %02x %02x %02x     CELL     0x%08x  ; %d\n",
               (unsigned)(a - start), a, p[0], p[1], p[2], p[3], val, (int32_t)val);
    }
    printf("   +%04x  %06x	%02x              END\n", (unsigned)(a - start), a, dc->image[a]);
    if (opts & DECODE_OPT_RAW) dump_raw(dc, start, end);
    printf("\n");
}

static void disasm_word(const decode_ctx_t *dc, const fs_word_entry_t *e, int opts) {
    insn_list_t l;
    const decode_insn_t *ins, *t;
    const char *n;
    char esc[ESCAPED_MAX], raw[32], text[ITEM_MAX], comment[128], tt[64];
    uint16_t page = (e->storage_ref >> 5) & 0x3FF;
    uint16_t slot = e->storage_ref & 0x1F;
    int i, b, rpos;

    decode_word_raw(dc, e, &l);

    printf(">> %.*s	  @ file 0x%06x (page %u, slot %u, tok 0x%04x)	 %u bytes, %d insns\n",
           e->name_len, e->name, l.start, page, slot, e->token_id,
           l.end - l.start, l.count);
    if (!l.ok_tail && (opts & DECODE_OPT_WARN))
        printf("   [!] word does not end with EXIT and is not followed by 0xFF padding\n");

    for (i = 0; i < l.count; i++) {
        ins = &l.data[i];
        raw[0] = '\0';
        rpos = 0;
        for (b = 0; b < ins->size && b < 8; b++)
            rpos += snprintf(raw + rpos, sizeof(raw) - (size_t)rpos, "%02x ",
                             dc->image[ins->file_addr + b]);
        text[0] = '\0';
        switch (ins->kind) {
            case OP_CALL:
                snprintf(text, sizeof(text), "%s", ins->call_name);
                break;
            case OP_JUMP:
                snprintf(text, sizeof(text), "JUMP     %s", ins->call_name);
                break;
            case OP_TICK:
                snprintf(text, sizeof(text), "(')      %s", ins->call_name);
                break;
            case OP_FIND:
                snprintf(text, sizeof(text), "FIND     %s", ins->call_name);
                break;
            case OP_PRIM:
            case OP_LOOP:
            case OP_BRANCH:
            case OP_0BRANCH:
                n = prim_name(ins->prim_id);
                if (!n) n = "???";
                if (ins->kind == OP_PRIM) {
                    snprintf(text, sizeof(text), "%s", n);
                } else {
                    snprintf(text, sizeof(text), "%-8s +0x%02x", n,
                        (unsigned)(ins->branch_target - l.start));
                }
                break;
            case OP_LIT:
                snprintf(text, sizeof(text), "LIT	   0x%02x", ins->lit_u);
                break;
            case OP_LITNEG:
                snprintf(text, sizeof(text), "LITNEG   %d", ins->lit_s);
                break;
            case OP_LIT16:
                snprintf(text, sizeof(text), "LIT16	   0x%04x", ins->lit_u);
                break;
            case OP_LIT32:
                snprintf(text, sizeof(text), "LIT32	   0x%08x", ins->lit_u);
                break;
            case OP_DOT_QUOTE:
                escape_str(ins->str, ins->str_len, esc, sizeof(esc));
                snprintf(text, sizeof(text), ".\" \"%s\"", esc);
                break;
            case OP_S_QUOTE:
                escape_str(ins->str, ins->str_len, esc, sizeof(esc));
                snprintf(text, sizeof(text), "S\" \"%s\"", esc);
                break;
            case OP_UNKNOWN:
                snprintf(text, sizeof(text), "???");break;
        }
        comment[0] = '\0';
        if (ins->kind == OP_BRANCH || ins->kind == OP_0BRANCH) {
            if (ins->branch_idx >= 0) {
                t = &l.data[ins->branch_idx];
                tt[0] = '\0';
                if (t->kind == OP_CALL || t->kind == OP_JUMP || t->kind == OP_FIND
                    || t->kind == OP_TICK)
                    snprintf(tt, sizeof(tt), "%s", t->call_name);
                else if (t->kind == OP_PRIM) {
                    n = prim_name(t->prim_id);
                    if (n) snprintf(tt, sizeof(tt), "%s", n);
                }
                snprintf(comment, sizeof(comment), "-> +%04x  %s",
                         (unsigned)(ins->branch_target - l.start), tt);
            } else {
                snprintf(comment, sizeof(comment), "-> +%04x  (past end)",
                         (unsigned)(ins->branch_target - l.start));
            }
        }
        printf("   +%04x  %06x	%-14s  %s",
               (unsigned)(ins->file_addr - l.start), ins->file_addr, raw, text);
        if (comment[0]) printf("  ; %s", comment);
        printf("\n");
    }
    if (opts & DECODE_OPT_RAW) dump_raw(dc, l.start, l.end);
    printf("\n");
    insn_list_free(&l);
}

/* ====== AST for decompiler ====== */

typedef enum {
    ST_SIMPLE, ST_IF, ST_IF_ELSE,
    ST_BEGIN_UNTIL, ST_BEGIN_AGAIN, ST_BEGIN_WHILE_REPEAT, ST_DO
} stmt_kind_t;

typedef struct stmt stmt_t;
struct stmt { stmt_kind_t kind; int insn_idx; stmt_t *body, *body2, *next; };

static stmt_t *new_stmt(stmt_kind_t k) {
    stmt_t *s;

    s = (stmt_t *)calloc(1, sizeof(*s));
    if (!s) no_memory();
    s->kind = k;
    s->insn_idx = -1;

    return s;
}

static void free_stmts(stmt_t *s) {
    stmt_t *n;

    while (s) {
        n = s->next;

        free_stmts(s->body);
        free_stmts(s->body2);
        free(s);

        s = n;
    }
}

static int resolve_target(const decode_insn_t *instrs, int end, uint32_t addr, int from) {
    int i;

    for (i = from + 1; i < end; i++)
        if (instrs[i].file_addr == addr) return i;

    if (end > 0 && addr > instrs[end - 1].file_addr) return end;

    return -1;
}

static stmt_t *parse_stmts(const decode_insn_t *instrs, int start, int end, int skip_first) {
    stmt_t *head = NULL, **tail = &head;
    int i = start, first = 1;
    int j, k, l, t, te, until_j, again_j, while_k, skip_begin;
    uint32_t next_addr;
    const decode_insn_t *ins;
    stmt_t *s;

    while (i < end) {
        ins = &instrs[i];
        skip_begin = skip_first && first;
        first = 0;

        if (!skip_begin) {
            until_j = -1;
            again_j = -1;
            for (j = i + 1; j < end; j++) {
                if (instrs[j].kind == OP_0BRANCH
                    && instrs[j].branch_target == ins->file_addr) {
                        until_j = j;
                        break;
                    }
                if (instrs[j].kind == OP_BRANCH
                    && instrs[j].branch_target == ins->file_addr) {
                        again_j = j;
                        break;
                    }
            }
            if (until_j >= 0) {
                s = new_stmt(ST_BEGIN_UNTIL);
                s->body = parse_stmts(instrs, i, until_j, 1);
                *tail = s; tail = &s->next; i = until_j + 1;
                continue;
            }
            if (again_j >= 0) {
                next_addr = (again_j + 1 < end) ? instrs[again_j + 1].file_addr : 0;
                while_k = -1;
                for (k = i + 1; k < again_j; k++) {
                    if (instrs[k].kind != OP_0BRANCH) continue;

                    if (next_addr && instrs[k].branch_target == next_addr) {
                        while_k = k;
                        break;
                    }
                    if (!next_addr && instrs[k].branch_target > instrs[end - 1].file_addr) {
                        while_k = k;
                        break;
                    }
                }
                if (while_k >= 0) {
                    s = new_stmt(ST_BEGIN_WHILE_REPEAT);
                    s->body	 = parse_stmts(instrs, i, while_k, 1);
                    s->body2 = parse_stmts(instrs, while_k + 1, again_j, 0);
                    *tail = s; tail = &s->next;
                } else {
                    s = new_stmt(ST_BEGIN_AGAIN);
                    s->body = parse_stmts(instrs, i, again_j, 1);
                    *tail = s; tail = &s->next;
                }
                i = again_j + 1; continue;
            }
        }

        if (ins->kind == OP_0BRANCH) {
            t = resolve_target(instrs, end, ins->branch_target, i);
            if (t >= 0) {
                if (t - 1 > i && instrs[t - 1].kind == OP_BRANCH) {
                    te = resolve_target(instrs, end, instrs[t - 1].branch_target, t - 1);
                    if (te > t) {
                        s = new_stmt(ST_IF_ELSE);
                        s->body	 = parse_stmts(instrs, i + 1, t - 1, 0);
                        s->body2 = parse_stmts(instrs, t, te, 0);
                        *tail = s; tail = &s->next; i = te; continue;
                    }
                }
                s = new_stmt(ST_IF);
                s->body = parse_stmts(instrs, i + 1, t, 0);
                *tail = s; tail = &s->next; i = t; continue;
            }
        }

        if (ins->kind == OP_PRIM && ins->prim_id == BC_DO) {	  /* DO */
            l = -1;
            for (j = i + 1; j < end; j++)
                if (instrs[j].kind == OP_LOOP
                    && instrs[j].branch_target == ins->file_addr + ins->size) {
                        l = j;
                        break;
                    }
            if (l >= 0) {
                s = new_stmt(ST_DO);
                s->insn_idx = l;
                s->body = parse_stmts(instrs, i + 1, l, 0);
                *tail = s; tail = &s->next; i = l + 1; continue;
            }
        }

        s = new_stmt(ST_SIMPLE);
        s->insn_idx = i;
        *tail = s; tail = &s->next; i++;
    }
    return head;
}

/* ====== pretty printer ====== */

static int render_inline_insn(const decode_insn_t *ins, char *out, size_t osz) {
    const char *n;
    char esc[ESCAPED_MAX];

    switch (ins->kind) {
        case OP_TICK:
            snprintf(out, osz, "['] %s", ins->call_name);
            return 0;
        case OP_CALL:
        case OP_FIND:
            snprintf(out, osz, "%s", ins->call_name);
            return 0;
        case OP_PRIM:
            n = prim_name(ins->prim_id);
            if (!n) return -1;
            snprintf(out, osz, "%s", n);
            return 0;
        case OP_LIT:
            snprintf(out, osz, "%u", ins->lit_u);
            return 0;
        case OP_LITNEG:
            snprintf(out, osz, "%d", ins->lit_s);
            return 0;
        case OP_LIT16:
            snprintf(out, osz, ins->lit_u >= 0x8000 ? "0x%04x" : "%u", ins->lit_u);
            return 0;
        case OP_LIT32:
            snprintf(out, osz, "0x%08x", ins->lit_u);
            return 0;
        case OP_DOT_QUOTE:
            escape_str(ins->str, ins->str_len, esc, sizeof(esc));
            snprintf(out, osz, ".\" %s\"", esc);
            return 0;
        case OP_S_QUOTE:
            escape_str(ins->str, ins->str_len, esc, sizeof(esc));
            snprintf(out, osz, "S\" %s\"", esc);
            return 0;
        default:
            return -1;
    }
}

/* Render all stmts in a block onto one line, or fail if not possible */
static int render_inline_block(const decode_insn_t *instrs, stmt_t *s, char *out, size_t osz) {
    size_t bl, total = 0;
    int r;
    char buf[ITEM_MAX], inner[ITEM_MAX], b1[ITEM_MAX], b2[ITEM_MAX];

    for (; s; s = s->next) {
        r = -1;
        if (s->kind == ST_SIMPLE) {
            r = render_inline_insn(&instrs[s->insn_idx], buf, sizeof(buf));
        } else if (s->kind == ST_IF) {
            if (render_inline_block(instrs, s->body, inner, sizeof(inner)) == 0) {
                r = snprintf(buf, sizeof(buf), inner[0] ? "if %s then" : "if%s then", inner);
                r = r < (int)sizeof(buf) ? 0 : -1;
            }
        } else if (s->kind == ST_IF_ELSE) {
            if (render_inline_block(instrs, s->body,  b1, sizeof(b1)) == 0 &&
                render_inline_block(instrs, s->body2, b2, sizeof(b2)) == 0) {
                r = snprintf(buf, sizeof(buf), "if %s else %s then", b1, b2);
                r = r < (int)sizeof(buf) ? 0 : -1;
            }
        }
        if (r != 0) return -1;

        bl = strlen(buf);
        if (total + bl + 2 >= osz) return -1;

        if (total > 0) out[total++] = ' ';
        memcpy(out + total, buf, bl); total += bl;
    }
    out[total] = 0;
    return 0;
}

static void emit_pretty(const decode_insn_t *instrs, stmt_t *stmts, int indent, int max_inline) {
    const char *pad = "";
    int k, r, consumed;
    size_t used, need;
    char buf[ITEM_MAX], item[ITEM_MAX], inner[ITEM_MAX], b1[ITEM_MAX], b2[ITEM_MAX];
    stmt_t *cur, *s;

    while (stmts) {									/* try to inline a prefix of consecutive inlineable stmts */
        buf[0] = '\0';
        consumed = 0;
        cur = stmts;
        while (cur) {
            r = -1;
            if (cur->kind == ST_SIMPLE)
                r = render_inline_insn(&instrs[cur->insn_idx], item, sizeof(item));
            else if (cur->kind == ST_IF) {
                if (render_inline_block(instrs, cur->body, inner, sizeof(inner)) == 0) {
                    r = snprintf(item, sizeof(item), inner[0] ? "if %s then" : "if%s then", inner);
                    r = r < (int)sizeof(item) ? 0 : -1;
                }
            } else if (cur->kind == ST_IF_ELSE) {
                if (render_inline_block(instrs, cur->body,	b1, sizeof(b1)) == 0 &&
                    render_inline_block(instrs, cur->body2, b2, sizeof(b2)) == 0) {
                    r = snprintf(item, sizeof(item), "if %s else %s then", b1, b2);
                    r = r < (int)sizeof(item) ? 0 : -1;
                }
            }
            if (r != 0) break;
            used = strlen(buf);
            need = strlen(item) + (used ? 1 : 0);
            if ((int)(indent + used + need) > max_inline) {
                if (consumed == 0) { /* must consume at least one */ }
                else break;
            }
            if (used + need >= sizeof(buf)) break;
            if (consumed > 0) buf[used++] = ' ';
            memcpy(buf + used, item, strlen(item) + 1);
            consumed++;
            cur = cur->next;
        }
        if (consumed > 0) {
            printf("%*s%s\n", indent, pad, buf);
            for (k = 0; k < consumed; k++) stmts = stmts->next;
            continue;
        }
        s = stmts;
        switch (s->kind) {
            case ST_IF:
                printf("%*sif\n", indent, pad);
                emit_pretty(instrs, s->body, indent + 4, max_inline);

                printf("%*sthen\n", indent, pad);
                break;
            case ST_IF_ELSE:
                printf("%*sif\n", indent, pad);
                emit_pretty(instrs, s->body, indent + 4, max_inline);

                printf("%*selse\n", indent, pad);
                emit_pretty(instrs, s->body2, indent + 4, max_inline);

                printf("%*sthen\n", indent, pad);
                break;
            case ST_BEGIN_UNTIL:
                printf("%*sbegin\n", indent, pad);
                emit_pretty(instrs, s->body, indent + 4, max_inline);

                printf("%*suntil\n", indent, pad);
                break;
            case ST_BEGIN_AGAIN:
                printf("%*sbegin\n", indent, pad);
                emit_pretty(instrs, s->body, indent + 4, max_inline);

                printf("%*sagain\n", indent, pad);
                break;
            case ST_BEGIN_WHILE_REPEAT:
                printf("%*sbegin\n", indent, pad);
                emit_pretty(instrs, s->body, indent + 4, max_inline);

                printf("%*swhile\n", indent, pad);
                emit_pretty(instrs, s->body2, indent + 4, max_inline);

                printf("%*srepeat\n", indent, pad);
                break;
            case ST_DO:
                printf("%*sdo\n", indent, pad);
                emit_pretty(instrs, s->body, indent + 4, max_inline);

                printf("%*s%s\n", indent, pad,
                    (instrs[s->insn_idx].prim_id == BC_PLUS_LOOP) ? "+loop" : "loop");
                break;
            default:
                /* should not happen - SIMPLE and short IFs were handled above */
                printf("%*s???\n", indent, pad);
        }
        stmts = stmts->next;
    }
}

static void emit_raw(const decode_insn_t *instrs, stmt_t *stmts, int indent) {
    const char *pad = "";
    char item[ITEM_MAX];
    stmt_t *s;

    for (; stmts; stmts = stmts->next) {
        s = stmts;
        switch (s->kind) {
            case ST_SIMPLE:
                if (render_inline_insn(&instrs[s->insn_idx], item, sizeof(item)) == 0)
                    printf("%*s%s\n", indent, pad, item);
                else
                    printf("%*s???\n", indent, pad);
                break;
            case ST_IF:
                printf("%*sif\n", indent, pad);
                emit_raw(instrs, s->body, indent + 4);

                printf("%*sthen\n", indent, pad);
                break;
            case ST_IF_ELSE:
                printf("%*sif\n", indent, pad);
                emit_raw(instrs, s->body, indent + 4);

                printf("%*selse\n", indent, pad);
                emit_raw(instrs, s->body2, indent + 4);

                printf("%*sthen\n", indent, pad);
                break;
            case ST_BEGIN_UNTIL:
                printf("%*sbegin\n", indent, pad);
                emit_raw(instrs, s->body, indent + 4);

                printf("%*suntil\n", indent, pad);
                break;
            case ST_BEGIN_AGAIN:
                printf("%*sbegin\n", indent, pad);
                emit_raw(instrs, s->body, indent + 4);

                printf("%*sagain\n", indent, pad);
                break;
            case ST_BEGIN_WHILE_REPEAT:
                printf("%*sbegin\n", indent, pad);
                emit_raw(instrs, s->body, indent + 4);

                printf("%*swhile\n", indent, pad);
                emit_raw(instrs, s->body2, indent + 4);

                printf("%*srepeat\n", indent, pad);
                break;
            case ST_DO:
                printf("%*sdo\n", indent, pad);
                emit_raw(instrs, s->body, indent + 4);

                printf("%*s%s\n", indent, pad,
                    (instrs[s->insn_idx].prim_id == BC_PLUS_LOOP) ? "+loop" : "loop");
                break;
        }
    }
}

static void decompile_created(const decode_ctx_t *dc, const fs_word_entry_t *e, int cells, int opts) {
    uint32_t start = word_file_addr(e, dc->tok_storage);
    int i, per_line = (opts & DECODE_OPT_PRETTY) ? 8 : 1;
    char does[80];

    printf("CREATE %.*s", e->name_len, e->name);
    if (created_does(dc, start, does, sizeof(does))) printf("  \\ DOES> from %s", does);
    for (i = 0; i < cells; i++)
        printf("%s%d ,", (i % per_line) ? " " : "\n    ",
               (int32_t)created_cell(dc, start + DODOES_HDR + (uint32_t)i * 4));
    printf("\n\n");
}

static int is_exit(const decode_insn_t *ins) {

    return ins->kind == OP_PRIM && ins->prim_id == BC_EXIT;
}

/* The compiler turned "call, return" into (JUMP). Restore the call and the
 * branch to the end of the word (or EXIT), the parser knows only those. */
static void expand_jumps(insn_list_t *l) {
    insn_list_t out;
    decode_insn_t ins;
    const decode_insn_t *next, *last;
    uint32_t end_addr;
    int i, j, is_target;

    if (l->count == 0) return;
    memset(&out, 0, sizeof(out));
    out.start = l->start;
    out.end = l->end;
    out.ok_tail = l->ok_tail;

    last = &l->data[l->count - 1];
    end_addr = last->file_addr + ((last->kind == OP_JUMP) ? last->size - 1U : 0U);

    for (i = 0; i < l->count; i++) {
        ins = l->data[i];
        if (ins.kind != OP_JUMP) {
            insn_list_push(&out, &ins);
            continue;
        }
        ins.kind = OP_CALL;
        ins.size--;
        insn_list_push(&out, &ins);

        next = (i + 1 < l->count) ? &l->data[i + 1] : NULL;
        if (!next || (i + 2 == l->count && is_exit(next))) continue;	/* the end of the word */

        is_target = 0;
        for (j = 0; j < l->count; j++)
            if ((l->data[j].kind == OP_BRANCH || l->data[j].kind == OP_0BRANCH
                || l->data[j].kind == OP_LOOP)
                && l->data[j].branch_target == next->file_addr) is_target = 1;

        ins.file_addr += ins.size;
        if (is_exit(next) && !is_target) {		/* it was a BRANCH, EXIT only fills the gap */
            ISET(&ins, OP_BRANCH, 2);
            ins.prim_id = BC_BRANCH;
            ins.branch_target = end_addr;
            i++;
        } else {
            ISET(&ins, OP_PRIM, 1);
            ins.prim_id = BC_EXIT;
        }
        insn_list_push(&out, &ins);
    }
    insn_list_free(l);
    *l = out;
}

static void decompile_word(const decode_ctx_t *dc, const fs_word_entry_t *e,
    int opts, int max_inline) {

    int count;
    insn_list_t l;
    stmt_t *tree;

    decode_word_raw(dc, e, &l);
    expand_jumps(&l);
    count = l.count;
    if (count > 0 && l.data[count - 1].kind == OP_PRIM
        && l.data[count - 1].prim_id == BC_EXIT) count--;	/* strip terminal EXIT (it's the `;`) */

    tree = parse_stmts(l.data, 0, count, 0);
    printf(": %.*s\n", e->name_len, e->name);

    if (opts & DECODE_OPT_PRETTY) {
        emit_pretty(l.data, tree, 4, max_inline);
    } else {
        emit_raw   (l.data, tree, 4);
    }
    printf(";\n\n");
    free_stmts(tree);
    insn_list_free(&l);
}

/* ====== public API ====== */

int decode_open(decode_ctx_t *dc, fs_dict_ctx_t *dict) {
    size_t sz = dict->img->flash_size;
    uint16_t page, slot;
    uint32_t i, idx;
    fs_word_entry_t *e;

    if (sz == 0) return -1;

    memset(dc, 0, sizeof(*dc));
    dc->dict = dict;

    dc->image = (uint8_t *)malloc(sz);
    if (!dc->image) return -1;

    safe_fseek(dict->img->fp, 0, SEEK_SET);
    if (fread(dc->image, 1, sz, dict->img->fp) != sz) {
        free(dc->image);
        return -1;
    }
    dc->image_size = sz;

    dc->tok_storage = dict->img->tok_storage;

    dc->n_entries = dict->total_entries;
    dc->entries = (fs_word_entry_t *)calloc(dc->n_entries ? dc->n_entries : 1,
        sizeof(fs_word_entry_t));

    if (!dc->entries) {
        free(dc->image);
        return -1;
    }
    dc->tok_map_size = 32768;
    dc->tok_map = (const fs_word_entry_t **)calloc(dc->tok_map_size, sizeof(fs_word_entry_t *));
    if (!dc->tok_map) {
        free(dc->entries);
        free(dc->image);
        return -1;
    }

    for (i = 0; i < dc->n_entries; i++) {
        if (fs_dict_get_entry(dict, i, &dc->entries[i]) < 0) continue;

        e = &dc->entries[i];
        if (!IS_WORD_ACTIVE(e->flags) || IS_WORD_PRIMITIVE(e->flags)) continue;

        page = (e->storage_ref >> 5) & 0x3FF;
        slot = e->storage_ref & 0x1F;
        idx = ((uint32_t)page << 5) | slot;
        if (idx < dc->tok_map_size) dc->tok_map[idx] = e;
    }
    return 0;
}

void decode_close(decode_ctx_t *dc) {

    free(dc->tok_map); free(dc->entries); free(dc->image);
    memset(dc, 0, sizeof(*dc));
}

void decode_word(decode_ctx_t *dc, const fs_word_entry_t *e, int mode, int opts, int max_inline) {
    int cells = created_cells(dc, word_file_addr(e, dc->tok_storage));
    char unit[UIC_TEXT_LEN];

    if (e->src_uic != UIC_UNASSIGNED) printf("\\ unit %s\n", uic_text(e->src_uic, unit));
    if (cells >= 0) {
        if (mode == DECODE_DISASM)
            disasm_created(dc, e, cells, opts);
        else
            decompile_created(dc, e, cells, opts);
        return;
    }
    if (mode == DECODE_DISASM)
        disasm_word(dc, e, opts);
    else
        decompile_word(dc, e, opts, max_inline);
}

/* "name" shows the words of all units, "[10,1]name" only one of them */
int decode_by_name(decode_ctx_t *dc, const char *name, int mode, int opts, int max_inline) {
    int32_t uic = parse_filename(&name);
    uint32_t i;
    size_t nl = strlen(name);
    int found = -1;
    fs_word_entry_t *e;

    for (i = 0; i < dc->n_entries; i++) {
        e = &dc->entries[i];
        if (!IS_WORD_ACTIVE(e->flags) || IS_WORD_PRIMITIVE(e->flags)) continue;
        if (uic >= 0 && e->src_uic != (uint16_t)uic) continue;
        if (e->name_len == nl && memcmp(e->name, name, nl) == 0) {
            decode_word(dc, e, mode, opts, max_inline);
            found = 0;
        }
    }
    return found;
}

void decode_all(decode_ctx_t *dc, int mode, int opts, int max_inline) {
    uint32_t i;
    fs_word_entry_t *e;

    for (i = 0; i < dc->n_entries; i++) {
        e = &dc->entries[i];
        if (!IS_WORD_ACTIVE(e->flags) || IS_WORD_PRIMITIVE(e->flags)) continue;
        decode_word(dc, e, mode, opts, max_inline);
    }
}
