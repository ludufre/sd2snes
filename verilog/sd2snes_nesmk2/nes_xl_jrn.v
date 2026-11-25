// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
//
// nes_xl_jrn.v -- diario dos tiles de CHR-RAM alterados (para o player copiar para a VRAM do SNES).  O jogo com CHR-RAM escreve os tiles depois do boot; o conversor
// (nes_xl_chr) grava a versao convertida na area estatica da PSRAM, mas a VRAM do SNES so' recebe o que o player copiar.  Aqui: anel de 1024 entradas (BRAM, 1 RAMB16)
// com o indice (9 bits) de cada tile concluido.  Uma entrada so' fica VISIVEL ao player (head_vis) quando todas as escritas anteriores ja' chegaram a' PSRAM
// (wr_idle do nes_mem estavel por 2 clk e conversor ocioso): o player nunca le' dado velho de uma entrada visivel.  O player le' cnt (bit 7 = estouro), depois LO e HI
// (a leitura de HI retira a entrada); escrever em CLR descarta tudo o que e' visivel e limpa o estouro (o player entao copia a CHR inteira).
`timescale 1ns / 1ps
module nes_xl_jrn (
  input            clk,
  input            rst,
  input            push,
  input            rc_done,         // pulso: a CHR-ROM foi reconvertida (troca de banco): marca estouro quando as escritas chegarem a' PSRAM

  input      [8:0] tile,
  input      [5:0] wr_seq,          // escritas do tradutor aceitas pela fila do nes_mem (modulo 64)
  input      [5:0] wr_done,         // ... e concluidas na PSRAM
  input            pop,             // pulso: leitura de HI
  input            clr,             // pulso: escrita em CLR
  output     [7:0] cnt,
  output     [7:0] lo,
  output     [7:0] hi,
  output    [10:0] hp11,        // entradas empurradas (modulo 2048): o tradutor grava no cabecalho do buffer, no fim da area visivel
  output    [10:0] tl11         // entradas ja' retiradas pelo player (modulo 2048)
);
  reg [8:0] jm [0:1023];
  reg [10:0] hp, hv, tl;            // head pendente, head visivel, tail (11 bits: distingue cheio de vazio)
  reg rc_pend; reg [5:0] rc_need; initial begin rc_pend = 1'b0; rc_need = 6'd0; end
  reg ovf; reg [8:0] rd; reg [5:0] need; reg [10:0] hpn;   // need = escritas que precisam estar concluidas para a ultima entrada empurrada ser visivel; hpn = head com essa entrada
  reg [10:0] n; reg full;           // contagens REGISTRADAS (1 clk de atraso: a CPU do SNES le' de tempos em tempos; corta os subtratores do caminho de 96 MHz)
  always @(posedge clk) begin
    n <= hv - tl; full <= ((hp - tl) >= 11'd1023);
    if (rst) begin hp <= 11'd0; hv <= 11'd0; tl <= 11'd0; ovf <= 1'b0; rc_pend <= 1'b0; end
    else begin
      if (push) begin
        jm[hp[9:0]] <= tile; hp <= hp + 11'd1; need <= wr_seq; hpn <= hp + 11'd1;
        if (full) ovf <= 1'b1;
      end
      // visivel quando TODAS as escritas aceitas ate' o empurrao ja' foram concluidas na PSRAM ((done - need) mod 64 < 32); nao depende da fila esvaziar (o tradutor escreve sem parar)
      if (!push && hv != hpn && (wr_done - need) < 6'd32) hv <= hpn;
      if (rc_done) begin rc_pend <= 1'b1; rc_need <= wr_seq; end
      else if (rc_pend && (wr_done - rc_need) < 6'd32) begin ovf <= 1'b1; rc_pend <= 1'b0; end
      if (clr) begin tl <= hv; ovf <= 1'b0; end
      else if (pop && n != 11'd0) tl <= tl + 11'd1;
    end
    rd <= jm[tl[9:0]];
  end
  assign cnt = {ovf, (n > 11'd127) ? 7'd127 : n[6:0]};
  assign lo = rd[7:0];
  assign hi = {7'd0, rd[8]};
  assign hp11 = hp;
  assign tl11 = tl;
endmodule
