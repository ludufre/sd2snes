#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
"""gen_dec.py SAIDA.hex -- tabela de decodificacao da CPU c6502 (256 palavras de 36 bits, 1 RAMB16 512x36).
Escrito do zero para este projeto.  FONTE: NESdev wiki "CPU unofficial opcodes" (matriz aaabbbcc), "6502 instructions" / "Status flags";
semantica dos opcodes ilegais escolhida igual a' m6502n (a CPU anterior deste projeto) para o lockstep: SLO RLA SRE RRA SAX LAX DCP ISB,
ANC ALR ARR XAA LXA SBX, SBC #$EB, SHA SHX SHY TAS LAS, NOPs de 1/2/3 bytes, JAM = NOP de 1 byte.
Campos (bit mais baixo primeiro):
  mode[3:0]  0 IMP 1 IMM 2 ZP 3 ZPX 4 ZPY 5 ABS 6 ABSX 7 ABSY 8 INDX 9 INDY 10 REL 11 ESP (especial)
  kind[5:4]  0 leitura 1 escrita 2 ler-modificar-escrever
  esp[9:6]   (mode ESP) 0 BRK 1 JSR 2 RTI 3 RTS 4 PHP 5 PHA 6 PLP 7 PLA 8 JMP abs 9 JMP ind
  alu[13:10] 0 nada 1 ORA 2 AND 3 EOR 4 ADC 5 SBC 6 CMP 7 BIT 8 LD 9 ANC 10 ALR 11 ARR 12 XAA 13 LXA 14 SBX 15 LAS
  dst[16:14] destino de LD/transferencia/inc-dec: 0 nada 1 A 2 X 3 Y 4 A+X 5 S
  csrc[18:17] fonte do CMP / da transferencia / do inc-dec: 0 A 1 X 2 Y 3 S
  sh[21:19]  operacao do deslocador (acumulador, memoria ou registrador): 0 nada 1 ASL 2 ROL 3 LSR 4 ROR 5 DEC 6 INC 7 COPIA (transferencia)
  st[24:22]  valor gravado: 0 A 1 X 2 Y 3 A&X 4 SHA 5 SHX 6 SHY 7 TAS
  flg[27:25] operacao de flag: 0 nada 1 CLC 2 SEC 3 CLI 4 SEI 5 CLV 6 CLD 7 SED
  incd[29:28] transferencia/inc/dec de registrador (IMP): 0 nada 1 copia 2 +1 3 -1
  nzx[30]    transferencia atualiza N/Z (todas menos TXS)
  rmw[34:31] 2a operacao dos ilegais RMW, ja' no codigo da ALU: 0 nada 1 ORA 2 AND 3 EOR 4 ADC(RRA) 6 CMP(DCP) 5 SBC(ISB)
  (csrc tambem escolhe o operando A do somador: 0 A 1 X 2 Y 3 A&X no SBX; nas transferencias 3 = S)
"""
import sys
IMP, IMM, ZP, ZPX, ZPY, ABS, ABSX, ABSY, INDX, INDY, REL, ESP = range(12)
RD, WR, RMW = 0, 1, 2
def w(mode=IMP, kind=RD, esp=0, alu=0, dst=0, csrc=0, sh=0, st=0, flg=0, incd=0, nzx=0, rmw2=0):
    if incd: sh = {1: 7, 2: 6, 3: 5}[incd]
    return mode | kind << 4 | esp << 6 | alu << 10 | dst << 14 | csrc << 17 | sh << 19 | st << 22 | flg << 25 | incd << 28 | nzx << 30 | rmw2 << 31
T = [None] * 256
m01 = [INDX, ZP, IMM, ABS, INDY, ZPX, ABSY, ABSX]
for aaa in range(8):
    for bbb in range(8):
        op = aaa << 5 | bbb << 2 | 1
        md = m01[bbb]
        if aaa == 4:   T[op] = w(md, RD) if bbb == 2 else w(md, WR, st=0)            # STA; $89 = NOP #
        elif aaa == 5: T[op] = w(md, RD, alu=8, dst=1)                                # LDA
        elif aaa == 6: T[op] = w(md, RD, alu=6, csrc=0)                               # CMP
        else:          T[op] = w(md, RD, alu=[1, 2, 3, 4][aaa] if aaa < 4 else 5)      # ORA AND EOR ADC / SBC(7)
        if aaa == 7: T[op] = w(md, RD, alu=5)
# cc=10
m10 = {1: ZP, 3: ABS}
for aaa in range(8):
    for bbb in range(8):
        op = aaa << 5 | bbb << 2 | 2
        shop = [1, 2, 3, 4, 0, 0, 5, 6][aaa]
        if bbb == 0: T[op] = w(IMM, RD, alu=8, dst=2) if aaa == 5 else (w(IMM, RD) if aaa >= 4 else w(IMP))   # LDX # / NOP # / JAM
        elif bbb in (1, 3, 5, 7):
            md = {1: ZP, 3: ABS, 5: (ZPY if aaa in (4, 5) else ZPX), 7: (ABSY if aaa in (4, 5) else ABSX)}[bbb]
            if aaa == 4: T[op] = w(md, WR, st=(5 if bbb == 7 else 1))                 # STX / $9E SHX
            elif aaa == 5: T[op] = w(md, RD, alu=8, dst=2)                            # LDX
            else: T[op] = w(md, RMW, sh=shop)
        elif bbb == 2:
            if aaa < 4: T[op] = w(IMP, sh=shop)                                       # ASL A etc.
            elif aaa == 4: T[op] = w(IMP, dst=1, csrc=1, incd=1, nzx=1)               # TXA
            elif aaa == 5: T[op] = w(IMP, dst=2, csrc=0, incd=1, nzx=1)               # TAX
            elif aaa == 6: T[op] = w(IMP, dst=2, csrc=1, incd=3, nzx=1)               # DEX
            else: T[op] = w(IMP)                                                      # NOP
        elif bbb == 6:
            if aaa == 4: T[op] = w(IMP, dst=5, csrc=1, incd=1, nzx=0)                 # TXS
            elif aaa == 5: T[op] = w(IMP, dst=2, csrc=3, incd=1, nzx=1)               # TSX
            else: T[op] = w(IMP)                                                      # NOP 1 byte
        else: T[op] = w(IMP)                                                          # bbb=4: JAM
