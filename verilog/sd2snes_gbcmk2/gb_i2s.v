// SPDX-License-Identifier: GPL-2.0-or-later
//
// gb_i2s.v -- M5.1b: saida I2S do audio do Game Boy para o DAC do Mk.II (CS4344), no lugar do dac.v do SGB
// (que traz MSU, buffer de audio em BRAM, filtro CIC e volume: 408 LUT no G2a).
//
// Derivado do a26_i2s.v do STorm2600 (AndinhoNFS, GPL-2.0-or-later; ver o cabecalho dele para as fontes do I2S e
// do CS4344): mesmo contador de fase, mesmas relacoes de clock e o mesmo atraso dos pinos.  Diferencas:
//   * ESTEREO: o APU entrega {direito[9:0], esquerdo[9:0]} em complemento de 2 (dac.v do SGB:
//     lrck ? sgb_apu_dat[19:10] : sgb_apu_dat[9:0]); a palavra carregada na borda do LRCK e a do canal da metade
//     que comeca (WS = 0 esquerdo, WS = 1 direito);
//   * escala fixa x32 (10 bits -> 16 bits, sem o volume selecionavel do SGB) e SEM o filtro CIC: retencao de ordem
//     zero, como o Atari.  Qualidade do som: HIPOTESE ate ouvir no console.
//   * clkin = 84 MHz (o CLK2 do shell do SGB), nao 96: MCLK = 10,5 MHz, LRCK = MCLK / 64.  O CS4344 aceita
//     MCLK/LRCK = 64 (modo de velocidade alta, segundo o datasheet que o a26_i2s cita): HIPOTESE ate o console.
`timescale 1ns / 1ps
module gb_i2s (
  input         clkin,
  input  [19:0] apu_dat,     // {direito[9:0], esquerdo[9:0]}, complemento de 2
  output        sdout,
  output        mclk_out,
  output        lrck_out,
  output        sclk_out
);
  reg [10:0] phase = 11'h100;
  reg        started = 1'b0;
  always @(posedge clkin) begin
    phase   <= phase + 11'd1;
    started <= 1'b1;
  end
  wire sclk_fall = started && (phase[3:0] == 4'd0);
  wire word_edge = sclk_fall && (phase[7:4] == 4'd0);

  // canal da metade que comeca nesta borda: phase[8] ja e o WS novo (antes do atraso de pino)
  wire [9:0]  amostra = phase[8] ? apu_dat[19:10] : apu_dat[9:0];
  wire [15:0] palavra = {amostra[9], amostra, 5'b00000};   // x32, sinal preservado

  reg [15:0] word = 16'h0000;
  reg        sd   = 1'b0;
  always @(posedge clkin) begin
    if (sclk_fall) begin
      sd   <= word[15];
      word <= word_edge ? palavra : {word[14:0], 1'b0};
    end
  end
  reg [2:0] d_mclk = 3'b000, d_lrck = 3'b000;
  reg [1:0] d_sclk = 2'b00;
  always @(posedge clkin) begin
    d_mclk <= {d_mclk[1:0], phase[2]};
    d_lrck <= {d_lrck[1:0], phase[8]};
    d_sclk <= {d_sclk[0],  phase[3]};
  end
  assign mclk_out = ~d_mclk[2];
  assign lrck_out =  d_lrck[2];
  assign sclk_out =  d_sclk[1];
  assign sdout    =  sd;
endmodule
