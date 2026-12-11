// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
// nes_ce.v -- clock enable da CPU do NES a partir do clock de 96 MHz do Mk.II (CLK2 do sd2snes_base).
//
// FONTE: NESdev wiki, "Cycle reference chart" (ref/web/nes_Cycle_reference_chart.html): NTSC master clock = 236.25 MHz / 11 =
//   21.477272... MHz "by definition"; CPU = master / 12 = 1.789773 MHz (2A03).
// Razao exata CPU/clk = (236.25/11/12) / 96 = 945 / 50688 = 105 / 5632 (mdc = 9).  Acumulador de fase: acc += 105 a cada clk;
// quando acc >= 5632, subtrai 5632 e gera ce.  Media exata de 105 pulsos a cada 5632 clk; espacamento 53 ou 54 clk
// (nunca menor que 53 clk = 552 ns, usado como multiciclo no ucf.extra do shell).
// Premissa: clk = 96 MHz exatos.  Nota: o shell restringe o clock a 96,04 MHz (24,01 MHz x 4); com o cristal real o erro e' de
// 4e-4 relativo (nao medido no hardware).
`timescale 1ns / 1ps
// (2026-11-11) FONTE PELO CLOCK DO SNES (NTSC): o NES e o SNES NTSC usam o mesmo cristal (21,477272 MHz; CPU do NES = mestre / 12).  Com o SNES_SYSCLK (pino P180)
// sincronizado e dividido por 12, o ritmo do NES fica amarrado ao do SNES (o quadro dos dois tem ~357366 ciclos do mestre): sem deriva, sem quadro repetido/pulado pela fase.
// Escolha: o PLAYER diz se o SNES e' NTSC ($213F bit 4 = 0) no bit 6 do registrador 7 (trava); so' entao o ce vem do SNES_SYSCLK.  Sem o bit (partida, players antigos,
// SNES PAL): acumulador por 96 MHz.  (A deteccao automatica por contagem de bordas custava ~70 LUT/FF e nao cabia na m3v.)
module nes_ce (
  input      clk,
  input      rst,
  input      sysclk,             // SNES_SYSCLK (assincrono)
  input      use_snes,           // 1 = SNES NTSC confirmado pelo player
  output reg ce,
  output     src_snes            // 1 = ce pelo clock do SNES
);
  (* ASYNC_REG = "TRUE" *) reg [2:0] sy; always @(posedge clk) sy <= {sy[1:0], sysclk};
  wire rise = sy[1] & ~sy[2];
  wire ntsc = use_snes;
  assign src_snes = ntsc;
  reg [3:0] d12; initial d12 = 4'd0;
  wire ce_s = rise && (d12 == 4'd11);
  always @(posedge clk) if (rise) d12 <= (d12 == 4'd11) ? 4'd0 : d12 + 4'd1;
  localparam [12:0] NUM = 13'd105, DEN = 13'd5632;
  reg [12:0] acc;
  wire [13:0] sum = {1'b0, acc} + {1'b0, NUM};
  reg ce_a;
  always @(posedge clk) begin
    if (rst) begin acc <= 13'd0; ce_a <= 1'b0; end
    else if (sum >= {1'b0, DEN}) begin acc <= sum[12:0] - DEN; ce_a <= 1'b1; end
    else begin acc <= sum[12:0]; ce_a <= 1'b0; end
  end
  always @(posedge clk) ce <= rst ? 1'b0 : (ntsc ? ce_s : ce_a);
endmodule
