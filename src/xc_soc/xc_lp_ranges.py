#!/usr/bin/env python3
"""Xeno Crisis Link Play: the one definition of the game state the hash covers (xc_lp_ranges.json).

xc_lp_ranges.json holds what is decided by hand (regions, exclude, hot, chunk_bytes) and what follows from it (sweep,
state, period_frames), so that a reader of the file alone sees the exact hashed words. load() recomputes the derived
part and refuses a stale file; `xc_ranges.py derive` rewrites it.

  regions  the RAM that may hold game state: .data, .bss, the heap up to its high-water mark
  exclude  byte ranges that are not game state (mixer, audio upload, stream builder, ...), each with its reason
  hot      ranges hashed every frame (inside the state, 1 KB at most)
  sweep    regions minus exclude, in whole words (a word with any excluded byte is out): what xc_lp.c walks
  state    the same set: what a model's per-$11 state hash must cover to match what H covers over a period

API (addresses are ints, ranges are half-open [start, end)):
  r = xc_lp_ranges.load(path=None)       # default: xc_lp_ranges.json next to this file
  r.regions, r.exclude, r.hot            # [(start, end, reason)]
  r.sweep, r.state                       # [(start, end)], word aligned, sorted, disjoint
  r.chunk_bytes, r.chunk_words, r.period # sweep chunk per frame, frames per full pass
  r.lo, r.hi                             # span of the regions (snapshot this to extract the state)
  r.state_bytes(snapshot, base=r.lo)     # the state bytes, concatenated, from a RAM snapshot taken at base
  r.contains(addr)                       # addr is hashed state
  r.excluded(addr)                       # the reason, or None

  xc_lp_ranges.py derive [file]          # recompute sweep/state/period_frames into the file
  xc_lp_ranges.py check|info [file]
  xc_lp_ranges.py header [file]          # the C tables of xc_lp.c on stdout (> xc_lp_ranges.h)

xc_lp_ranges.h is generated from the file and kept in the tree with it, so that the build needs no
Python; `make ranges` here writes it again and `make check-ranges` tells when it is stale.
"""
import json, os, sys

DEFAULT = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'xc_lp_ranges.json')
DERIVED = ('sweep', 'state', 'period_frames')


def _int(v):
    return int(v, 0) if isinstance(v, str) else int(v)


def _span(r):
    return _int(r['start']), _int(r['end'])


class Ranges:
    def __init__(self, cfg):
        self.regions = [(*_span(r), r['reason']) for r in cfg['regions']]
        self.exclude = sorted((*_span(r), r['reason']) for r in cfg['exclude'])
        self.chunk_bytes = _int(cfg.get('chunk_bytes', 1024))
        if self.chunk_bytes % 4 or self.chunk_bytes <= 0:
            raise ValueError('chunk_bytes must be a positive multiple of 4')
        self.chunk_words = self.chunk_bytes // 4
        sweep = []
        for lo, hi, _ in self.regions:
            pieces = [(lo, hi)]
            for es, ee, _ in self.exclude:
                nxt = []
                for a, b in pieces:
                    if ee <= a or es >= b:
                        nxt.append((a, b)); continue
                    if es > a: nxt.append((a, es))
                    if ee < b: nxt.append((ee, b))
                pieces = nxt
            for a, b in pieces:
                a = (a + 3) & ~3; b &= ~3
                if b > a: sweep.append((a, b))
        sweep.sort()
        for (a, b), (c, d) in zip(sweep, sweep[1:]):
            if c < b: raise ValueError('overlapping regions at %08X' % c)
        self.sweep = sweep
        self.state = list(sweep)
        self.hot = []
        for r in cfg['hot']:
            a, b = _span(r)
            a &= ~3; b = (b + 3) & ~3
            if not any(sa <= a and b <= sb for sa, sb in sweep):
                raise ValueError('hot range %08X-%08X is not inside the hashed state' % (a, b))
            self.hot.append((a, b, r['reason']))
        if sum(b - a for a, b, _ in self.hot) > 1024:
            raise ValueError('hot set larger than 1 KB')
        total = sum(b - a for a, b in sweep) // 4
        self.period = -(-total // self.chunk_words)
        self.lo = min(a for a, _, _ in self.regions)
        self.hi = max(b for _, b, _ in self.regions)

    def state_bytes(self, snapshot, base=None):
        base = self.lo if base is None else base
        return b''.join(snapshot[a - base:b - base] for a, b in self.state)

    def contains(self, addr):
        return any(a <= addr < b for a, b in self.state)

    def excluded(self, addr):
        for a, b, why in self.exclude:
            if a <= addr < b: return why
        return None

    def derived(self):
        return {'sweep': [{'start': '0x%08X' % a, 'end': '0x%08X' % b} for a, b in self.sweep],
                'state': [{'start': '0x%08X' % a, 'end': '0x%08X' % b} for a, b in self.state],
                'period_frames': self.period}


def load(path=None, check=True):
    cfg = json.load(open(path or DEFAULT))
    r = Ranges(cfg)
    if check and any(k in cfg for k in DERIVED):
        d = r.derived()
        if any(cfg.get(k) != d[k] for k in DERIVED):
            raise ValueError('%s: sweep/state/period_frames are stale; run xc_lp_ranges.py derive' % (path or DEFAULT))
    return r


def header(path=None):
    """The C tables xc_lp.c includes: the hot ranges and the sweep, word pointers, half-open."""
    r = load(path)
    out = ['/* generated by xc_lp_ranges.py header from %s: do not edit */' % os.path.basename(path or DEFAULT),
           '#include <stdint.h>',
           'struct xc_lp_range { const uint32_t* start; const uint32_t* end; };',
           '#define XC_LP_CHUNK_WORDS %du' % r.chunk_words,
           '#define XC_LP_HOT_N %du' % len(r.hot),
           '#define XC_LP_SWEEP_N %du' % len(r.sweep),
           'static const struct xc_lp_range XC_LP_HOT[XC_LP_HOT_N] = {']
    for a, b, why in r.hot:
        out.append('\t{ (const uint32_t*)0x%08Xu, (const uint32_t*)0x%08Xu },   /* %s */' % (a, b, why))
    out.append('};')
    out.append('static const struct xc_lp_range XC_LP_SWEEP[XC_LP_SWEEP_N] = {')
    for a, b in r.sweep:
        out.append('\t{ (const uint32_t*)0x%08Xu, (const uint32_t*)0x%08Xu },   /* %d bytes */' % (a, b, b - a))
    out.append('};')
    return '\n'.join(out) + '\n'


def derive(path=None):
    path = path or DEFAULT
    cfg = json.load(open(path))
    cfg.update(Ranges(cfg).derived())
    open(path, 'w').write(json.dumps(cfg, indent=2) + '\n')


if __name__ == '__main__':
    cmd = sys.argv[1] if len(sys.argv) > 1 else 'info'
    p = sys.argv[2] if len(sys.argv) > 2 else None
    if cmd == 'header':
        sys.stdout.write(header(p))
        sys.exit(0)
    if cmd == 'derive':
        derive(p)
    r = load(p)
    if cmd in ('info', 'derive'):
        print('regions %08X-%08X, hot %d ranges / %d B, state %d ranges / %d B, chunk %d B, period %d frames'
              % (r.lo, r.hi, len(r.hot), sum(b - a for a, b, _ in r.hot), len(r.state),
                 sum(b - a for a, b in r.state), r.chunk_bytes, r.period))
    elif cmd != 'check':
        sys.exit(__doc__)
