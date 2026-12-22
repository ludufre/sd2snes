#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Projeto: AndinhoNFS - STormSMS (GPL-2.0-only)
# fix_snes_checksum.py -- poe a soma e o complemento no cabecalho de uma imagem LoROM de 32 KB (no lugar).
import sys
p = sys.argv[1]; d = bytearray(open(p, 'rb').read())
assert len(d) == 0x8000, len(d)
d[0x7FDC:0x7FE0] = b'\xff\xff\x00\x00'
s = sum(d) & 0xFFFF
d[0x7FDC:0x7FDE] = (s ^ 0xFFFF).to_bytes(2, 'little'); d[0x7FDE:0x7FE0] = s.to_bytes(2, 'little')
open(p, 'wb').write(d)
