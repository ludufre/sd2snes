#!/usr/bin/env python3
"""ovlptr.py <ovlN.elf> <ovlN.dis> [allowed...]

Link-time check of one card overlay (ovl.h): its code must not leave the address of
anything of its own -- a string or table of its .rodata, one of its functions, its AHB
scratch -- in memory that outlives it.

An overlay lives in the block (ptrcache) only until the next overlay, module or READDIR
sort takes it.  An address of its image kept in a global, in a struct of the firmware
(romprops...) or in PSRAM points, from then on, at whatever the block holds; and a string
of the overlay is a COPY of the firmware's literal (the overlay is linked apart from it),
so a resident test by address (romprops.fpga_conf == FPGA_DSP) never matches it.  The
cure is one resident object that both sides name (the overlay is linked against the
firmware's symbols), e.g. the core file names of fpga.h.

What is checked, on the linked overlay: every word store (str/strd/stm) of a register that
may hold an address inside the overlay's image or scratch.  What each register may hold is
followed inside each function, from where it got the address (a literal-pool load, adr,
movw/movt, a mov of one) through every path to the store -- the paths meet at branch
targets, back edges included, until nothing changes; a call forgets r0-r3/ip/lr, and pointer
arithmetic on an address is not followed.  The store is allowed when it goes to the stack
(sp, or a register made from sp) or to the overlay's own .bss slice; anywhere else -- a
resident address, or a pointer the code got from its caller -- it is an error.  Not seen:
an address handed to a resident function that keeps it, or that writes it to PSRAM
(sram_writelong...), and a struct holding one copied by memcpy.

allowed: an exception, for a pointer that only the overlay itself ever reads back (so
that it is used only while the overlay is in the block, at the same address).  Each is
the stored object -- a string's text (with no blank in it), or a symbol name -- listed in
OVL<N>_PTR_OK of ovl/ovl<N>.mk with the reason next to it.  An exception that matches
nothing is an error too (it rots otherwise).

Exit 1 on a hit."""
import os, re, struct, sys

elf_path, dis_path = sys.argv[1:3]
allowed = set(sys.argv[3:])

# ---- minimal ELF32 LE reader (as ovlreach.py) -------------------------------------------
data = open(elf_path, 'rb').read()
shoff, = struct.unpack_from('<I', data, 0x20)
shentsize, shnum, shstrndx = struct.unpack_from('<HHH', data, 0x2e)
secs = []
for i in range(shnum):
    name, typ, flags, addr, off, size, link, info, align, entsize = \
        struct.unpack_from('<IIIIIIIIII', data, shoff + i * shentsize)
    secs.append((name, typ, flags, addr, off, size, link))
shstr = secs[shstrndx][4]
def secname(s):
    return data[shstr + s[0]:data.index(b'\0', shstr + s[0])].decode()
