#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 digitalfate. See LICENSE in the root of the project.
"""
fdecomp - Forth decompiler + disassembler for the custom threaded VM.

Reads image file directly: parses superblock, filesystem, DICT.SYS.

Usage:
  fdecomp.py IMAGE [--list|--disasm|--decompile] [--raw] [--fs-ls] [--dict FILE] [WORD...]

  --list      list words in DICT.SYS
  --disasm    disassemble (default) with addresses + bytes + branch targets
  --decompile reconstruct high-level Forth source
  --raw       add hex+ASCII dump of each word (matches your original .txt format)
  --fs-ls     list files in the FS
  --dict FILE use external dict (e.g. extracted DICT.SYS) instead of reading from image
  WORD ...    specific words (default: all active colon words)
"""
import sys, struct
from dataclasses import dataclass, field
from typing import Optional, List

# --- global.h constants ------------------------------------------------------

FLASH_MAGIC        = 0xC001C0DE
PAGE_SIZE          = 256
SECTOR_SIZE        = 4096
DIR_ENTRY_SIZE     = 64
MAX_FILE_SECTORS   = 14
MAX_FILENAME_LEN   = 32
PAGES_PER_SECTOR   = 16
ENTRIES_PER_PAGE   = 4
INVALID_SECTOR     = 0xFFFF
INDIRECT_FLAG      = 0x8000
SECTOR_NUM_MASK    = 0x7FFF
DATA_PTRS_PER_IND  = 2047      # 2048 - 1 (slot 2047 = next indirect)
INDIRECT_NEXT_IDX  = 2047
UIC_DICT           = 0x0001    # MAKE_UIC(0, 1)
UIC_UNASSIGNED     = 0xFFFF

# --- prims_def.h -------------------------------------------------------------

PRIMS = {
    0x20:'+',0x21:'-',0x22:'*',0x23:'/',0x24:'MOD',0x25:'/MOD',
    0x26:'AND',0x27:'OR',0x28:'XOR',0x29:'INVERT',
    0x2C:'=',0x2D:'<',0x2E:'>',0x2F:'0=',
    0x30:'DUP',0x31:'DROP',0x32:'SWAP',0x33:'OVER',0x34:'ROT',
    0x35:'@',0x36:'!',0x37:'C@',0x38:'C!',
    0x39:'>R',0x3A:'R>',0x3B:'R@',
    0x3C:'.',0x3D:'KEY?',0x3E:'KEY',0x3F:'EMIT',
    0x40:'LIT',0x41:'LITNEG',0x42:'LIT16',0x43:'LIT32',
    0x44:'."',0x45:'S"',
    0x49:'J',0x4A:'DO',0x4B:'LOOP',
    0x4C:'?BRANCH',0x4D:'BRANCH',0x4E:'EXECUTE',0x4F:'EXIT',
    0x50:'REWRITE',0x51:'PROGRAM',0x52:'REWRITE-END',
}

# --- big-endian helpers ------------------------------------------------------

def u16be(buf, off=0):  return struct.unpack('>H', buf[off:off+2])[0]
def u32be(buf, off=0):  return struct.unpack('>I', buf[off:off+4])[0]

def s8(v):  return v - 256 if v >= 128 else v

# --- superblock --------------------------------------------------------------

def parse_superblock(image):
    """Superblock is at page 1 (offset 0x100), see check_superblock()."""
    for pnum in (1, 0):                   # just in case it was put into page 0
        off = pnum * PAGE_SIZE
        if off + 24 > len(image):
            continue
        magic = u32be(image, off)
        if magic == FLASH_MAGIC:
            return dict(
                tok_storage = u32be(image, off + 4),
                tok_bitmap  = u32be(image, off + 8),
                fs_offset   = u32be(image, off + 12),
                dir_secs    = u32be(image, off + 16),
                flash_size  = u32be(image, off + 20),
            )
    # diagnostics: show what is seen in page 0 and page 1
    p0 = image[0:24].hex() if len(image) >= 24 else '?'
    p1 = image[PAGE_SIZE:PAGE_SIZE+24].hex() if len(image) >= PAGE_SIZE+24 else '?'
    raise ValueError(
        f'superblock magic 0x{FLASH_MAGIC:08x} not found at page 1 or 0\n'
        f'  page 0: {p0}\n'
        f'  page 1: {p1}'
    )

