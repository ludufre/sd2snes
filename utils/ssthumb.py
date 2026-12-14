#!/usr/bin/env python3
import argparse
import struct
import sys
import zlib

STATE_SIZE = 0x50000
VRAM, CGRAM, OAM, PPUREG = 0x20000, 0x40000, 0x40200, 0x45000
BLOCK_OFF = 0x41100
MAGIC = b"STHM"
VERSION = 1
TW, TH = 8, 7
W, H = TW * 8, TH * 8
NT = TW * TH
NPAL = 4
PAL_OFF = 16
SEL_OFF = PAL_OFF + 32 * NPAL
TILE_OFF = SEL_OFF + NT
STHM_SIZE = TILE_OFF + 32 * NT
BACK = 0xFF

BPP = {0: (2, 2, 2, 2), 1: (4, 4, 2, 0), 2: (4, 4, 0, 0), 3: (8, 4, 0, 0),
       4: (8, 2, 0, 0), 5: (4, 2, 0, 0), 6: (4, 0, 0, 0), 7: (0, 0, 0, 0)}

DEPTH = {
    "m0": (4, 1, 5, 2, 10, 7, 11, 8, 9, 6, 3, 0),
    "m1": (4, 1, 5, 2, 9, 7, BACK, BACK, 8, 6, 3, 0),
    "m1p": (5, 2, 6, 3, 9, 0, BACK, BACK, 8, 7, 4, 1),
    "m2": (5, 1, 7, 3, BACK, BACK, BACK, BACK, 6, 4, 2, 0),
    "m7": (BACK, BACK, BACK, BACK, BACK, BACK, BACK, BACK, 4, 2, 1, 0),
}

OBJ_SIZES = (((8, 8), (16, 16)), ((8, 8), (32, 32)), ((8, 8), (64, 64)), ((16, 16), (32, 32)),
             ((16, 16), (64, 64)), ((32, 32), (64, 64)), ((16, 32), (32, 64)), ((16, 32), (32, 32)))


def reg(st, n):
    return st[PPUREG + 2 * n + 1]


def reg2(st, n):
    return st[PPUREG + 2 * n] | st[PPUREG + 2 * n + 1] << 8


def vword(st, a):
    a = (a & 0x7FFF) * 2
    return st[VRAM + a] | st[VRAM + a + 1] << 8


def color(st, i):
    return (st[CGRAM + 2 * i] | st[CGRAM + 2 * i + 1] << 8) & 0x7FFF


def depth_table(mode, bgmode):
    if mode == 0:
        return DEPTH["m0"]
    if mode == 1:
        return DEPTH["m1p"] if bgmode & 0x08 else DEPTH["m1"]
    if mode == 7:
        return DEPTH["m7"]
    return DEPTH["m2"]


