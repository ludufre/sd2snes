// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
//
// nes_xlat.v -- tradutor NES -> formato SNES (opcao C minima, NROM/CHR-ROM e CHR-RAM): reune nes_xl_chr (conversao do CHR), nes_xl_tmap (mapa de tiles incremental) e
// nes_xl_frame (OAM, paletas, rolagem por linha, cabecalho, triplo buffer) e um arbitro de escrita para a PSRAM.  Escrito do zero; o PRINCIPIO (o FPGA grava tudo ja' no
// formato do SNES e o SNES so' faz DMA/HDMA, com triplo buffer e trava) vem do STorm2600 (mesmo autor).
//
// LAYOUT na PSRAM (bytes; o SNES enxerga o byte `a` em banco = a>>15, offset $8000 | a[14:0], como o Atari: $380000 = $70:8000):
//   triplo buffer n (n = 0..2) em FB0 + n*$8000 (= $70:8000, $71:8000, $72:8000):
//     +$0000 cabecalho 16 B: palavra 0 = $014E (versao 1, 'N'); 1 = contador de quadros; 2 = flags {mir_mode[1:0], ctrl[4], ctrl[3], mask[4] (OBJ ligado), mask[3] (BG ligado), 8x16, layoutH};
//            3 = {mask, ctrl}
//     +$1100 OAM do SNES: 128 objetos x 4 B (x, y, tile, atributo) = 512 B, depois a tabela alta (32 B, zero)       (544 B no total, DMA para $2104)
//     +$1320 paleta BG (16 palavras BGR555 = CGRAM[0..15]; paleta p, cor k em 4p+k; cor 0 = $3F00)    +$1340 paleta OBJ (4 x 4 palavras -> CGRAM[128+16p .. +3])
//     +$1400 rolagem por linha NES (240 x 4 B: HOFS16, VOFS16), HDMA modo 3 em $210D/$210E
//   area estatica STATIC = $398000 (= $73:8000):  +$0000 mapa do BG1 (4 KB)   +$2000 CHR dos BG 2bpp (8 KB)   +$4000 CHR dos OBJ 4bpp (16 KB)
`timescale 1ns / 1ps
module nes_xlat #(
  parameter [23:0] FB0    = 24'h380000,
  parameter [23:0] STATIC = 24'h398000,
  parameter PAL_HEX       = "nes_pal.hex",
  parameter RC_EN         = 0,             // 1 = banco de CHR-ROM comutavel (reconversao + descarte do quadro sem tiles novos)
  parameter AB            = 1,             // (pv5) cinza/enfase por linha (faixa B); a m3v desliga (nenhum dos 39 jogos usa: out/triagem/censo_efeitos.csv)
  parameter FX            = 1,             // 1 = paleta no meio do quadro e cinza/enfase por linha (desligados nas familias k1/k2: decisao do usuario, censo out/triagem/censo_efeitos.csv)
  parameter M5_EN         = 0,             // MMC5: mapa de telas por quadrante (nes_xl_tmap)
  parameter CK_EN         = 0              // 1 = cache de bancos de CHR: CHR-ROM inteiro convertido no boot + lista de trechos de bancos por quadro (sem CHR-RAM, sem diario)
) (
  input      [1:0]  psel,                 // (pc) paleta escolhida (reg 2 da janela): 0 calculada, 1 TV, 2 RGB
  input      [5:0]  ck_n8k,               // CK_EN: CHR-ROM em unidades de 8 KB
  output     [4:0]  chr_ah,               // CK_EN: bits 17:13 do endereco linear do CHR-ROM durante a conversao
  input      [63:0] ck_sb,                // CK_EN: banco de 1 KB de cada janela $0000/$0400/.../$1C00 (8 x 8 bits, janela 0 nos bits 7:0)
  input             ck_chg,               // CK_EN: pulso: algum registrador de banco de CHR mudou
  input             clk,
  input             rst,
  input             ce,
  input      [8:0]  line,
  input      [8:0]  dot,
  input      [7:0]  ctrl,
  input      [7:0]  mask,
  input      [14:0] v,
  input      [2:0]  fx,
  input      [1:0]  mir_mode,
  input             anchor_pulse,
  input             ev_we,
  input             ev_v6,            // 2a escrita de $2006 (nes_ppu_mirror)
  input             ev_x5,            // 1a escrita de $2005
  input             ev_same,          // escrita de nametable com o mesmo valor (nes_ppu_mirror)
  input      [13:0] ev_addr,
  input      [7:0]  ev_data,
  // portas de leitura do espelho do PPU
  output     [11:0] nt_a,
  input             m5_on, input [7:0] m5_ntmap, input [9:0] m5_fill, input m5_exw, input [9:0] m5_exa, input [7:0] m5_exd,   // (m5c) endereco/dado da escrita na ExRAM
  input      [7:0]  nt_d,
  input             nt_free,
  output     [7:0]  oam_a,
  input      [7:0]  oam_d,
  output     [4:0]  pal_a,
  input      [5:0]  pal_d,
  output            chr_en,
  output     [12:0] chr_a,
  input      [7:0]  chr_d,
  input             chr_ok,
  input             chr_present,
  input      [7:0]  rc_bank,            // banco de CHR-ROM efetivo: uma mudanca reconverte os 8 KB (RC_EN)
  output            chr_busy,
  input      [5:0]  wr_seq,           // nes_mem: escritas aceitas / concluidas (modulo 64)
  input      [5:0]  wr_done,
  input             jrn_pop,
  input             jrn_clr,
  input             map_clr,          // o player copiou o mapa: descarta o aviso de mapa alterado
  output            map_dirty,        // mapa do BG1 (area estatica) alterado e ja' gravado na PSRAM desde o ultimo map_clr
  output     [7:0]  jrn_cnt,
  output     [7:0]  jrn_lo,
  output     [7:0]  jrn_hi,
  output    [10:0]  jrn_tl,
  // escritor da PSRAM: wr = pulso de 1 clk, ww = 1 palavra / 0 byte
  output reg        wr,
  output reg [23:0] wa,
  output reg [15:0] wd,
  output reg        ww,
  input             wready,
  output            conv_done,
  output     [1:0]  newest,
  output     [7:0]  frames,
  input             lock_v,
  input             lock2_v,
  input      [1:0]  lock2_i,
  input      [1:0]  lock_i
);
  wire rqc, rqt, rqf, wf; wire [23:0] ac, at, af; wire [15:0] dc, dt, df; wire wc; reg ackc, ackt, ackf;
  wire jpush, jsettled, rc_done; wire [8:0] jtile; wire [10:0] jrn_hp;
  wire [1:0] mbuf; wire fsync, vb_; wire [7:0] mver;     // mapa versionado por quadro
  wire mk_take; wire [32:0] mk_l;                         // (pv5) marcas do mapa por quadro
  generate if (CK_EN == 0) begin : g_jrn
    nes_xl_jrn jrn (.clk(clk), .rst(rst), .push(jpush), .rc_done(rc_done), .tile(jtile), .wr_seq(wr_seq), .wr_done(wr_done), .pop(jrn_pop), .clr(jrn_clr), .cnt(jrn_cnt), .lo(jrn_lo), .hi(jrn_hi), .hp11(jrn_hp), .tl11(jrn_tl));
  end else begin : g_nojrn
    assign jrn_cnt = 8'd0; assign jrn_lo = 8'd0; assign jrn_hi = 8'd0; assign jrn_hp = 11'd0; assign jrn_tl = 11'd0;
  end endgenerate
  nes_xl_chr  #(.STATIC(STATIC), .RC_EN(RC_EN), .CK_EN(CK_EN)) xc (.ck_n8k(ck_n8k), .chr_ah(chr_ah), .jpush(jpush), .jtile(jtile), .settled(jsettled), .chr_present(chr_present), .rc_bank(rc_bank), .rc_done(rc_done), .busy(chr_busy), .clk(clk), .rst(rst), .ev_we(ev_we), .ev_addr(ev_addr), .ev_data(ev_data),
    .chr_en(chr_en), .chr_a(chr_a), .chr_d(chr_d), .chr_ok(chr_ok), .rq(rqc), .rq_a(ac), .rq_d(dc), .rq_w(wc), .ack(ackc), .done(conv_done));
  nes_xl_tmap #(.STATIC(STATIC), .FB0(FB0), .M5_EN(M5_EN)) xt (.m5_on(m5_on), .m5_ntmap(m5_ntmap), .m5_fill(m5_fill), .m5_exw(m5_exw), .m5_exa(m5_exa), .m5_exd(m5_exd), .mbuf(mbuf), .fsync(fsync), .vb(vb_), .mver(mver), .mk_take(mk_take), .mk_l(mk_l), .clk(clk), .rst(rst), .go(conv_done), .ev_we(ev_we & ~ev_same), .ev_addr(ev_addr), .ev_data(ev_data), .bgt(ctrl[4]), .mir_mode(mir_mode),
    .nt_a(nt_a), .nt_d(nt_d), .nt_free(nt_free), .rq(rqt), .rq_a(at), .rq_d(dt), .ack(ackt), .idle());
  nes_xl_frame #(.FB0(FB0), .PAL_HEX(PAL_HEX), .RC_EN(RC_EN), .CK_EN(CK_EN), .PL_EN(FX), .AB_EN(FX && (AB != 0))) xf (.psel(psel), .ck_sb(ck_sb), .ck_chg(ck_chg), .mbuf(mbuf), .fsync(fsync), .vb(vb_), .mver(mver), .mk_take(mk_take), .mk_l(mk_l), .ppl((M5_EN != 0) && m5_on), .m5_ntmap(m5_ntmap), .clk(clk), .rst(rst), .ce(ce), .go(conv_done), .line(line), .dot(dot), .anchor_pulse(anchor_pulse), .ctrl(ctrl), .mask(mask), .v(v), .fx(fx),
    .mir_mode(mir_mode), .oam_a(oam_a), .oam_d(oam_d), .pal_a(pal_a), .pal_d(pal_d), .rq(rqf), .rq_a(af), .rq_d(df), .rq_w(wf), .ack(ackf), .newest(newest), .frames(frames), .lock_v(lock_v), .lock_i(lock_i), .lock2_v(lock2_v), .lock2_i(lock2_i), .ev_we(ev_we), .ev_addr(ev_addr), .ev_data(ev_data), .ev_v6(ev_v6), .ev_x5(ev_x5), .jh(jrn_hp));
  // mapa alterado: o player so' copia os 4 KB do mapa (1,5 ms do vblank) se algum tile do mapa foi escrito; assim sobra tempo de vblank para os tiles de CHR-RAM.  O aviso so' fica
  // visivel depois que a ultima escrita do mapa chegou a' PSRAM (wr_seq/wr_done, como o diario).  Nasce alterado (a 1a copia vai sempre).
  reg md_pend, md_vis; reg [5:0] md_need;
  assign map_dirty = md_vis;
  always @(posedge clk) begin
    if (rst) begin md_pend <= 1'b1; md_vis <= 1'b0; md_need <= 6'd0; end
    else begin
      if (ackt) begin md_pend <= 1'b1; md_need <= wr_seq + 6'd1; end
      else if (md_pend && (wr_done - md_need) < 6'd32) begin md_vis <= 1'b1; md_pend <= 1'b0; end
      if (map_clr) md_vis <= 1'b0;
    end
  end
  // arbitro: quadro > mapa > CHR; um pedido por clk; ack de 1 clk; um requisitante com ack ativo e' ignorado no clk seguinte
  always @(posedge clk) begin
    wr <= 1'b0; ackc <= 1'b0; ackt <= 1'b0; ackf <= 1'b0;
    if (rst) begin end
    else if (wready) begin
      if (rqf && !ackf)      begin wr <= 1'b1; wa <= af; wd <= df; ww <= wf; ackf <= 1'b1; end
      else if (rqt && !ackt) begin wr <= 1'b1; wa <= at; wd <= dt; ww <= 1'b1; ackt <= 1'b1; end
      else if (rqc && !ackc) begin wr <= 1'b1; wa <= ac; wd <= dc; ww <= wc;   ackc <= 1'b1; end
    end
  end
endmodule
