#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
# gen_apu_tables.py -- gera apu_pulse.hex (31 entradas) e apu_tnd.hex (203) em 16 bits. FONTE: NESdev APU_Mixer (formulas das tabelas).
import sys
out = sys.argv[1] if len(sys.argv) > 1 else "."
pul = [0] + [95.52 / (8128.0 / n + 100) for n in range(1, 31)]
tnd = [0] + [163.67 / (24329.0 / n + 100) for n in range(1, 203)]
open(out + "/apu_pulse.hex", "w").write("".join("%04X\n" % round(x * 65535) for x in pul + [pul[-1]]))
open(out + "/apu_tnd.hex", "w").write("".join("%04X\n" % round(x * 65535) for x in tnd + [tnd[-1]] * (256 - len(tnd))))
