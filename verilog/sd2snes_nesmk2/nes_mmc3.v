// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
// nes_mmc3.v -- mapper 4 (MMC3) (nasceu como prova de conceito da triagem, fpga/poc/poc_mmc3.v): registradores, PRG de 8 KB (ate' 512 KB), CHR em 8 janelas
// de 1 KB (para o cache de bancos), espelhamento, PRG-RAM, e o contador de IRQ clocado pelas subidas de A12 DEDUZIDAS do PPU sombra (linha/ponto/ctrl/mask).
// FONTE: NESdev MMC3 (ref/web/nota_MMC3.md): registradores $8000-$E001, modos de PRG/CHR, contador (recarga se 0 ou pedido; IRQ quando 0 e ligado; revisao nova),
//   A12: BG $0000/sprites $1000 -> clock no ponto 260; BG $1000/sprites $0000 -> ponto 324; 8x16 -> pelos sprites da linha (aqui: ponto 260, com a busca $FF de preenchimento);
//   escrita em $2006 que sobe A12 tambem conta.
`timescale 1ns / 1ps
module nes_mmc3 (
  input             clk, input rst, input cpu_ce,
  input      [15:0] ab, input [7:0] dout, input we,
  input      [8:0]  line, input [8:0] dot, input ppu_ce, input [7:0] ctrl, input [7:0] mask,
  input             v12,                    // A12 do endereco do PPU fora da renderizacao (v[12])
  input             a12_2006,               // pulso: escrita em $2006 levou v[12] de 0 para 1
  input      [2:0]  a12_slot,               // 8x16: 1a vaga de sprite da linha que busca em $1000 (PPU sombra)
  input             a12_none,               // 8x16: nenhuma vaga busca em $1000
  input      [2:0]  mvar,                   // 0 = MMC3; Namco 108: 1 = 206, 2 = 88, 3 = 154, 4 = 95, 5 = 76; Taito 6 = 33, 7 = 48.  FONTE: NESdev INES_Mapper_206/088/154/095/076/033/048
  input      [5:0]  prg_mask,              // bancos de 8 KB - 1
  input      [7:0]  chr_mask,              // bancos de 1 KB - 1
  output reg [5:0]  bank8_0, output reg [5:0] bank8_1, output reg [5:0] bank8_2, output reg [5:0] bank8_3,   // bancos de 8 KB em $8000/$A000/$C000/$E000 (resolvidos)
  output     [63:0] chr_sb,                // 8 janelas de 1 KB
  output            chg,                   // banco de CHR mudou (novo trecho)
  output reg        mir_h, output reg ram_en, output reg ram_wp,
  output reg        n108_1s, output reg n108_pg,   // 154: tela unica (pagina n108_pg)
  output     [3:0]  ntq,                   // 118 (bit 7) e 95 (bit 5): pagina de CIRAM de cada quadrante $2000/$2400/$2800/$2C00 = bit do banco CRU mapeado na janela 0-3 (FONTE: NESdev INES_Mapper_118/095)
  output            irq
);
  reg [2:0] sel; reg prg_mode, chr_inv; reg [7:0] r [0:7];
  reg [7:0] latch, cnt; reg reload, irq_en, irq_p; reg chg_t, irq_p_clr;
  integer i;
  // ---- A12 do PPU sombra ----
  wire rendering = mask[3] | mask[4];
  wire vis = (line < 9'd240) || (line == 9'd261);
  wire bg1 = ctrl[4], sp1 = ctrl[3], big = ctrl[5];
  // o espelho do PPU avanca o ponto de 3 em 3 (um passo por ciclo de CPU): o evento e' a TRAVESSIA do ponto 260/324 na mesma linha, nao a igualdade
  reg [8:0] dq, lq; always @(posedge clk) begin dq <= dot; lq <= line; end
  wire same = (line == lq);
  // 8x16: a subida de A12 acontece na busca de padrao da 1a vaga que usa $1000 (ponto 260 + 8k); 8x8 com sprites em $1000: ponto 260.  FONTE: NESdev MMC3 (A12 em 8x16)
  wire [8:0] a12d = (big ? (9'd260 + {3'd0, a12_slot, 3'b000}) : 9'd260);   // testados -1 e -2 (SMB3, 100 q): pioram (112 x 98 eventos fora do ciclo)
  wire at260 = rendering && vis && same && dq < a12d && dot >= a12d && ((big && !bg1 && !a12_none) || (!big && !bg1 && sp1));
  wire at324 = rendering && vis && same && dq < 9'd324 && dot >= 9'd324 && !big && bg1 && !sp1;
  // pre-render com fundo em $1000: o A12 ficou baixo no vblank (v em $2xxx) e sobe na 1a busca de padrao (ponto 5): pulso extra (o filtro de M2 ve o tempo baixo longo). Visto no Armadillo x emulador de referencia
  wire at5 = rendering && line == 9'd261 && same && dq < 9'd5 && dot >= 9'd5 && bg1 && !v12;
  wire clk_a12 = at260 | at324 | at5 | a12_2006;
  always @(posedge clk) begin
    chg_t <= 1'b0; irq_p_clr <= 1'b0;
    if (rst) begin sel <= 3'd0; prg_mode <= 1'b0; chr_inv <= 1'b0; n108_1s <= 1'b0; n108_pg <= 1'b0; for (i = 0; i < 8; i = i + 1) r[i] <= 8'd0; latch <= 8'd0; reload <= 1'b0; irq_en <= 1'b0; mir_h <= 1'b0; ram_en <= 1'b0; ram_wp <= 1'b0; end
    else if (cpu_ce && we && ab[15] && mvar >= 3'd6) begin          // Taito TC0190 (33) / TC0690 (48): registradores diretos (mascara $A003/$E003)
      case ({ab[14:13], ab[1:0]})
        4'b00_00: begin r[6] <= {2'b00, dout[5:0]}; if (mvar == 3'd6) mir_h <= dout[6]; end
        4'b00_01: r[7] <= {2'b00, dout[5:0]};
        4'b00_10: begin r[0] <= {dout[6:0], 1'b0}; chg_t <= 1'b1; end        // 2 KB: valor = banco de 2 KB (nao deslocado)
        4'b00_11: begin r[1] <= {dout[6:0], 1'b0}; chg_t <= 1'b1; end
        4'b01_00, 4'b01_01, 4'b01_10, 4'b01_11: begin r[{1'b0, ab[1:0]} + 3'd2] <= dout; chg_t <= 1'b1; end
        4'b10_00: if (mvar == 3'd7) latch <= ~dout;                             // 48: latch invertido
        4'b10_01: if (mvar == 3'd7) reload <= 1'b1;
        4'b10_10: if (mvar == 3'd7) irq_en <= 1'b1;
        4'b10_11: if (mvar == 3'd7) irq_p_clr <= 1'b1;
        default:  if (mvar == 3'd7 && ab[1:0] == 2'b00) mir_h <= dout[6];       // $E000
      endcase
    end
    else if (cpu_ce && we && ab[15]) begin
      case ({ab[14:13], ab[0]})
        3'b000: begin sel <= dout[2:0]; if (mvar == 3'd0) begin prg_mode <= dout[6]; chr_inv <= dout[7]; end if (mvar == 3'd3) begin n108_1s <= 1'b1; n108_pg <= dout[6]; end end
        3'b001: begin r[sel] <= dout; if (mvar == 3'd3) begin n108_1s <= 1'b1; n108_pg <= dout[6]; end end
        3'b010: if (mvar == 3'd0) mir_h <= dout[0];
        3'b011: if (mvar == 3'd0) begin ram_en <= dout[7]; ram_wp <= dout[6]; end
        3'b100: if (mvar == 3'd0) latch <= dout;
        3'b101: if (mvar == 3'd0) reload <= 1'b1;
        3'b110: if (mvar == 3'd0) irq_en <= 1'b0;
        default: if (mvar == 3'd0) irq_en <= 1'b1;
      endcase
    end
    else if (clk_a12) reload <= 1'b0;
    bank8_0 <= (prg_mode ? (prg_mask - 6'd1) : r[6][5:0]) & prg_mask;
    bank8_1 <= r[7][5:0] & prg_mask;
    bank8_2 <= (prg_mode ? r[6][5:0] : (prg_mask - 6'd1)) & prg_mask;
    bank8_3 <= prg_mask;
  end
  always @(posedge clk) begin
    if (rst) begin cnt <= 8'd0; irq_p <= 1'b0; end
    else begin
      if (clk_a12) begin
        if (cnt == 8'd0 || reload) begin cnt <= latch; if (latch == 8'd0 && irq_en) irq_p <= 1'b1; end
        else begin cnt <= cnt - 8'd1; if (cnt == 8'd1 && irq_en) irq_p <= 1'b1; end
      end
      if ((cpu_ce && we && ab[15] && {ab[14:13], ab[0]} == 3'b110 && mvar < 3'd6) || irq_p_clr) irq_p <= 1'b0;
    end
  end
  assign irq = irq_p;
`ifdef M3DBG
  always @(posedge clk) begin
    if (cpu_ce && we && ab[15] && ab[14]) $display("M3W %04X %02X line=%0d dot=%0d cnt=%0d", ab, dout, line, dot, cnt);
    if (clk_a12) $display("M3A line=%0d dot=%0d cnt=%0d latch=%0d rl=%b en=%b ctrl=%02X mask=%02X", line, dot, cnt, latch, reload, irq_en, ctrl, mask);
  end