# --- filesystem --------------------------------------------------------------

@dataclass
class FsEntry:
    dir_id:    int
    sectors:   List[int]
    flags:     int
    name:      str
    slot:      int

    @property
    def is_free(self):     return (self.flags & 0x01) != 0
    @property
    def is_deleted(self):  return (self.flags & 0x80) == 0
    @property
    def is_active(self):   return not self.is_free and not self.is_deleted

    @property
    def uic_str(self):
        if self.dir_id == UIC_UNASSIGNED: return '[*,*]'
        return f'[{self.dir_id >> 8},{self.dir_id & 0xFF}]'

def parse_fs_entry(raw, slot):
    if len(raw) < 64: raw = raw + b'\xFF' * (64 - len(raw))
    dir_id  = u16be(raw, 0)
    sectors = [u16be(raw, 2 + i*2) for i in range(MAX_FILE_SECTORS)]
    flags_u8 = raw[30]
    name_len = raw[31]
    if name_len > MAX_FILENAME_LEN:
        name_len = 0 if (flags_u8 & 0x01) else MAX_FILENAME_LEN
    name = raw[32:32+name_len].decode('ascii', errors='replace')
    return FsEntry(dir_id, sectors, flags_u8, name, slot)

def parse_fs_entries(image, fs_offset, dir_secs):
    entries = []
    dir_page_start = fs_offset // PAGE_SIZE
    total_pages = dir_secs * PAGES_PER_SECTOR
    for p in range(total_pages):
        off = (dir_page_start + p) * PAGE_SIZE
        page = image[off:off + PAGE_SIZE]
        if len(page) < PAGE_SIZE:
            break
        for j in range(ENTRIES_PER_PAGE):
            slot = p * ENTRIES_PER_PAGE + j
            entries.append(parse_fs_entry(page[j*64:(j+1)*64], slot))
    return entries

def find_file(entries, uic, name):
    for e in entries:
        if e.is_active and e.dir_id == uic and e.name == name:
            return e
    return None

def read_indirect_ptr(image, ind_phys_sec, ptr_idx):
    ind_page  = ind_phys_sec * PAGES_PER_SECTOR + (ptr_idx >> 7)
    byte_off  = (ptr_idx & 0x7F) * 2
    off = ind_page * PAGE_SIZE + byte_off
    return u16be(image, off)

def read_file(image, entry: FsEntry) -> bytes:
    """Read all pages of a file in file order, trimming trailing 0xFF pages."""
    pages = []
    for s in entry.sectors:
        if s == INVALID_SECTOR: break
        if s & INDIRECT_FLAG:
            phys = s & SECTOR_NUM_MASK
            while phys != INVALID_SECTOR:
                for ptr_idx in range(DATA_PTRS_PER_IND):
                    data_phys = read_indirect_ptr(image, phys, ptr_idx)
                    if data_phys == INVALID_SECTOR:
                        continue
                    for p in range(PAGES_PER_SECTOR):
                        off = (data_phys * PAGES_PER_SECTOR + p) * PAGE_SIZE
                        pages.append(image[off:off + PAGE_SIZE])
                next_ind = read_indirect_ptr(image, phys, INDIRECT_NEXT_IDX)
                phys = (next_ind & SECTOR_NUM_MASK) if next_ind != INVALID_SECTOR else INVALID_SECTOR
        else:
            for p in range(PAGES_PER_SECTOR):
                off = (s * PAGES_PER_SECTOR + p) * PAGE_SIZE
                pages.append(image[off:off + PAGE_SIZE])
    while pages and all(b == 0xFF for b in pages[-1]):
        pages.pop()
    return b''.join(pages)