# cc=00
for aaa in range(8):
    for bbb in range(8):
        op = aaa << 5 | bbb << 2
        if bbb == 4: T[op] = w(REL); continue
        if bbb == 0:
            if aaa == 0: T[op] = w(ESP, esp=0)
            elif aaa == 1: T[op] = w(ESP, esp=1)
            elif aaa == 2: T[op] = w(ESP, esp=2)
            elif aaa == 3: T[op] = w(ESP, esp=3)
            elif aaa == 4: T[op] = w(IMM, RD)                                         # $80 NOP #
            elif aaa == 5: T[op] = w(IMM, RD, alu=8, dst=3)                           # LDY #
            elif aaa == 6: T[op] = w(IMM, RD, alu=6, csrc=2)                          # CPY #
            else: T[op] = w(IMM, RD, alu=6, csrc=1)                                   # CPX #
        elif bbb == 2:
            T[op] = [w(ESP, esp=4), w(ESP, esp=6), w(ESP, esp=5), w(ESP, esp=7, alu=8, dst=1),
                     w(IMP, dst=3, csrc=2, incd=3, nzx=1), w(IMP, dst=3, csrc=0, incd=1, nzx=1),
                     w(IMP, dst=3, csrc=2, incd=2, nzx=1), w(IMP, dst=2, csrc=1, incd=2, nzx=1)][aaa]   # PHP PLP PHA PLA DEY TAY INY INX
        elif bbb == 6:
            T[op] = [w(IMP, flg=1), w(IMP, flg=2), w(IMP, flg=3), w(IMP, flg=4),
                     w(IMP, dst=1, csrc=2, incd=1, nzx=1), w(IMP, flg=5), w(IMP, flg=6), w(IMP, flg=7)][aaa]  # CLC SEC CLI SEI TYA CLV CLD SED
        elif bbb in (1, 3):
            md = ZP if bbb == 1 else ABS
            if aaa == 1: T[op] = w(md, RD, alu=7)                                     # BIT
            elif aaa == 2 and bbb == 3: T[op] = w(ESP, esp=8)                         # JMP abs
            elif aaa == 3 and bbb == 3: T[op] = w(ESP, esp=9)                         # JMP (ind)
            elif aaa == 4: T[op] = w(md, WR, st=2)                                    # STY
            elif aaa == 5: T[op] = w(md, RD, alu=8, dst=3)                            # LDY
            elif aaa == 6: T[op] = w(md, RD, alu=6, csrc=2)                           # CPY
            elif aaa == 7: T[op] = w(md, RD, alu=6, csrc=1)                           # CPX
            else: T[op] = w(md, RD)                                                   # NOP zp / abs
        elif bbb == 5:
            T[op] = w(ZPX, WR, st=2) if aaa == 4 else (w(ZPX, RD, alu=8, dst=3) if aaa == 5 else w(ZPX, RD))   # STY zp,X / LDY zp,X / NOP zp,X
        elif bbb == 7:
            T[op] = w(ABSX, WR, st=6) if aaa == 4 else (w(ABSX, RD, alu=8, dst=3) if aaa == 5 else w(ABSX, RD))  # $9C SHY / LDY abs,X / NOP abs,X
# cc=11 (ilegais)
m11 = [INDX, ZP, IMM, ABS, INDY, ZPX, ABSY, ABSX]
for aaa in range(8):
    for bbb in range(8):
        op = aaa << 5 | bbb << 2 | 3
        md = m11[bbb]
        if bbb == 5 and aaa in (4, 5): md = ZPY
        if bbb == 7 and aaa in (4, 5): md = ABSY
        if bbb == 2:
            T[op] = [w(IMM, RD, alu=9), w(IMM, RD, alu=9), w(IMM, RD, alu=10), w(IMM, RD, alu=11),
                     w(IMM, RD, alu=12), w(IMM, RD, alu=13), w(IMM, RD, alu=14, csrc=3), w(IMM, RD, alu=5)][aaa]
        elif aaa == 4:
            st = 3
            if op == 0x93 or op == 0x9F: st = 4
            if op == 0x9B: st = 7
            T[op] = w(md, WR, st=st)                                                  # SAX / SHA / TAS
        elif aaa == 5:
            T[op] = w(md, RD, alu=15) if op == 0xBB else w(md, RD, alu=8, dst=4)      # LAS / LAX
        else:
            sh = [1, 2, 3, 4, 0, 0, 5, 6][aaa]; r2 = [1, 2, 3, 4, 0, 0, 6, 5][aaa]
            T[op] = w(md, RMW, sh=sh, rmw2=r2)                                        # SLO RLA SRE RRA DCP ISB
assert all(t is not None for t in T)
with open(sys.argv[1], 'w') as f:
    for t in T: f.write('%09x\n' % t)
