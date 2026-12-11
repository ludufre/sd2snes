// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
//
// nes_top.v -- NES atras da lista de portas do `dma` da casca (interface de a26_top do STorm2600, mesmo autor, ref/storm2600/fpga/a26_top.v) + a SRAM U511.
//   * janela $2020-$202F (enable/reg_*).  ESCRITA: 0 = controle 1 (A B Sel Start Up Dn Lf Rt); 3 bit0 = run; 4 = PRG em unidades de 16 KB; 5 = CHR em unidades de 8 KB;
//     8 = mapper (0 NROM, 1 MMC1).  LEITURA: 0/1 quadro; 2 ctrl; 3 mask; 4..6 "NES"; 7 versao; 8 assinatura; 9/10 v; 11/12 t; 13 x; 14 bit0 = ready (imagem na SRAM); 15 stall (x256 clk)
//   * PRG/CHR: o firmware deixa a imagem (PRG depois CHR) em ROM_BASE da PSRAM (como o .a26 do STorm2600); depois de `run`, nes_mem copia PRG+CHR para a SRAM e
//     so' entao o console arranca (ready).  Em operacao a SRAM nao compete com o DMA do SNES.  MEMSEL=1 usa a PSRAM direto (plano B, so' para medida).
//   * audio: saida do mixer do APU (aud_sample) -> a26_i2s do shell.
`timescale 1ns / 1ps
module nes_top #(parameter FAM = 0,     // familia do core: 0 = 'd' (NROM + UxROM + AxROM), 1 = 'm1' (NROM + MMC1 com PRG-RAM em PSRAM), 2 = 'c' (NROM + CNROM + GxROM + Color Dreams + BNROM: banco de CHR-ROM de 8 KB)
                                          // 3 = 'm1k' (MMC1 com CHR-ROM pelo CACHE de bancos), 4 = 'ck' (familia do 'c' pelo CACHE de bancos: troca de banco no meio do quadro)
  parameter M5_MULT = 1,                  // m5: multiplicador do MMC5 (nes_mmc5.v)
  parameter M5_FX = 1,                    // m5 (FAM 15): 1 = paleta no meio do quadro e cinza/enfase por linha (como o m3k); 0 = sem (como o k2b)
  parameter DIAG = 0, parameter CPU_SEL = 0, parameter MEMSEL = 1, parameter APU_EN = 2, parameter ILLEGAL = 0, parameter [23:0] ROM_BASE = 24'h008000) (
  input             clkin,
  input             snes_sysclk,   // SNES_SYSCLK (21,477 MHz NTSC): ritmo do NES amarrado ao SNES (nes_ce)
  input             reset,
  input             enable,
  input      [3:0]  reg_addr,
  input      [7:0]  reg_data_in,
  output     [7:0]  reg_data_out,
  input             reg_oe_falling,
  input             reg_we_rising,
  output            loop_enable,
  output     [1:0]  busy,
  input             BUS_RDY,
  output            BUS_RRQ,
  output            BUS_WRQ,
  output     [23:0] ROM_ADDR,
  output     [15:0] ROM_DATA_OUT,
  input      [15:0] ROM_DATA_IN,
  output            ROM_WORD_ENABLE,
  output     [4:0]  aud_mix,
  output signed [15:0] aud_sample,
  // SRAM U511 (CY62148EV30): pinos RAM_* do main.v
  output     [18:0] sram_a,
  inout      [7:0]  sram_d,
  output            sram_oe_n,
  output            sram_we_n
);
  assign loop_enable = 1'b0;
  assign busy = 2'b00;
  assign aud_mix = 5'd0;

  reg [7:0] r_pad, r_pad2; reg r_run; reg [2:0] r_lock, r_lock2; reg r_ntsc; reg [7:0] r_prg16, r_chr8; reg [7:0] r_map; reg [7:0] r_mir; reg wq_we; reg [3:0] wq_a; reg [7:0] wq_d; reg [7:0] data_out_r; reg [7:0] sig;
  reg [1:0] r_psel; initial r_psel = 2'd0;   // (pc) paleta escolhida pelo player (reg 2): 0 calculada, 1 TV, 2 RGB; o core converte com ela
  initial begin r_lock = 3'd0; r_lock2 = 3'd0; r_ntsc = 1'b0; r_pad = 8'h00; r_pad2 = 8'h00; r_run = 1'b0; r_prg16 = 8'd2; r_chr8 = 8'd1; r_map = 8'd0; r_mir = 8'd0; wq_we = 1'b0; data_out_r = 8'h00; sig = 8'h00; end
  assign reg_data_out = data_out_r;

  // conta os pulsos do `reset` da casca (SNES_reset_strobe) e NAO e' zerado por eles: o primeiro e' a partida do SNES; um 2o pulso com o jogo rodando derruba `run` (diagnostico, reg 8)
  reg [7:0] rstcnt; reg reset_q; initial begin rstcnt = 8'd0; reset_q = 1'b0; end
  always @(posedge clkin) begin reset_q <= reset; if (reset & ~reset_q) rstcnt <= rstcnt + 8'd1; end
  wire ce, ready;
  wire ce_ph;   // (pv6) ce depois da trava de fase (nes_phase)
  wire sys_rst = reset | ~r_run | ~ready;
  wire ce_src_snes;   // 1 = ce pelo clock do SNES (NTSC detectado)
  nes_ce u_ce (.clk(clkin), .rst(sys_rst), .sysclk(snes_sysclk), .use_snes(r_ntsc), .ce(ce), .src_snes(ce_src_snes));

  // ---- memoria externa ------------------------------------------------------------------------------------------
  wire [19:0] prg_a; wire prg_en; wire [7:0] prg_d; wire prg_ok;
  wire [17:0] ca0, ca1; wire [7:0] cd0, cd1; wire cok0, cok1;
  localparam CK = (FAM == 3 || FAM == 4 || FAM == 5 || FAM == 7 || FAM == 8 || FAM == 9 || FAM == 10 || FAM == 11 || FAM == 12 || FAM == 13 || FAM == 14 || FAM == 15) ? 1 : 0;   // 15 = m5 (MMC5, Fase 1)   // 14 = m3v (variantes do MMC3: Namco 108 + Taito 33/48)   // 7/8/9/10 = k1a (Konami VRC2/4, VRC1) / k1b (Jaleco 18, FME-7, Sunsoft-3) / k1c (Namco 210, Taito X1, Irem G-101, Sunsoft-1/2) / k1d (Bandai+EEPROM, Irem H3001) / 11 = k1e (Namco 163)   // 7 = 'k1' (VRC2/4, Jaleco 18, FME-7, Namco 210, Bandai 16/159)   // 5 = 'm3k' (MMC3 pelo cache + IRQ pelo PPU sombra); 6 = 'm3r' (MMC3 com CHR-RAM de 8 KB, sem cache)
  wire [7:0] sram_do; wire sram_doe; wire sram_oe_w, sram_we_w; wire [18:0] sram_a_w; wire [7:0] sram_di = sram_d;
  assign sram_d = sram_doe ? sram_do : 8'hzz;
  assign sram_a = sram_a_w; assign sram_oe_n = sram_oe_w; assign sram_we_n = sram_we_w;
  wire xw_wr, xw_w, xw_ready, xl_conv; wire [23:0] xw_a; wire [15:0] xw_d; wire [1:0] xl_newest; wire [7:0] xl_frames;
  wire [5:0] wr_seq_w, wr_done_w; wire [7:0] jrn_cnt, jrn_lo, jrn_hi; wire [10:0] jrn_tl; reg jpop_q, jclr_q, mclr_q; wire map_dirty_w;
  // regs 10-12: diario de tiles de CHR-RAM alterados (nes_xl_jrn): 10 = quantidade (bit 7 = estouro) / escrever = descartar tudo; 11 = indice[7:0]; 12 = indice[8] (a leitura retira a entrada)
  wire prg_inv_w;
  // banco de CHR de 8 KB (FAM 2): a base da CHR na imagem soma o banco (mascarado pelo tamanho, potencia de 2); registrada (muda so' quando o jogo escreve no mapper)
  reg  [7:0] chr_m; always @(posedge clkin) chr_m <= r_chr8 - 8'd1;   // mascara do tamanho do CHR registrada (timing: tirava a subtracao do caminho banco -> conversor)
  wire [7:0] chr_bank_w; reg [7:0] chr_bank_eff; always @(posedge clkin) chr_bank_eff <= chr_bank_w & chr_m;   // registrado (timing do ck): vale 1 clk depois da escrita no mapper
  reg  [19:0] chr_off_r; always @(posedge clkin) chr_off_r <= (FAM == 2) ? ({r_prg16, 14'd0} + {chr_bank_eff, 13'd0}) : {r_prg16, 14'd0};   // so' o core 'c' soma o banco de CHR; registrado em todos (timing)
  wire [19:0] chr_off = chr_off_r;
  wire [19:0] ld_len  = {r_prg16, 14'd0} + {r_chr8, 13'd0};
  wire BUS_RRQ_w;
  assign BUS_RRQ = BUS_RRQ_w;
  nes_mem #(.MEMSEL(MEMSEL), .ROM_BASE(ROM_BASE)) mem (.clk(clkin), .rst(reset | ~r_run), .ld_len(ld_len), .chr_off(chr_off), .ready(ready),
    .prg_a(prg_a), .prg_inv(prg_inv_w), .prg_en(prg_en), .prg_d(prg_d), .prg_ok(prg_ok), .chr_a0(ca0), .chr_d0(cd0), .chr_ok0(cok0), .chr_a1(ca1), .chr_d1(cd1), .chr_ok1(cok1),
    .sram_a(sram_a_w), .sram_do(sram_do), .sram_doe(sram_doe), .sram_di(sram_di), .sram_oe_n(sram_oe_w), .sram_we_n(sram_we_w),
    .BUS_RDY(BUS_RDY), .BUS_RRQ(BUS_RRQ_w), .BUS_WRQ(BUS_WRQ), .ROM_ADDR(ROM_ADDR), .ROM_DATA_OUT(ROM_DATA_OUT), .ROM_WORD_ENABLE(ROM_WORD_ENABLE), .ROM_DATA_IN(ROM_DATA_IN),
    .fb_wr(xw_wr), .fb_wa(xw_a), .fb_wd(xw_d), .fb_ww(xw_w), .fb_ready(xw_ready), .wr_seq(wr_seq_w), .wr_done(wr_done_w));

  localparam [14:0] RBV = (FAM == 7) ? 13'h0801 : (FAM == 8) ? 13'h0106 : (FAM == 9) ? 13'h0668 : (FAM == 10) ? 13'h0090 : (FAM == 11) ? 15'h1000 : (FAM == 12) ? 15'h2000 : (FAM == 13) ? 15'h4000 : 15'h0000;
  wire cap_we_unused;
  wire cap_we; wire [15:0] cap_addr; wire [7:0] cap_data; wire [31:0] cap_cyc;
  wire ev_we; wire [13:0] ev_addr; wire [7:0] ev_data; wire [31:0] cyc, stall_cycles;
  wire [8:0] ln, dt; wire [15:0] fr; wire [14:0] v, t; wire [2:0] fx; wire [7:0] ctrl, mask; wire anc, sy, stn; wire [15:0] ab;
  wire [15:0] mix_u16;
  wire [15:0] dg_pc; wire [7:0] dg_nmi, dg_s0, dg_p16, dg_p16n, dg_p02;
  nes_sys #(.MAPPER(0), .DISC(1), .DIAG(DIAG), .UX_EN(FAM == 0), .AX_EN(FAM == 0), .M1_EN(FAM == 1 || FAM == 3), .CH_EN(FAM == 2 || FAM == 4), .M3_EN(FAM == 5 || FAM == 6 || FAM == 14), .M3V((FAM == 14) ? 2 : 0), .RB_EN(RBV), .FX_EN((FAM == 15) ? M5_FX : (RBV == 0)), .M5_EN(FAM == 15), .M5_MULT(M5_MULT), .CK_EN(CK), .CPU_SEL(CPU_SEL), .WRAM_ADDR(ROM_BASE + 24'h0C2000), .APU_EN(APU_EN), .ILLEGAL(ILLEGAL), .EXT(1), .PRG_AW(18), .MIRROR_VERT(0), .CHR_RAM(0), .CHR_SIM(0)) sys (.psel(r_psel), .ck_n8k(r_chr8[5:0]),
    .wr_seq(wr_seq_w), .wr_done(wr_done_w), .jrn_pop(jpop_q), .jrn_clr(jclr_q), .map_clr(mclr_q), .map_dirty(map_dirty_w), .jrn_cnt(jrn_cnt), .jrn_lo(jrn_lo), .jrn_hi(jrn_hi), .jrn_tl(jrn_tl), .ee_pl_rst(wq_we && wq_a == 4'd14), .ee_pl_we(wq_we && wq_a == 4'd13), .ee_pl_d(wq_d), .map_sel(r_map), .chr_bank(chr_bank_w), .chr_bank_eff(chr_bank_eff), .prg_last(r_prg16[5:0] - 6'd1), .prg_inv(prg_inv_w), .chr_ram_rt(r_chr8 == 8'd0),
    .mir_dyn(~r_mir[0]), .clk(clkin), .rst(sys_rst), .ce_raw(ce_ph), .pad1(r_pad), .pad2(r_pad2),
    .cap_we(cap_we), .cap_addr(cap_addr), .cap_data(cap_data), .cap_cyc(cap_cyc),
    .ev_ppu_we(ev_we), .ev_ppu_addr(ev_addr), .ev_ppu_data(ev_data), .cyc(cyc),
    .aud_sample(aud_sample), .aud_mix_u16(mix_u16),
    .xw_wr(xw_wr), .xw_a(xw_a), .xw_d(xw_d), .xw_w(xw_w), .xw_ready(xw_ready), .xl_conv_done(xl_conv), .xl_newest(xl_newest), .xl_frames(xl_frames), .lock_v(r_lock[2]), .lock_i(r_lock[1:0]), .lock2_v(r_lock2[2]), .lock2_i(r_lock2[1:0]),
    .ppu_line(ln), .ppu_dot(dt), .ppu_frame(fr), .ppu_v(v), .ppu_t(t), .ppu_x(fx), .ppu_ctrl(ctrl), .ppu_mask(mask),
    .anchor_pulse(anc), .dbg_sync(sy), .dbg_ab(ab),
    .ext_prg_a(prg_a), .ext_prg_en(prg_en), .ext_prg_d(prg_d), .ext_prg_ok(prg_ok), .ext_chr_a0(ca0), .ext_chr_d0(cd0), .ext_chr_ok0(cok0),
    .ext_chr_a1(ca1), .ext_chr_d1(cd1), .ext_chr_ok1(cok1), .stall_cycles(stall_cycles), .stall_now(stn),
    .dg_pc(dg_pc), .dg_nmi(dg_nmi), .dg_s0(dg_s0), .dg_p16(dg_p16), .dg_p16n(dg_p16n), .dg_p02(dg_p02));

  always @(posedge clkin) begin
    // a decodificacao do endereco do SNES e' registrada primeiro (1 clk): corta o caminho SNES_ADDR -> enables a 96 MHz
    wq_we <= reg_we_rising & enable; wq_a <= reg_addr; wq_d <= reg_data_in;
    jclr_q <= wq_we & (wq_a == 4'd10); mclr_q <= wq_we & (wq_a == 4'd11); jpop_q <= reg_oe_falling & enable & (reg_addr == 4'd12);
    if (reset) begin r_pad <= 8'h00; r_pad2 <= 8'h00; r_run <= 1'b0; end
    else if (wq_we) begin
      case (wq_a)
        4'd0: r_pad <= wq_d;
        4'd1: r_pad2 <= wq_d;
        4'd2: r_psel <= wq_d[1:0];               // (pc) paleta (o player escreve no boot e no combo)
        4'd3: r_run <= wq_d[0];
        4'd4: r_prg16 <= wq_d;
        4'd5: r_chr8 <= wq_d;
        4'd7: begin r_lock <= {wq_d[7], wq_d[1:0]}; r_ntsc <= wq_d[6]; end   // trava do buffer (bit 7 = valida, bits 1:0 = buffer); bit 6 = SNES NTSC (ce pelo SNES_SYSCLK)
        4'd8: r_map <= wq_d;
        4'd15: r_lock2 <= {wq_d[7], wq_d[1:0]};   // 2a trava (r6, 4 buffers): o player trava o quadro ja' preparado
        4'd13: ; 4'd14: ;                         // carga do save da EEPROM (ee_pl_*: 13 = byte, endereco sobe; 14 = volta o endereco a 0); 10-12 = diario de CHR-RAM
        4'd9: r_mir <= wq_d;                      // espelhamento (valor do iNES-footer: 2 = vertical, 3 = horizontal): bit 0 = 0 -> vertical
        default: ;
      endcase
    end
    if (cap_we) sig <= {sig[6:0], sig[7]} ^ cap_addr[7:0] ^ cap_data;
    if (ev_we)  sig <= {sig[6:0], sig[7]} ^ ev_addr[7:0] ^ ev_data ^ {1'b0, ev_addr[13:8], 1'b0} ^ mix_u16[15:8];
  end

  // (pv6) TRAVA DE FASE (so' NTSC, ce pelo SNES_SYSCLK): com os clocks amarrados a linha do SNES em que o core publica cada quadro fica FIXA, mas sorteada a cada
  // partida.  Publicando entre ~100 e ~215 o preparo do cache do player (110-150 linhas) nunca termina antes do IRQ: o laco principal nao fica ocioso, a pre-carga
  // nao roda e o player segura 40-85% dos quadros (laco fechado com o player real, out/regr/closed).  Aqui: mede o tempo da publicacao ate' a escrita da trava pelo
  // player (no IRQ do SNES, linha ~227); fora da janela boa, PAUSA o NES uma vez (como um quadro de atraso) para a publicacao cair ~15 linhas depois do IRQ.
  nes_phase u_ph (.clk(clkin), .ce_in(ce), .line(ln), .lock_we(wq_we && wq_a == 4'd7 && wq_d[6]), .ce_out(ce_ph));

  always @(posedge clkin) begin
    if (reg_oe_falling & enable) begin
      case (reg_addr)
        4'd0:  data_out_r <= {6'b000000, xl_newest};     // buffer mais novo (como o STorm2600)
        4'd1:  data_out_r <= xl_frames;                  // contador de quadros publicados
        4'd2:  data_out_r <= ctrl;
        4'd3:  data_out_r <= mask;
        4'd4:  data_out_r <= dg_pc[7:0];           // diagnostico: PC do ultimo opcode
        4'd5:  data_out_r <= jrn_tl[7:0];              // diario de CHR-RAM: entradas ja' retiradas (modulo 2048): reg 5 = bits 7:0, reg 6 = bits 10:8 (le-se como palavra de 16 bits; PC do diagnostico saiu)
        4'd6:  data_out_r <= {5'd0, jrn_tl[10:8]};               // diario de CHR-RAM: entradas ja' retiradas (modulo 256); o player so' copia ate' o contador do cabecalho do buffer exibido
        4'd7:  data_out_r <= 8'hE3;                // versao (diagnostico)
        4'd8:  data_out_r <= rstcnt;               // pulsos de reset recebidos desde a configuracao (1 = so' a partida do SNES)
        4'd9:  data_out_r <= {dg_s0[7:1], map_dirty_w};   // bit 0 = mapa do BG1 alterado (escrever o reg 11 limpa); diagnostico: sprite 0 nos bits 7:1
        4'd10: data_out_r <= jrn_cnt;              // diario de CHR-RAM: quantidade visivel (bit 7 = estouro)
        4'd11: data_out_r <= jrn_lo;
        4'd12: data_out_r <= jrn_hi;
        4'd13: data_out_r <= fr[7:0];              // quadros do PPU do NES
        4'd14: data_out_r <= {6'b0, xl_conv, ready};
        4'd15: data_out_r <= stall_cycles[15:8];
        default: data_out_r <= 8'h00;
      endcase
    end
  end
endmodule
