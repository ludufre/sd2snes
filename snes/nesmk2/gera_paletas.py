#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
"""gera_paletas.py SAIDA_DIR -- as 3 paletas do player (frente das paletas, 09/12/2026): calculada (a de hoje), TV e RGB.

Gera em SAIDA_DIR:
  pal_calc.hex / pal_tv.hex / pal_rgb.hex   64 cores BGR555 (formato do rtl/nes_pal.hex)
  pal_calc.txt / pal_tv.txt / pal_rgb.txt   indice e RGB de 8 bits
  pal_tabs.inc                              tabelas novas do player: PalTV e PalRGB, cada uma 8 enfases x 64 cores (1 KB); a calculada continua no
                                            pal_emph.inc de sempre (PalEmph), que este roteiro confere (--confere CAMINHO)

1) CALCULADA: a de hoje, refeita aqui com as MESMAS contas do pv6c/.../ferramentas/gen_nes_palette.py (confere byte a byte com o rtl/nes_pal.hex).
   FONTE: NESdev wiki "NTSC video" (Brightness Levels, Color Phases, Composite decoding, Normalizing signals).
2) TV: as mesmas contas, com duas mudancas, ambas da mesma pagina (NESdev wiki "NTSC video", edicao de 10/09/2026):
   - setup de 7,5 IRE ("Normalizing signals"): preto = nivel do $0F + 7.5/140, branco = nivel do $0F + 100/140 (a pagina: "most TVs");
   - matiz: a distorcao de fase diferencial do 2C02G ("Differential Phase Distortion": -5 graus por fileira da paleta), girando a fase da
     fileira x (x = 0..3) em -5*x graus (12 amostras por ciclo = 30 graus por amostra).
3) RGB: o PPU 2C03 (PlayChoice-10, Vs.), tabela de 64 triplas R G B de 3 bits publicada na NESdev wiki "PPU palettes", secao "2C03 and 2C05"
   (edicao de 13/09/2026), com a conversao da pagina C = 255 * DAC / 7.  Enfase nos PPU RGB (mesma pagina): o canal enfatizado vai ao MAXIMO
   (em vez de escurecer os outros, como no 2C02).
Nada copiado de emulador.
Enfase das paletas 1 e 2 (2C02): os canais NAO enfatizados caem para 13/16, a mesma regra do player_lpl/mk_pal_emph.py (FONTE NESdev PPUMASK/NTSC_video).
"""
import math
import sys
from pathlib import Path

LOW = [0.228, 0.312, 0.552, 0.880]
HIGH = [0.616, 0.840, 1.100, 1.100]
T0 = 10.0

# NESdev wiki "PPU palettes", secao "2C03 and 2C05": R G B (0-7), indices $00..$3F
RGB_2C03 = """333 014 006 326 403 503 510 420 320 120 031 040 022 000 000 000
555 036 027 407 507 704 700 630 430 140 040 053 044 000 000 000
777 357 447 637 707 737 740 750 660 360 070 276 077 000 000 000
777 567 657 757 747 755 764 772 773 572 473 276 467 000 000 000""".split()


def ntsc(idx, black, white, gira_fileira):
    level, color = (idx >> 4) & 3, idx & 15
    fil = level
    if color > 13:
        level = 1
    low, high = LOW[level], HIGH[level]
    if color == 0:
        low = high
    if color > 12:
        high = low
    sig = [(high if (color + p) % 12 < 6 else low) for p in range(12)]
    sig = [(s - black) / (white - black) for s in sig]
    d = gira_fileira * fil / 30.0                 # graus -> amostras (12 amostras = 360 graus)
    y = sum(sig) / 12.0
    u = 2.0 * sum(s * math.sin(2 * math.pi * (p + 0.5 - T0 - d) / 12.0) for p, s in enumerate(sig)) / 12.0
    v = 2.0 * sum(s * math.cos(2 * math.pi * (p + 0.5 - T0 - d) / 12.0) for p, s in enumerate(sig)) / 12.0
    r = y + 1.139883 * v
    g = y - 0.394642 * u - 0.580622 * v
    b = y + 2.032062 * u
    clip = lambda c: max(0.0, min(1.0, c))
    return tuple(int(round(clip(c) * 255)) for c in (r, g, b))


