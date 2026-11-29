// SPDX-License-Identifier: GPL-2.0-only
// Creditos: base sd2snes (ikari / mrehkopf); base brasileira e firmware sd2snes v1.11.2-br (ludufre); referencia tecnica: NESdev wiki; AndinhoNFS / STorm.
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
//
// (FDS) COPIA da pv6c ALTERADA: 4o cliente (disco do FDS, porta 3); (marco 3) clientes de CHR-ROM (1 e 2) e chr_off RETIRADOS: o FDS so' usa CHR-RAM (BRAM
//       no nes_sys).  Ver docs/ORIGEM_COPIA.md.
// nes_mem.v -- memoria externa do NES (PRG + CHR) para o Mk.II.  Duas opcoes, escolhidas pelo parametro MEMSEL:
//   MEMSEL=0  SRAM U511 (CY62148EV30, 512 KB x 8, 45 ns) ligada ao FPGA (esquematico RevF; pinos conferidos: out/nes_fase2.txt).  Plano principal.
//             Depois de cada reset um carregador copia `ld_len` bytes da PSRAM (onde o firmware do sd2snes deixou a imagem, ROM_BASE) para a SRAM,
//             byte a byte pelo slot da arbitragem (mesmo protocolo do dma.v / a26_mem.v do STorm2600); so' entao `ready` sobe.
//             Em operacao a SRAM nao compete com o DMA do SNES (barramento proprio) => PRG sempre disponivel.
//   MEMSEL=1  PSRAM direta (plano B): cada leitura de PRG/CHR pede um slot; durante o DMA do SNES (SNES le a PSRAM) nao ha' slot, e o nes_sys
//             congela o clock do console (stall) ate' o dado chegar.  Serve para MEDIR o impacto (out/nes_fase2.txt).
// Interface dos clientes (PRG da CPU e, no FDS, o disco; os de CHR-ROM foram retirados): "endereco -> dado".  O dado vale quando *_ok = 1;
// *_ok cai no mesmo instante em que o endereco muda (comparacao combinacional com o ultimo endereco servido).  Prioridade: PRG > CHR0 > CHR1.
// Endereco na imagem (FDS): BIOS em 0x00000, lados esticados a partir de 0x10000, RAM em 0xC6000 (ver nes_sys.v e fds_drive.v).
//
// Tempos da SRAM (CY62148EV30-45): tRC/tWC = 45 ns, tPWE = 35 ns, tAA = 45 ns.  A 96 MHz (10,42 ns): leitura = 5 clk (52 ns) com OE baixo; escrita = WE baixo
// por 4 clk (41,7 ns) com dado/endereco estaveis 1 clk antes e depois.  FONTE: folha de dados Cypress CY62148EV30 (nao armazenada neste repositorio; valores
// de memoria do fabricante -- HIPOTESE: conferir na folha).
`timescale 1ns / 1ps

module nes_mem #(
  parameter MEMSEL = 0,
  parameter [23:0] ROM_BASE = 24'h300000,
  parameter STAGES = 2                // 1 = comparacao + escolha do endereco no mesmo clk; 2 = enderecos registrados (fecha o timing a 96 MHz)
) (
  input             clk,
  input             rst,
  input      [19:0] ld_len,       // bytes a copiar da PSRAM para a SRAM (MEMSEL=0); 0 => nada a copiar
  output reg        ready,
  // clientes
  input      [19:0] prg_a,
  input             prg_inv,        // pulso: descarta o byte de PRG em cache (a PRG-RAM em PSRAM foi escrita)
  input             prg_en,         // a CPU/DMA esta' acessando PRG agora (a_eff[15]); sem isso nao ha' pedido de PRG (antes: pedido especulativo a cada acesso a RAM/pilha)
  output reg [7:0]  prg_d,
  output            prg_ok,
  // (FDS) porta 3: o drive do FDS (fds_drive) le o lado esticado; endereco na imagem (como o PRG), dado vale com dk_ok.
  // Prioridade PRG > DISCO: o PRG para o console (cada clk de espera e' perda); o disco tem ~149 ciclos de CPU (~8.000 clk) de folga entre bytes.
  input      [19:0] dk_a,
  input             dk_en,
  output reg [7:0]  dk_d,
  output            dk_ok,
  input             dk_inv,         // (FDS, marco 3) pulso: o drive gravou na imagem -> descarta o byte de disco em cache (nunca e' o endereco pedido agora; seguranca)
  // SRAM (MEMSEL=0)
  output reg [18:0] sram_a,
  output reg [7:0]  sram_do,
  output reg        sram_doe,
  input      [7:0]  sram_di,
  output reg        sram_oe_n,
  output reg        sram_we_n,
  // slot da PSRAM (mesmo formato do dma.v)
  input             BUS_RDY,
  output            BUS_RRQ,
  output            BUS_WRQ,
  output     [23:0] ROM_ADDR,
  output     [15:0] ROM_DATA_OUT,
  output            ROM_WORD_ENABLE,
  input      [15:0] ROM_DATA_IN,
  // escritas do tradutor (FIFO de 16): fb_wr = pulso, fb_wa = endereco de byte na PSRAM, fb_ww 1 = palavra / 0 = byte
  input             fb_wr,
  input      [23:0] fb_wa,
  input      [15:0] fb_wd,
  input             fb_ww,
  output            fb_ready,
  output reg [5:0]  wr_seq,           // escritas do tradutor aceitas (modulo 64)
  output reg [5:0]  wr_done           // escritas do tradutor concluidas na PSRAM (modulo 64)
);
  // ---- enderecos e "ok" --------------------------------------------------------------------------------------------
  wire [19:0] img0 = prg_a;
  reg  [19:0] sv0, sv3;            // ultimo endereco servido (3 = disco do FDS)
  reg  [19:0] r0, r3;               // enderecos registrados (2o estagio: ver abaixo)
  reg         vd0, vd3;
  // PRG: ok pelo endereco registrado r0 (timing, 2026-11-11: mapper -> endereco -> comparacao viva -> stall_r nao cabia em 1 clk).  O atraso de 1 clk nao alcanca o ce:
  // nes_sys so' admite um ce >= GAP_MIN (24) clk depois do anterior, e o endereco da CPU so' muda no ce.
  assign prg_ok  = (STAGES == 2) ? (vd0 & (sv0 == r0)) : (vd0 & (sv0 == img0));
  reg ok3_q; always @(posedge clk) ok3_q <= vd3 & (sv3 == r3);   // (FDS) disco: ok registrado (o drive so' olha no fim do byte, >= 149 ciclos depois)
  assign dk_ok = ok3_q;
  // pendencias REGISTRADAS: a comparacao de 20 bits + a escolha do endereco da SRAM no mesmo ciclo nao fecha a 96 MHz (caminho critico medido: -2,076 ns no esqueleto v2,
  // out/p12/nes_skel2/); o FSM usa a copia registrada (1 clk de atraso, irrelevante: o clock do console tem >= 53 clk por ciclo de CPU)
  reg  [3:0] pr; reg en_r, dken_r;
  // enderecos registrados (2o estagio): a soma + comparacao de 20 bits tambem nao fecha em 1 clk (v4: -0,335 ns, v5: -0,124 ns)
  wire [19:0] a0 = (STAGES == 2) ? r0 : img0;
  always @(posedge clk) begin
    r0 <= img0; r3 <= dk_a;
    en_r <= prg_en; dken_r <= dk_en;
    pr <= {dken_r & ~(vd3 & (sv3 == r3)), 2'b00, en_r & ~(vd0 & (sv0 == r0))};   // (FDS) bits 2:1 = clientes de CHR-ROM retirados
  end
  wire pend0 = pr[0], pend3 = pr[3];

  // ---- FSM ------------------------------------------------------------------------------------------------------
  localparam [3:0] S_RST = 0, S_LDQ = 1, S_LDW = 2, S_LDS = 3, S_IDLE = 4, S_RD = 5, S_PQ = 6, S_PW = 7, S_WQ = 8, S_WW = 9, S_SET = 10, S_SET2 = 11, S_PA = 12;
  reg [3:0]  st;
  reg [19:0] ld_i;
  reg [7:0]  ld_b;
  reg [3:0]  cnt;
  reg [1:0]  who;
  reg [19:0] ia;                   // endereco em servico
  reg        rrq;
  reg        wrq;
  assign BUS_RRQ = rrq & BUS_RDY;
  assign BUS_WRQ = wrq & BUS_RDY;
  // FIFO de escrita do tradutor.  Byte em endereco impar: o dado vai na faixa [15:8] (main.v: DMA_ROM_DATAr[15:8] -> ROM_DATA[7:0] quando ROM_ADDR0 = 1)
  (* ram_style = "block" *) reg [40:0] wf [0:15]; reg [3:0] wfw, wfr; reg [4:0] wfn;
  reg [40:0] whead;                // cabeca da fila, lida de forma SINCRONA (a fila vai para BRAM: libera ~80 LUT); valida 1 clk depois do ponteiro mudar
  always @(posedge clk) whead <= wf[wfr];

  // folga de 4 entradas: o arbitro do tradutor (nes_xlat) concede olhando fb_ready e o push so' acontece no clk seguinte; ate' 2 concessoes podem estar em voo
  // (uma por requisitante em clks consecutivos) quando a contagem muda.  Com `wfn < 15` a 2a concessao era confirmada (ack) e DESCARTADA aqui (achado: tb_hw, PSRAM por vagas).
  assign fb_ready = (wfn < 5'd12);
  wire wpush = fb_wr;
  wire wpop  = (st == S_WW) & BUS_RDY;
  always @(posedge clk) begin
    if (rst) begin wfw <= 4'd0; wfr <= 4'd0; wfn <= 5'd0; wr_seq <= 6'd0; wr_done <= 6'd0; end
    else begin
      if (wpush) begin wf[wfw] <= {fb_ww, fb_wa, fb_wd}; wfw <= wfw + 4'd1; wr_seq <= wr_seq + 6'd1; end
      if (wpop) wr_done <= wr_done + 6'd1;
      if (wpop) wfr <= wfr + 4'd1;
      wfn <= wfn + {4'd0, wpush} - {4'd0, wpop};
    end
  end
  assign ROM_WORD_ENABLE = (st == S_WQ || st == S_WW) ? whead[40] : 1'b0;
  assign ROM_DATA_OUT = (!whead[40] && whead[16]) ? {whead[7:0], 8'h00} : whead[15:0];
  // ROM_ADDR e' um REGISTRADOR carregado no estado S_PA, 1 clk antes de BUS_RRQ/WRQ subirem: o caminho combinacional (soma ROM_BASE + ia, mux) ate' o arbitro do main.v
  // (ROM_ADDR016 ... MCU_DINr) estava nos piores caminhos de timing (out/p12/nes_skel7).  O dado da escrita (ROM_DATA_OUT) continua combinacional.
  reg [23:0] rom_a_r; reg [1:0] pa_k;
  assign ROM_ADDR = rom_a_r;

  initial begin st = S_RST; ready = 1'b0; vd0 = 1'b0; vd3 = 1'b0; sram_oe_n = 1'b1; sram_we_n = 1'b1; sram_doe = 1'b0; rrq = 1'b0; end

  always @(posedge clk) begin
    if (rst) begin
      wrq <= 1'b0; st <= S_RST; ready <= 1'b0; vd0 <= 1'b0; vd3 <= 1'b0; sram_oe_n <= 1'b1; sram_we_n <= 1'b1; sram_doe <= 1'b0; rrq <= 1'b0; ld_i <= 20'd0;
    end else begin case (st)
      S_RST: begin
        if (MEMSEL == 0 && ld_len != 20'd0) begin st <= S_PA; pa_k <= 2'd2; end
        else begin st <= S_IDLE; ready <= 1'b1; end
      end
      // ---- carregador PSRAM -> SRAM: um byte por pedido ----
      S_LDQ: if (BUS_RDY) begin rrq <= 1'b0; st <= S_LDW; end                  // o pedido foi aceito neste clk (BUS_RRQ & BUS_RDY)
      S_LDW: if (BUS_RDY) begin                                                // dado chegou
        ld_b <= ROM_DATA_IN[7:0];
        sram_a <= ld_i[18:0]; sram_do <= ROM_DATA_IN[7:0]; sram_doe <= 1'b1; sram_oe_n <= 1'b1; sram_we_n <= 1'b1;
        cnt <= 4'd5; st <= S_LDS;
      end
      S_LDS: begin                                                             // escrita: 1 clk de preparo, 4 clk de WE baixo, 1 de manutencao
        cnt <= cnt - 4'd1;
        if (cnt == 4'd5) sram_we_n <= 1'b0;
        if (cnt == 4'd1) sram_we_n <= 1'b1;
        if (cnt == 4'd0) begin
          sram_doe <= 1'b0;
          ld_i <= ld_i + 20'd1;
          if (ld_i + 20'd1 == ld_len) begin ready <= 1'b1; st <= S_IDLE; end
          else begin st <= S_PA; pa_k <= 2'd2; end
        end
      end
      // ---- operacao ----
      S_IDLE: begin
        if (pend0)      begin who <= 2'd0; ia <= a0; end
        else if (pend3) begin who <= 2'd3; ia <= r3; end
        if (!(pend0 || pend3) && wfn != 5'd0) begin st <= S_PA; pa_k <= 2'd1; end
        if (pend0 || pend3) begin
          if (MEMSEL == 0) begin
            sram_a <= pend0 ? a0[18:0] : r3[18:0]; sram_oe_n <= 1'b0; cnt <= 4'd5; st <= S_RD;
          end else begin st <= S_PA; pa_k <= 2'd0; end
        end
      end
      S_RD: begin
        cnt <= cnt - 4'd1;
        if (cnt == 4'd0) begin
          sram_oe_n <= 1'b1;
          case (who)
            // so' confirma o endereco que a CPU ainda quer: um pedido em voo de um endereco antigo nao pode sobrescrever sv0/sv1/sv2 (o ok do endereco atual cairia sozinho e o stall

            // registrado so' reagiria 1 clk depois: dado velho consumido; achado em tb_hw com ciclos lentos do SNES)

            2'd0: if (ia == a0) begin prg_d <= sram_di;  sv0 <= ia; vd0 <= 1'b1; end
            default: if (ia == r3) begin dk_d <= sram_di; sv3 <= ia; vd3 <= 1'b1; end
          endcase
          st <= S_SET;
        end
      end
      S_SET: st <= S_SET2;
      S_SET2: st <= S_IDLE;                                                     // deixa pr refletir o dado recem servido
      S_PA: begin                                                                 // carrega o endereco registrado e so' entao pede o slot
        rom_a_r <= (pa_k == 2'd1) ? whead[39:16] : (ROM_BASE + ((pa_k == 2'd2) ? {4'd0, ld_i} : {4'd0, ia}));
        if (pa_k == 2'd1) begin wrq <= 1'b1; st <= S_WQ; end
        else begin rrq <= 1'b1; st <= (pa_k == 2'd2) ? S_LDQ : S_PQ; end
      end
      S_WQ: if (BUS_RDY) begin wrq <= 1'b0; st <= S_WW; end
      S_WW: if (BUS_RDY) st <= S_IDLE;
      S_PQ: if (BUS_RDY) begin rrq <= 1'b0; st <= S_PW; end
      S_PW: if (BUS_RDY) begin
        case (who)
          // so' confirma o endereco que a CPU ainda quer: um pedido em voo de um endereco antigo nao pode sobrescrever sv0/sv1/sv2 (o ok do endereco atual cairia sozinho e o stall

          // registrado so' reagiria 1 clk depois: dado velho consumido; achado em tb_hw com ciclos lentos do SNES)

          2'd0: if (ia == a0) begin prg_d <= ROM_DATA_IN[7:0];  sv0 <= ia; vd0 <= 1'b1; end
          default: if (ia == r3) begin dk_d <= ROM_DATA_IN[7:0]; sv3 <= ia; vd3 <= 1'b1; end
        endcase
        st <= S_SET;
      end
      default: st <= S_IDLE;
    endcase
    if (prg_inv && sv0[19:18] == 2'b11) vd0 <= 1'b0;
    if (dk_inv) vd3 <= 1'b0;      // so' o byte em cache da janela da PRG-RAM (imagem >= $C0000); o cache do PRG propriamente dito nao e' tocado
    end
  end
endmodule
