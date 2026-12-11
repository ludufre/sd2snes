#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
# mk_aux_hex.py NES_PAL.HEX SAIDA.HEX [TV.HEX RGB.HEX] -- inicializacao COMPLETA (1024 x 18 bits) da BRAM auxiliar do nes_xl_frame: zeros e as paletas
# do NES (64 cores BGR555 cada): $200-$23F a calculada; com TV e RGB (paleta no core, 09/12/2026): $240-$27F a TV, $280-$2BF a RGB e $2C0-$2FF de novo a
# calculada (o registro de 2 bits nunca vale 3, mas se valer a cor e' a calculada e nao preto).  Sem TV/RGB a saida e' a de sempre (beta 1).
# O XST ignora $readmemh com faixa ("partially initialized ... ignored", WARNING:Xst:2319): a memoria tem de ser inicializada inteira.
import sys


def le(caminho):
    pal = [l.strip() for l in open(caminho) if l.strip()]
    assert len(pal) == 64, caminho
    return pal


pal = le(sys.argv[1])
tabs = [pal] + ([le(sys.argv[3]), le(sys.argv[4]), pal] if len(sys.argv) > 3 else [])
mem = ['00000'] * 1024
for k, t in enumerate(tabs):
    for i, c in enumerate(t):
        mem[512 + 64 * k + i] = '%05X' % int(c, 16)
open(sys.argv[2], 'w').write('\n'.join(mem) + '\n')