def calc():
    return [ntsc(i, 0.312, 1.100, 0.0) for i in range(64)]


def tv():
    preto = LOW[1] + 7.5 / 140.0      # nivel do $0F (= $1D) + setup
    branco = LOW[1] + 100.0 / 140.0
    return [ntsc(i, preto, branco, -5.0) for i in range(64)]


def rgb():
    return [tuple(int(round(255 * int(d) / 7)) for d in t) for t in RGB_2C03]


def bgr555(c):
    r, g, b = c
    return ((b >> 3) << 10) | ((g >> 3) << 5) | (r >> 3)


def emph_rows(pal, modo):
    att = lambda c: (c * 13) >> 4
    rows = []
    for e in range(8):
        row = []
        for c in pal:
            w = bgr555(c)
            r, g, b = w & 31, (w >> 5) & 31, (w >> 10) & 31
            if e:
                if modo == 'rgb':          # PPU RGB: o canal enfatizado vai ao maximo
                    if e & 1: r = 31
                    if e & 2: g = 31
                    if e & 4: b = 31
                else:                      # 2C02: os nao enfatizados caem para 13/16
                    if not (e & 1): r = att(r)
                    if not (e & 2): g = att(g)
                    if not (e & 4): b = att(b)
            row.append(r | (g << 5) | (b << 10))
        rows.append(row)
    return rows


def main():
    out = Path(sys.argv[1]); out.mkdir(parents=True, exist_ok=True)
    pals = [('calc', 'PalEmph', calc(), '2c02'), ('tv', 'PalTV', tv(), '2c02'), ('rgb', 'PalRGB', rgb(), 'rgb')]
    inc = ['; pal_tabs.inc -- GERADO por roteiros/gera_paletas.py (nao editar).  SPDX-License-Identifier: GPL-2.0-only',
           '; Projeto: AndinhoNFS - STormNes (GPL-2.0-only)',
           '; PalTV e PalRGB (a calculada e\' a PalEmph do pal_emph.inc), cada uma 8 enfases x 64 cores BGR555 (1 KB): Pal + (enfase*64 + indice)*2']
    for nome, rot, pal, modo in pals:
        (out / f'pal_{nome}.hex').write_text(''.join('%04X\n' % bgr555(c) for c in pal))
        (out / f'pal_{nome}.txt').write_text(''.join('%02X %3d %3d %3d\n' % ((i,) + c) for i, c in enumerate(pal)))
        palavras = [x for row in emph_rows(pal, modo) for x in row]
        if nome == 'calc':
            if '--confere' in sys.argv:       # a calculada TEM de ser a de hoje (PalEmph do pal_emph.inc)
                import re
                t = Path(sys.argv[sys.argv.index('--confere') + 1]).read_text().split('PalEmph:')[1]
                assert [int(x, 16) for x in re.findall(r'\$([0-9A-F]{4})', t)] == palavras, 'calculada diferente do pal_emph.inc'
                print('calculada = pal_emph.inc (512 palavras)')
            continue
        inc.append(f'{rot}:')
        for i in range(0, 512, 16):
            inc.append('        dw ' + ', '.join('$%04X' % x for x in palavras[i:i + 16]))
    (out / 'pal_tabs.inc').write_text('\n'.join(inc) + '\n')
    for nome, _, pal, _ in pals:
        print('%-5s $22 = RGB %3d %3d %3d  (BGR555 $%04X)' % ((nome,) + pal[0x22] + (bgr555(pal[0x22]),)))


if __name__ == '__main__':
    main()
