// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormSMS (GPL-2.0-only)
// clk_test_sms.v -- no lugar do clk_test da base so no nucleo SMS (o arquivo da base nao muda).  O firmware so consulta
// a medida na tela de informacoes do menu, com o nucleo base carregado; aqui ela devolve 0.
module clk_test(
  input         clk,
  input         sysclk,
  output [31:0] snes_sysclk_freq
);
  assign snes_sysclk_freq = 32'd0;
endmodule
