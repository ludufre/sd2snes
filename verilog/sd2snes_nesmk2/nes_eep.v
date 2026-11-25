// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
// nes_eep.v -- EEPROM serial dos cartuchos Bandai (LZ93D50): 24C02 (mapper 16, I2C padrao) e X24C01 (mapper 159).
// FONTE: NESdev INES_Mapper_016 ($800D: bit 7 = leitura, bit 6 = SDA, bit 5 = SCL; leitura de $6000-$7FFF: bit 4 = SDA da EEPROM);
//        I2C (inicio = SDA cai com SCL alto, fim = SDA sobe com SCL alto, bit amostrado na subida de SCL, ACK no 9o pulso).
// 24C02: byte de dispositivo 1010xxxR, endereco de 8 bits, pagina de 8 bytes na escrita, MSB primeiro.
// X24C01: sem byte de dispositivo: 1o byte = endereco de 7 bits + R/W, bits do menos significativo para o mais (confirmado no DBZ Kyoushuu x emulador de referencia).
// SAVE NO CARTAO: cada byte gravado sai tambem em ew/ewa/ewd (o nes_sys escreve na janela de PRG-RAM da PSRAM, que o firmware grava no .srm); na partida o player
// devolve a janela (carregada do .srm) byte a byte por pl_rst/pl_we/pl_d, com a CPU parada.
module nes_eep (
  input            clk,
  input            rst,
  input            c01,          // 1 = X24C01 (128 bytes)
  input            wr,           // escrita em $800D (um pulso)
  input      [7:0] d,
  output           sda_o,        // bit lido em $6000-$7FFF (bit 4)
  input            pl_rst,       // carga do save: endereco de carga volta a 0
  input            pl_we,        // um byte da carga (o endereco sobe sozinho)
  input      [7:0] pl_d,
  output reg       ew,           // espelho para a janela de PRG-RAM: pulso por byte gravado
  output reg [7:0] ewa,
  output reg [7:0] ewd
);
  reg [7:0] mem [0:255];
  reg scl, sda, rd_en, out;
  reg [2:0] st; localparam IDLE = 3'd0, RX = 3'd1, ACK = 3'd2, TX = 3'd3, TXA = 3'd4;
  reg [1:0] nxt; localparam N_DEV = 2'd0, N_ADR = 2'd1, N_DAT = 2'd2;
  reg [3:0] bits; reg [7:0] sh, tx, addr, wadr, pla; reg rw, acked, ld, mw;
  wire nscl = d[5], nsda = d[6];
  wire [7:0] am = c01 ? {1'b0, addr[6:0]} : addr;
  // um porto so' (leitura e escrita no mesmo endereco): carga do save, gravacao pendente (mw, 1 clk depois do byte) ou o endereco corrente
  wire [7:0] ma = pl_we ? pla : mw ? wadr : am;
  wire [7:0] mq = mem[ma];
  wire mwe = pl_we | mw; wire [7:0] mwd = pl_we ? pl_d : sh;   // uma escrita so' (forma que o XST reconhece como RAM distribuida)
  always @(posedge clk) if (mwe) mem[ma] <= mwd;
  always @(posedge clk) if (pl_rst) pla <= 8'd0; else if (pl_we) pla <= pla + 8'd1;
  assign sda_o = out & (rd_en ? 1'b1 : sda);
  always @(posedge clk) begin
    ew <= 1'b0; mw <= 1'b0;
    if (mw) begin ew <= 1'b1; ewa <= wadr; ewd <= sh; end
    if (rst) begin scl <= 1'b1; sda <= 1'b1; rd_en <= 1'b0; out <= 1'b1; st <= IDLE; nxt <= N_DEV; bits <= 4'd0; addr <= 8'd0; rw <= 1'b0; acked <= 1'b0; ld <= 1'b0; end
    else if (ld && !mw) begin ld <= 1'b0; tx <= mq; out <= c01 ? mq[0] : mq[7]; end     // carrega o byte do novo endereco (as escritas da CPU vem dezenas de clk depois)
    else if (wr) begin
      scl <= nscl; sda <= nsda; rd_en <= d[7];
      if (scl && nscl && sda && !nsda) begin st <= RX; nxt <= c01 ? N_ADR : N_DEV; bits <= 4'd0; out <= 1'b1; end   // inicio (ou reinicio)
      else if (scl && nscl && !sda && nsda) begin st <= IDLE; out <= 1'b1; end                                     // fim
      else if (!scl && nscl) begin                                                                                 // subida de SCL: amostra
        if (st == RX) begin sh <= c01 ? {nsda, sh[7:1]} : {sh[6:0], nsda}; bits <= bits + 4'd1; end
        if (st == TXA) acked <= !nsda;
      end
      else if (scl && !nscl) begin                                                                                 // descida de SCL: avanca a saida
        case (st)
          RX: if (bits == 4'd8) begin
                st <= ACK; out <= 1'b0; bits <= 4'd0;
                case (nxt)
                  N_DEV: if (sh[7:4] == 4'b1010) begin rw <= sh[0]; nxt <= sh[0] ? N_DAT : N_ADR; end else begin st <= IDLE; out <= 1'b1; end
                  N_ADR: if (c01) begin addr <= {1'b0, sh[6:0]}; rw <= sh[7]; nxt <= N_DAT; end
                         else begin addr <= sh; nxt <= N_DAT; end
                  default: begin mw <= 1'b1; wadr <= am; addr <= c01 ? {1'b0, addr[6:2], addr[1:0] + 2'd1} : {addr[7:3], addr[2:0] + 3'd1}; end   // pagina: 4 bytes (X24C01) / 8 bytes (24C02)
                endcase
              end
          ACK: begin
                 bits <= 4'd0;
                 if (rw && nxt == N_DAT) begin st <= TX; ld <= 1'b1; end         // o byte sai no clk seguinte (ld)
                 else begin st <= RX; out <= 1'b1; end
               end
          TX:  if (bits == 4'd7) begin st <= TXA; out <= 1'b1; end
               else begin bits <= bits + 4'd1; tx <= c01 ? {1'b0, tx[7:1]} : {tx[6:0], 1'b0}; out <= c01 ? tx[1] : tx[6]; end
          TXA: if (acked) begin addr <= addr + 8'd1; st <= TX; bits <= 4'd0; ld <= 1'b1; end
               else st <= IDLE;
          default: ;
        endcase
      end
    end
  end
endmodule