`endif
  // ---- CHR: 2 KB R0/R1 em $0000 (bit 0 ignorado), R2-R5 1 KB em $1000; chr_inv troca as metades ----
  wire       a16 = (mvar == 3'd2 || mvar == 3'd3);                 // 88/154: A16 do CHR = metade da tabela de padroes
  wire [7:0] lo_ = a16 ? 8'h3F : 8'hFF, hi_ = a16 ? 8'h40 : 8'h00;
  wire [7:0] w0 = (mvar == 3'd5) ? ({r[2][6:0], 1'b0} & chr_mask) : ({r[0][7:1], 1'b0} & lo_ & chr_mask);
  wire [7:0] w1 = (mvar == 3'd5) ? ({r[2][6:0], 1'b1} & chr_mask) : ({r[0][7:1], 1'b1} & lo_ & chr_mask);
  wire [7:0] w2 = (mvar == 3'd5) ? ({r[3][6:0], 1'b0} & chr_mask) : ({r[1][7:1], 1'b0} & lo_ & chr_mask);
  wire [7:0] w3 = (mvar == 3'd5) ? ({r[3][6:0], 1'b1} & chr_mask) : ({r[1][7:1], 1'b1} & lo_ & chr_mask);
  wire [7:0] w4 = (mvar == 3'd5) ? ({r[4][6:0], 1'b0} & chr_mask) : ((r[2] | hi_) & chr_mask);
  wire [7:0] w5 = (mvar == 3'd5) ? ({r[4][6:0], 1'b1} & chr_mask) : ((r[3] | hi_) & chr_mask);
  wire [7:0] w6 = (mvar == 3'd5) ? ({r[5][6:0], 1'b0} & chr_mask) : ((r[4] | hi_) & chr_mask);
  wire [7:0] w7 = (mvar == 3'd5) ? ({r[5][6:0], 1'b1} & chr_mask) : ((r[5] | hi_) & chr_mask);
  wire nb0 = (mvar == 3'd4) ? r[0][5] : r[0][7], nb1 = (mvar == 3'd4) ? r[1][5] : r[1][7];
  wire [3:0] nbi = (mvar == 3'd4) ? {r[5][5], r[4][5], r[3][5], r[2][5]} : {r[5][7], r[4][7], r[3][7], r[2][7]};
  assign ntq = chr_inv ? nbi : {nb1, nb1, nb0, nb0};
  assign chr_sb = chr_inv ? {w3, w2, w1, w0, w7, w6, w5, w4} : {w7, w6, w5, w4, w3, w2, w1, w0};
  // banco de CHR mudou DE FATO (novo trecho no tradutor): R0-R5 com valor novo, ou $8000 trocando a inversao de CHR (so' o MMC3).  Antes qualquer escrita em $8000/$8001
  // abria um trecho: trechos repetidos (SMB3: 6-7 por quadro, variando de um quadro para o outro) faziam o player segurar quadros.
  reg chg_r; always @(posedge clk) chg_r <= (cpu_ce && we && ab[15] && ab[14:13] == 2'b00 && mvar < 3'd6 &&
                                             ((ab[0] && sel <= 3'd5 && r[sel] != dout) || (!ab[0] && mvar == 3'd0 && dout[7] != chr_inv))) || chg_t;
  assign chg = chg_r;
endmodule
