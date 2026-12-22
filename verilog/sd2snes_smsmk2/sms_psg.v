// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormSMS (GPL-2.0-only)
//
// sms_psg.v -- PSG do Master System (3 tons + ruido), escrito do zero a partir do comportamento documentado do chip:
//   * relogio = Z80 / 16 (um passo a cada 16 ce da Z80);
//   * tom: contador de 10 bits recarregado com o periodo; a saida inverte a cada recarga; periodo 0 ou 1 = saida fixa
//     em 1;
//   * ruido: periodo 10h, 20h, 40h ou o do tom 3; LFSR de 16 bits (branco: realimenta bit 0 xor bit 3; periodico: so o
//     bit 0), reiniciado com 8000h a cada escrita no registrador do ruido;
//   * volume: atenuacao de 4 bits, 2 dB por passo, 15 = mudo.  Saida bipolar por canal (+nivel / -nivel), soma dos 4
//     canais feita em serie (um canal por ce, tabela de volume registrada).
// M1c (tempo): tudo anda SO no ce da Z80 (>= 26 clk entre dois): a escrita fica travada em wq_* ate o ce seguinte, e o
//   reset tambem e aplicado no ce.  Por isso os registradores do PSG tem multiciclo de 8 clk (ucf.extra,
//   TS_PSG).  Conferencia (SMS_DBG): nenhum registrador fora de wq_* muda num clk que nao segue um ce (dbg_psg).
`timescale 1ns / 1ps
module sms_psg (
  input                    clk,
  input                    reset,
  input                    zce,
  input                    wr,          // pulso: escrita na porta do PSG (1 clk depois de um ce)
  input             [7:0]  d,
  output reg signed [15:0] sample
`ifdef SMS_DBG
 ,output reg               dbg_psg      // 1 = algum registrador do multiciclo mudou fora do ce