def render(st):
    bgmode = reg(st, 0x05)
    mode = bgmode & 7
    tm = reg(st, 0x2C)
    dt = depth_table(mode, bgmode)
    idx = [0] * (W * H)
    dep = [BACK] * (W * H)

    if tm & 0x10:
        obsel = reg(st, 0x01)
        base = (obsel & 7) << 13
        gap = ((obsel >> 3) & 3) + 1
        sizes = OBJ_SIZES[obsel >> 5]
        hi = st[OAM + 512:OAM + 544]
        for s in range(128):
            o = OAM + 4 * s
            x9 = st[o] | ((hi[s >> 2] >> ((s & 3) * 2)) & 1) << 8
            top = (st[o + 1] + 1) & 0xFF
            tile = st[o + 2]
            attr = st[o + 3]
            w, h = sizes[(hi[s >> 2] >> ((s & 3) * 2 + 1)) & 1]
            tile9 = tile | (attr & 1) << 8
            d = dt[8 + ((attr >> 4) & 3)]
            palbase = 128 + ((attr >> 1) & 7) * 16
            for j in range(H):
                dy = (4 * j + 2 - top) & 0xFF
                if dy >= h:
                    continue
                if attr & 0x80:
                    dy = h - 1 - dy
                for i in range(W):
                    dx = (4 * i + 2 - x9) & 0x1FF
                    if dx >= w:
                        continue
                    p = j * W + i
                    if dep[p] != BACK:
                        continue
                    if attr & 0x40:
                        dx = w - 1 - dx
                    col = ((tile9 & 15) + (dx >> 3)) & 15
                    row = (((tile9 >> 4) & 15) + (dy >> 3)) & 15
                    t = row << 4 | col
                    a = base + (gap * 0x1000 if tile9 & 0x100 else 0) + t * 16 + (dy & 7)
                    ci = pix(st, a, 4, 7 - (dx & 7))
                    if ci:
                        idx[p] = palbase + ci
                        dep[p] = d

    if mode != 7:
        nba = reg(st, 0x0B) | reg(st, 0x0C) << 8
        for L in range(4):
            bpp = BPP[mode][L]
            if not bpp or not (tm >> L) & 1:
                continue
            sc = reg(st, 0x07 + L)
            mapbase = (sc & 0xFC) << 8
            chbase = ((nba >> (4 * L)) & 15) << 12
            big = (bgmode >> (4 + L)) & 1
            hires = mode in (5, 6)
            tsz = 16 if big else 8
            wmask = (64 if sc & 1 else 32) * (8 if hires else tsz) - 1
            hmask = (64 if sc & 2 else 32) * tsz - 1
            vstep = 0x800 if (sc & 3) == 3 else 0x400
            hofs = reg2(st, 0x0D + 2 * L) & 0x3FF
            vofs = reg2(st, 0x0E + 2 * L) & 0x3FF
            dl, dh = dt[2 * L], dt[2 * L + 1]
            words = bpp * 4
            if mode == 0:
                cgb, pmul = 32 * L, 4
            elif bpp == 2:
                cgb, pmul = 0, 4
            elif bpp == 4:
                cgb, pmul = 0, 16
            else:
                cgb, pmul = 0, 0
            for j in range(H):
                py = (4 * j + 2 + vofs) & hmask
                ty, fy = py // tsz, py % tsz
                rowa = mapbase + (ty & 31) * 32 + (vstep if ty & 32 else 0)
                for i in range(W):
                    p = j * W + i
                    if dep[p] < dh:
                        continue
                    px = (4 * i + 2 + hofs) & wmask
                    if hires:
                        tx, fx = px >> 3, (px & 7) << 1
                    else:
                        tx, fx = px // tsz, px % tsz
                    e = vword(st, rowa + (tx & 31) + (0x400 if tx & 32 else 0))
                    d = dh if e & 0x2000 else dl
                    if dep[p] <= d:
                        continue
                    ch = e & 0x3FF
                    gy = (tsz - 1 - fy) if e & 0x8000 else fy
                    if hires:
                        gx = (15 - fx) if e & 0x4000 else fx
                    else:
                        gx = (tsz - 1 - fx) if e & 0x4000 else fx
                    ch = (ch + (gy >> 3) * 16 + (gx >> 3)) & 0x3FF
                    ci = pix(st, chbase + ch * words + (gy & 7), bpp, 7 - (gx & 7))
                    if ci:
                        idx[p] = cgb + ((e >> 10) & 7) * pmul + ci
                        dep[p] = d
    return idx, dep


