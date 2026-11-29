#!/usr/bin/env python3
"""Deterministic corpus of valid + malformed IPS/BPS patches for the host
harness. Every malformed file models a real way an SD-card patch can be bad
(truncation, absurd sizes, out-of-range references) -- the patcher must fail
CLEAN on all of them: no hang, no write outside the ROM window.
"""
import sys
import zlib
from pathlib import Path


def vli(n):
    """beat/BPS variable-length integer (matches bps_decode_vli)."""
    out = bytearray()
    while True:
        x = n & 0x7F
        n >>= 7
        if n == 0:
            out.append(x | 0x80)
            return bytes(out)
        out.append(x)
        n -= 1


def svli(n):
    """signed delta: (abs << 1) | negative-bit."""
    return vli((abs(n) << 1) | (1 if n < 0 else 0))


def bps(source_size, target_size, actions, footer=True, src=b"", tgt=b"", meta=b""):
    body = b"BPS1" + vli(source_size) + vli(target_size) + vli(len(meta)) + meta + actions
    if footer:
        body += zlib.crc32(src).to_bytes(4, "little")
        body += zlib.crc32(tgt).to_bytes(4, "little")
        body += zlib.crc32(body).to_bytes(4, "little")
    return body


def a_sourceread(ln):        return vli(((ln - 1) << 2) | 0)
def a_targetread(data):      return vli(((len(data) - 1) << 2) | 1) + data
def a_sourcecopy(ln, delta): return vli(((ln - 1) << 2) | 2) + svli(delta)
def a_targetcopy(ln, delta): return vli(((ln - 1) << 2) | 3) + svli(delta)