syms = {}
symlist = []
for s in secs:
    if s[1] != 2:   # SHT_SYMTAB
        continue
    stroff = secs[s[6]][4]
    for j in range(s[5] // 16):
        st_name, st_value, st_size, st_info, st_other, st_shndx = \
            struct.unpack_from('<IIIBBH', data, s[4] + j * 16)
        n = data[stroff + st_name:data.index(b'\0', stroff + st_name)].decode()
        if n and not n.startswith('$'):
            syms.setdefault(n, st_value)
            # the overlay's own objects (the firmware's, from --just-symbols, are absolute)
            if 0 < st_shndx < 0xff00 and st_size:
                symlist.append((st_value, st_size, n))

def need(n):
    if n not in syms:
        sys.exit('ovlptr: no %s in %s' % (n, elf_path))
    return syms[n]
img_lo, img_hi = need('__ovl_start'), need('__ovl_scratch_end')
bss = [(s[3], s[3] + s[5]) for s in secs if secname(s) == '.bss']
bss_lo, bss_hi = bss[0] if bss else (0, 0)

def read(addr, size):
    for s in secs:
        if s[1] == 1 and s[3] <= addr and addr + size <= s[3] + s[5]:
            return data[s[4] + addr - s[3]: s[4] + addr - s[3] + size]
    return None

def own(v):
    return v is not None and img_lo <= (v & ~1) < img_hi

def describe(v):
    """the object at v: one of the overlay's symbols, or the text of a string literal"""
    for sa, ss, n in symlist:
        if sa == v or (sa & ~1) == v & ~1 and ss and sa & 1:   # a function: the Thumb bit
            return n
    for sa, ss, n in symlist:
        if sa <= v < sa + ss:
            return '%s+%d' % (n, v - sa)
    b = read(v, max(0, min(64, img_hi - v))) or b''
    t = b.split(b'\0')[0]
    if t and all(32 <= c < 127 for c in t):
        return t.decode()
    return '0x%08x' % v

# ---- the code -----------------------------------------------------------------------
fn_re = re.compile(r'^([0-9a-f]+) <([^>]+)>:$')
ins_re = re.compile(r'^\s*([0-9a-f]+):\t[0-9a-f ]+\t(\S+)\s*(.*)$')
funcs, cur = {}, None
for line in open(dis_path):
    line = line.rstrip('\n')
    m = fn_re.match(line)
    if m:
        cur = funcs.setdefault(m.group(2), [])
        continue
    m = ins_re.match(line)
    if m and cur is not None:
        ops = m.group(3).split('@')[0].split(';')[0].strip()
        cmt = m.group(3)[len(m.group(3).split('@')[0]):]
        cur.append((int(m.group(1), 16), m.group(2), ops, cmt))

REG = r'(r\d+|sl|fp|ip|sp|lr|pc)'
def regs_in(s):
    return re.findall(r'\b' + REG + r'\b', s)
def reglist(s):
    out = []
    m = re.search(r'\{([^}]*)\}', s)
    for part in (m.group(1).split(',') if m else []):
        part = part.strip()
        r = re.match(r'r(\d+)-r(\d+)$', part)
        out += ['r%d' % k for k in range(int(r.group(1)), int(r.group(2)) + 1)] if r else [part]
    return out
def base_mnem(m):
    return m.split('.')[0]
COND = r'(eq|ne|cs|cc|hs|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le|al)?'
NO_DEST = re.compile(r'^(cmp|cmn|tst|teq|b|bl|blx|bx|cbz|cbnz|it\w*|nop|push|pop|stm\w*|str\w*|'
                     r'dmb|dsb|isb|cpsid|cpsie|msr|svc|bkpt|wfi|wfe|tbb|tbh|ldm\w*)' + COND + r'$')
CLOBBER = ['r0', 'r1', 'r2', 'r3', 'ip', 'lr']

UNK = frozenset(['unk'])
def merge(x, y):
    """what a register may hold where two paths meet"""
    return {r: x.get(r, UNK) | y.get(r, UNK) for r in set(x) | set(y)}
def branch_target(ops):
    t = re.search(r'\b([0-9a-f]{6,8})\b', ops)
    return int(t.group(1), 16) if t else None
IT_COUNT = lambda bm: len(bm) - 1 if re.match(r'^it[te]{0,3}$', bm) else 0
verbose = os.environ.get('OVLPTR_VERBOSE')

bad, used, n_st = 0, set(), 0
def scan(fn, ins, entry, report):
    """one pass in address order; entry = what each branch target may see on entry, merged
    from every branch to it (forward and back); returns whether entry grew"""
    global bad, n_st
    grew = False
    val, live, itleft = {}, True, 0
    for a, m, ops, cmt in ins:
        if a in entry:
            val = merge(val, entry[a]) if live else dict(entry[a])
            live = True
        elif not live:
            val, live = {}, True
        bm = base_mnem(m)
        if bm.startswith('.'):
            continue
        cond = itleft > 0
        itleft = max(0, itleft - 1)
        n = IT_COUNT(bm)
        if n:
            itleft = n
            continue
        if cond and re.search(COND[:-1] + r'$', bm):   # inside an IT block: strbhi -> strb
            bm = bm[:-2]
        rs = regs_in(ops)
        # ---- control flow -------------------------------------------------------------
        if bm.startswith(('b', 'cb')) and not bm.startswith(('bl', 'bx', 'bic')):
            t = branch_target(ops)
            if t is not None:
                nv = merge(entry[t], val) if t in entry else dict(val)
                if nv != entry.get(t):
                    entry[t], grew = nv, True
            if bm == 'b' and not cond:
                live = False
            continue
        if bm in ('bx', 'tbb', 'tbh') or (bm.startswith(('pop', 'ldm')) and 'pc' in reglist(ops)) \
           or (bm.startswith(('ldr', 'mov')) and rs and rs[0] == 'pc'):
            if not cond:
                live = False
            continue
        # ---- stores -------------------------------------------------------------------
        if bm.startswith(('strb', 'strh')):          # a byte or a halfword is no address
            if '!' in ops or re.search(r'\],\s*#', ops):
                mm = re.search(r'\[\s*' + REG + r'\b', ops)
                if mm:
                    val.pop(mm.group(1), None)
            continue
        if bm.startswith(('str', 'stm')):
            if bm.startswith('stm'):
                base = ops.split(',')[0].rstrip('!').strip()
                srcs = reglist(ops)
            else:
                mm = re.match(r'(.*?)\[\s*' + REG + r'\b', ops)
                if not mm:
                    continue
                base = mm.group(2)
                srcs = regs_in(mm.group(1))
            bv = frozenset(['stack']) if base == 'sp' else val.get(base, UNK)
            safe = all(x == 'stack' or isinstance(x, int) and (bss_lo <= x < bss_hi or own(x))
                       for x in bv)
            for r in srcs if report else ():
                for v in sorted(x for x in val.get(r, UNK) if isinstance(x, int) and own(x)):
                    n_st += 1
                    if safe:
                        if verbose:
                            print('ovlptr: ok %s+0x%x: %s %s <%s> to %s' % (fn, a - ins[0][0], m,
                                  ops, describe(v), 'the stack' if 'stack' in bv else 'its .bss'))
                        continue
                    what = describe(v)
                    if what in allowed:
                        used.add(what)
                        continue
                    ints = sorted(x for x in bv if isinstance(x, int))
                    where = ('the resident 0x%08x' % ints[0]) if ints and 'unk' not in bv \
                        else 'a pointer from outside (%s)' % base
                    print('ovlptr: ERROR %s+0x%x: %s %s stores the overlay\'s own <%s> into %s'
                          % (fn, a - ins[0][0], m, ops, what, where))
                    bad += 1
            if '!' in ops or re.search(r'\],\s*#', ops):
                val.pop(base, None)
            continue
        # ---- what a register holds ----------------------------------------------------
        if bm in ('bl', 'blx'):
            for r in CLOBBER:
                val.pop(r, None)
            continue
        if bm.startswith(('ldm', 'pop')):
            for r in reglist(ops):
                val.pop(r, None)
            if '!' in ops:
                val.pop(ops.split(',')[0].rstrip('!').strip(), None)
            continue
        if NO_DEST.match(bm) or not rs:
            continue
        d = rs[0]
        new = None
        if bm.startswith('ldr') and re.search(r'\[pc\b', ops):
            t = re.search(r'\(([0-9a-f]+)\b', cmt)
            w = read(int(t.group(1), 16), 4) if t else None
            if w and not bm.startswith(('ldrb', 'ldrh', 'ldrs')):
                new = frozenset([struct.unpack('<I', w)[0]])
        elif bm == 'adr' or (bm.startswith('add') and len(rs) > 1 and rs[1] == 'pc'):
            t = re.search(r'adr\w*\s+\w+,\s*([0-9a-f]+)', cmt) or \
                re.search(r'\b([0-9a-f]{6,8})\b', ops if bm == 'adr' else cmt)
            if t:
                new = frozenset([int(t.group(1), 16)])
        elif bm.startswith('movw'):
            t = re.search(r'#(\d+)', ops)
            new = frozenset([int(t.group(1))]) if t else None
        elif bm.startswith('movt'):
            t = re.search(r'#(\d+)', ops)
            lo = val.get(d, UNK)
            if t and all(isinstance(x, int) for x in lo):
                new = frozenset((int(t.group(1)) << 16) | (x & 0xffff) for x in lo)
        elif bm in ('mov', 'movs') and len(rs) == 2 and '#' not in ops:
            new = frozenset(['stack']) if rs[1] == 'sp' else val.get(rs[1], UNK)
        elif bm.startswith(('add', 'sub')) and len(rs) >= 2 and rs[1] == 'sp':
            new = frozenset(['stack'])
        new = new or UNK
        val[d] = (val.get(d, UNK) | new) if cond else new
        if re.search(r'\],\s*#|\]!', ops) and len(rs) > 1:   # load with writeback
            val.pop(rs[1], None)
    return grew

for fn, ins in funcs.items():
    if re.match(r'__\w+_veneer$', fn):
        continue
    # A may-analysis: what each register may hold (a set of addresses, 'stack', 'unk'), the
    # paths meeting at every branch target; passes until no target learns anything new
    entry = {}
    for k in range(32):
        if not scan(fn, ins, entry, False):
            break
    else:
        sys.exit('ovlptr: %s: no fixed point' % fn)
    scan(fn, ins, entry, True)

for a in sorted(allowed - used):
    print('ovlptr: ERROR exception <%s> (OVL_PTR_OK) matches no store: drop it' % a)
    bad += 1
print('ovlptr: %s: %d functions, %d stores of an own address checked, %d outside'
      % (elf_path.split('/')[-1], len(funcs), n_st, bad))
sys.exit(1 if bad else 0)
