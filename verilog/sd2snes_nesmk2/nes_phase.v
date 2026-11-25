`timescale 1ns / 1ps
// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
// nes_phase.v -- (pv6) TRAVA DE FASE da publicacao dos quadros (so' NTSC, ce pelo SNES_SYSCLK).  Escrito do zero para este projeto.
// Com os clocks amarrados, a linha do SNES em que o core publica cada quadro fica FIXA, mas sorteada a cada partida.  Publicando entre ~100 e ~215, o
// preparo do cache do player (110-150 linhas) nunca termina antes do IRQ: o laco principal nao fica ocioso, a pre-carga nao roda e o player segura 40-85%
// dos quadros (laco fechado com o player real).  Aqui: na escrita da trava pelo player (lock_we, no IRQ do SNES, linha ~227), o NES deve estar entre as
// linhas LMIN e LMAX (publica, no fim da area visivel, 5-35 linhas depois do IRQ).  Fora disso, deixa de entregar DROP pulsos de CPU (16 linhas do NES):
// na escrita seguinte o NES esta' 16 linhas mais cedo; a janela (31 linhas) nao e' pulada.  Converge em no maximo ~16 quadros e, com os clocks amarrados,
// nao volta a andar.  A divida de pulsos do nes_sys nao cobra isto (so' cobra os pulsos perdidos no bloqueio do DMA).
module nes_phase (
  input            clk,
  input            ce_in,
  input      [8:0] line,          // linha do PPU do NES
  input            lock_we,       // escrita da trava pelo player com o bit NTSC
  output           ce_out
);
  localparam [8:0]  LMIN = 9'd205, LMAX = 9'd235;
  localparam [10:0] DROP = 11'd1819;                   // 16 linhas x 113,67 ciclos de CPU
  reg [10:0] drop; initial drop = 11'd0;
  assign ce_out = ce_in & (drop == 11'd0);
  always @(posedge clk) begin
    if (lock_we && drop == 11'd0 && (line < LMIN || line > LMAX)) drop <= DROP;
    else if (ce_in && drop != 11'd0) drop <= drop - 11'd1;
  end
endmodule