def count_file_pages(image, entry: FsEntry) -> int:
    data = read_file(image, entry)
    if not data: return 0
    return (len(data) + PAGE_SIZE - 1) // PAGE_SIZE

# --- word dictionary ---------------------------------------------------------

@dataclass
class WordEntry:
    token_id:    int
    storage_ref: int
    src_uic:     int
    flags:       int
    name:        str
    src_file:    str
    file_addr:   int            # absolute file offset of word's bytecode

    @property
    def page(self):   return (self.storage_ref >> 5) & 0x3FF
    @property
    def socket(self): return self.storage_ref & 0x1F
    @property
    def tok_addr(self): return (self.page << 8) + (self.socket << 3)

    @property
    def is_free(self):      return (self.flags & 0x01) != 0
    @property
    def is_deleted(self):   return (self.flags & 0x80) == 0
    @property
    def is_active(self):    return not self.is_free and not self.is_deleted
    @property
    def is_immediate(self): return (self.flags & 0x02) == 0
    @property
    def is_smudged(self):   return (self.flags & 0x04) == 0
    @property
    def is_primitive(self): return (self.flags & 0x08) == 0

def parse_word_entries(data: bytes, tok_storage_offset: int) -> List[WordEntry]:
    out = []
    for off in range(0, len(data) - 63, 64):
        c = data[off:off+64]
        token_id, storage_ref, src_uic = struct.unpack('>HHH', c[:6])
        flags_u8 = c[6]
        flags_s8 = s8(flags_u8)
        is_free    = (flags_u8 & 0x01) != 0
        is_deleted = flags_s8 >= 0
        if is_free or is_deleted:
            continue
        name_len = min(c[7], 24)
        name = c[8:8+name_len].decode('ascii', errors='replace')
        src = bytearray()
        for i in range(32):
            ch = c[32+i]
            if ch in (0xFF, 0x00): break
            src.append(ch)
        src = src.decode('ascii', errors='replace')
        page   = (storage_ref >> 5) & 0x3FF
        socket = storage_ref & 0x1F
        file_addr = tok_storage_offset + (page << 8) + (socket << 3)
        out.append(WordEntry(token_id, storage_ref, src_uic, flags_u8,
                             name, src, file_addr))
    return out

def load_entries_from_image(image):
    sb = parse_superblock(image)
    entries_fs = parse_fs_entries(image, sb['fs_offset'], sb['dir_secs'])
    dict_entry = find_file(entries_fs, UIC_DICT, 'DICT.SYS')
    if dict_entry is None:
        raise ValueError('DICT.SYS not found in image (UIC [0,1])')
    dict_data = read_file(image, dict_entry)
    return parse_word_entries(dict_data, sb['tok_storage']), sb, entries_fs

def load_entries_from_file(path, tok_storage_offset=0x2000):
    """Load from a standalone DICT.SYS dump (fallback)."""
    data = open(path, 'rb').read()
    return parse_word_entries(data, tok_storage_offset)

# --- world -------------------------------------------------------------------

class World:
    def __init__(self, image: bytes, entries: List[WordEntry]):
        self.image = image
        self.entries = entries
        self.by_file_addr = {}   # file_addr -> WordEntry (for word boundary)
        self.by_tok_addr  = {}   # tok_addr  -> WordEntry (for token resolution)
        self.by_name      = {}
        for e in entries:
            if e.is_active and not e.is_primitive:
                self.by_file_addr[e.file_addr] = e
                self.by_tok_addr[e.tok_addr]   = e
                self.by_name[e.name]           = e
        self.sorted_file_addrs = sorted(self.by_file_addr.keys())

    def resolve_token(self, page: int, socket: int) -> str:
        tok_addr = (page << 8) + (socket << 3)
        e = self.by_tok_addr.get(tok_addr)
        return e.name if e else f'p{page}.s{socket}'

    def next_word_addr(self, file_start: int) -> Optional[int]:
        for a in self.sorted_file_addrs:
            if a > file_start: return a
        return None

# --- instruction model + decoder ---------------------------------------------

