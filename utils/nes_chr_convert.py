#!/usr/bin/env python3
"""Reference converter from NES CHR to the SNES tile format (CHR conversion contract of the NES core).

This file is the canonical CONTRACT of the tile conversion between the MCU firmware (src/nes.c,
the C implementation, which writes the pre-converted regions into PSRAM at load time) and the
65816 renderer's test harness (which generates fixtures). Any implementation in
another language MUST produce bytes identical to this one.

Formats:
- NES 2bpp tile (16 B): bytes 0..7 = plane 0 (rows 0..7), bytes 8..15 = plane 1.
- SNES 2bpp tile (16 B): for row r, byte[2r] = plane 0, byte[2r+1] = plane 1 (interleaved).
  Used by the BGs in Mode 0 (2bpp BG -- same size as the NES tile).
- SNES 4bpp tile (32 B): bytes 0..15 = plane0/plane1 pairs per row (same as 2bpp),
  bytes 16..31 = plane2/plane3 pairs per row, ALWAYS ZERO (the NES has only 2 planes).
  Used by the OBJs (SNES sprites are always 4bpp -- 2x the size of the NES tile).

Destination PSRAM regions (written by the MCU at load time):
  0x500000+ = the whole CHR converted to SNES 2bpp (BG)   [size == NES CHR]
  0x600000+ = the whole CHR converted to SNES 4bpp (OBJ)  [size == 2x NES CHR]
(0x400000 is the NESL verification breadcrumb -- do NOT use it.)

CLI usage:
  nes_chr_convert.py input.chr output.bin --bpp 2|4
  nes_chr_convert.py rom.nes output.bin --bpp 2 --from-ines   (extracts the CHR from the .nes first)
"""
import argparse
import sys


def nes_tile_to_snes2(tile: bytes) -> bytes:
    """Tile NES 16 B -> tile SNES 2bpp 16 B (intercala plano 0/1 por linha)."""
    assert len(tile) == 16
    out = bytearray(16)
    for r in range(8):
        out[2 * r] = tile[r]          # plano 0, linha r
        out[2 * r + 1] = tile[8 + r]  # plano 1, linha r
    return bytes(out)


def nes_tile_to_snes4(tile: bytes) -> bytes:
    """Tile NES 16 B -> tile SNES 4bpp 32 B (planos 2/3 zerados)."""
    out = bytearray(32)               # 16..31 ficam 0x00 (planos 2/3)
    out[0:16] = nes_tile_to_snes2(tile)
    return bytes(out)


def convert_chr(data: bytes, bpp: int) -> bytes:
    """Converte um blob CHR NES inteiro (multiplo de 16 B) pro formato SNES pedido."""
    if len(data) % 16 != 0:
        raise ValueError(f"CHR de {len(data)} bytes nao e multiplo de 16")
    conv = nes_tile_to_snes2 if bpp == 2 else nes_tile_to_snes4
    out = bytearray()
    for off in range(0, len(data), 16):
        out += conv(data[off:off + 16])
    return bytes(out)


def chr_from_ines(rom: bytes) -> bytes:
    """Extrai a CHR-ROM de um .nes (iNES; pula trainer se presente)."""
    if rom[:4] != b"NES\x1a":
        raise ValueError("nao e um arquivo iNES")
    prg = rom[4] * 16384
    chr_size = rom[5] * 8192
    off = 16 + (512 if rom[6] & 0x04 else 0) + prg
    if chr_size == 0:
        raise ValueError("ROM usa CHR-RAM (chr=0), nada a converter no load")
    return rom[off:off + chr_size]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("input")
    ap.add_argument("output")
    ap.add_argument("--bpp", type=int, choices=(2, 4), required=True)
    ap.add_argument("--from-ines", action="store_true",
                    help="entrada e um .nes; extrai a CHR-ROM antes de converter")
    args = ap.parse_args()

    data = open(args.input, "rb").read()
    if args.from_ines:
        data = chr_from_ines(data)
    out = convert_chr(data, args.bpp)
    open(args.output, "wb").write(out)
    print(f"{len(data)} B CHR NES -> {len(out)} B SNES {args.bpp}bpp")
    return 0


# Autoteste do contrato: tile de exemplo com todos os padroes de linha distintos.
_T = bytes(range(0x00, 0x08)) + bytes(range(0x80, 0x88))
assert nes_tile_to_snes2(_T) == bytes(
    [0x00, 0x80, 0x01, 0x81, 0x02, 0x82, 0x03, 0x83,
     0x04, 0x84, 0x05, 0x85, 0x06, 0x86, 0x07, 0x87])
assert nes_tile_to_snes4(_T)[16:] == bytes(16)

if __name__ == "__main__":
    sys.exit(main())
