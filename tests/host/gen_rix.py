#!/usr/bin/env python3
"""Writes a ROM index (src/romidx_fmt.h, layout 1: the master /sd2snes/romindex.rix and its parts romindexNNN.rix) for
the host test of the search module (run_romidx.sh): what the Link's writer makes, from a list of files in the walk's
order.

    gen_rix.py OUT.rix [--keys] [--unsorted] [--gen N] [--budget N] [--bad-hcrc] [--truncate N] [--drop-part N]
                       [--part-gen N] < list

OUT.rix is the master; the parts go next to it (and older ones past the new count are removed). The list: one file a
line, "<whole path>\\t<size>[\\t<crc32 hex>]" (bytes as cp1252), in the walk's order (a folder's files one after the
other). --budget: a part's records (romidx_fmt.h RIX_PART_BUDGET) smaller, to have parts out of a few files;
--truncate N: part 1 cut at N bytes; --drop-part N: part N not written; --part-gen N: part N of another generation;
--keys: a writer of THE QUICK KEY (minor 1): every file's RIX_E_CRC is a key (RIX_EF_KEY; the list's hex, else one made
from the path), counted in RIX_H_NKEY / RIX_P_NKEY."""
import os
import struct
import sys
import zlib

SEC = 512
BUDGET = 131072
CONS = {"sfc": 1, "smc": 1, "swc": 1, "fig": 1, "sfrom": 2, "bs": 3, "st": 4, "sgb": 5, "gb": 6, "gbc": 7,
        "nes": 8, "sms": 9, "a26": 10}
FOLD = {}
for src, dst in (("ÀÁÂÃÄÅàáâãäå", "a"), ("Çç", "c"), ("ÈÉÊËèéêë", "e"), ("ÌÍÎÏìíîï", "i"), ("Ññ", "n"),
                 ("ÒÓÔÕÖØòóôõöø", "o"), ("ÙÚÛÜùúûü", "u"), ("Ýýÿ", "y")):
    for ch in src:
        FOLD[ch.encode("cp1252")[0]] = ord(dst)


def fold(b):
    out = bytearray()
    for c in b:
        if 0x41 <= c <= 0x5A:
            c += 0x20
        elif c == 0x5F:
            c = 0x20
        else:
            c = FOLD.get(c, c)
        out.append(c)
    return bytes(out)


def section(records):
    """Records packed into whole sectors, none across a sector's end: (bytes, [offset of each record])."""
    out, offs = bytearray(), []
    for r in records:
        if len(out) % SEC + len(r) > SEC:
            out += bytes(SEC - len(out) % SEC)
        offs.append(len(out))
        out += r
    if len(out) % SEC or not out:
        out += bytes(SEC - len(out) % SEC)
    return bytes(out), offs


def part_file(files, num, gen, unsorted, keys=False):
    dirs = []
    for d, *_ in files:
        if not dirs or dirs[-1] != d:
            dirs.append(d)
    numbered, cur = [], -1
    last = None
    for d, *_ in files:
        if d != last:
            cur += 1
            last = d
        numbered.append(cur)
    order = list(range(len(files)))
    if not unsorted:
        order.sort(key=lambda i: (fold(files[i][1]), numbered[i], i))
    drecs = [struct.pack("<HBB", 4 + len(d) + 1, 0, 0) + d + b"\0" for d in dirs]
    dsec, doffs = section(drecs)
    frecs, ncrc = [], 0
    for i in order:
        d, leaf, size, crc = files[i]
        con = CONS[leaf.rpartition(b".")[2].decode("latin1").lower()]
        if keys:
            crc = crc if crc is not None else zlib.crc32(d + b"/" + leaf) & 0xFFFFFFFF
        flags = ((4 if keys else 1) if crc is not None else 0) | (2 if size % 1024 == 512 else 0)
        ncrc += crc is not None
        frecs.append(struct.pack("<HBBHIII", 18 + len(leaf) + 1, flags, con, numbered[i], size, 0x5A2B6000,
                                 crc or 0) + leaf + b"\0")
    fsec, _ = section(frecs)
    dir_off = SEC
    dtab_off = dir_off + len(dsec)
    dtab = b"".join(struct.pack("<I", dir_off + o) for o in doffs)
    dtab_sec = dtab + bytes((-len(dtab)) % SEC)
    file_off = dtab_off + len(dtab_sec)
    total = file_off + len(fsec)
    body = dsec + dtab_sec + fsec
    h = bytearray(SEC)
    h[0:4] = b"RIDP"
    h[4], h[5] = 1, 1 if keys else 0
    struct.pack_into("<HIIIIIIIIIIIHHI", h, 6, SEC, gen, num, len(dirs), len(files), dir_off, len(dsec), dtab_off,
                     len(dtab), file_off, len(fsec), total, 0 if unsorted else 1, 0, 0 if keys else ncrc)
    if keys:
        struct.pack_into("<I", h, 60, ncrc)      # RIX_P_NKEY
    struct.pack_into("<I", h, 160, zlib.crc32(body) & 0xFFFFFFFF)
    struct.pack_into("<I", h, 508, zlib.crc32(bytes(h[:508])) & 0xFFFFFFFF)
    return bytes(h) + body, ncrc


