// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
//
// c6502.v -- CPU 6502 do NES (2A03: sem modo decimal) escrita DO ZERO para este projeto (fase B, 2026-11), compacta (v2: caminho de dados em
// barramentos e resultado unico; v1/v2 com a mesma sequencia de ciclos em c6502_v1.v / c6502_v2.v; v4 (AND com mascara) ficou maior):
//   * decodificacao por TABELA (256 x 36 bits em 1 RAMB16, gerada por verilog/sd2snes_nesmk2/tools/gen_dec.py);
//   * um bloco de CONTROLE combinacional por estado que gera seletores pequenos (fonte do endereco baixo/alto, do PC, do dado escrito, cargas
//     dos registradores de endereco, operacao da pilha, estrobos de execucao, proximo estado);
//   * execucao em dois blocos: DESLOCADOR (ASL/ROL/LSR/ROR/INC/DEC/copia: acumulador, memoria, transferencias e INX/DEX/INY/DEY) e ALU
//     (logicas, somador unico para ADC/SBC/CMP/DCP/ISB/RRA/SBX, BIT, LD e os ilegais imediatos); A/X/Y/S recebem so' desses dois resultados.
// Mesma lista de portas e mesmo modelo de barramento da m6502n: ab/we/dout descrevem o ciclo APRESENTADO, que termina no proximo flanco com
// ce = 1 (we = 0: din vale nesse flanco).  Um pulso de ce = um ciclo de CPU; segurar ce congela a CPU (o DMA de OAM e o do DMC ficam fora).
// FONTES (NESdev wiki): "CPU" (2A03 sem decimal; a flag D existe e e' empilhada), "CPU addressing modes" e a tabela de ciclos do 6502 (acessos de
//   cada ciclo, leituras mudas, escrita dupla nas RMW, penalidade de pagina so' nas leituras), "CPU interrupts" (NMI por borda, IRQ por nivel
//   mascarado por I, amostragem no fim do penultimo ciclo, sequencia de 7 ciclos, sequestro do vetor pelo NMI ate' o fim do 4o ciclo, B = 0
//   nas interrupcoes), "CPU power up state" (reset: 3 decrementos da pilha suprimidos, S = $FD, I = 1), "Status flags", "CPU unofficial opcodes"
//   (ilegais; os instaveis com a mesma semantica da CPU anterior do projeto: XAA/LXA com a constante $EE, SHx = registrador & (H+1)).
//   Modo decimal (so' com BCD=1, para o teste do Klaus Dormann): 6502.org, "Decimal Mode" (B. Clark), apendice A.
`timescale 1ns / 1ps

module c6502 #(parameter BCD = 0, parameter INT_PIPE = 1, parameter ILLEGAL = 1, parameter DEC_HEX = "c6502_dec.hex", parameter DEC_LATE = 0) (
  input             clk,
  input             rst,     // sincrono, ativo alto
  input             ce,      // um pulso por ciclo de CPU
  input             nmi,     // NMI, ativo ALTO (borda)
  input             irq,     // IRQ, ativo ALTO (nivel)
  input      [7:0]  din,
  output reg [15:0] ab,
  output reg        we,
  output reg [7:0]  dout,
  output            sync     // 1 enquanto o ciclo apresentado e' a busca de um opcode
);
  localparam [5:0]
    RPRE = 0, RV0 = 1, RV1 = 2, FETCH = 3, OP1 = 4, ZPD = 5, ILO = 6, IHI = 7, AHI = 8, FIX = 9, EA = 10, RMWD = 11, RMWW = 12,
    BR1 = 13, BR2 = 14, PUSH = 15, PLD = 16, PLR = 17, JSRD = 18, JSRH = 19, JSRL = 20, JSRA = 21, RTSD = 22, RTSL = 23, RTSH = 24,
    RTSI = 25, RTID = 26, RTIP = 27, K1 = 28, K2 = 29, K3 = 30, K4 = 31, K5 = 32, JIL = 33, JIH = 34;
  localparam [3:0] M_IMP = 0, M_IMM = 1, M_ZP = 2, M_ZPX = 3, M_ZPY = 4, M_ABS = 5, M_ABSX = 6, M_ABSY = 7, M_INDX = 8, M_INDY = 9, M_REL = 10, M_ESP = 11;

  reg [7:0]  A, X, Y, S, IR, ADL, ADH, T;                      // T: valor lido da RMW ou deslocamento do desvio
  reg [15:0] PC;
  reg        fC, fZ, fI, fD, fV, fN;
  reg        cx, intr, vnmi, nmi_q, nmi_p, s1, s2;
  reg [5:0]  st;
  reg [2:0]  rc;
  assign sync = (st == FETCH);

  // ---- tabela de decodificacao (BRAM, leitura sincrona no flanco da busca do opcode) ----
  (* ram_style = "block" *) reg [35:0] dec [0:255];
  initial $readmemh(DEC_HEX, dec);
  reg [35:0] D;
  wire take_int = (INT_PIPE == 2) ? s2 : s1;
  // DEC_LATE = 1: le a tabela 1 clk depois da busca, pelo IR ja' registrado (tira o caminho barramento -> endereco da BRAM; exige ce espacado, como no core: ~53 clk)
  reg fetch_d; always @(posedge clk) fetch_d <= ce && st == FETCH;
  always @(posedge clk) if (DEC_LATE ? fetch_d : (ce && st == FETCH)) D <= dec[DEC_LATE ? IR : (take_int ? 8'h00 : din)];
  wire       ill  = (IR[1:0] == 2'b11);
  wire       noil = (ILLEGAL == 0) && ill;                       // sem ilegais: NOP de 1 byte
  wire [3:0] md   = noil ? M_IMP : D[3:0];
  wire [1:0] kind = noil ? 2'd0 : D[5:4];
  wire [3:0] esp  = D[9:6];
  wire [3:0] alu  = D[13:10];
  wire [2:0] dst  = D[16:14];
  wire [1:0] csrc = D[18:17];
  wire [2:0] sh   = noil ? 3'd0 : D[21:19];
  wire [2:0] stv_ = D[24:22];
  wire [2:0] flg  = noil ? 3'd0 : D[27:25];
  wire       nzx  = D[30];
  wire [2:0] rmw2 = D[33:31];                                   // 2a operacao das RMW ilegais, ja' no codigo da ALU
  wire       wr   = (kind == 2'd1);
  wire       ilx  = (rmw2 != 3'd0);                              // RMW ilegal (2a operacao)

  // ---- somas de endereco e desvio ----
  wire [15:0] pc1  = PC + 16'd1;
  // somador de indice: ADL + X/Y (zp,X / abs,X/Y / (zp),Y) ou ADL + 1 (byte alto do ponteiro: ILO, JIL)
  wire        one  = (st == ILO) || (st == JIL);
  wire [7:0]  idx  = one ? 8'd1 : (md == M_ZPX || md == M_ABSX || md == M_INDX) ? X : Y;
  wire [8:0]  lsum = {1'b0, ADL} + {1'b0, idx};
  wire        cond = (IR[7:6] == 2'b00) ? (fN == IR[5]) : (IR[7:6] == 2'b01) ? (fV == IR[5]) : (IR[7:6] == 2'b10) ? (fC == IR[5]) : (fZ == IR[5]);
  wire [15:0] btgt = PC + {{8{T[7]}}, T};                         // desvio: alvo calculado no ciclo seguinte (PC ja' avancou)
  wire [7:0]  hp1  = ADH + 8'd1;

  // =============================================================================================================================
  // CONTROLE: seletores do ciclo seguinte (a partir do estado atual)
  // =============================================================================================================================
  // endereco baixo: proximo PC / pilha / dado lido / soma de indice / ADL / constante;  alto: proximo PC / PC atual / constante / dado / ADH(+cx)
  localparam L_PC = 0, L_S = 1, L_DIN = 2, L_SUM = 3, L_ADL = 4, L_VEC = 5;
  localparam H_PC = 0, H_PCO = 1, H_K = 2, H_DIN = 3, H_ADHC = 4;
  localparam P_HOLD = 0, P_INC = 1, P_DA = 2, P_BR = 3;
  localparam O_SV = 0, O_P = 1, O_PCH = 2, O_PCL = 3, O_DIN = 4, O_SHR = 5;
  reg [2:0] sl, sh_, so; reg [1:0] sp; reg nwe, kwe, kab;      // kwe/kab = 1: we / ab inalterados
  reg ladl, ladls, ladh, ltd, lcx, sdec, sinc, xalu, ximp, xrmw, xplr, xrti, xk2, xk3, xtas, xcs, pbrk;
  reg [7:0] khi;
  reg [5:0] nst; reg [7:0] vlo;
  always @* begin
    sl = L_PC; sh_ = H_PC; sp = P_HOLD; so = O_SV; nwe = 1'b0; kwe = 1'b0; kab = 1'b0; nst = FETCH; vlo = 8'h00; khi = 8'hFF;
    ladl = 1'b0; ladls = 1'b0; ladh = 1'b0; ltd = 1'b0; lcx = 1'b0; sdec = 1'b0; sinc = 1'b0; pbrk = 1'b0;
    xalu = 1'b0; ximp = 1'b0; xrmw = 1'b0; xplr = 1'b0; xrti = 1'b0; xk2 = 1'b0; xk3 = 1'b0; xtas = 1'b0; xcs = 1'b0;
    case (st)
      RPRE: begin sl = L_VEC; sh_ = H_K; nst = RPRE;
              case (rc) 3'd0: begin khi = 8'h00; vlo = 8'h00; end 3'd1: begin khi = 8'h01; vlo = 8'h00; end
                        3'd2: begin khi = 8'h01; vlo = 8'hFF; end 3'd3: begin khi = 8'h01; vlo = 8'hFE; end
                        default: begin vlo = 8'hFC; nst = RV0; end endcase end
      RV0:  begin ladl = 1'b1; sl = L_VEC; sh_ = H_K; vlo = 8'hFD; nst = RV1; end
      RV1, JSRA, JIH: sp = P_DA;                                                                                        // PC <= {din, ADL}
      K5:   begin sp = P_DA; xcs = 1'b1; end
      FETCH: begin if (!take_int) sp = P_INC; nst = OP1; end
      OP1: case (md)
        M_ESP: case (esp)
          4'd0: begin if (!intr) sp = P_INC; sl = L_S; sh_ = H_K; khi = 8'h01; nwe = 1'b1; so = O_PCH; sdec = 1'b1; nst = K1; end   // BRK/interrupcao
          4'd1: begin ladl = 1'b1; sp = P_INC; sl = L_S; sh_ = H_K; khi = 8'h01; nst = JSRD; end                                      // JSR
          4'd2: begin sl = L_S; sh_ = H_K; khi = 8'h01; nst = RTID; end                                                               // RTI
          4'd3: begin sl = L_S; sh_ = H_K; khi = 8'h01; nst = RTSD; end                                                               // RTS
          4'd4: begin sl = L_S; sh_ = H_K; khi = 8'h01; nwe = 1'b1; so = O_P; pbrk = 1'b1; sdec = 1'b1; nst = PUSH; end              // PHP (B = 1)
          4'd5: begin sl = L_S; sh_ = H_K; khi = 8'h01; nwe = 1'b1; so = O_SV; sdec = 1'b1; nst = PUSH; end                           // PHA (valor gravado = A)
          4'd6, 4'd7: begin sl = L_S; sh_ = H_K; khi = 8'h01; nst = PLD; end                                                          // PLP/PLA
          default: begin ladl = 1'b1; sp = P_INC; nst = AHI; end                                                                      // JMP abs/(ind)
        endcase
        M_REL: begin sp = P_INC; if (cond) begin ltd = 1'b1; nst = BR1; end end                                                     // desvio: guarda o deslocamento
        M_IMM: begin xalu = 1'b1; sp = P_INC; end
        M_ZP:  begin sp = P_INC; sl = L_DIN; sh_ = H_K; khi = 8'h00; nwe = wr; nst = EA; end
        M_ZPX, M_ZPY, M_INDX: begin ladl = 1'b1; sp = P_INC; sl = L_DIN; sh_ = H_K; khi = 8'h00; nst = ZPD; end
        M_ABS, M_ABSX, M_ABSY: begin ladl = 1'b1; sp = P_INC; nst = AHI; end
        M_INDY: begin ladl = 1'b1; sp = P_INC; sl = L_DIN; sh_ = H_K; khi = 8'h00; nst = ILO; end
        default: ximp = 1'b1;                                                                                              // implicito
      endcase
      ZPD: if (md == M_INDX) begin ladls = 1'b1; sl = L_SUM; sh_ = H_K; khi = 8'h00; nst = ILO; end
           else begin sl = L_SUM; sh_ = H_K; khi = 8'h00; nwe = wr; nst = EA; end
      ILO: begin ladl = 1'b1; sl = L_SUM; sh_ = H_K; khi = 8'h00; nst = IHI; end                                        // ADL <= byte baixo; le' ADL+1
      IHI: if (md == M_INDX) begin sl = L_ADL; sh_ = H_DIN; nwe = wr; nst = EA; end
           else begin lcx = 1'b1; ladls = 1'b1; ladh = 1'b1; sl = L_SUM; sh_ = H_DIN; nst = FIX; end
      AHI: if (md == M_ESP && esp == 4'd8) sp = P_DA;                                                                     // JMP abs
           else if (md == M_ESP) begin ladh = 1'b1; sl = L_ADL; sh_ = H_DIN; nst = JIL; end                               // JMP (ind)
           else if (md == M_ABSX || md == M_ABSY) begin lcx = 1'b1; ladls = 1'b1; ladh = 1'b1; sp = P_INC; sl = L_SUM; sh_ = H_DIN; nst = FIX; end
           else begin sp = P_INC; sl = L_ADL; sh_ = H_DIN; nwe = wr; nst = EA; end
      JIL: begin ladl = 1'b1; sl = L_SUM; sh_ = H_ADHC; nst = JIH; end                                                    // ADL <= byte baixo; le' {ADH, ADL+1}
      FIX: if (kind == 2'd0 && !cx) xalu = 1'b1;                                                                          // leitura sem cruzar: o dado ja' veio
           else begin sl = L_ADL; sh_ = H_ADHC; nwe = wr; xtas = 1'b1; nst = EA; end
      EA: case (kind)
            2'd0: xalu = 1'b1;
            2'd1: ;
            default: begin ltd = 1'b1; so = O_DIN; nwe = 1'b1; kab = 1'b1; nst = RMWD; end                               // escreve de volta o valor velho
          endcase
      RMWD: begin xrmw = 1'b1; so = O_SHR; kwe = 1'b1; kab = 1'b1; nst = RMWW; end
      BR1: begin sp = P_BR; if (btgt[15:8] != PC[15:8]) begin sh_ = H_PCO; nst = BR2; end end                                                // {PCH antigo, PCL novo}
      PLD: begin sinc = 1'b1; sl = L_S; sh_ = H_K; khi = 8'h01; nst = PLR; end
      PLR: xplr = 1'b1;
      JSRD: begin sl = L_S; sh_ = H_K; khi = 8'h01; nwe = 1'b1; so = O_PCH; sdec = 1'b1; nst = JSRH; end
      JSRH: begin sl = L_S; sh_ = H_K; khi = 8'h01; nwe = 1'b1; so = O_PCL; sdec = 1'b1; nst = JSRL; end
      JSRL: nst = JSRA;
      RTSD: begin sinc = 1'b1; sl = L_S; sh_ = H_K; khi = 8'h01; nst = RTSL; end
      RTID: begin sinc = 1'b1; sl = L_S; sh_ = H_K; khi = 8'h01; nst = RTIP; end
      RTIP: begin xrti = 1'b1; sinc = 1'b1; sl = L_S; sh_ = H_K; khi = 8'h01; nst = RTSL; end
      RTSL: begin ladl = 1'b1; sinc = 1'b1; sl = L_S; sh_ = H_K; khi = 8'h01; nst = RTSH; end
      RTSH: begin sp = P_DA; nst = (esp == 4'd2) ? FETCH : RTSI; end
      RTSI: sp = P_INC;
      K1: begin sl = L_S; sh_ = H_K; khi = 8'h01; nwe = 1'b1; so = O_PCL; sdec = 1'b1; nst = K2; end
      K2: begin sl = L_S; sh_ = H_K; khi = 8'h01; nwe = 1'b1; so = O_P; pbrk = ~intr; sdec = 1'b1; xk2 = 1'b1; nst = K3; end
      K3: begin xk3 = 1'b1; xcs = 1'b1; sl = L_VEC; sh_ = H_K; vlo = vnmi ? 8'hFA : 8'hFE; nst = K4; end
      K4: begin ladl = 1'b1; xcs = 1'b1; sl = L_VEC; sh_ = H_K; vlo = vnmi ? 8'hFB : 8'hFF; nst = K5; end
      default: ;                                                                                                           // RMWW, BR2, PUSH, JSRL: ab = PC
    endcase
  end

  // ---- valores selecionados ----
  reg [15:0] pcn;
  always @* case (sp) P_INC: pcn = pc1; P_DA: pcn = {din, ADL}; P_BR: pcn = btgt; default: pcn = PC; endcase
  wire [7:0] sx = sinc ? (S + 8'd1) : S;                          // pilha: S (empilha) ou S+1 (desempilha)
  reg [7:0] abl_n, abh_n;
  always @* case (sl)
    L_PC: abl_n = pcn[7:0]; L_S: abl_n = sx; L_DIN: abl_n = din; L_SUM: abl_n = lsum[7:0]; L_ADL: abl_n = ADL; default: abl_n = vlo; endcase
  always @* case (sh_)
    H_PC: abh_n = pcn[15:8]; H_PCO: abh_n = PC[15:8]; H_K: abh_n = khi; H_DIN: abh_n = din; default: abh_n = ADH + {7'd0, cx & (st == FIX)}; endcase

  // =============================================================================================================================
  // EXECUCAO
  // =============================================================================================================================
  wire [7:0] tsrc  = (csrc == 2'd0) ? A : (csrc == 2'd1) ? X : (csrc == 2'd2) ? Y : S;
  wire       regop = (sh >= 3'd5);                                // INC/DEC/copia
  wire [7:0] shin  = (st == RMWD) ? T : regop ? tsrc : A;
  reg  [7:0] shr; reg shc;
  always @* begin
    shc = fC;
    case (sh)
      3'd1: begin shr = {shin[6:0], 1'b0}; shc = shin[7]; end
      3'd2: begin shr = {shin[6:0], fC};   shc = shin[7]; end
      3'd3: begin shr = {1'b0, shin[7:1]}; shc = shin[0]; end
      3'd4: begin shr = {fC, shin[7:1]};   shc = shin[0]; end
      3'd5: shr = shin - 8'd1;
      3'd6: shr = shin + 8'd1;
      default: shr = shin;
    endcase
  end
  wire       rmwx = (st == RMWD);
  wire [3:0] op   = rmwx ? {1'b0, rmw2} : alu;                   // a tabela ja' traz a 2a operacao das RMW ilegais no codigo da ALU (PLA: LD)
  wire [7:0] opb  = rmwx ? shr : din;
  wire       cin_ = (rmwx && rmw2 == 3'd4) ? shc : fC;          // RRA soma com o carry que saiu do ROR
  wire       cmpo = (op == 4'd6) || (op == 4'd14);
  wire [7:0] adda = (op == 4'd14) ? (A & X) : (op == 4'd6) ? ((csrc == 2'd1) ? X : (csrc == 2'd2) ? Y : A) : A;
  wire       sub  = (op == 4'd5) || cmpo;
  wire [7:0] opbx = sub ? ~opb : opb;
  wire [8:0] sum  = {1'b0, adda} + {1'b0, opbx} + {8'd0, cmpo ? 1'b1 : cin_};
  wire       ovf  = (adda[7] ~^ opbx[7]) & (adda[7] ^ sum[7]);
  wire [7:0] anda = A & opb;
  wire [7:0] lxa  = (A | 8'hEE) & opb;
  // modo decimal (so' BCD=1)
  wire       dec_on = (BCD != 0) && fD;
  wire [4:0] dl0 = {1'b0, A[3:0]} + {1'b0, opb[3:0]} + {4'd0, cin_};
  wire [4:0] dl1 = (dl0 > 5'd9) ? {1'b1, dl0[3:0] + 4'd6} : dl0;
  wire [9:0] dh0 = {2'b0, A[7:4], 4'b0} + {2'b0, opb[7:4], 4'b0} + {5'b0, dl1};
  wire [9:0] dh1 = (dh0 >= 10'h0A0) ? (dh0 + 10'h060) : dh0;
  wire       dv  = (A[7] ~^ opb[7]) & (A[7] ^ dh0[7]);
  wire [9:0] sl0 = {6'b0, A[3:0]} - {6'b0, opb[3:0]} + {9'b0, cin_} - 10'd1;
  wire [9:0] sl1 = sl0[9] ? ({6'b0, sl0[3:0] - 4'd6} - 10'h010) : sl0;
  wire [9:0] sh0 = {2'b0, A[7:4], 4'b0} - {2'b0, opb[7:4], 4'b0} + sl1;
  wire [9:0] sh1 = sh0[9] ? (sh0 - 10'h060) : sh0;
  // barramento de resultado da ALU e destinos
  reg [7:0] R; reg aw, xw, yw, swr, rnz, rc_, rv_, rcv, rvv;
  always @* begin
    R = opb; aw = 1'b0; xw = 1'b0; yw = 1'b0; swr = 1'b0; rnz = 1'b1; rc_ = 1'b0; rv_ = 1'b0; rcv = sum[8]; rvv = ovf;
    case (op)
      4'd1: begin R = A | opb; aw = 1'b1; end
      4'd2: begin R = anda; aw = 1'b1; end
      4'd3: begin R = A ^ opb; aw = 1'b1; end
      4'd4: begin R = dec_on ? dh1[7:0] : sum[7:0]; aw = 1'b1; rc_ = 1'b1; rv_ = 1'b1; if (dec_on) begin rcv = dh1[9] | dh1[8]; rvv = dv; end end
      4'd5: begin R = dec_on ? sh1[7:0] : sum[7:0]; aw = 1'b1; rc_ = 1'b1; rv_ = 1'b1; end
      4'd6: begin R = sum[7:0]; rc_ = 1'b1; end
      4'd8: begin R = opb; aw = (dst == 3'd1 || dst == 3'd4); xw = (dst == 3'd2 || dst == 3'd4); yw = (dst == 3'd3); end
      4'd9: begin R = anda; aw = 1'b1; rc_ = 1'b1; rcv = anda[7]; end                               // ANC
      4'd10: begin R = {1'b0, anda[7:1]}; aw = 1'b1; rc_ = 1'b1; rcv = anda[0]; end                 // ALR
      4'd11: begin R = {fC, anda[7:1]}; aw = 1'b1; rc_ = 1'b1; rcv = anda[7]; rv_ = 1'b1; rvv = anda[7] ^ anda[6]; end   // ARR
      4'd12: begin R = lxa & X; aw = 1'b1; end                                                      // XAA
      4'd13: begin R = lxa; aw = 1'b1; xw = 1'b1; end                                               // LXA
      4'd14: begin R = sum[7:0]; xw = 1'b1; rc_ = 1'b1; end                                         // SBX
      4'd15: begin R = opb & S; aw = 1'b1; xw = 1'b1; swr = 1'b1; end                               // LAS
      default: rnz = 1'b0;                                                                          // nada / BIT (flags a parte)
    endcase
  end
  // N/Z: no modo decimal o Z vem do binario (ADC e SBC) e o N do intermediario (ADC) ou do binario (SBC)
  wire       nflag = (dec_on && op == 4'd4) ? dh0[7] : (dec_on && op == 4'd5) ? sum[7] : R[7];
  wire       zflag = (dec_on && (op == 4'd4 || op == 4'd5)) ? (sum[7:0] == 8'h00) : (R == 8'h00);
  // valor gravado (STA/STX/STY/SAX/PHA e os SHx/TAS): registrador escolhido E mascara (H+1 nos SHx/TAS, FF nos outros)
  wire [1:0] svs = stv_[2] ? ((stv_ == 3'd5) ? 2'd1 : (stv_ == 3'd6) ? 2'd2 : 2'd3) : stv_[1:0];
  wire [7:0] svr = (svs == 2'd0) ? A : (svs == 2'd1) ? X : (svs == 2'd2) ? Y : (A & X);
  wire [7:0] svm = stv_[2] ? hp1 : 8'hFF;
  wire       xexe  = xalu || (xplr && esp == 4'd7) || (xrmw && ilx);
  wire       ximps = ximp && (sh != 3'd0) && !regop;              // ASL/ROL/LSR/ROR A
  wire       ximpr = ximp && regop;                               // transferencias / INX...
  wire       xshr  = ximp || (xrmw && !ilx);                      // resultado = deslocador
  wire [7:0] RF    = xshr ? shr : R;
  wire       wa = (xexe && aw) || ximps || (ximpr && dst == 3'd1);
  wire       wx = (xexe && xw) || (ximpr && dst == 3'd2);
  wire       wy = (xexe && yw) || (ximpr && dst == 3'd3);
  wire       ws = (xexe && swr) || (ximpr && dst == 3'd5);
  wire       bit_ = xexe && (op == 4'd7);
  wire       wnz = (xexe && (rnz || op == 4'd7)) || ximps || (ximpr && nzx) || (xrmw && !ilx);
  wire       nf  = bit_ ? opb[7] : xshr ? shr[7] : nflag;
  wire       zf  = bit_ ? (anda == 8'h00) : xshr ? (shr == 8'h00) : zflag;
  wire       wc  = (xexe && rc_) || ximps || (xrmw && (!ilx || rmw2 <= 3'd3));
  wire       cf  = (xexe && rc_) ? rcv : shc;
  wire       wv  = (xexe && (rv_ || op == 4'd7));
  wire       vf  = bit_ ? opb[6] : rvv;

  always @(posedge clk) begin
    if (rst) begin
      st <= RPRE; rc <= 3'd0; ab <= 16'h0000; we <= 1'b0; dout <= 8'h00;
      A <= 8'h00; X <= 8'h00; Y <= 8'h00; S <= 8'hFD; PC <= 16'h0000; IR <= 8'hEA; ADL <= 8'h00; ADH <= 8'h00; T <= 8'h00;
      fC <= 1'b0; fZ <= 1'b0; fI <= 1'b1; fD <= 1'b0; fV <= 1'b0; fN <= 1'b0;
      cx <= 1'b0; intr <= 1'b0; vnmi <= 1'b0; nmi_q <= 1'b0; nmi_p <= 1'b0; s1 <= 1'b0; s2 <= 1'b0;
    end else if (ce) begin
      // detectores de interrupcao: fim de CADA ciclo (FONTE: CPU interrupts)
      nmi_q <= nmi;
      if (nmi & ~nmi_q) nmi_p <= 1'b1;
      s1 <= nmi_p | (nmi & ~nmi_q) | (irq & ~fI);
      s2 <= s1;
      if (st == RPRE) rc <= rc + 3'd1;
      if (st == FETCH) begin IR <= take_int ? 8'h00 : din; intr <= take_int; end
      // barramento do ciclo seguinte
      st <= nst; PC <= pcn;
      if (!kab) ab <= {abh_n, abl_n};
      if (!kwe) we <= nwe;
      case (so)
        O_SV:  dout <= svr & svm;
        O_P:   dout <= {fN, fV, 1'b1, pbrk, fD, fI, fZ, fC};
        O_PCH: dout <= pcn[15:8];
        O_PCL: dout <= pcn[7:0];
        O_DIN: dout <= din;
        default: dout <= shr;
      endcase
      // registradores de endereco e pilha
      if (ladl) ADL <= din; else if (ladls) ADL <= lsum[7:0];
      if (ladh) ADH <= din;
      if (ltd) T <= din;
      if (lcx) cx <= lsum[8];
      if (sdec) S <= S - 8'd1; else if (sinc) S <= S + 8'd1;
      if (xtas && stv_ == 3'd7) S <= A & X;                                                          // TAS
      // ---- execucao: resultado unico RF -> A/X/Y/S; N/Z de RF; C/V por fonte ----
      if (wa) A <= RF; if (wx) X <= RF; if (wy) Y <= RF; if (ws) S <= RF;
      if (wnz) begin fN <= nf; fZ <= zf; end
      if (wc) fC <= cf;
      if (wv) fV <= vf;
      if (ximp) case (flg) 3'd1: fC <= 1'b0; 3'd2: fC <= 1'b1; 3'd3: fI <= 1'b0; 3'd4: fI <= 1'b1; 3'd5: fV <= 1'b0; 3'd6: fD <= 1'b0; 3'd7: fD <= 1'b1; default: ; endcase
      if ((xplr && esp != 4'd7) || xrti) begin fN <= din[7]; fV <= din[6]; fD <= din[3]; fI <= din[2]; fZ <= din[1]; fC <= din[0]; end   // PLP / RTI
      // interrupcao: vetor decidido no fim do 4o ciclo; I = 1; sem amostragem nos 3 ultimos ciclos
      if (xk2) begin vnmi <= nmi_p | (nmi & ~nmi_q); if (nmi_p | (nmi & ~nmi_q)) nmi_p <= 1'b0; end
      if (xk3) fI <= 1'b1;
      if (xcs) begin s1 <= 1'b0; s2 <= 1'b0; end
    end
  end
endmodule