`endif
);
  reg [9:0] per0 = 0, per1 = 0, per2 = 0, cnt0 = 0, cnt1 = 0, cnt2 = 0;
  reg [3:0] vol0 = 4'hF, vol1 = 4'hF, vol2 = 4'hF, vol3 = 4'hF;
  reg [2:0] nreg = 0;
  reg [9:0] ncnt = 0;
  reg       o0 = 1, o1 = 1, o2 = 1, nclk = 0;
  reg [15:0] lfsr = 16'h8000;
  reg [1:0] lch = 0; reg ltyp = 0;
  reg [3:0] div = 0;
  reg [1:0] fase = 0;
  reg [12:0] lv = 0; reg lo = 0;
  reg signed [15:0] acc = 0;
  initial sample = 16'sd0;

  // ---------------------------------------------------------------- trava da escrita (o unico que muda fora do ce)
  reg wq_p = 1'b0; reg [7:0] wq_d = 8'h00;
  always @(posedge clk) begin
    if (wr) begin wq_p <= 1'b1; wq_d <= d; end
    else if (zce) wq_p <= 1'b0;
  end

  function [12:0] nivel(input [3:0] a);
    case (a)
      4'd0: nivel = 13'd8191; 4'd1: nivel = 13'd6506; 4'd2: nivel = 13'd5168; 4'd3: nivel = 13'd4105;
      4'd4: nivel = 13'd3261; 4'd5: nivel = 13'd2590; 4'd6: nivel = 13'd2057; 4'd7: nivel = 13'd1634;
      4'd8: nivel = 13'd1298; 4'd9: nivel = 13'd1031; 4'd10: nivel = 13'd819; 4'd11: nivel = 13'd650;
      4'd12: nivel = 13'd516; 4'd13: nivel = 13'd410; 4'd14: nivel = 13'd326; default: nivel = 13'd0;
    endcase
  endfunction

  wire [1:0] ch  = wq_d[7] ? wq_d[6:5] : lch;
  wire       typ = wq_d[7] ? wq_d[4] : ltyp;
  wire       nw  = wq_p && ch == 2'd3 && !typ;                   // escrita no registrador do ruido
  wire       tick = div == 4'd15;
  wire [9:0] nper = (nreg[1:0] == 2'd0) ? 10'h010 : (nreg[1:0] == 2'd1) ? 10'h020 : (nreg[1:0] == 2'd2) ? 10'h040 : per2;
  wire [3:0] va = (fase == 2'd0) ? vol0 : (fase == 2'd1) ? vol1 : (fase == 2'd2) ? vol2 : vol3;
  wire       oa = (fase == 2'd0) ? o0 : (fase == 2'd1) ? o1 : (fase == 2'd2) ? o2 : lfsr[0];
  wire signed [15:0] cv = lo ? {3'b000, lv} : -{3'b000, lv};     // canal consultado no ce anterior

  always @(posedge clk) if (zce) begin
    if (reset) begin
      per0 <= 10'd0; per1 <= 10'd0; per2 <= 10'd0; vol0 <= 4'hF; vol1 <= 4'hF; vol2 <= 4'hF; vol3 <= 4'hF;
      nreg <= 3'd0; lch <= 2'd0; ltyp <= 1'b0;
      div <= 4'd0; cnt0 <= 10'd0; cnt1 <= 10'd0; cnt2 <= 10'd0; ncnt <= 10'd0;
      o0 <= 1'b1; o1 <= 1'b1; o2 <= 1'b1; nclk <= 1'b0; lfsr <= 16'h8000;
      fase <= 2'd0; lv <= 13'd0; lo <= 1'b0; acc <= 16'sd0; sample <= 16'sd0;
    end else begin
      // ---- escrita travada
      if (wq_p) begin
        if (wq_d[7]) begin lch <= wq_d[6:5]; ltyp <= wq_d[4]; end
        if (typ) begin
          case (ch) 2'd0: vol0 <= wq_d[3:0]; 2'd1: vol1 <= wq_d[3:0]; 2'd2: vol2 <= wq_d[3:0]; default: vol3 <= wq_d[3:0]; endcase
        end else if (ch == 2'd3) nreg <= wq_d[2:0];
        else if (wq_d[7]) begin
          case (ch) 2'd0: per0[3:0] <= wq_d[3:0]; 2'd1: per1[3:0] <= wq_d[3:0]; default: per2[3:0] <= wq_d[3:0]; endcase
        end else begin
          case (ch) 2'd0: per0[9:4] <= wq_d[5:0]; 2'd1: per1[9:4] <= wq_d[5:0]; default: per2[9:4] <= wq_d[5:0]; endcase
        end
      end
      // ---- geradores (passo a cada 16 ce)
      div <= div + 4'd1;
      if (tick) begin
        if (cnt0 <= 10'd1) begin cnt0 <= per0; o0 <= (per0 <= 10'd1) ? 1'b1 : ~o0; end else cnt0 <= cnt0 - 10'd1;
        if (cnt1 <= 10'd1) begin cnt1 <= per1; o1 <= (per1 <= 10'd1) ? 1'b1 : ~o1; end else cnt1 <= cnt1 - 10'd1;
        if (cnt2 <= 10'd1) begin cnt2 <= per2; o2 <= (per2 <= 10'd1) ? 1'b1 : ~o2; end else cnt2 <= cnt2 - 10'd1;
        if (ncnt <= 10'd1) begin
          ncnt <= nper; nclk <= ~nclk;
          if (!nclk) lfsr <= {nreg[2] ? (lfsr[0] ^ lfsr[3]) : lfsr[0], lfsr[15:1]};   // borda de subida
        end else ncnt <= ncnt - 10'd1;
      end
      if (nw) lfsr <= 16'h8000;
      // ---- volume (tabela registrada) e soma: um canal por ce, amostra a cada 4 ce
      fase <= fase + 2'd1;
      lv <= nivel(va); lo <= oa;
      if (fase == 2'd0) begin sample <= acc + cv; acc <= 16'sd0; end     // cv = canal 3
      else if (fase == 2'd1) acc <= cv;                                 // canal 0
      else acc <= acc + cv;
    end
  end

`ifdef SMS_DBG
  wire [163:0] st_mc = {per0, per1, per2, cnt0, cnt1, cnt2, vol0, vol1, vol2, vol3, nreg, ncnt, o0, o1, o2, nclk, lfsr,
                        lch, ltyp, div, fase, lv, lo, acc, sample};
  reg  [163:0] st_q = 164'd0; reg zce_q = 1'b0, arm = 1'b0;
  initial dbg_psg = 1'b0;
  always @(posedge clk) begin
    st_q <= st_mc; zce_q <= zce; arm <= 1'b1;
    if (arm && st_q !== st_mc && !zce_q) dbg_psg <= 1'b1;
  end
`endif
endmodule