def main():
    args = sys.argv[1:]
    out = args.pop(0)
    opt = lambda k, d=None: int(args[args.index(k) + 1]) if k in args else d
    unsorted = "--unsorted" in args
    gen = opt("--gen", 7)
    budget = opt("--budget", BUDGET)
    files = []
    for line in sys.stdin.buffer.read().split(b"\n"):
        if not line.strip():
            continue
        f = line.split(b"\t")
        path, size = f[0], int(f[1])
        crc = int(f[2], 16) if len(f) > 2 else None
        d, _, leaf = path.rpartition(b"/")
        files.append((d or b"/", leaf, size, crc))
    # the parts: where the walk's order fills RIX_PART_BUDGET (romidx_fmt.h WHERE A PART ENDS)
    parts, cur, cost, last = [], [], 0, None
    for f in files:
        d, leaf = f[0], f[1]
        c = 18 + len(leaf) + 1 + (4 + len(d) + 1 + 4 if d != last or not cur else 0)
        if cur and cost + c > budget:
            parts.append(cur)
            cur, cost = [], 0
            c = 18 + len(leaf) + 1 + 4 + len(d) + 1 + 4
        cur.append(f)
        cost += c
        last = d
    if cur:
        parts.append(cur)
    base = os.path.dirname(out)
    pbytes, ncrc, counts, ndirs, last = 0, 0, [0] * 16, 0, None
    for d, leaf, *_ in files:
        con = CONS[leaf.rpartition(b".")[2].decode("latin1").lower()]
        counts[0] += 1
        counts[con] += 1
        if d != last:
            ndirs += 1
            last = d
    for n, p in enumerate(parts, 1):
        data, nc = part_file(p, n, gen + 1 if opt("--part-gen") == n else gen, unsorted, "--keys" in args)
        ncrc += nc
        pbytes += len(data)
        if n == 1 and "--truncate" in args:
            data = data[:opt("--truncate")]
        path = os.path.join(base, "romindex%03d.rix" % n)
        if opt("--drop-part") == n:
            if os.path.exists(path):
                os.remove(path)
            continue
        open(path, "wb").write(data)
    k = len(parts) + 1
    while os.path.exists(os.path.join(base, "romindex%03d.rix" % k)):
        os.remove(os.path.join(base, "romindex%03d.rix" % k))
        k += 1
    h = bytearray(SEC)
    h[0:4] = b"RIDX"
    keys = "--keys" in args
    h[4], h[5] = 1, 1 if keys else 0
    struct.pack_into("<HIIIIII", h, 6, SEC, gen, 1763856000, ndirs, len(files), len(parts), pbytes)
    struct.pack_into("<IHHII", h, 48, SEC, 0 if unsorted else 1, 0, 0 if keys else ncrc, 1234)
    if keys:
        struct.pack_into("<I", h, 32, ncrc)      # RIX_H_NKEY
    struct.pack_into("<16I", h, 64, *counts)
    h[128:128 + 20] = b"sd2snes+ Link 0.37.0"
    struct.pack_into("<I", h, 508, zlib.crc32(bytes(h[:508])) & 0xFFFFFFFF)
    if "--bad-hcrc" in args:
        h[508] ^= 0xFF
    open(out, "wb").write(bytes(h))
    print("gen_rix: %d files in %d part(s)" % (len(files), len(parts)), file=sys.stderr)


if __name__ == "__main__":
    main()
