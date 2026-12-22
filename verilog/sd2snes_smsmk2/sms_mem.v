// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormSMS (GPL-2.0-only)
//
// sms_mem.v -- memoria da Z80 do Master System (escrito do zero): mapper Sega, ROM na PSRAM, WRAM e RAM do cartucho
//   na SRAM U511.
//   * Mapa: 0000-03FF ROM banco 0 fixo; 0400-3FFF quadro 0 (FFFDh); 4000-7FFF quadro 1 (FFFEh); 8000-BFFF quadro 2
//     (FFFFh) ou RAM do cartucho (FFFCh bit 3; bit 2 = qual dos 2 bancos de 16 KB); C000-FFFF WRAM de 8 KB (espelhada).
//     Escritas em FFFC-FFFF vao aos registradores do mapper E a WRAM, como no console.
//   * ROM: endereco na PSRAM = base (r_base, em unidades de 64 KB) + banco (mascarado por r_mask) x 16 KB + deslocamento;
//     pedido de 1 byte pelo canal da casca (BUS_RRQ/BUS_RDY, o mesmo protocolo do nes_mem.v), ROM_ADDR registrado.
//     Enquanto o dado nao chega, wait_n = 0 (a Z80 espera em T-estados inteiros).
//   * SRAM U511 (assincrona, 55 ns): WRAM em 00000-01FFF, RAM do cartucho em 08000-0FFFF.  Leitura: endereco e OE no
//     clk seguinte ao go; a Z80 so amostra no ce seguinte (~26 clk).  Escrita: endereco e dado, WE baixo por 8 clk
//     (83 ns), WE alto, dado solto 1 clk depois.
`timescale 1ns / 1ps
module sms_mem (
  output reg irq_ready,
  input             clk,
  input             reset,
  input             go,           // bus_go de memoria (nao I/O)
  input      [15:0] a,
  input             wr,
  input      [7:0]  d,
  output reg [7:0]  q,
  output            wait_n,
  input      [7:0]  r_base,
  input      [7:0]  r_mask,
  output     [7:0]  pk_map,       // registradores do mapper para o lado do SNES (pk_sel)
  input      [1:0]  pk_sel,
  // PSRAM (canal da casca)
  input             BUS_RDY,
  output            BUS_RRQ,
  output reg [23:0] ROM_ADDR,
  input      [15:0] ROM_DATA_IN,
  // SRAM U511
  output reg [18:0] sram_a,
  inout      [7:0]  sram_d,
  output reg        sram_oe_n,
  output reg        sram_we_n
);
  reg [7:0] fffc, bank0, bank1, bank2;
  assign pk_map = (pk_sel == 2'd0) ? fffc : (pk_sel == 2'd1) ? bank0 : (pk_sel == 2'd2) ? bank1 : bank2;

  // ---------------------------------------------------------------- decodificacao
  wire       e_wram = (a[15:14] == 2'b11);
  wire       e_cram = (a[15:14] == 2'b10) && fffc[3];
  wire [7:0] bk = (a[15:14] == 2'b00) ? ((a[13:10] == 4'd0) ? 8'd0 : bank0) :
                  (a[15:14] == 2'b01) ? bank1 : bank2;
  wire [18:0] sa = e_wram ? {6'd0, a[12:0]} : {3'b000, 1'b1, fffc[2], a[13:0]};   // 08000 + banco x 16 KB

  // ---------------------------------------------------------------- PSRAM
  // Fixed mapper page, IM1 entry 0038..003F, refill after every reset.
  reg  [1:0] rs;                  // 0 livre, 1 pedido, 2 esperando o dado
  reg [7:0] irq_rom[0:7];
  reg [2:0] pos;
  // leitura cedo da Z80 (21/12): o endereco chega do banco de registradores no clk do go; o acerto no cache e o indice
  // sao registrados nesse clk e a BRAM e lida no seguinte (a Z80 so amostra o dado no fim do T2, ~26 clk depois)
  reg irq_hit; reg [2:0] irq_i;
  always @(posedge clk)
    if (!reset && !irq_ready && rs==2 && BUS_RDY)
      irq_rom[pos] <= ROM_DATA_IN[7:0];
  // ---- buffer da PSRAM (v25, sem custo de area de BRAM): cada leitura traz a palavra de 16 bits (o byte pedido e o
  //   vizinho); a palavra fica guardada (w0) e a seguinte e buscada quando o canal esta livre (w1).  Leitura que cai
  //   em w0 ou w1 nao vai a PSRAM: o dado sai no clk seguinte ao go (a Z80 so amostra no fim do T2).  A ROM nao muda
  //   durante o jogo; o buffer e zerado no reset.  Chave = endereco de palavra na PSRAM (depois do mapper).
  //   A PSRAM so liga os 2 bytes num pedido de palavra em endereco par (ROM_BLE/ROM_BHE no main.v, com
  //   ROM_WORD_ENABLE = 1 no sms_top): por isso todo pedido da Z80 vai ao endereco par e o byte e escolhido aqui.
  //   (1a versao pedia o byte impar: a outra metade era lixo do barramento -> tela preta no console, 21/12.)
  reg        w0ok, w1ok, pfr;            // pfr: o pedido em curso e a busca antecipada (nao o da Z80)
  reg [22:0] w0a, w1a, pfa;              // w1a = w0a + 1, registrado (tempo)
  reg [15:0] w0d, w1d;                   // [7:0] byte par, [15:8] byte impar
  reg        chk, chk2, pend;            // chk: compara; chk2: entrega ou pede; pend: esperando a busca acabar
  reg        h0, h1;                     // acerto em w0 / w1 (registrado no chk)
  reg [23:0] ca;                         // endereco (byte) do pedido da Z80 em exame
  wire [15:0] pal = ROM_ADDR[0] ? {ROM_DATA_IN[7:0], ROM_DATA_IN[15:8]} : ROM_DATA_IN;   // canal: [7:0] = byte pedido
  assign BUS_RRQ = (rs == 2'd1) & BUS_RDY;
  assign wait_n  = (rs == 2'd0 || pfr) && !chk && !chk2 && !pend;
  reg  [7:0] sram_do; reg sram_doe; reg [3:0] ws; reg ler_sram;
  assign sram_d = sram_doe ? sram_do : 8'bzzzzzzzz;
  reg  [7:0] sram_q;
  always @(posedge clk) sram_q <= sram_d;

  always @(posedge clk) begin
    if (reset) begin
      irq_ready <= 0; pos <= 0;
      fffc <= 8'h00; bank0 <= 8'h00; bank1 <= 8'h01; bank2 <= 8'h02;
      rs <= 2'd0; ws <= 4'd0; sram_oe_n <= 1'b1; sram_we_n <= 1'b1; sram_doe <= 1'b0; ler_sram <= 1'b0;
      q <= 8'hFF; irq_hit <= 1'b0;
      w0ok <= 1'b0; w1ok <= 1'b0; pfr <= 1'b0; chk <= 1'b0; chk2 <= 1'b0; pend <= 1'b0;
    end else begin
      irq_hit <= 1'b0;
      if (irq_hit) q <= irq_rom[irq_i];
      // ---- pedido da Z80 em exame (1 clk depois do go): acerto em w0/w1, ou pedido a PSRAM
      if (pend && rs == 2'd0) begin pend <= 1'b0; chk <= 1'b1; end   // a Z80 esperava o canal: confere de novo
      else if (chk) begin                                         // 1o estagio: so compara
        chk <= 1'b0; chk2 <= 1'b1;
        h0 <= w0ok && ca[23:1] == w0a;
        h1 <= w1ok && ca[23:1] == w1a;
      end
      else if (chk2) begin                                        // 2o estagio: entrega ou pede
        chk2 <= 1'b0;
        if (h0) q <= ca[0] ? w0d[15:8] : w0d[7:0];
        else if (h1 && w1ok) begin
          q <= ca[0] ? w1d[15:8] : w1d[7:0];
          w0a <= w1a; w1a <= w1a + 23'd1; w0d <= w1d; w1ok <= 1'b0;   // anda: a busca seguinte sai com o canal livre
        end else if (rs != 2'd0) pend <= 1'b1;                   // canal ocupado pela busca antecipada
        else begin ROM_ADDR <= {ca[23:1], 1'b0}; rs <= 2'd1; end   // sempre a palavra (par): os 2 bytes valem
      end
      // ---- busca antecipada da palavra seguinte, com o canal livre
      else if (irq_ready && !go && rs == 2'd0 && !pend && w0ok && !w1ok) begin
        ROM_ADDR <= {w1a, 1'b0}; pfa <= w1a; pfr <= 1'b1; rs <= 2'd1;
      end
      if (!irq_ready && rs==0) begin
        ROM_ADDR <= {r_base,13'd7,pos};
        rs <= 1;
      end
      if (!irq_ready && rs==2 && BUS_RDY) begin
        pos <= pos+1'b1;
        if(pos==7) irq_ready <= 1;
      end
      if (ler_sram) q <= sram_q;                       // segue o pino ate o proximo acesso (a Z80 amostra no ce)
      // ---- ROM: pedido, aceite, dado
      case (rs)
        2'd1: if (BUS_RDY) rs <= 2'd2;               // aceito neste clk (BUS_RRQ & BUS_RDY)
        2'd2: if (BUS_RDY) begin
                rs <= 2'd0;
                if (pfr) begin                                     // busca antecipada chegou
                  pfr <= 1'b0;
                  if (pfa == w1a) begin w1d <= pal; w1ok <= 1'b1; end
                end else begin                                     // pedido da Z80
                  q <= irq_ready ? (ca[0] ? ROM_DATA_IN[15:8] : ROM_DATA_IN[7:0]) : ROM_DATA_IN[7:0];
                  if (irq_ready) begin w0a <= ROM_ADDR[23:1]; w1a <= ROM_ADDR[23:1] + 23'd1; w0d <= pal; w0ok <= 1'b1; w1ok <= 1'b0; end
                end
              end
        default: ;
      endcase
      // ---- escrita na SRAM
      if (ws != 4'd0) begin
        ws <= ws - 4'd1;
        if (ws == 4'd10) sram_we_n <= 1'b0;
        if (ws == 4'd2)  sram_we_n <= 1'b1;
        if (ws == 4'd1)  sram_doe <= 1'b0;
      end
      if (go && irq_ready) begin
        ler_sram <= 1'b0;
        if (wr) begin
          if (a[15:2] == 14'h3FFF)
            case (a[1:0]) 2'd0: fffc <= d; 2'd1: bank0 <= d; 2'd2: bank1 <= d; default: bank2 <= d; endcase
          if (e_wram || e_cram) begin
            sram_a <= sa; sram_do <= d; sram_doe <= 1'b1; sram_oe_n <= 1'b1; ws <= 4'd11;
          end
        end else if (e_wram || e_cram) begin
          sram_a <= sa; sram_oe_n <= 1'b0; ler_sram <= 1'b1;
        end else begin
          if(a[15:3]==13'd7) begin irq_hit <= 1'b1; irq_i <= a[2:0]; end
          else begin
          ca <= {r_base, 16'h0000} + {2'b00, bk & r_mask, a[13:0]};
          chk <= 1'b1;
          end
        end
      end
    end
  end
endmodule
