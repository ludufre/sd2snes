#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
# mk_aux_hex.py NES_PAL.HEX SAIDA.HEX -- inicializacao COMPLETA (1024 x 18 bits) da BRAM auxiliar do nes_xl_frame: zeros, paleta do NES (64 cores BGR555) em $200-$23F.
# O XST ignora $readmemh com faixa ("partially initialized ... ignored", WARNING:Xst:2319): a memoria tem de ser inicializada inteira.
import sys
pal = [l.strip() for l in open(sys.argv[1]) if l.strip()]
assert len(pal) == 64
mem = ['00000'] * 1024
for i, c in enumerate(pal): mem[512 + i] = '%05X' % int(c, 16)
open(sys.argv[2], 'w').write('\n'.join(mem) + '\n')
