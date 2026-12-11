#!/usr/bin/env python3
"""ovlreach.py <firmware.elf> <firmware.dis> <overlay undef list>
              [--ovl-dis <overlays.dis>] [--game <file.c>:<label>:<label> | <file.c>:<function>]...
              [--session <veneer name>]... <veneer names...>

Link-time check of the card overlay rules (ovl.h), on the final code (after LTO):

 1. nothing reachable from the in-game command server (game_cmd_serve), from the game loops,
    from the USB server (usbint_handler, which the game loop serves too) short of load_rom,
    from an exception/interrupt handler, or from a function a card module reaches through
    its API table (mod_api) may enter an overlay -- in a game the block can hold a session
    module, and a module calling into an overlay would have its own code overwritten.
    load_rom is where a USB boot goes: it drops the session module before anything else.
    The game loops live inside main (msu1_loop inlined under LTO), so they cannot be found
    as a function of the image: --game names them in the SOURCE, as the text between two
    labels or a function's body.  Every function called there is a root, found in the image
    by name; one the image lacks (inlined, static) is followed into its own body in the
    sources of the --game file's directory, so whatever it calls is a root in its place.
    (ovl_ensure also refuses at run time while a module is live.)  The exception is a SESSION
    overlay (--session names its veneers, OVL<N>_SESSION in its .mk): a session module sits at
    the top of the block and such an overlay is built to fit under it (the Makefile checks
    its image against the biggest session module, ovl.c against the live one), so the game
    loops, the in-game command server and the USB server may enter it -- never an
    interrupt handler nor the module API table;
 2. nothing an overlay calls into may reuse ptrcache (READDIR sort, module loader, the
    ZX0 window, the overlay loader itself): the running overlay would be overwritten;
 3. an overlay makes no call through a pointer (--ovl-dis, the overlays' own code): its
    target is out of sight of rules 1-2, and one into another overlay would be refused at
    run time, the feature going quiet.

"Enter an overlay" = reach a veneer (a resident function of the given names) or the
loader.  "Reuse ptrcache" = a function whose literal pool holds an address inside
ptrcache.  Direct calls and tail calls (bl / b) are followed; calls through a function
pointer are not (listed as a warning when a root's closure makes any).  Exit 1 on a hit,
with the call path."""
import re, struct, sys

import os
elf_path, dis_path, undef_path = sys.argv[1:4]
args, games, ovl_dis, session = sys.argv[4:], [], None, set()
while args and args[0].startswith('--'):
    if args[0] == '--game':
        games.append(args[1])
    elif args[0] == '--session':
        session.add(args[1])
    elif args[0] == '--ovl-dis':
        ovl_dis = args[1]
    else:
        sys.exit('ovlreach: unknown option %s' % args[0])
    args = args[2:]
veneers = set(args)
# never return: whatever runs under them never comes back to the caller's code
NORETURN = {'led_panic'}
# leaving the game: load_rom drops the session module (module_drop) before anything else
GAME_EXIT = {'load_rom'}

# ---- symbols and section bytes from the ELF (minimal ELF32 LE reader) ---------------
data = open(elf_path, 'rb').read()
shoff, = struct.unpack_from('<I', data, 0x20)
shentsize, shnum, shstrndx = struct.unpack_from('<HHH', data, 0x2e)
secs = []
for i in range(shnum):
    name, typ, flags, addr, off, size, link, info, align, entsize = \
        struct.unpack_from('<IIIIIIIIII', data, shoff + i * shentsize)
    secs.append((name, typ, flags, addr, off, size, link))