def main(outdir):
    out = Path(outdir)
    out.mkdir(parents=True, exist_ok=True)

    rom = bytes((i * 7 + 13) & 0xFF for i in range(4096))
    (out / "rom4k.bin").write_bytes(rom)
    # big enough that rom_base + target_size + len(rom) crosses SRAM_SAVE_ADDR
    rom7m = bytes(1024) * (7 * 1024)
    (out / "rom7m.bin").write_bytes(rom7m)

    # -- valid BPS exercising all four actions (incl. the dist==1 RLE path) --
    # target_rel / source_rel are CUMULATIVE across actions (deltas).
    tgt = bytearray()
    acts = bytearray()
    acts += a_sourceread(16);            tgt += rom[0:16]   # out 16
    acts += a_targetread(b"01234567");   tgt += b"01234567" # out 24
    acts += a_sourcecopy(8, 4);          tgt += rom[4:12]   # src_rel 4, out 32
    acts += a_targetcopy(8, 0);          tgt += tgt[0:8]    # tgt_rel 0->8, dist 32
    acts += a_targetcopy(16, 31)                            # tgt_rel 8+31=39 ==
    tgt += bytes([tgt[39]]) * 16                            # out(40)-1 -> RLE fill
    tgt = bytes(tgt)
    (out / "ok-small.bps").write_bytes(
        bps(len(rom), len(tgt), bytes(acts), src=rom, tgt=tgt))
    (out / "ok-small.bps.target").write_bytes(tgt)

    # -- malformed BPS --------------------------------------------------------
    # < 12 bytes: action_end = fsize - 12 underflows; header VLI hits EOF
    (out / "tiny-truncated.bps").write_bytes(b"BPS1\x00")
    # an action VLI starts inside the action region and runs into EOF
    (out / "vli-straddles-eof.bps").write_bytes(
        bps(len(rom), len(rom), b"\x00", footer=False) + b"\x00" * 12)
    # absurd declared target (16 MB) -- must be rejected before any write
    (out / "huge-target.bps").write_bytes(
        bps(len(rom), 0x1000000, a_sourceread(16), src=rom, tgt=b""))
    # target passes the 8 MB cap but rom7m source backup would cross SaveRAM
    (out / "overflow-window.bps").write_bytes(
        bps(len(rom7m), 0x800000, a_sourceread(16), src=rom7m, tgt=b""))
    # writes 32 bytes into a declared 16-byte target
    (out / "target-overrun.bps").write_bytes(
        bps(len(rom), 16, a_targetread(b"X" * 32), src=rom, tgt=b""))
    # SourceCopy reaches past source_size
    (out / "source-oob.bps").write_bytes(
        bps(len(rom), 64, a_sourcecopy(32, len(rom) - 8), src=rom, tgt=b""))

    # -- valid IPS (offsets >= 512 so the copier-header heuristics stay off) --
    recs = bytearray()
    recs += (0x000200).to_bytes(3, "big") + (16).to_bytes(2, "big") + b"ABCDEFGHIJKLMNOP"
    recs += (0x000300).to_bytes(3, "big") + (0).to_bytes(2, "big") \
            + (32).to_bytes(2, "big") + b"\xEE"                      # RLE
    itgt = bytearray(rom)
    itgt[0x200:0x210] = b"ABCDEFGHIJKLMNOP"
    itgt[0x300:0x320] = b"\xEE" * 32
    (out / "ok-small.ips").write_bytes(b"PATCH" + recs + b"EOF")
    (out / "ok-small.ips.target").write_bytes(bytes(itgt))

    # -- the SAME patch, offsets authored against a HEADERED ROM (+512) -------
    # Applying it literally lands 512 bytes too high; the user's "headered"
    # override has to shift every record back down by exactly 512, reproducing
    # ok-small.ips.target.  "headerless" on the same file must NOT shift, so it
    # reproduces the shifted image instead -- the two together prove the
    # override is honoured in both directions and is independent of the ROM's
    # own header (this base is headerless).
    hrecs = bytearray()
    hrecs += (0x000400).to_bytes(3, "big") + (16).to_bytes(2, "big") + b"ABCDEFGHIJKLMNOP"
    hrecs += (0x000500).to_bytes(3, "big") + (0).to_bytes(2, "big") \
             + (32).to_bytes(2, "big") + b"\xEE"                     # RLE
    (out / "headered.ips").write_bytes(b"PATCH" + hrecs + b"EOF")
    htgt = bytearray(rom)
    htgt[0x400:0x410] = b"ABCDEFGHIJKLMNOP"
    htgt[0x500:0x520] = b"\xEE" * 32
    (out / "headered.ips.literal").write_bytes(bytes(htgt))

    # -- malformed IPS --------------------------------------------------------
    # record far beyond the ROM region (and beyond SRAM_SAVE_ADDR)
    (out / "oob-offset.ips").write_bytes(
        b"PATCH" + (0xF00000).to_bytes(3, "big") + (16).to_bytes(2, "big")
        + b"Z" * 16 + b"EOF")
    # truncated at a record boundary: no EOF marker
    (out / "truncated-noeof.ips").write_bytes(b"PATCH" + bytes(recs))

    # -- bps_apply_staged: an image staged from its own file (a BIOS) ---------
    # 64 KB is enough for every path: the engine only ever moves file_buf-sized runs.
    img = bytes((i * 13 + (i >> 8) * 5 + 1) & 0xFF for i in range(0x10000))
    (out / "image64k.bin").write_bytes(img)
    (out / "image64k.smc").write_bytes(bytes(512) + img)        # with a copier header
    other = bytes([img[0] ^ 0xFF]) + img[1:]                    # one byte off: another dump
    (out / "image64k-other.bin").write_bytes(other)

    def staged(parts, src=img, size=len(img)):
        """parts: (action bytes, bytes the action yields) pairs covering the whole image."""
        acts = b"".join(a for a, _ in parts)
        tgt = b"".join(t for _, t in parts)
        return bps(len(src), size, acts, src=src, tgt=tgt), tgt

    lit = bytes((i * 3 + 7) & 0xFF for i in range(700))        # longer than file_buf
    # The literal lands on image[0:700] FIRST; the SourceCopy that follows asks for those
    # very source bytes, so it only comes out right when Source* reads the second copy.
    tgt = bytearray()
    parts = []
    parts.append((a_targetread(lit), lit));                      tgt += lit
    parts.append((a_sourcecopy(600, 0), img[0:600]));            tgt += img[0:600]
    t = bytes(tgt[100:400])
    parts.append((a_targetcopy(300, 100), t));                   tgt += t
    rest = len(img) - len(tgt)
    parts.append((a_sourceread(rest), img[len(tgt):]))
    ok, okt = staged(parts)
    assert len(okt) == len(img)
    (out / "staged-ok.bps").write_bytes(ok)
    (out / "staged-ok.bps.target").write_bytes(okt)
    # made from another image: whole and well-formed, but its source CRC is not this one's
    oth, _ = staged(parts, src=other)
    (out / "staged-othersrc.bps").write_bytes(oth)
    # one byte of the literal flipped on the card: the patch's own CRC no longer holds
    bad = bytearray(ok)
    bad[40] ^= 0x01
    (out / "staged-badcrc.bps").write_bytes(bytes(bad))
    # cut short (a copy that stopped half way)
    (out / "staged-truncated.bps").write_bytes(ok[:len(ok) // 2])
    # a patch that would grow the image
    grow = bps(len(img), len(img) + 0x8000, a_sourceread(len(img)) + a_targetread(bytes(0x8000)),
               src=img, tgt=img + bytes(0x8000))
    (out / "staged-grow.bps").write_bytes(grow)
    # Whole file, right source, but the action stream goes wrong AFTER it wrote 700 bytes
    # of the image: a SourceCopy past the end of the source.  The image must come back.
    midacts = a_targetread(lit) + a_sourcecopy(64, len(img) - 8) + a_sourceread(len(img) - 764)
    (out / "staged-midfail.bps").write_bytes(
        bps(len(img), len(img), midacts, src=img, tgt=b""))
    # ... and one whose actions end before the image is whole
    (out / "staged-short.bps").write_bytes(
        bps(len(img), len(img), a_targetread(lit) + a_sourceread(1000), src=img, tgt=b""))

    # -- conversion patches: conv/<CRC-32 of the image>.bps takes another version of the
    #    image to the one the patch was made from, then the patch goes on --------------
    conv_dir = out / "conv"
    conv_dir.mkdir(exist_ok=True)
    for f in conv_dir.glob("*.bps"):
        f.unlink()

    def version(seed):
        """another version of img: bytes changed inside the 600 that staged-ok.bps
        SourceCopies, so the patch only comes out right from a converted second copy"""
        v = bytearray(img)
        for k in range(0, 0x10000, 997):
            v[k] = (v[k] + seed) & 0xFF
        for k in range(5, 600, 7):
            v[k] ^= seed
        return bytes(v)

    def conversion(src, meta):
        """src -> img: TargetRead of the first 700, a SourceCopy that starts right at the
        write cursor (the edge of what is allowed over the copy), then single-byte
        TargetReads where src differs and SourceReads of the rest"""
        assert src[700:900] == img[700:900]
        acts = a_targetread(img[0:700]) + a_sourcecopy(200, 700)
        o = 900
        while o < len(img):
            e = o
            if src[o] != img[o]:
                acts += a_targetread(img[o:o + 1]); o += 1
                continue
            while e < len(img) and src[e] == img[e]: e += 1
            acts += a_sourceread(e - o); o = e
        return bps(len(src), len(img), acts, src=src, tgt=img, meta=meta)

    def put_conv(name, src, patch):
        (out / name).write_bytes(src)
        (out / (name[:-4] + ".smc")).write_bytes(bytes(512) + src)
        (conv_dir / ("%08X.bps" % zlib.crc32(src))).write_bytes(patch)

    # converted, then patched: the target of staged-ok.bps
    v = version(0x21)
    put_conv("image64k-conv.bin", v, conversion(v, b"ja"))
    # the conversion's metadata is the menu's language ("en"): left as it is
    v = version(0x33)
    put_conv("image64k-conv-same.bin", v, conversion(v, b"en"))
    # a conversion with one byte flipped on the card: its own CRC no longer holds
    v = version(0x45)
    bad = bytearray(conversion(v, b"ja")); bad[40] ^= 0x01
    put_conv("image64k-conv-bad.bin", v, bytes(bad))
    # a whole conversion to some other image than the patch's source
    v = version(0x57)
    put_conv("image64k-conv-elsewhere.bin", v,
             bps(len(v), len(v), a_targetread(b"Z") + a_sourceread(len(v) - 1),
                 src=v, tgt=b"Z" + v[1:], meta=b"ja"))
    # a valid conversion with a SourceCopy BEHIND the write cursor: right over the image,
    # refused over the copy, after the image was converted -- the image has to come back
    # as the file has it
    v = bytearray(img); v[0:300] = bytes(300); v[300:600] = img[700:1000]; v = bytes(v)
    back = (a_targetread(img[0:700]) + a_sourcecopy(300, 300)
            + a_sourcecopy(len(img) - 1000, 400))
    put_conv("image64k-conv-back.bin", v, bps(len(v), len(img), back, src=v, tgt=img, meta=b"ja"))

    # every conversion above that claims img really makes it (a reference apply)
    def ref_apply(p, src):
        pos = 4
        def rd():
            nonlocal pos
            d, sh = 0, 1
            while True:
                x = p[pos]; pos += 1
                d += (x & 0x7F) * sh
                if x & 0x80: return d
                sh <<= 7; d += sh
        rd(); rd(); m = rd(); pos += m
        t = bytearray(); srel = trel = 0
        while pos < len(p) - 12:
            d = rd(); a, ln = d & 3, (d >> 2) + 1
            if a == 0: t += src[len(t):len(t) + ln]
            elif a == 1: t += p[pos:pos + ln]; pos += ln
            else:
                d2 = rd(); dl = -(d2 >> 1) if d2 & 1 else d2 >> 1
                if a == 2: srel += dl; t += src[srel:srel + ln]; srel += ln
                else:
                    trel += dl
                    for _ in range(ln): t.append(t[trel]); trel += 1
        return bytes(t)
    for f in ("image64k-conv.bin", "image64k-conv-same.bin", "image64k-conv-back.bin"):
        src = (out / f).read_bytes()
        assert ref_apply((conv_dir / ("%08X.bps" % zlib.crc32(src))).read_bytes(), src) == img, f
    assert ref_apply(ok, img) == okt

    print(f"corpus written to {out}/")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "corpus")
