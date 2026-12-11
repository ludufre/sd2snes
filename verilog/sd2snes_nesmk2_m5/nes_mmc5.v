// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
// nes_mmc5.v -- mapper 5 (MMC5), Fase 1 = SO' o Castlevania III (USA) e os hacks dele com o mesmo PRG (CRC 95CA9EC7).  Escrito do zero pela NESdev.
// FONTE: https://www.nesdev.org/wiki/MMC5
// O que fica (usado pelo CV3; provas: bancada = contadores_m5.vh, rodada full de 2.000 quadros; estatica = roteiros/estudo_mmc5.py):
//   PRG modo 2 ($5115 16 KB em $8000, $5116 8 KB em $C000, $5117 8 KB em $E000); CHR modo 3 (1 KB) com os conjuntos A ($5120-$5127) e B ($5128-$512B);
//   $5104 (modo da ExRAM), $5105 (telas), $5106/$5107 (preenchimento: $5105 = FF exibido em 240 linhas na bancada), ExRAM pela CPU (208 escritas no modo 0),
//   IRQ de linha ($5203/$5204), multiplicador ($5205/$5206) se MULT=1 (ver abaixo).
// CORTES (cada um com o motivo):
//   * PRG modos 0, 1 e 3 e o $5114: o CV3 so' escreve $5100 = 2 (bancada: so' o valor 02; estatica: 3 escritas, todas #$02); o $5114 so' vale no modo 3
//     (estatica: 0 escritas).  A partida em modo 3 com $5117 = $FF ($E000 = ultimo banco) e' igual ao modo 2 com $5117 = $FF no reset: o vetor de reset funciona.
//   * bit 7 (ROM/RAM) de $5115-$5117 e a PRG-RAM ($5102/$5103/$5113 e a janela $6000-$7FFF): a bancada viu 0 escritas em $6000-$7FFF; estatica: 0 escritas
//     em $5102/$5103/$5113; o cabecalho nao tem PRG-RAM.
//   * CHR modos 0, 1 e 2: so' $5101 = 3 (bancada: so' o valor 03).  No modo 3 cada registrador JA' E' o banco de 1 KB da janela: as 16 janelas deixam de ser
//     pre-calculadas em registradores (antes: 4 modos x 16 janelas em flip-flops) -- sa/sb sao os proprios registradores.
//   * $5130 (bits altos do banco de CHR): 0 escritas na bancada e na estatica; 128 KB de CHR = 128 bancos de 1 KB cabem em 8 bits.
//   * "ultimo conjunto escrito" para o $2007: a bancada viu 0 leituras de CHR por $2007 (chr_leituras = 0); a leitura usa o conjunto A (ver nes_sys).
//   * som ($5000-$5015), divisao vertical ($5200-$5202), atributo estendido: ja' fora (bancada: divisao 0; $5104 so' = 0).
// MULTIPLICADOR (MULT): a bancada NAO o viu em 2.000 quadros (0 escritas em $5205/$5206), mas a estatica acha uma rotina real no banco de 8 KB 11 do PRG
//   (offsets $17DF4-$17E0E: LDA tabela,Y / STA $5205 / LDA $0606,X / STA $5206 / LDA $5205, duas vezes).  Sem ele essa rotina leria barramento aberto.
//   MULT=0 corta (decisao do dono); o padrao e' 1.
`timescale 1ns / 1ps
module nes_mmc5 #(parameter MULT = 1) (
  input             clk, input rst, input cpu_ce,
  input      [15:0] ab, input [7:0] dout, input we,
  input      [8:0]  line, input [7:0] mask,
  input      [5:0]  prg_mask,               // bancos de 8 KB - 1
  input      [7:0]  chr_mask,               // bancos de 1 KB - 1
  output     [5:0]  pb0, output [5:0] pb1, output [5:0] pb2, output [5:0] pb3,   // bancos de 8 KB em $8000/$A000/$C000/$E000
  output     [63:0] sa, output [63:0] sb,  // conjuntos A e B em 8 janelas de 1 KB (janela k nos bits 8k+7:8k); B repete $0000-$0FFF em $1000-$1FFF
  output reg        chg,                    // pulso: registrador de CHR com valor NOVO (trecho novo no tradutor)
  output reg [7:0]  nt_map, output reg [7:0] fill_t, output reg [1:0] fill_c, output reg [1:0] ex_mode,
  output            ex_cpu,                 // ciclo da CPU em $5C00-$5FFF
  output            ex_we,                  // escrita da CPU na ExRAM permitida neste ciclo
  output            rd_on, output [7:0] rd_d, input [7:0] ex_q,
  output            irq
);
  reg [7:0] p15, p16, p17;
  reg [7:0] ca [0:7]; reg [7:0] cb [0:3];   // bancos de 1 KB ja' mascarados pelo tamanho do CHR
  reg [7:0] tline; reg ien, ipend, infr; reg [7:0] ma, mb;
  integer i;
  wire w = cpu_ce & we;
  wire rendering = mask[3] | mask[4];
  wire [7:0] cd = dout & chr_mask;
  always @(posedge clk) begin
    chg <= 1'b0;
    if (rst) begin p15 <= 8'hFF; p16 <= 8'hFF; p17 <= 8'hFF;
                   nt_map <= 8'd0; fill_t <= 8'd0; fill_c <= 2'd0; ex_mode <= 2'd0; tline <= 8'd0; ien <= 1'b0; ma <= 8'hFF; mb <= 8'hFF;
                   for (i = 0; i < 8; i = i + 1) ca[i] <= 8'd0; for (i = 0; i < 4; i = i + 1) cb[i] <= 8'd0; end
    else if (w && ab[15:8] == 8'h51) begin
      // valor novo num registrador de CHR (escritas repetidas nao abrem trecho: o SNES so' tem 8 trechos por quadro)
      chg <= (ab[7:4] == 4'h2 && !ab[3] && ca[ab[2:0]] != cd) || (ab[7:4] == 4'h2 && ab[3:2] == 2'b10 && cb[ab[1:0]] != cd);
      case (ab[7:0])
        8'h04: ex_mode <= dout[1:0]; 8'h05: nt_map <= dout;  8'h06: fill_t <= dout;  8'h07: fill_c <= dout[1:0];
        8'h15: p15 <= dout; 8'h16: p16 <= dout; 8'h17: p17 <= dout;
        default: ;
      endcase
      if (ab[7:4] == 4'h2) begin
        if (!ab[3]) ca[ab[2:0]] <= cd;
        else if (ab[2] == 1'b0) cb[ab[1:0]] <= cd;
      end
    end
    else if (w && ab[15:8] == 8'h52) begin
      case (ab[7:0]) 8'h03: tline <= dout; 8'h04: ien <= dout[7]; 8'h05: ma <= dout; 8'h06: mb <= dout; default: ; endcase
    end
  end
  // ---- PRG modo 2 (combinacional: os registradores so' mudam na escrita) ----
  assign pb0 = {p15[5:1], 1'b0} & prg_mask; assign pb1 = {p15[5:1], 1'b1} & prg_mask; assign pb2 = p16[5:0] & prg_mask; assign pb3 = p17[5:0] & prg_mask;
  // ---- CHR modo 3: janela k = registrador k ----
  assign sa = {ca[7], ca[6], ca[5], ca[4], ca[3], ca[2], ca[1], ca[0]};
  assign sb = {cb[3], cb[2], cb[1], cb[0], cb[3], cb[2], cb[1], cb[0]};
  // ---- IRQ de linha: "in frame" e comparacao na troca de linha ----
  reg [8:0] lq;
  always @(posedge clk) begin
    lq <= line;
    if (rst) begin ipend <= 1'b0; infr <= 1'b0; end
    else begin
      if (!rendering || line >= 9'd240) infr <= 1'b0;
      else if (line != lq) begin infr <= 1'b1; if (infr && tline != 8'd0 && line[7:0] == tline) ipend <= 1'b1; end
      if (cpu_ce && !we && ab == 16'h5204) ipend <= 1'b0;
    end
  end
  assign irq = ipend & ien;
  // ---- multiplicador (bloco MULT18X18) ----
  wire [15:0] prod = (MULT != 0) ? ma * mb : 16'd0;
  // ---- ExRAM: regras de acesso da CPU ----
  assign ex_cpu = (ab[15:10] == 6'b010111);
  assign ex_we  = we && ex_cpu && ((ex_mode == 2'd2) || (!ex_mode[1] && infr));
  assign rd_on  = (ab == 16'h5204) || ((MULT != 0) && (ab == 16'h5205 || ab == 16'h5206)) || (ex_cpu && ex_mode[1]);
  assign rd_d   = (ab == 16'h5204) ? {ipend, infr, 6'd0} : (MULT != 0 && ab == 16'h5205) ? prod[7:0] : (MULT != 0 && ab == 16'h5206) ? prod[15:8] : ex_q;
endmodule