syms = {}          # name -> (addr, size, type)
for name, typ, flags, addr, off, size, link in secs:
    if typ != 2:   # SHT_SYMTAB
        continue
    stroff = secs[link][4]
    for j in range(size // 16):
        st_name, st_value, st_size, st_info, st_other, st_shndx = \
            struct.unpack_from('<IIIBBH', data, off + j * 16)
        n = data[stroff + st_name:data.index(b'\0', stroff + st_name)].decode()
        if n and not n.startswith('$'):
            syms.setdefault(n, (st_value, st_size, st_info & 15))

def read(addr, size):
    for name, typ, flags, saddr, off, ssize, link in secs:
        if typ == 1 and saddr <= addr and addr + size <= saddr + ssize:
            return data[off + addr - saddr: off + addr - saddr + size]
    return None

def base(n):
    return n.split('.')[0]

ptr = syms.get('ptrcache')
if not ptr:
    sys.exit('ovlreach: no ptrcache in %s' % elf_path)
p_lo, p_hi = ptr[0], ptr[0] + max(ptr[1], 8192)

# ---- call graph from the disassembly ------------------------------------------------
fn_re = re.compile(r'^[0-9a-f]+ <([^>]+)>:$')
ref_re = re.compile(r'<([^>+]+)(\+0x[0-9a-f]+)?>')
calls, uses_ptr, indirect = {}, set(), set()
cur = None
for line in open(dis_path):
    line = line.rstrip('\n')
    m = fn_re.match(line)
    if m:
        cur = m.group(1)
        calls.setdefault(cur, set())
        continue
    if cur is None or '\t' not in line:
        continue
    parts = line.split('\t')
    if len(parts) < 3:
        continue
    mnem = parts[2].strip().split()[0] if parts[2].strip() else ''
    if mnem == '.word':
        try:
            v = int(parts[3].strip().split()[0], 16)
        except (IndexError, ValueError):
            continue
        if p_lo <= v < p_hi:
            uses_ptr.add(cur)
        continue
    if mnem.startswith(('b', 'cb')):
        if mnem.startswith(('blx', 'bx')) and '<' not in line:
            if not (len(parts) > 3 and parts[3].strip() == 'lr'):   # bx lr = a return
                indirect.add(cur)
            continue
        m = ref_re.search(line)
        if m and m.group(1) != cur:
            calls[cur].add(m.group(1))

LOADER = {'ovl_ensure', 'ovl_read', 'ovl_enter'}
enter = {f for f in calls if base(f) in veneers or base(f) in LOADER
         or any(base(g) in LOADER for g in calls[f])}
if not enter:
    sys.exit('ovlreach: no veneer found in the firmware (wrong names?)')

def closure(roots, stop=()):
    """BFS; returns {fn: parent} for every function reached"""
    seen = {r: None for r in roots if r in calls}
    todo = list(seen)
    while todo:
        f = todo.pop()
        if f in stop or base(f) in NORETURN:
            continue
        for g in calls.get(f, ()):
            if g not in seen:
                seen[g] = f
                todo.append(g)
    return seen

def path(seen, f):
    out = []
    while f is not None:
        out.append(f)
        f = seen[f]
    return ' <- '.join(out)

bad = 0
# ---- rule 1 --------------------------------------------------------------------------
roots = {'game_cmd_serve': sorted(f for f in calls if base(f) == 'game_cmd_serve')}
roots['usbint_handler'] = sorted(f for f in calls if base(f) == 'usbint_handler')
roots['exception/interrupt handlers'] = sorted(f for f in calls if base(f).endswith('Handler'))
api = [n for n in syms if base(n) == 'mod_api']
mod_fns = []
for n in api:
    a, s, t = syms[n]
    blob = read(a, s) or b''
    for k in range(0, len(blob) - 3, 4):
        v = struct.unpack_from('<I', blob, k)[0] & ~1
        for fn, (fa, fs, ft) in syms.items():
            if ft == 2 and fa & ~1 == v and fn in calls:
                mod_fns.append(fn)
                break
roots['the module API table'] = sorted(set(mod_fns))
# the game loops, from the sources (--game)
C_KEYWORDS = {'if', 'while', 'for', 'switch', 'return', 'sizeof', 'do', 'else', 'case',
              'goto', 'defined', '__attribute__', 'typeof', '_Static_assert'}
src_cache = {}
def c_text(path):
    if path not in src_cache:
        t = open(path, errors='replace').read()
        t = re.sub(r'/\*.*?\*/', lambda m: '\n' * m.group(0).count('\n'), t, flags=re.S)
        t = re.sub(r'//[^\n]*', '', t)
        t = re.sub(r'"(\\.|[^"\\\n])*"', '""', t)
        t = re.sub(r"'(\\.|[^'\\\n])+'", "0", t)
        src_cache[path] = t
    return src_cache[path]
def body_at(t, i):
    """the {...} block starting at the first brace at/after i"""
    i = t.index('{', i)
    depth = 0
    for j in range(i, len(t)):
        depth += {'{': 1, '}': -1}.get(t[j], 0)
        if depth == 0:
            return t[i:j + 1]
    return t[i:]
def fn_body(name, srcdir):
    pat = re.compile(r'^[A-Za-z_][\w \t\*]*?\b%s\s*\([^;{]*\)\s*(__attribute__\s*\(\(.*?\)\)\s*)?\{'
                     % re.escape(name), re.M | re.S)
    for f in sorted(os.listdir(srcdir)):
        if f.endswith('.c'):
            m = pat.search(c_text(os.path.join(srcdir, f)))
            if m:
                return body_at(c_text(os.path.join(srcdir, f)), m.end() - 1)
    return None
def game_roots(spec):
    parts = spec.split(':')
    path, srcdir = parts[0], os.path.dirname(parts[0]) or '.'
    t = c_text(path)
    if len(parts) == 3:
        a = re.search(r'^\s*%s\s*:' % re.escape(parts[1]), t, re.M)
        b = re.search(r'^\s*%s\s*:' % re.escape(parts[2]), t, re.M)
        if not a or not b or b.start() < a.start():
            sys.exit('ovlreach: --game %s: labels not found in %s' % (spec, path))
        text = t[a.end():b.start()]
    else:
        text = fn_body(parts[1], srcdir)
        if text is None:
            sys.exit('ovlreach: --game %s: no function %s in %s' % (spec, parts[1], srcdir))
        if parts[1] in calls:
            return {parts[1]}
    found, seen_src, todo = set(), set(), [text]
    while todo:
        for name in set(re.findall(r'\b([A-Za-z_]\w*)\s*\(', todo.pop())):
            if name in C_KEYWORDS or name in seen_src:
                continue
            seen_src.add(name)
            hit = [f for f in calls if base(f) == name]
            if hit:
                found.update(hit)
            else:
                b = fn_body(name, srcdir)   # inlined or static: what it calls
                if b:
                    todo.append(b)
    if not found:
        sys.exit('ovlreach: --game %s: no function of the image called there' % spec)
    return found
if games:
    roots['the game loops'] = sorted(set().union(*(game_roots(g) for g in games)))
    if os.environ.get('OVLREACH_ROOTS'):
        print('ovlreach: game loop roots: %s' % ' '.join(roots['the game loops']))
# a root that vanished (inlined, renamed) would pass the check unchecked: only the
# interrupt handlers may be absent
REQUIRED = {'game_cmd_serve', 'usbint_handler', 'the module API table', 'the game loops'}
for what, r in roots.items():
    # the overlay entry points themselves are where a hit stops being interesting
    seen = closure(r, stop=enter | ({f for f in calls if base(f) in GAME_EXIT}
                                    if what in ('usbint_handler', 'the game loops') else set()))
    if not seen:
        if what in REQUIRED:
            print('ovlreach: ERROR %s not found in the image (inlined or renamed?), not checked'
                  % what)
            bad += 1
            continue
        print('ovlreach: warning: %s not found in the image, not checked' % what)
    ok = set() if what in ('exception/interrupt handlers', 'the module API table') \
        else {f for f in enter if base(f) in session}
    hits = sorted(f for f in seen if f in enter and f not in ok)
    ind = sorted(f for f in seen if f in indirect)
    print('ovlreach: %-30s %4d functions reached, %d through pointers not followed'
          % (what + ':', len(seen), len(ind)))
    for h in hits:
        print('ovlreach: ERROR %s enters an overlay: %s' % (what, path(seen, h)))
        bad += 1

# ---- rule 2 --------------------------------------------------------------------------
undef = [l.strip() for l in open(undef_path) if l.strip()]
targets = [f for f in calls if base(f) in set(undef)]
seen = closure(targets)
forbid = uses_ptr | enter
hits = sorted(f for f in seen if f in forbid)
print('ovlreach: %-30s %4d functions reached from %d overlay imports, %d through pointers not followed'
      % ('overlay imports:', len(seen), len(targets), len(sorted(f for f in seen if f in indirect))))
for h in hits:
    print('ovlreach: ERROR the overlay reaches a ptrcache user: %s' % path(seen, h))
    bad += 1
# ---- rule 3 --------------------------------------------------------------------------
if ovl_dis:
    cur, n_fn, bad3 = None, 0, 0
    for line in open(ovl_dis):
        line = line.rstrip('\n')
        m = fn_re.match(line)
        if m:
            cur, n_fn = m.group(1), n_fn + 1
            continue
        p = line.split('\t')
        if cur is None or len(p) < 4:
            continue
        mnem, ops = p[2].strip(), p[3].strip()
        # the linker's long-branch stubs into the firmware (__<name>_veneer: ldr pc, [pc])
        # are direct calls to a named function
        if re.match(r'__\w+_veneer$', cur):
            continue
        # blx/bx rN (bx lr is a return), or a load/move into pc (pop/ldm, ldr pc, [sp] return)
        if (mnem.startswith(('blx', 'bx')) and '<' not in line and ops != 'lr') or \
           (mnem.startswith(('ldr', 'mov')) and re.match(r'pc\s*,', ops)
            and not re.match(r'pc\s*,\s*\[sp\]', ops)):
            print('ovlreach: ERROR an overlay calls through a pointer: %s: %s %s' % (cur, mnem, ops))
            bad3 += 1
    print('ovlreach: %-30s %4d functions, %d calls through a pointer' % ('overlay code:', n_fn, bad3))
    bad += bad3
print('ovlreach: ptrcache users: %s' % ', '.join(sorted(uses_ptr)))
sys.exit(1 if bad else 0)
