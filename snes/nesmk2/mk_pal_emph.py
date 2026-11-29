#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
# mk_pal_emph.py NES_PAL.HEX SAIDA.INC -- tabela do player: 8 enfases x 64 cores (BGR555), a partir da MESMA paleta do core (verilog/sd2snes_nesmk2/nes_pal.hex).
# Enfase (NTSC: bit 0 = vermelho, 1 = verde, 2 = azul): os canais NAO enfatizados caem para 13/16 (aproximacao do 2C02; FONTE NESdev PPUMASK/NTSC_video).
import sys
pal = [int(l, 16) for l in open(sys.argv[1]) if l.strip()]
assert len(pal) == 64
att = lambda c: (c * 13) >> 4
out = ['; SPDX-License-Identifier: GPL-2.0-only',
       '; pal_emph.inc -- gerado por snes/nesmk2/mk_pal_emph.py (GPL-2.0-only). PalEmph + (enfase*64 + indice)*2 = cor BGR555',
       '; Projeto: AndinhoNFS - STormNes (GPL-2.0-only)']
out.append('PalEmph:')
for e in range(8):
    row = []
    for c in pal:
        r, g, b = c & 31, (c >> 5) & 31, (c >> 10) & 31
        if e:
            if not (e & 1): r = att(r)
            if not (e & 2): g = att(g)
            if not (e & 4): b = att(b)
        row.append(r | (g << 5) | (b << 10))
    for i in range(0, 64, 16):
        out.append('        dw ' + ', '.join('$%04X' % x for x in row[i:i + 16]))
open(sys.argv[2], 'w').write('\n'.join(out) + '\n')
