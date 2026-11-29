// SPDX-License-Identifier: GPL-2.0-only
// Creditos: base sd2snes (ikari / mrehkopf); base brasileira e firmware sd2snes v1.11.2-br (ludufre); referencia tecnica: NESdev wiki; AndinhoNFS / STorm.
// Projeto: AndinhoNFS - STorm FDS (GPL-2.0-only)
//
// fds_regs.v -- registradores do Famicom Disk System ($4020-$4026 escrita, $4030-$4033 leitura): timer de IRQ, liga/desliga ($4023),
// controle ($4025: espelhamento e comandos do drive), saida externa ($4026), sinal de byte transferido e IRQ de byte.
// Escrito do zero pela NESdev (pagina "Family Computer Disk System", lida em 19/11/2026; notas em docs/NOTAS_NESDEV.md).
//
// TUDO anda no pulso `ce` (1 ciclo de CPU do NES): este bloco fica dentro de snes_nes/sys, no grupo "nes_slow" do ucf.extra (multiciclo de 150 ns).
// Nenhum flip-flop daqui muda fora de `ce`.  As entradas do drive (fds_drive) tambem so' mudam em `ce`.
// O endereco/dado da CPU (ab, we, dout) e a_eff so' mudam em `ce`; acessos sao validados por cpu_ce (= ce num ciclo em que a CPU acessa o barramento).
`timescale 1ns / 1ps

module fds_regs (
  input             clk,
  input             rst,
  input             ce,             // 1 ciclo de CPU (inclui ciclos de DMA: o timer conta ciclos, nao instrucoes)
  input             cpu_ce,         // ciclo em que a CPU faz o acesso apresentado em ab/we/dout
  input      [15:0] ab,
  input             we,
  input      [7:0]  dout,
  input      [15:0] a_eff,          // endereco efetivo do ciclo (CPU ou DMA): decodifica a leitura
  input      [7:0]  bus_last,       // ultimo byte do barramento (barramento aberto)
  output            rd_sel,         // o ciclo atual le $4030-$4033
  output reg [7:0]  rd_d,           // dado lido (combinacional; vale enquanto rd_sel)
  output            irq,
  output            mir_h,          // 1 = espelhamento horizontal ($4025 bit 3)
  // ---- drive (fds_drive) ----
  output     [7:0]  ctl,            // $4025 como o drive ve (com a E/S de disco desligada vale $06)
  output            dio_en,         // $4023 bit 0
  output     [7:0]  wdata,          // $4024 (byte a gravar; marco 3)
  input             byte_tick,      // pulso (num ce): o drive completou um byte (seta o sinal de byte transferido)
  input      [7:0]  byte_d,         // byte lido do disco (vai para $4031 no byte_tick)
  input             disk_in,        // 1 = disco inserido
  input             wprot,          // 1 = protegido contra gravacao
  input             ready_n,        // $4032 bit 1: 0 = pronto
  input             end_head        // $4030 bit 6: cabeca no fim do lado
);
  // ---- decodificacao.  FONTE: NESdev FDS: $402x so' escrita, $403x so' leitura ----
  wire wr  = cpu_ce & we & (ab[15:4] == 12'h402);
  wire w20 = wr & (ab[3:0] == 4'h0), w21 = wr & (ab[3:0] == 4'h1), w22 = wr & (ab[3:0] == 4'h2), w23 = wr & (ab[3:0] == 4'h3);
  wire w24 = wr & (ab[3:0] == 4'h4), w25 = wr & (ab[3:0] == 4'h5), w26 = wr & (ab[3:0] == 4'h6);
  assign rd_sel = (a_eff[15:2] == 14'h100C) & ~we;                     // $4030-$4033
  wire rd = cpu_ce & rd_sel;
  wire le30 = rd & (a_eff[1:0] == 2'd0), le31 = rd & (a_eff[1:0] == 2'd1);

  reg [15:0] reload, cnt; reg t_en, t_rep, t_irq;
  reg [7:0]  r23, r24, r25, r26, r31; reg flag;
  assign dio_en = r23[0];
  assign ctl = r25;
  assign wdata = r24;
  assign mir_h = r25[3];
  // Condicoes do sinal de byte.  FONTE (NESdev FDS, marco 3): "The following conditions must be met for the byte transfer flag to be updated at all, otherwise it
  // will always return 0": gravacao ($4025.D2 = 0): D6 = 1 e D5 = 1 ("motor state is irrelevant"); leitura (D2 = 1): D6 = 1, D5 = 1 e motor ligado (D1 = 0).
  // Aqui: fora dessas condicoes o sinal fica em 0 (e mascarado no mesmo ciclo).  Sem isto, o sinal levantado na transferencia do CRC de uma gravacao ficava
  // pendurado ate' a BIOS religar o bit 6 para ler o proximo bloco -> IRQ na hora, byte velho, erro $24 (achado na bancada, disco de teste).
  wire flag_ok = r25[6] & r25[5] & (~r25[2] | ~r25[1]);
  wire flag_v  = flag & flag_ok;
  // IRQ: timer + byte transferido (com $4025 bit 7).  O vigia da DRAM nao e' modelado (RAM sem refresh): bit 1 de $4030 = 0.  FONTE: NESdev FDS ($4030, $4025)
  assign irq = t_irq | (flag_v & r25[7]);

  always @(posedge clk) begin
    if (rst) begin
      reload <= 16'd0; cnt <= 16'd0; t_en <= 1'b0; t_rep <= 1'b0; t_irq <= 1'b0;
      r23 <= 8'h00; r24 <= 8'h00; r25 <= 8'h06; r26 <= 8'h7F; r31 <= 8'h00; flag <= 1'b0;   // E/S de disco desligada: $4025 = $06, $4026 = $7F (FONTE: $4023 bit 0)
    end else if (ce) begin
      // ---- reconhecimentos por leitura.  FONTE: ler $4030 reconhece todos os IRQs menos o de byte; ler $4031 apaga o sinal de byte ----
      if (le30) t_irq <= 1'b0;
      if (le31) flag <= 1'b0;
      // ---- timer.  FONTE: ligado, desce 1 por ciclo; em 0 com o timer ligado: IRQ, recarga e, sem repeticao, desliga ----
      if (t_en) begin
        if (cnt == 16'd0) begin t_irq <= 1'b1; cnt <= reload; if (!t_rep) t_en <= 1'b0; end
        else cnt <= cnt - 16'd1;
      end
      // ---- byte do drive ----
      if (byte_tick) begin flag <= 1'b1; r31 <= byte_d; end
      // ---- escritas ----
      if (w20) reload[7:0] <= dout;                                     // FONTE: $4020/$4021 valem mesmo com o disco desligado
      if (w21) reload[15:8] <= dout;
      if (w22 && r23[0]) begin                                          // FONTE: com o disco desligado a escrita em $4022 nao tem efeito
        t_rep <= dout[0]; t_en <= dout[1];
        if (dout[1]) cnt <= reload;                                     // FONTE: escrita com o bit 1 recarrega o contador
        else t_irq <= 1'b0;                                             // FONTE: bit 1 em 0 para o contador e reconhece o IRQ
      end
      if (w24 && r23[0]) begin r24 <= dout; flag <= 1'b0; end           // FONTE: escrever $4024 apaga o sinal de byte
      if (w25 && r23[0]) r25 <= dout;
      if (w26 && r23[0]) r26 <= dout;
      if (w23) begin
        r23 <= dout;
        if (!dout[0]) begin                                             // FONTE: bit 0 em 0 para o timer, reconhece, $4025 = $06, $4026 = $7F, desliga o IRQ de byte
          t_en <= 1'b0; t_irq <= 1'b0; flag <= 1'b0; r25 <= 8'h06; r26 <= 8'h7F;
        end
      end
      if (!flag_ok) flag <= 1'b0;                                       // fora das condicoes o sinal nao anda (le' 0)
    end
  end

  // ---- leitura (combinacional; a CPU amostra no ce) ----
  // Bits sem funcao (marcados "x" na NESdev) = barramento aberto: escolha do marco antigo para $4032 ($47 com o barramento em $40), estendida a $4030.
  // $4033 bit 7 (alimentacao boa): so' vale com o motor ligado; parado le 0.  FONTE: NESdev $4033.  Sem disco o drive nao responde: 0.
  // $4033 bits 6-0: entradas do conector com resistor para cima; um bit de $4026 em 0 le 0 (coletor aberto) => = $4026[6:0].
  always @* begin
    case (a_eff[1:0])
      2'd0: rd_d = {flag_v, end_head, bus_last[5], 1'b0, r25[3], bus_last[2], 1'b0, t_irq};   // bit 4 = CRC sempre sem erro; bit 1 = vigia (nao modelado)
      2'd1: rd_d = r31;
      2'd2: rd_d = {bus_last[7:3], wprot | ~disk_in, ready_n, ~disk_in};
      default: rd_d = {disk_in & ~r25[1], r26[6:0]};
    endcase
  end
endmodule