def pix(st, a, bpp, bit):
    ci = 0
    for k in range(bpp // 2):
        w = vword(st, a + 8 * k)
        ci |= ((w >> bit) & 1) << (2 * k)
        ci |= ((w >> (8 + bit)) & 1) << (2 * k + 1)
    return ci


def dist(a, b):
    return (abs((a & 31) - (b & 31)) + abs(((a >> 5) & 31) - ((b >> 5) & 31))
            + abs(((a >> 10) & 31) - ((b >> 10) & 31)))


def canon(st, idx):
    colors, cid = [], {}
    for i in sorted(set(idx)):
        c = color(st, i)
        if c not in colors:
            colors.append(c)
        cid[i] = colors.index(c)
    return colors, cid


def pick(colors, weight):
    w = list(weight)
    pal = []
    while len(pal) < 15:
        best, bk = 0, -1
        for k, v in enumerate(w):
            if v > best:
                best, bk = v, k
        if bk < 0:
            break
        pal.append(colors[bk])
        w[bk] = 0
    return pal


def nearest(colors, pal):
    m, e = [], []
    for c in colors:
        bk, bd = 0, 999
        for k, p in enumerate(pal):
            d = dist(c, p)
            if d < bd:
                bk, bd = k, d
        m.append(bk + 1)
        e.append(bd)
    return m, e


def tile_pixels(idx, t):
    ty, tx = divmod(t, TW)
    return [idx[(ty * 8 + r) * W + tx * 8 + c] for r in range(8) for c in range(8)]


def build(st, idx=None):
    if len(st) < STATE_SIZE:
        raise ValueError("not a .state (%d bytes)" % len(st))
    if idx is None:
        idx, _ = render(st)
    colors, cid = canon(st, idx)
    tiles = [tile_pixels(idx, t) for t in range(NT)]
    pairs = []
    for px in tiles:
        cnt = {}
        for v in px:
            cnt[cid[v]] = cnt.get(cid[v], 0) + 1
        pairs.append(cnt)
    maps = []
    best, sel = [0] * NT, [0] * NT
    out = bytearray(STHM_SIZE)
    for g in range(NPAL):
        group = range(NT)
        if g:
            group = sorted(range(NT), key=lambda t: (-best[t], t))[:NT // (g + 1)]
        w = [0] * len(colors)
        for t in group:
            for k, n in pairs[t].items():
                w[k] += n
        pal = pick(colors, w)
        m, e = nearest(colors, pal)
        maps.append(m)
        for k, c in enumerate(pal):
            struct.pack_into("<H", out, PAL_OFF + 32 * g + 2 * (k + 1), c)
        for t in range(NT):
            s = sum(n * e[k] for k, n in pairs[t].items())
            if not g or s < best[t]:
                best[t], sel[t] = s, g
    out[0:4] = MAGIC
    out[4], out[5], out[6], out[7] = VERSION, TW, TH, NPAL
    out[8], out[9] = reg(st, 0x05), reg(st, 0x2C)
    out[SEL_OFF:SEL_OFF + NT] = bytes(sel)
    for t in range(NT):
        m = maps[sel[t]]
        o = TILE_OFF + 32 * t
        for r in range(8):
            p = [0, 0, 0, 0]
            for c in range(8):
                v = m[cid[tiles[t][r * 8 + c]]]
                for b in range(4):
                    p[b] = (p[b] << 1) | ((v >> b) & 1)
            out[o + 2 * r], out[o + 2 * r + 1] = p[0], p[1]
            out[o + 16 + 2 * r], out[o + 17 + 2 * r] = p[2], p[3]
    return bytes(out)


def decode(block):
    if len(block) < STHM_SIZE or block[:4] != MAGIC or block[4] != VERSION:
        return None
    pals = [struct.unpack_from("<16H", block, PAL_OFF + 32 * g) for g in range(NPAL)]
    out = [None] * (W * H)
    for t in range(NT):
        pal = pals[block[SEL_OFF + t] & (NPAL - 1)]
        ty, tx = divmod(t, TW)
        o = TILE_OFF + 32 * t
        for r in range(8):
            b0, b1, b2, b3 = block[o + 2 * r], block[o + 2 * r + 1], block[o + 16 + 2 * r], block[o + 17 + 2 * r]
            for c in range(8):
                s = 7 - c
                v = (b0 >> s & 1) | (b1 >> s & 1) << 1 | (b2 >> s & 1) << 2 | (b3 >> s & 1) << 3
                out[(ty * 8 + r) * W + tx * 8 + c] = pal[v] if v else None
    return out


def bgr_rgb(c):
    return ((c & 31) * 255 // 31, ((c >> 5) & 31) * 255 // 31, ((c >> 10) & 31) * 255 // 31)


def write_png(path, w, h, pixels, scale=1):
    raw = bytearray()
    for y in range(h * scale):
        raw.append(0)
        for x in range(w * scale):
            c = pixels[(y // scale) * w + x // scale]
            raw += bytes(bgr_rgb(c) if c is not None else (255, 0, 255))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)  # noqa: E731
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w * scale, h * scale, 8, 2, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b""))
    with open(path, "wb") as f:
        f.write(png)


def main():
    ap = argparse.ArgumentParser(description="savestate thumbnail (STHM) reference")
    ap.add_argument("state")
    ap.add_argument("--png", help="the thumbnail built from the state, 4x")
    ap.add_argument("--frame", help="the unquantized 64x56 sample grid, 4x")
    ap.add_argument("--inner", help="the block stored inside the state, 4x")
    ap.add_argument("--block", help="write the built block")
    ap.add_argument("--check", action="store_true", help="compare with the block inside the state")
    a = ap.parse_args()
    st = open(a.state, "rb").read()
    idx, _ = render(st)
    blk = build(st, idx)
    if a.block:
        open(a.block, "wb").write(blk)
    if a.png:
        write_png(a.png, W, H, decode(blk), 4)
    if a.frame:
        write_png(a.frame, W, H, [color(st, v) for v in idx], 4)
    inner = st[BLOCK_OFF:BLOCK_OFF + STHM_SIZE]
    if a.inner:
        d = decode(inner)
        if d is None:
            print("no valid block inside the state", file=sys.stderr)
        else:
            write_png(a.inner, W, H, d, 4)
    if a.check:
        if inner == blk:
            print("match: %d bytes" % STHM_SIZE)
            return 0
        diff = [i for i in range(STHM_SIZE) if inner[i] != blk[i]]
        print("MISMATCH: %d bytes differ, first at +%d (state %02x, built %02x)"
              % (len(diff), diff[0], inner[diff[0]], blk[diff[0]]))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