@dataclass
class Instr:
    addr:        int
    size:        int
    op:          str
    text:        str
    args:        dict = field(default_factory=dict)
    target_addr: Optional[int] = None
    comment:     str = ''

def fmt_str(s: str) -> str:
    out = []
    for ch in s:
        if   ch == '\x1b': out.append('\\e')
        elif ch == '\n':   out.append('\\n')
        elif ch == '\r':   out.append('\\r')
        elif ch == '\t':   out.append('\\t')
        elif ch == '\\':   out.append('\\\\')
        elif ch == '"':    out.append('\\"')
        elif 32 <= ord(ch) < 127: out.append(ch)
        else:              out.append(f'\\x{ord(ch):02x}')
    return ''.join(out)

def decode_at(w: World, pc: int, word_start: int) -> Instr:
    b0 = w.image[pc]

    if b0 < 0x20:                                                # sys-slot
        name = w.resolve_token(0, b0)
        return Instr(pc, 1, 'CALL', name, {'name': name})

    if b0 < 0x80:                                                # primitive
        if b0 == 0x40:                                           # LIT u8
            v = w.image[pc+1]
            return Instr(pc, 2, 'LIT', f'LIT      0x{v:02x}',
                         {'v': v}, comment=f'({v})')
        if b0 == 0x41:                                           # LITNEG s8
            v = s8(w.image[pc+1])
            return Instr(pc, 2, 'LITNEG', f'LITNEG   {v}', {'v': v})
        if b0 == 0x42:                                           # LIT16 u16 BE
            v = u16be(w.image, pc+1)
            ins = Instr(pc, 3, 'LIT16', f'LIT16    0x{v:04x}', {'v': v})
            if v >= 0x8000:
                p, s = (v >> 5) & 0x3FF, v & 0x1F
                ins.comment = f'({w.resolve_token(p, s)})'
            else:
                ins.comment = f'({v})'
            return ins
        if b0 == 0x43:                                           # LIT32 u32 BE
            v = u32be(w.image, pc+1)
            ins = Instr(pc, 5, 'LIT32', f'LIT32    0x{v:08x}', {'v': v})
            if 0x8000 <= v <= 0xFFFF:
                p, s = (v >> 5) & 0x3FF, v & 0x1F
                ins.comment = f'(token {w.resolve_token(p, s)})'
            return ins
        if b0 == 0x44:                                           # ."  bytes 0x00
            i = pc + 1
            while w.image[i] != 0: i += 1
            s = w.image[pc+1:i].decode('latin-1')
            return Instr(pc, i + 1 - pc, '."', f'." "{fmt_str(s)}"', {'str': s})
        if b0 == 0x45:                                           # S"  len bytes
            n = w.image[pc+1]
            s = w.image[pc+2:pc+2+n].decode('latin-1')
            return Instr(pc, 2 + n, 'S"', f'S" "{fmt_str(s)}"', {'str': s})
        if b0 in (0x4B, 0x4C, 0x4D):                             # LOOP/?BRANCH/BRANCH
            off = w.image[pc+1]
            op = PRIMS[b0]
            return Instr(pc, 2, op, f'{op:8s} +0x{off:02x}',
                         {'off': off, 'target': word_start + off})
        op = PRIMS.get(b0, f'?{b0:02x}')
        return Instr(pc, 1, op, op)

    # token (2 bytes BE): 1ppppppppppsssss
    tok = (b0 << 8) | w.image[pc+1]
    p, s = (tok >> 5) & 0x3FF, tok & 0x1F
    name = w.resolve_token(p, s)
    return Instr(pc, 2, 'CALL', name, {'name': name, 'tok': tok})

