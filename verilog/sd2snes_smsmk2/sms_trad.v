// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormSMS (GPL-2.0-only)
//
// sms_trad.v -- M3: tradutor de imagem (escrito do zero).  Sem buffer: serve ao SNES, pela janela ($2025/$2026 indice,
//   $2027 dado que anda sozinho), vistas da VRAM/CRAM do VDP ja no formato do PPU do SNES, lidas da porta B da VRAM:
//     indice 4000h-7FFFh  tiles: 512 tiles 4bpp do SNES (32 bytes cada).  So troca de bits do endereco: o byte o do tile
//                         no SNES (o[4] = planos 2/3, o[3:1] = linha, o[0] = plano par/impar) e o byte {linha, plano}
//                         do SMS.
//     indice 8800h-881Fh  CRAM crua (6 bits; o M2 usava 4000h)
//     indice 9000h-903Fh  CRAM do SNES: cor c em 2c/2c+1, BGR555 (2 bits por canal -> {v, v, v[1]})
//     indice 9800h-9EFFh  mapa do SNES: 32 x 28 entradas da tabela de nomes (base do registrador 2); o byte alto vira
//                         {vflip, hflip, prioridade, 00, paleta, 0, tile 8}
//     indice A000h-A21Fh  OAM do SNES: 128 sprites 8x8 (SNES i = SMS i/2, metade i%2: 8x16 vira dois 8x8) + tabela
//                         alta.  Y = 208 encerra a lista (ate a proxima escrita no indice); Y + 17 (o SMS desenha a partir da linha Y + 1, o SNES
//                         na linha visivel y; 192 linhas no meio das 224); X - 8 com o bit 3 do registrador 0; tile + 256 com o bit 2 do registrador 6;
//                         prioridade 2, paleta 0 (CGRAM 128).  A lista tem de ser lida em ordem, desde o comeco.
//     indice A800h-A81Fh  mapa de blocos alterados: 256 bits, um por bloco de 64 bytes da VRAM (uma linha do mapa = um
//                         bloco); a leitura de um byte o zera, sem perder uma escrita da Z80 no mesmo instante
//     indice B000h-B7FFh  ROM, 2 KB do comeco (so com a Z80 parada: o player le a assinatura do nosso teste)
//   Tempo: o indice so muda no $2025/$2026 ou numa leitura, e duas leituras estao a >= 35 clk (8 ciclos de 21,477 MHz);
//   por isso as vistas (endereco da porta B e o dado) sao multiciclo (TS_TRAD, 8 clk), conferido em sms_top (SMS_DBG).
//   O mapa de sujos fica fora do multiciclo: sai de um registro (sj_q) atualizado todo clk.
`timescale 1ns / 1ps
module sms_trad (
  input             clk,
  input      [15:0] idx,
  input             rd_ev,        // o SNES le o dado neste clk (o indice anda depois)
  input             idx_wr,       // o SNES escreveu o indice
  output reg [13:0] va,           // endereco da porta B da VRAM
  input      [7:0]  vq,           // VRAM[va] (1 clk)
  output     [4:0]  ca,           // endereco da CRAM
  input      [5:0]  cq,
  input      [7:0]  r0, r1, r2, r5, r6,
  input             vw_ev,        // a Z80 escreveu a VRAM neste clk ...
  input      [7:0]  vw_blk,       // ... neste bloco de 64 bytes
  output reg [7:0]  tv,           // dado da vista (multiciclo)
  output reg [7:0]  sj_q,         // byte do mapa de sujos no indice (1 clk)
  output            e_sujo,
  // ROM (so com a Z80 parada)
  input             zrst,
  input      [7:0]  r_base,
  input             BUS_RDY,
  output            pk_rrq,
  output reg [23:0] pk_adr,
  input      [15:0] ROM_DATA_IN
);
  wire [1:0] es = idx[15:14];
  wire [2:0] sub = idx[13:11];
  wire e_tile = (es == 2'd1);
  wire e_crs  = (es == 2'd2) && (sub == 3'd1);
  wire e_csn  = (es == 2'd2) && (sub == 3'd2);
  wire e_mapa = (es == 2'd2) && (sub == 3'd3);
  wire e_oam  = (es == 2'd2) && (sub == 3'd4);
  assign e_sujo = (es == 2'd2) && (sub == 3'd5);
  wire e_rom  = (es == 2'd2) && (sub == 3'd6);

  // ---------------------------------------------------------------- OAM: sprite do SNES i = idx[8:2], SMS n = i / 2
  wire [5:0] n = idx[8:3];
  wire       metade = idx[2];
  wire       alta = idx[9];                 // tabela alta (A200h-A21Fh): byte m = sprites 4m..4m+3 = SMS 2m e 2m+1
  reg        t_fase = 1'b0, t_fq = 1'b0;    // tabela alta: le X[2m] e X[2m+1] alternando a cada clk
  reg  [7:0] t_xa = 8'd0, t_xb = 8'd0;
  reg        t_fim = 1'b0;                  // Y = 208 ja visto nesta leitura da lista
  always @* begin
    va = idx[13:0];
    if (e_tile) va = {idx[13:5], idx[3:1], idx[4], idx[0]};
    else if (e_mapa) va = {r2[3:1], idx[10:0]};
    else if (e_oam) begin
      if (alta) va = {r5[6:1], 1'b1, idx[4:0], t_fase, 1'b0};
      else case (idx[1:0])
        2'd1:    va = {r5[6:1], 2'b00, n};               // Y
        2'd0:    va = {r5[6:1], 1'b1, n, 1'b0};          // X
        default: va = {r5[6:1], 1'b1, n, 1'b1};          // tile
      endcase
    end
  end
  always @(posedge clk) begin
    t_fase <= ~t_fase; t_fq <= t_fase;
    if (t_fq) t_xb <= vq; else t_xa <= vq;
    if (idx_wr) t_fim <= 1'b0;
    else if (rd_ev && e_oam && !alta && idx[1:0] == 2'd1 && vq == 8'hD0) t_fim <= 1'b1;
  end
  wire [8:0] x9  = {1'b0, vq} - (r0[3] ? 9'd8 : 9'd0);
  wire       xna = r0[3] && (t_xa < 8'd8);
  wire       xnb = r0[3] && (t_xb < 8'd8);
  wire       oculto = t_fim || (vq == 8'hD0) || (metade && !r1[1]);
  wire [7:0] y = vq + {4'd1, metade, 3'd1};               // + 17 (+ 8 na metade de baixo)
  reg  [7:0] v_oam;
  always @* begin
    if (alta) v_oam = {1'b0, xnb, 1'b0, xnb, 1'b0, xna, 1'b0, xna};
    else case (idx[1:0])
      2'd0: v_oam = x9[7:0];
      2'd1: v_oam = (oculto || (y>=208) || (y<9)) ? 8'hF0 : y;
      2'd2: v_oam = r1[1] ? {vq[7:1], metade} : vq;
      default: v_oam = {4'b0010, 3'b000, r6[2]};
    endcase
  end

  // ---------------------------------------------------------------- CRAM
  assign ca = e_crs ? idx[4:0] : idx[5:1];
  wire [4:0] er = {cq[1:0], cq[1:0], cq[1]};
  wire [4:0] eg = {cq[3:2], cq[3:2], cq[3]};
  wire [4:0] eb = {cq[5:4], cq[5:4], cq[5]};

  // ---------------------------------------------------------------- ROM (Z80 parada)
  reg  [1:0]  t_ps = 2'd0;
  reg         t_pv = 1'b0;
  reg  [10:0] t_pa = 11'd0;
  reg  [7:0]  t_pd = 8'd0;
  assign pk_rrq = (t_ps == 2'd1) & BUS_RDY;
  always @(posedge clk) begin
    case (t_ps)
      2'd0: if (zrst && e_rom && (!t_pv || t_pa != idx[10:0])) begin
              t_ps <= 2'd1; t_pv <= 1'b0; t_pa <= idx[10:0];
              pk_adr <= {r_base, 16'h0000} + {13'd0, idx[10:0]};
            end
      2'd1: if (BUS_RDY) t_ps <= 2'd2;
      2'd2: if (BUS_RDY) begin t_pd <= ROM_DATA_IN[7:0]; t_pv <= 1'b1; t_ps <= 2'd0; end
      default: t_ps <= 2'd0;
    endcase
    if (!zrst) begin t_ps <= 2'd0; t_pv <= 1'b0; end
  end

  // ---------------------------------------------------------------- dado da vista
  always @* begin
    tv = vq;                                                     // tiles (e VRAM crua)
    if (e_crs) tv = {2'b00, cq};
    else if (e_csn) tv = idx[0] ? {1'b0, eb, eg[4:3]} : {eg[2:0], er};
    else if (e_mapa) tv = idx[0] ? {vq[2], vq[1], vq[4], 2'b01, vq[3], 1'b0, vq[0]} : vq;
    else if (e_oam) tv = v_oam;
    else if (e_rom) tv = (t_pv && t_pa == idx[10:0]) ? t_pd : 8'h00;
  end

  // ---------------------------------------------------------------- mapa de sujos (32 x 8 bits, LUT-RAM)
  // Todo bloco comeca sujo (o player copia tudo no comeco).  Escrita da Z80: marca o bit (le-modifica-escreve num clk);
  // leitura do SNES: devolve sj_q1 (via t_pk); no clk seguinte zera so os bits devolvidos (o evento e o byte
  // ficam em registradores: a decodificacao do endereco do SNES nao chega a RAM no mesmo clk).  Uma marca pendente no
  // mesmo byte e juntada, em outro byte espera 1 clk.  Duas leituras do SNES ficam a >= 35 clk.
  (* ram_style = "distributed" *) reg [7:0] sj_m [0:31];
  integer k;
  initial for (k = 0; k < 32; k = k + 1) sj_m[k] = 8'hFF;
  reg        sj_p = 1'b0;
  reg  [7:0] sj_b = 8'd0;
  reg        sj_clr = 1'b0;          // limpeza pendente (lido no clk anterior)
  reg  [4:0] sj_ia = 5'd0;           // byte lido
  reg  [7:0] sj_v = 8'd0;            // valor devolvido ao SNES
  reg  [7:0] sj_q1 = 8'd0;           // sj_q do clk anterior: e o que o SNES recebe (t_pk no sms_top)
  wire       sj_mesmo = sj_p && (sj_b[7:3] == sj_ia);
  wire [4:0] sj_a = sj_clr ? sj_ia : sj_b[7:3];
  wire [7:0] sj_r = sj_m[sj_a];
  wire [7:0] sj_bit = 8'h01 << sj_b[2:0];
  always @(posedge clk) begin
    sj_q <= sj_m[idx[4:0]];
    sj_q1 <= sj_q;
    sj_clr <= rd_ev && e_sujo;
    if (rd_ev) begin sj_ia <= idx[4:0]; sj_v <= sj_q1; end
    if (sj_clr) begin
      sj_m[sj_a] <= (sj_r & ~sj_v) | (sj_mesmo ? sj_bit : 8'h00);
      if (sj_mesmo) sj_p <= 1'b0;
    end else if (sj_p) begin
      sj_m[sj_a] <= sj_r | sj_bit;
      sj_p <= 1'b0;
    end
    if (vw_ev) begin sj_p <= 1'b1; sj_b <= vw_blk; end
  end
endmodule
