// SPDX-License-Identifier: GPL-2.0-only
// Creditos: base sd2snes (ikari / mrehkopf); base brasileira e firmware sd2snes v1.11.2-br (ludufre); referencia tecnica: NESdev wiki; AndinhoNFS / STorm.
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
//
// (FDS) COPIA da pv6c ALTERADA (marco 3): leitura de CHR-ROM RETIRADA (portas chr_en/chr_a/chr_d/chr_ok/chr_present): o FDS so' tem CHR-RAM; o boot escreve
//       zeros com os MESMOS estados e tempos de antes (C0..C4 viram so' espera), para o console partir no mesmo clk.  Ver docs/ORIGEM_COPIA.md.
// nes_xl_chr.v -- converte o CHR do NES para os formatos de tile do SNES na PSRAM (area estatica STATIC): BG 2bpp (+$2000, 512 tiles x 16 B) e OBJ 4bpp (+$4000, 512 tiles x 32 B).
//   * boot: percorre os 8 KB do CHR (CHR-ROM lido por chr_a/chr_d; sem CHR-ROM escreve zeros) e escreve, por linha de tile, a palavra {plano1, plano0} no BG e no OBJ, mais a
//     palavra zero dos planos 2 e 3 do OBJ.  FONTE: SNESdev (formato de tile planar entrelacado: 2bpp = 16 B, byte 2r = plano 0 da linha r, byte 2r+1 = plano 1; 4bpp = 32 B:
//     16 B dos planos 0/1 e 16 B dos planos 2/3); NESdev PPU_pattern_tables (tile = 16 B: 8 B do plano 0 depois 8 B do plano 1; bit 7 = pixel mais a esquerda nos dois).
//   * em operacao (CHR-RAM): cada escrita do jogo em $0000-$1FFF ($2007) vira 2 escritas de BYTE (BG e OBJ) na posicao convertida.
//   Endereco NES a (13 bits): tile = a[12:4], plano = a[3], linha = a[2:0].
`timescale 1ns / 1ps
module nes_xl_chr #(parameter [23:0] STATIC = 24'h398000, parameter RC_EN = 0,
  parameter CK_EN = 0,                            // 1 = CACHE DE BANCOS: converte TODO o CHR-ROM no boot (ate' 256 KB = 16384 tiles) para CK_BG + 16t (2bpp) e CK_OBJ + 32t (4bpp); sem CHR-RAM
  parameter [23:0] CK_BG = 24'h100000, parameter [23:0] CK_OBJ = 24'h180000) (
  input      [5:0]  ck_n8k,             // CK_EN: tamanho do CHR-ROM em unidades de 8 KB (1..32)
  output reg [4:0]  chr_ah,             // CK_EN: bits 17:13 do endereco linear do CHR-ROM (chr_a = bits 12:0)
  input      [7:0]  rc_bank,            // RC_EN: banco de CHR-ROM efetivo; mudou -> refaz a conversao dos 8 KB
  output reg        rc_done,           // pulso: a reconversao terminou (o diario marca estouro e o player recarrega a CHR inteira)
  output            busy,
  output reg        jpush,            // pulso: o tile jtile acabou de ser escrito por inteiro (CHR-RAM) -> diario para o player
  output reg [8:0]  jtile,
  output            settled,          // nenhuma escrita deste bloco em andamento             // fila de eventos quase cheia: a CPU espera antes da proxima escrita de CHR-RAM (sem perder tiles)
  input             clk,
  input             rst,
  input             ev_we,
  input      [13:0] ev_addr,
  input      [7:0]  ev_data,
  output reg        rq,
  output reg [23:0] rq_a,
  output reg [15:0] rq_d,
  output reg        rq_w,
  input             ack,
  output reg        done
);
  (* ram_style = "block" *) reg [20:0] qd [0:15]; reg [3:0] qw, qr; reg [20:0] qrd;   // fila em BRAM (leitura sincrona em qrd)
  always @(posedge clk) qrd <= qd[qr];
  wire q_empty = (qw == qr), q_full = ((qw + 4'd1) == qr);
  reg busy_r; always @(posedge clk) busy_r <= ((qw - qr) >= 4'd12);   // registrado: margem de 3 entradas cobre o atraso
  assign busy = busy_r;
  always @(posedge clk) begin
    if (rst) qw <= 4'd0;
    else if (ev_we && ev_addr < 14'h2000 && !q_full) begin qd[qw] <= {ev_addr[12:0], ev_data}; qw <= qw + 4'd1; end
  end
  localparam [3:0] EVR = 14, IDLE = 0, C0 = 1, C1 = 2, C2 = 3, C3 = 4, C4 = 5, W1 = 6, W2 = 7, W3 = 8, WN = 9, REQ0 = 10, REQ1 = 11, EV0 = 12, EV1 = 13;
  reg [3:0]  st, rnxt;
  reg [16:0] cur;                    // {tile[13:0], linha[2:0]} (CK_EN; sem cache so' os 12 bits de baixo contam)
  reg [7:0]  p0, p1; reg wc; initial wc = 1'b0;
  reg [20:0] ev;
  reg rc_req, rc_run; reg [7:0] rc_prev; initial begin rc_req = 1'b0; rc_run = 1'b0; rc_prev = 8'd0; end
  reg [8:0]  cur_tile; reg pend; reg [9:0] idle_n;     // tile em escrita; ha' escrita nao publicada; ociosidade (clk)
  assign settled = (st == IDLE) && !rq && q_empty;
  wire [8:0] tile = cur[11:3];
  wire [13:0] tilek = cur[16:3];
  // fim da passada: comparacao REGISTRADA (timing a 96 MHz: o caminho tamanho-1 + 17 bits de comparacao nao cabia em 1 clk); cur fica parado varios estados antes do WN
  reg [4:0] nm1; reg last_r;
  always @(posedge clk) begin nm1 <= ck_n8k[4:0] - 5'd1; last_r <= (CK_EN != 0) ? (cur == {nm1, 12'hFFF}) : (cur[11:0] == 12'd4095); end
  wire last = last_r;
  wire [2:0] row  = cur[2:0];
  always @(posedge clk) begin
    jpush <= 1'b0; rc_done <= 1'b0;
    if (rst) begin st <= IDLE; rq <= 1'b0; done <= 1'b0; cur <= 17'd0; qr <= 4'd0; pend <= 1'b0; idle_n <= 10'd0; end
    else case (st)
      IDLE: begin
        if (!done) begin cur <= 17'd0; st <= C0; end
        else if (RC_EN != 0 && rc_req && q_empty) begin rc_req <= 1'b0; rc_run <= 1'b1; done <= 1'b0; end
        else if (CK_EN == 0 && !q_empty) begin st <= EVR; idle_n <= 10'd0; end
        else if (pend) begin
          // fim de rajada: 1023 clk (10,6 us, maior que o intervalo entre dois STA $2007 de um laco de carga) sem escrita -> publica o ultimo tile
          idle_n <= idle_n + 10'd1;
          if (idle_n == 10'd1023) begin jpush <= 1'b1; jtile <= cur_tile; pend <= 1'b0; end
        end
      end
      EVR: begin                                                               // qrd (leitura sincrona da fila) ja' vale
        ev <= qrd; qr <= qr + 4'd1; st <= EV0;
        // FONTE (regra de projeto): o player so' copia o tile para a VRAM depois que ele foi escrito por inteiro: o indice entra no diario quando o jogo passa para OUTRO tile
        if (pend && qrd[20:12] != cur_tile) begin jpush <= 1'b1; jtile <= cur_tile; end
        cur_tile <= qrd[20:12]; pend <= 1'b1;
      end
      C0: begin chr_ah <= (CK_EN != 0) ? tilek[13:9] : 5'd0; st <= C1; end                       // (FDS) plano 0: so' espera (sem CHR-ROM)
      C1: if (wc) begin wc <= 1'b0; st <= C2; end else wc <= 1'b1;   // 2 clk: o ok do porto 1 vale 2 clk depois do endereco (nes_mem: endereco e ok registrados)
      C2: begin p0 <= 8'd0; st <= C3; end
      C3: if (wc) begin wc <= 1'b0; st <= C4; end else wc <= 1'b1;
      C4: begin p1 <= 8'd0; st <= W1; end
      W1: begin rq_w <= 1'b1; rq_a <= (CK_EN != 0) ? (CK_BG | {6'd0, tilek, row, 1'b0}) : ((STATIC | 24'h2000) | {11'd0, tile, row, 1'b0}); rq_d <= {p1, p0}; rnxt <= W2; st <= REQ0; end
      W2: begin rq_a <= (CK_EN != 0) ? (CK_OBJ | {5'd0, tilek, 1'b0, row, 1'b0}) : ((STATIC | 24'h4000) | {9'd0, tile, 1'b0, row, 1'b0}); rq_d <= {p1, p0}; rnxt <= W3; st <= REQ0; end
      W3: begin rq_a <= (CK_EN != 0) ? (CK_OBJ | {5'd0, tilek, 1'b1, row, 1'b0}) : ((STATIC | 24'h4000) | {9'd0, tile, 1'b1, row, 1'b0}); rq_d <= 16'h0000; rnxt <= WN; st <= REQ0; end
      WN: begin
        if (last) begin
          if (RC_EN != 0 && rc_req) begin rc_req <= 1'b0; cur <= 17'd0; st <= C0; end      // o banco mudou durante a passada: refaz
          else begin done <= 1'b1; st <= IDLE; if (RC_EN != 0 && rc_run) begin rc_run <= 1'b0; rc_done <= 1'b1; end end
        end else begin cur <= cur + 17'd1; st <= C0; end
      end
      REQ0: begin rq <= 1'b1; st <= REQ1; end
      REQ1: if (ack) begin rq <= 1'b0; st <= rnxt; end
      // ---- CHR-RAM: byte do padrao ----
      EV0: begin rq_w <= 1'b0; rq_a <= (STATIC | 24'h2000) | {11'd0, ev[20:12], ev[10:8], ev[11]}; rq_d <= {8'd0, ev[7:0]}; rnxt <= EV1; st <= REQ0; end    // {tile, linha, plano}
      EV1: begin rq_a <= (STATIC | 24'h4000) | {9'd0, ev[20:12], 1'b0, ev[10:8], ev[11]}; rq_d <= {8'd0, ev[7:0]}; rnxt <= IDLE; st <= REQ0; end
      default: st <= IDLE;
    endcase
    if (RC_EN != 0) begin rc_prev <= rc_bank; if (rc_bank != rc_prev) rc_req <= 1'b1; end      // a mudanca de banco tem prioridade sobre o clear no mesmo clk
    if (rst) begin rc_req <= 1'b0; rc_run <= 1'b0; rc_done <= 1'b0; end
  end
endmodule
