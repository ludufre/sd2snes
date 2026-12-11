// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
// nes_eep.v -- EEPROM serial dos cartuchos Bandai (LZ93D50): 24C02 (mapper 16, 256 bytes) e X24C01 (mapper 159, 128 bytes).  Lote 4 (core k1d).
// FONTE: https://www.nesdev.org/wiki/INES_Mapper_016 ($800D: bit 7 = leitura ligada, bit 6 = SDA, bit 5 = SCL; leitura de $6000-$7FFF: bit 4 = SDA da EEPROM)
// FONTE: https://www.nesdev.org/wiki/INES_Mapper_159 (X24C01: a Bandai o programou como little-endian, mas ele E' big-endian e o acesso de varios bytes soma o
//        endereco de acordo).  Por isso os dois chips sao modelados com o bit MAIS significativo primeiro (a versao anterior, nunca lancada, modelava o X24C01 ao contrario:
//        igual byte a byte, errada no acesso de varios bytes).
// Protocolo I2C (folhas de dados 24C02 / X24C01): inicio = SDA cai com SCL alto; fim = SDA sobe com SCL alto; bit amostrado na subida de SCL; ACK no 9o pulso.
//   24C02:  byte de dispositivo 1010xxxR, endereco de 8 bits, pagina de escrita de 8 bytes.
//   X24C01: sem byte de dispositivo: 1o byte = 7 bits de endereco + R/W; pagina de escrita de 4 bytes.
// TEMPO (regra dos cores novos, MAPPERS_FALTANTES §7): o que muda so' no ce (s_*) e' logica lenta (multiciclo); o motor (f_*, f_mem) anda a cada clk e fica no grupo
// rapido do ucf.extra.  A travessia lenta -> rapida e' so' s_tog/s_dq (parados depois do ce); rapida -> lenta e' so' f_out -> s_sda (amostrado no ce).
// SAVE: cada byte gravado sai em ew/ewa/ewd (o nes_sys o escreve na janela de PRG-RAM da PSRAM, que o firmware grava no .srm do jogo); na partida o player devolve a
// janela (carregada do .srm) byte a byte por pl_rst/pl_we/pl_d, com a CPU parada.
// sd2snes+ Mk.III (verilog/sd2snes_nes/, core K): every register inside the NES core closes on its clock enable (the main.sdc gives
// the whole core a multicycle), so the engine and its block RAM below advance only on `ce` (the core's PPU-dot enable, from
// module Mapper1K) instead of on every clk; the state machine is unchanged.  The reload comes from nes_wrap after each core reset.
module nes_eep (
  input            clk,
  input            rst,
  input            ce,           // ciclo de CPU
  input            c01,          // 1 = X24C01 (128 bytes)
  input            wr,           // escrita em $800D (so' no ce)
  input      [7:0] d,
  output           sda_o,        // bit lido em $6000-$7FFF (bit 4)
  input            pl_rst,       // carga do save: endereco de carga volta a 0
  input            pl_we,        // um byte da carga (o endereco sobe sozinho)
  input      [7:0] pl_d,
  output           ew,           // espelho para a janela de PRG-RAM: pulso por byte gravado
  output     [7:0] ewa,
  output     [7:0] ewd
);
  // ---- lado lento (so' no ce) ----
  reg s_tog, s_sda; reg [2:0] s_dq;                                  // s_dq = {leitura, SDA, SCL} da ultima escrita
  always @(posedge clk) if (rst) begin s_tog <= 1'b0; s_dq <= 3'b011; end else if (wr) begin s_tog <= ~s_tog; s_dq <= d[7:5]; end
  // ---- motor (a cada clk) ----
  reg f_tq, f_scl, f_sda, f_rd, f_out;
  reg [2:0] f_st; localparam IDLE = 3'd0, RX = 3'd1, ACK = 3'd2, TX = 3'd3, TXA = 3'd4;
  reg [1:0] f_nxt; localparam N_DEV = 2'd0, N_ADR = 2'd1, N_DAT = 2'd2;
  reg [3:0] f_bits; reg [7:0] f_sh, f_tx, f_addr, f_pla, f_ma, f_wd, f_mq; reg f_rw, f_acked, f_we, f_ew; reg [7:0] f_ewa, f_ewd; reg [2:0] f_ld;
  (* ram_style = "block", ramstyle = "M9K" *) reg [7:0] f_mem [0:255];
  always @(posedge clk) if (ce) begin if (f_we) f_mem[f_ma] <= f_wd; f_mq <= f_mem[f_ma]; end
  integer k; initial for (k = 0; k < 256; k = k + 1) f_mem[k] = 8'h00;
  wire nscl = s_dq[0], nsda = s_dq[1];
  wire ev = s_tog ^ f_tq;                                            // houve escrita em $800D no ce anterior
  wire [7:0] am = c01 ? {1'b0, f_addr[6:0]} : f_addr;
  assign ew = f_ew, ewa = f_ewa, ewd = f_ewd;
  always @(posedge clk) if (rst) s_sda <= 1'b1; else if (ce) s_sda <= f_out & (f_rd | f_sda);   // o dreno aberto: 0 de qualquer lado vence
  assign sda_o = s_sda;
  always @(posedge clk) if (rst | ce) begin
    f_we <= 1'b0; f_ew <= 1'b0; f_tq <= s_tog; f_ld <= {f_ld[1:0], 1'b0};
    if (pl_rst) f_pla <= 8'd0;
    if (rst) begin f_tq <= 1'b0; f_scl <= 1'b1; f_sda <= 1'b1; f_rd <= 1'b0; f_out <= 1'b1; f_st <= IDLE; f_nxt <= N_DEV; f_bits <= 4'd0; f_addr <= 8'd0; f_rw <= 1'b0; f_acked <= 1'b0; f_ld <= 3'd0; end
    else begin
      if (f_ld[0]) f_ma <= am;                                       // leitura: endereco (1), BRAM (2), byte (3); a CPU so' volta a escrever dezenas de clk depois
      if (f_ld[2]) begin f_tx <= f_mq; f_out <= f_mq[7]; end
      if (ev) begin
        f_scl <= nscl; f_sda <= nsda; f_rd <= s_dq[2];
        if (f_scl && nscl && f_sda && !nsda) begin f_st <= RX; f_nxt <= c01 ? N_ADR : N_DEV; f_bits <= 4'd0; f_out <= 1'b1; end   // inicio (ou reinicio)
        else if (f_scl && nscl && !f_sda && nsda) begin f_st <= IDLE; f_out <= 1'b1; end                                         // fim
        else if (!f_scl && nscl) begin                                                                                           // subida de SCL: amostra
          if (f_st == RX) begin f_sh <= {f_sh[6:0], nsda}; f_bits <= f_bits + 4'd1; end
          if (f_st == TXA) f_acked <= !nsda;
        end
        else if (f_scl && !nscl) begin                                                                                           // descida de SCL: avanca a saida
          case (f_st)
            RX: if (f_bits == 4'd8) begin
                  f_st <= ACK; f_out <= 1'b0; f_bits <= 4'd0;
                  case (f_nxt)
                    N_DEV: if (f_sh[7:4] == 4'b1010) begin f_rw <= f_sh[0]; f_nxt <= f_sh[0] ? N_DAT : N_ADR; end else begin f_st <= IDLE; f_out <= 1'b1; end
                    N_ADR: begin f_nxt <= N_DAT; if (c01) begin f_addr <= {1'b0, f_sh[7:1]}; f_rw <= f_sh[0]; end else f_addr <= f_sh; end
                    default: begin                                   // byte de dados: grava e anda dentro da pagina (4 bytes no X24C01, 8 no 24C02)
                      f_ma <= am; f_wd <= f_sh; f_we <= 1'b1; f_ew <= 1'b1; f_ewa <= am; f_ewd <= f_sh;
                      f_addr <= c01 ? {1'b0, f_addr[6:2], f_addr[1:0] + 2'd1} : {f_addr[7:3], f_addr[2:0] + 3'd1};
                    end
                  endcase
                end
            ACK: begin
                   f_bits <= 4'd0;
                   if (f_rw && f_nxt == N_DAT) begin f_st <= TX; f_ld[0] <= 1'b1; end
                   else begin f_st <= RX; f_out <= 1'b1; end
                 end
            TX:  if (f_bits == 4'd7) begin f_st <= TXA; f_out <= 1'b1; end
                 else begin f_bits <= f_bits + 4'd1; f_tx <= {f_tx[6:0], 1'b0}; f_out <= f_tx[6]; end
            TXA: if (f_acked) begin f_addr <= f_addr + 8'd1; f_st <= TX; f_bits <= 4'd0; f_ld[0] <= 1'b1; end
                 else f_st <= IDLE;
            default: ;
          endcase
        end
      end
    end
    if (pl_we) begin f_ma <= f_pla; f_wd <= pl_d; f_we <= 1'b1; f_pla <= f_pla + 8'd1; end   // carga do save (com o core em reset: fora do if do rst)
  end
endmodule