def decode_word(w: World, start: int):
    """Decode word from `start` (file offset). Returns (instrs, endpc, ok_tail)."""
    page_end = ((start // PAGE_SIZE) + 1) * PAGE_SIZE
    nxt = w.next_word_addr(start)
    end = min(nxt, page_end) if nxt is not None else page_end

    instrs = []
    pc = start
    while pc < end:
        if w.image[pc] == 0xFF:                     # padding marker between instructions
            break
        ins = decode_at(w, pc, start)
        instrs.append(ins)
        pc += ins.size

    ok_tail = (not instrs) or (instrs[-1].op == 'EXIT') or (pc < page_end and w.image[pc] == 0xFF)
    return instrs, pc, ok_tail

def annotate_targets(instrs):
    by_addr = {ins.addr: ins for ins in instrs}
    for ins in instrs:
        if 'target' not in ins.args: continue
        t = ins.args['target']
        ins.target_addr = t
        tgt = by_addr.get(t)
        if tgt is not None:
            ins.comment = f'-> +{t - instrs[0].addr:04x}  {tgt.text.split()[0]}'
        else:
            ins.comment = f'-> +{t - instrs[0].addr:04x}  (past end)'

# --- hex dump (matches your .txt format) -------------------------------------

def hexdump(data, base_addr, width=16):
    for i in range(0, len(data), width):
        chunk = data[i:i+width]
        hx = ' '.join(f'{b:02x}' for b in chunk)
        asc = ''.join(chr(b) if 32 <= b < 127 else '.' for b in chunk)
        yield f'{base_addr + i:08x}  {hx:<{width*3-1}}  |{asc}|'

# --- disassembler ------------------------------------------------------------

def disasm_word(w: World, e: WordEntry, show_raw=False):
    start = e.file_addr
    instrs, endpc, ok_tail = decode_word(w, start)
    annotate_targets(instrs)

    word_len = endpc - start
    print(f'>> {e.name}   @ file 0x{start:06x} '
          f'(page {e.page}, slot {e.socket}, tok 0x{e.token_id:04x})'
          f'   {word_len} bytes, {len(instrs)} insns')

    if not ok_tail:
        print(f'   [!] word does not end with EXIT and is not followed by 0xFF padding')

    for ins in instrs:
        off = ins.addr - start
        raw = ' '.join(f'{b:02x}' for b in w.image[ins.addr:ins.addr+ins.size])
        com = f'   ; {ins.comment}' if ins.comment else ''
        print(f'   +{off:04x}  {ins.addr:06x}  {raw:15s}  {ins.text}{com}')

    if show_raw:
        print()
        for line in hexdump(w.image[start:endpc], start):
            print(f'   {line}')
    print()

# ---------- pretty printer ---------------------------------------------------

def render_inline_item(s, max_len):
    """Try to render one statement inline. Returns text or None."""
    k = s[0]
    if k == 'SIMPLE':
        return fmt_instr(s[1])
    if k == 'IF':
        body = render_inline_full(s[1], max_len - 10)
        if body is None:
            return None
        return f'if {body} then' if body else 'if then'
    if k == 'IF-ELSE':
        b1 = render_inline_full(s[1], max_len - 20)
        if b1 is None: return None
        b2 = render_inline_full(s[2], max_len - 20)
        if b2 is None: return None
        return f'if {b1} else {b2} then'
    return None                       # loops are never inlined

def render_inline_prefix(stmts, max_len):
    """Longest run of inlineable statements starting at index 0.
    Returns (text, count) or (None, 0)."""
    parts, total = [], 0
    for s in stmts:
        p = render_inline_item(s, max_len - total - 1)
        if p is None:
            break
        parts.append(p)
        total += len(p) + 1
        if total > max_len:
            parts.pop()
            break
    if not parts:
        return (None, 0)
    return (' '.join(parts), len(parts))

def render_inline_full(stmts, max_len):
    """Render *all* stmts as one line, or None if not possible."""
    text, count = render_inline_prefix(stmts, max_len)
    if count == len(stmts) and count > 0:
        return text
    return None

def emit_pretty(stmts, indent, out, max_inline=80):
    """Pretty-print: group SIMPLE runs, inline short if-blocks, keep loops multiline."""
    ind = '    ' * indent
    i = 0
    while i < len(stmts):
        text, count = render_inline_prefix(stmts[i:], max_inline - len(ind))
        if count > 0:
            out.append(f'{ind}{text}')
            i += count
            continue
        s = stmts[i]
        k = s[0]
        if k == 'IF':
            out.append(f'{ind}if')
            emit_pretty(s[1], indent + 1, out, max_inline)
            out.append(f'{ind}then')
        elif k == 'IF-ELSE':
            out.append(f'{ind}if')
            emit_pretty(s[1], indent + 1, out, max_inline)
            out.append(f'{ind}else')
            emit_pretty(s[2], indent + 1, out, max_inline)
            out.append(f'{ind}then')
        elif k == 'BEGIN-UNTIL':
            out.append(f'{ind}begin')
            emit_pretty(s[1], indent + 1, out, max_inline)
            out.append(f'{ind}until')
        elif k == 'BEGIN-AGAIN':
            out.append(f'{ind}begin')
            emit_pretty(s[1], indent + 1, out, max_inline)
            out.append(f'{ind}again')
        elif k == 'BEGIN-WHILE-REPEAT':
            out.append(f'{ind}begin')
            emit_pretty(s[1], indent + 1, out, max_inline)
            out.append(f'{ind}while')
            emit_pretty(s[2], indent + 1, out, max_inline)
            out.append(f'{ind}repeat')
        elif k == 'DO':
            out.append(f'{ind}do')
            emit_pretty(s[1], indent + 1, out, max_inline)
            out.append(f'{ind}loop')
        elif k == 'SIMPLE':
            out.append(f'{ind}{fmt_instr(s[1])}')
        i += 1

# --- high-level decompiler ---------------------------------------------------

def _resolve_target(instrs, end, target_addr, i):
    """Return index in instrs[..end) matching target_addr, or end if target is past range."""
    for k in range(i + 1, end):
        if instrs[k].addr == target_addr:
            return k
    if end > 0 and target_addr > instrs[end - 1].addr:
        return end            # 'then' at end of range (e.g. before LOOP or stripped EXIT)
    return None

def parse(instrs, start, end, skip_begin_at_start=False):
    stmts = []
    i = start
    first = True
    while i < end:
        ins = instrs[i]
        skip_begin = skip_begin_at_start and first
        first = False

        # --- BEGIN..UNTIL / BEGIN..AGAIN / BEGIN..WHILE..REPEAT ---
        if not skip_begin:
            until_j = again_j = None
            for j in range(i+1, end):
                if instrs[j].op == '?BRANCH' and instrs[j].target_addr == ins.addr:
                    until_j = j; break
                if instrs[j].op == 'BRANCH' and instrs[j].target_addr == ins.addr:
                    again_j = j; break

            if until_j is not None:
                body = parse(instrs, i, until_j, skip_begin_at_start=True)
                stmts.append(('BEGIN-UNTIL', body)); i = until_j + 1; continue

            if again_j is not None:
                # WHILE's ?branch jumps *after* REPEAT (i.e. to again_j+1)
                if again_j + 1 < len(instrs):
                    next_addr = instrs[again_j + 1].addr
                else:
                    next_addr = None      # nothing after REPEAT -> treat as past-end

                while_k = None
                for k in range(i+1, again_j):
                    if instrs[k].op != '?BRANCH' or instrs[k].target_addr is None:
                        continue
                    if next_addr is not None and instrs[k].target_addr == next_addr:
                        while_k = k; break
                    if next_addr is None and instrs[k].target_addr > instrs[end - 1].addr:
                        while_k = k; break

                if while_k is not None:
                    b1 = parse(instrs, i, while_k, skip_begin_at_start=True)
                    b2 = parse(instrs, while_k + 1, again_j)
                    stmts.append(('BEGIN-WHILE-REPEAT', b1, b2))
                else:
                    b = parse(instrs, i, again_j, skip_begin_at_start=True)
                    stmts.append(('BEGIN-AGAIN', b))
                i = again_j + 1; continue

        # --- IF / IF-ELSE-THEN ---
        if ins.op == '?BRANCH' and ins.target_addr is not None:
            t_idx = _resolve_target(instrs, end, ins.target_addr, i)
            if t_idx is not None:
                # IF-ELSE detection: instruction right before target must be BRANCH
                if t_idx - 1 > i and instrs[t_idx - 1].op == 'BRANCH':
                    then_end_addr = instrs[t_idx - 1].target_addr
                    then_end = _resolve_target(instrs, end, then_end_addr, t_idx - 1)
                    if then_end is not None and then_end > t_idx:
                        stmts.append(('IF-ELSE',
                                      parse(instrs, i+1, t_idx - 1),
                                      parse(instrs, t_idx, then_end)))
                        i = then_end; continue
                # plain IF
                stmts.append(('IF', parse(instrs, i+1, t_idx)))
                i = t_idx; continue

        # --- DO..LOOP ---
        if ins.op == 'DO':
            l = None
            for j in range(i+1, end):
                if instrs[j].op == 'LOOP' and instrs[j].target_addr == ins.addr + ins.size:
                    l = j; break
            if l is not None:
                stmts.append(('DO', parse(instrs, i+1, l)))
                i = l + 1; continue

        stmts.append(('SIMPLE', ins))
        i += 1
    return stmts

def fmt_instr(ins: Instr) -> str:
    if ins.op == 'CALL':   return ins.args['name']
    if ins.op in ('LIT', 'LITNEG'): return str(ins.args['v'])
    if ins.op == 'LIT16':
        v = ins.args['v']
        return f'{v:#06x}' if v >= 0x8000 else str(v)
    if ins.op == 'LIT32':  return f'{ins.args["v"]:#010x}'
    if ins.op in ('."', 'S"'):
        return f'{ins.op} {fmt_str(ins.args["str"])}"'
    return ins.op.lower()

def emit(stmts, indent, out):
    ind = '    ' * indent
    for s in stmts:
        k = s[0]
        if k == 'SIMPLE':
            out.append(f'{ind}{fmt_instr(s[1])}')
        elif k == 'IF':
            out.append(f'{ind}if'); emit(s[1], indent+1, out); out.append(f'{ind}then')
        elif k == 'IF-ELSE':
            out.append(f'{ind}if'); emit(s[1], indent+1, out)
            out.append(f'{ind}else'); emit(s[2], indent+1, out)
            out.append(f'{ind}then')
        elif k == 'BEGIN-UNTIL':
            out.append(f'{ind}begin'); emit(s[1], indent+1, out); out.append(f'{ind}until')
        elif k == 'BEGIN-AGAIN':
            out.append(f'{ind}begin'); emit(s[1], indent+1, out); out.append(f'{ind}again')
        elif k == 'BEGIN-WHILE-REPEAT':
            out.append(f'{ind}begin'); emit(s[1], indent+1, out)
            out.append(f'{ind}while'); emit(s[2], indent+1, out)
            out.append(f'{ind}repeat')
        elif k == 'DO':
            out.append(f'{ind}do'); emit(s[1], indent+1, out); out.append(f'{ind}loop')

def decompile_word(w, e, pretty=True, max_inline=80):
    instrs, _, _ = decode_word(w, e.file_addr)
    annotate_targets(instrs)
    if instrs and instrs[-1].op == 'EXIT':
        instrs = instrs[:-1]
    tree = parse(instrs, 0, len(instrs))
    out = [f': {e.name}']
    if pretty:
        emit_pretty(tree, 1, out, max_inline)
    else:
        emit(tree, 1, out)
    out.append(';')
    print('\n'.join(out))
    print()

# --- commands ----------------------------------------------------------------

def cmd_list(w: World):
    print(f'{"file@":>8}  {"tok":>6}  {"p:s":>7}  {"flags":5s}  {"source":30s}  name')
    print('-' * 90)
    for e in sorted(w.entries, key=lambda x: x.file_addr):
        if not e.is_active: continue
        fl = ('I' if e.is_immediate else '.') + \
             ('H' if e.is_smudged   else '.') + \
             ('P' if e.is_primitive else 'F')
        src = e.src_file if e.src_file else '<console>'
        print(f'{e.file_addr:#08x}  {e.token_id:#06x}  '
              f'{e.page:3d}:{e.socket:<3d}  {fl:5s}  {src:30s}  {e.name}')

def cmd_fs_ls(image, entries_fs):
    print(f'{"slot":>4}  {"uic":>7}  {"flags":5s}  {"sectors":>7}  {"size":>8}  name')
    print('-' * 70)
    for e in entries_fs:
        if not e.is_active: continue
        fl = ('S' if (e.flags & 0x02) == 0 else '-') + \
             ('B' if (e.flags & 0x04) == 0 else 'T') + \
             ('P' if (e.flags & 0x08) == 0 else '-')
        try:
            pages = count_file_pages(image, e)
        except Exception:
            pages = 0
        n_sec = sum(1 for s in e.sectors if s != INVALID_SECTOR)
        print(f'{e.slot:4d}  {e.uic_str:>7}  {fl:5s}  {n_sec:7d}  {pages*256:8d}  {e.name}')

# --- main --------------------------------------------------------------------

def main():
    args = sys.argv[1:]
    if not args:
        print(__doc__); return

    mode = 'disasm'
    show_raw = False
    fs_ls = False
    dict_file = None
    pretty = True
    max_inline = 80
    files, names = [], []

    i = 0
    while i < len(args):
        a = args[i]
        if   a == '--list':       mode = 'list'
        elif a == '--disasm':     mode = 'disasm'
        elif a == '--decompile':  mode = 'decompile'
        elif a == '--raw':        show_raw = True
        elif a == '--fs-ls':      fs_ls = True
        elif a == '--pretty':     pretty = True
        elif a == '--no-pretty':  pretty = False
        elif a == '--dict':
            i += 1
            if i >= len(args):
                print('error: --dict requires an argument'); return
            dict_file = args[i]
        elif a == '--max-inline':
            i += 1
            if i >= len(args):
                print('error: --max-inline requires an argument'); return
            try:
                max_inline = int(args[i])
            except ValueError:
                print(f'error: --max-inline expects an integer, got {args[i]!r}'); return
        elif a.startswith('-'):
            print(f'unknown option: {a}'); return
        elif not files:
            files.append(a)
        else:
            names.append(a)
        i += 1

    if not files:
        print(__doc__); return

    image_path = files[0]
    try:
        image = open(image_path, 'rb').read()
    except OSError as ex:
        print(f'error: cannot open {image_path}: {ex}'); return

    # --- superblock ---
    try:
        sb = parse_superblock(image)
    except ValueError as ex:
        print(f'error: {ex}'); return

    if len(image) < sb['flash_size']:
        print(f'[!] image truncated: {len(image)} bytes < flash_size {sb["flash_size"]}')

    # --- filesystem directory ---
    entries_fs = parse_fs_entries(image, sb['fs_offset'], sb['dir_secs'])

    if fs_ls:
        cmd_fs_ls(image, entries_fs)
        return

    # --- dictionary ---
    if dict_file:
        try:
            entries = load_entries_from_file(dict_file, sb['tok_storage'])
        except OSError as ex:
            print(f'error: cannot open {dict_file}: {ex}'); return
    else:
        try:
            entries = load_entries_from_image(image)[0]
        except ValueError as ex:
            print(f'error: {ex}'); return

    w = World(image, entries)

    if mode == 'list':
        cmd_list(w); return

    # --- pick target words ---
    if names:
        targets = []
        for n in names:
            e = w.by_name.get(n)
            if e is None:
                print(f'// word not found: {n}')
            else:
                targets.append(e)
    else:
        targets = [e for e in entries if e.is_active and not e.is_primitive]

    if not targets:
        print('// no matching words')
        return

    for e in sorted(targets, key=lambda x: x.file_addr):
        if mode == 'disasm':
            disasm_word(w, e, show_raw)
        elif mode == 'decompile':
            decompile_word(w, e, pretty, max_inline)


if __name__ == '__main__':
    main()
