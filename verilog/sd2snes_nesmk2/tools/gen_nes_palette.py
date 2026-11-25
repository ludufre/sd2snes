#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
"""
gen_nes_palette.py -- generate the 64-colour NES (2C02, NTSC) palette from the public description of the NTSC signal.

FONTE (only): NESdev wiki, "NTSC video" (ref/web/nes_NTSC_video.html), sections "Brightness Levels", "Color Phases",
"Composite decoding" and "Normalizing signals", and "PPU palettes" (ref/web/nes_PPU_palettes.html) for the meaning of $xY.
No emulator, no palette file and no code of another project was read or used.

What it does, step by step (the formulas are the ones of the page):
  1. terminated voltages of the page:  low  = 0.228 0.312 0.552 0.880 (levels 0-3), high = 0.616 0.840 1.100 1.100
     colour $xY: level = x (0-3), phase wave number Y; $x0 emits the HIGH level only; $xD..$xF emit the LOW level only;
     $xE/$xF are forced to level 1 (= $1D, black).
  2. colour $xY (1 <= Y <= 12) is a square wave that is HIGH for 6 of the 12 samples of a colour-burst cycle: HIGH when (Y + p) % 12 < 6 (p = sample).
  3. composite decoding (YUV): Y = mean of the 12 samples; U = 2 * mean(signal * sin(w(p - t0))), V = 2 * mean(signal * cos(w(p - t0))),
     w = 2 pi / 12; the 2.0 is the page's "chroma saturation correction".  t0 is fixed by the page's statement that the colour burst
     (pure -U) is the phase of wave 8: wave 8 is HIGH on samples 4..9, its centre is at p = 7.0, and -U must point there, so t0 = 10.
  4. normalisation (the page's example): signal = (signal - 0.312) / (1.100 - 0.312)   (black = level $1D/$0F, white = level $20/$30).
  5. YUV -> RGB with the page's matrix: R = Y + 1.139883 V;  G = Y - 0.394642 U - 0.580622 V;  B = Y + 2.032062 U;  clip to [0,1].
  6. 8 bits: round(c * 255); SNES CGRAM word: BGR555 = (B>>3)<<10 | (G>>3)<<5 | (R>>3) (the format of nes_pal.hex).
Not modelled (the page says they are optional): differential phase distortion, emphasis (done by the PPU model/player), the 7.5 IRE setup.

usage: gen_nes_palette.py OUT.hex [--rgb OUT.txt]
"""
import math
import sys

LOW = [0.228, 0.312, 0.552, 0.880]
HIGH = [0.616, 0.840, 1.100, 1.100]
BLACK, WHITE = 0.312, 1.100
T0 = 10.0


def wave(color, p):
    return (color + p) % 12 < 6


def entry(idx):
    level, color = (idx >> 4) & 3, idx & 15
    if color > 13:
        level = 1                       # $xE / $xF: forced to level 1
    low, high = LOW[level], HIGH[level]
    if color == 0:
        low = high                      # only the HIGH level
    if color > 12:
        high = low                      # only the LOW level
    sig = [(high if wave(color, p) else low) for p in range(12)]
    sig = [(s - BLACK) / (WHITE - BLACK) for s in sig]
    y = sum(sig) / 12.0
    u = 2.0 * sum(s * math.sin(2 * math.pi * (p + 0.5 - T0) / 12.0) for p, s in enumerate(sig)) / 12.0
    v = 2.0 * sum(s * math.cos(2 * math.pi * (p + 0.5 - T0) / 12.0) for p, s in enumerate(sig)) / 12.0
    r = y + 1.139883 * v
    g = y - 0.394642 * u - 0.580622 * v
    b = y + 2.032062 * u
    clip = lambda c: max(0.0, min(1.0, c))
    return tuple(int(round(clip(c) * 255)) for c in (r, g, b))


def main():
    out = sys.argv[1]
    rgb = [entry(i) for i in range(64)]
    with open(out, "w") as f:
        for r, g, b in rgb:
            f.write("%04X\n" % (((b >> 3) << 10) | ((g >> 3) << 5) | (r >> 3)))
    if "--rgb" in sys.argv:
        with open(sys.argv[sys.argv.index("--rgb") + 1], "w") as f:
            for i, (r, g, b) in enumerate(rgb):
                f.write("%02X %3d %3d %3d\n" % (i, r, g, b))


if __name__ == "__main__":
    main()
