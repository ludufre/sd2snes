// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
// clk_test_nes.v -- substituto do clk_test do sd2snes_base SO' no core NES (o arquivo da base nao e' editado: o main.prj do nosso projeto aponta para este).
// O firmware so' usa o clk_test por FPGA_CMD_GETSYSCLK ($FE) em get_snes_sysclk() (tela de informacoes do sistema, no MENU); ao voltar ao menu o firmware
// reprograma o FPGA com o core base (main.c: fpga_pgm(FPGA_BASE)).  Com o core NES carregado ninguem consulta: a medida devolve 0.  Economia ~76 LUT.
module clk_test(
  input clk,
  input sysclk,
  output [31:0] snes_sysclk_freq
);
  assign snes_sysclk_freq = 32'd0;
endmodule
