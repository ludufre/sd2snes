// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
//
// nes_ppu_mirror.v -- "espelho do PPU" do NES para o esqueleto da opcao A/B: registradores $2000-$2007, latch de
// endereco/rolagem (v, t, x, w), nametables (2 KB, espelhamento fixo), paletas, OAM, contador de linha/ciclo do PPU,
// flag de vblank e NMI.  NAO gera pixels e NAO le CHR (leituras de $2007 em $0000-$1FFF devolvem 0).
//
// Escrito do zero para este projeto a partir da documentacao publica (NESdev wiki; copias em ref/web/).  Cada regra leva
// "FONTE:" com a pagina.  Nenhum codigo de terceiros foi copiado.
//
// Tempo: `ce` = um ciclo de CPU; o PPU avanca 3 pontos por ce.
//   FONTE: PPU_frame_timing: "The NTSC PPU runs at 3 times the CPU clock rate"; quadro = 341*262 = 89342 pontos; com a imagem
//          ligada, cada quadro IMPAR tem 1 ponto a menos (pula de (339,261) para (0,0)).
//   A origem e' (linha 0, ponto 0) no instante do reset (nestest.log: primeira instrucao em "PPU:  0, 21 CYC:7").
//   Eventos sao detectados por janela: E esta' em (pos, pos+3].  A leitura de $2002 NAO tem os casos especiais de +-1 ponto
//   em volta do ponto de ajuste do vblank (FONTE: PPU_frame_timing, "VBL Flag Timing") -- limitacao conhecida.
//
// Flags:
//   vblank  : liga em (241,1), desliga em (261,1) ou ao ler $2002.   FONTE: PPU_registers, "Vblank flag"; PPU_frame_timing.
//   NMI     : nmi = vblank & ctrl[7]; borda detectada na CPU. Ligar ctrl[7] com vblank=1 gera NMI na hora.
//             FONTE: PPU_registers, "Vblank NMI" ("Changing NMI enable from 0 to 1 while the vblank flag ... is 1 will
//             immediately trigger an NMI").
//   sprite0 : PARAMETRO S0_APPROX.  1 = APROXIMACAO: liga na 1a ponto da linha OAM[0].Y+1+S0_LINE_OFS se a imagem esta ligada
//             (sem ler CHR nao ha' como saber o pixel exato).  0 = nunca liga.  Isto e' o que a opcao A (sem PPU sombra) consegue.
//   overflow: nao implementado (sempre 0).
//   Aquecimento: escritas em $2000/$2001/$2005/$2006 sao ignoradas ate a linha de pre-render do primeiro quadro.
//             FONTE: PPU_registers ("ignores writes to most registers (specifically $2000, $2001, $2005 and $2006) until
//             reaching the pre-render scanline of the next frame").
//
// Rolagem (v/t/x/w).  FONTE: PPU_scrolling (ref/web/nes_PPU_scrolling.html):
//   $2000 w: t[11:10] = d[1:0]                      $2005 w1: t[4:0]=d[7:3], x=d[2:0]; w2: t[14:12]=d[2:0], t[9:5]=d[7:3]
//   $2006 w1: t[13:8]=d[5:0], t[14]=0; w2: t[7:0]=d; v=t                     $2002 leitura zera w
//   com imagem ligada: ponto 256 -> incrementa Y de v ("Y increment"); ponto 257 -> v[10], v[4:0] = t[10], t[4:0];
//   pre-render, pontos 280..304 -> v[14:11], v[9:5] = t[14:11], t[9:5].
//   Aqui os incrementos de X grossa durante a linha NAO sao feitos (so' afetam v dentro da linha; o ponto 257 os sobrescreve).
//   `v` na saida, apos o ponto 257 de uma linha visivel, e' a rolagem da proxima linha.
//
// Escritas em $2007 vao para o espaco do PPU: $2000-$3EFF nametable (2 KB, FONTE: PPU_nametables / Mirroring: com
// MIRROR_VERT=1 o bit A10 do CIRAM = endereco[10], com 0 = endereco[11]), $3F00-$3FFF paleta (FONTE: PPU_palettes: $3F10/14/18/1C
// espelham $3F00/04/08/0C), $0000-$1FFF CHR (so' gera o evento ev_ppu_we, nao armazena).  O evento ev_ppu_we sai para
// o tradutor (SNES) e e' o que um emulador de referencia registra como 'P' no log.
`timescale 1ns / 1ps

module nes_ppu_mirror #(
  parameter MIRROR_VERT  = 0,
  parameter S0_APPROX    = 2,        // 0 = sem sprite 0 hit; 1 = aproximacao (linha Y+1+ofs); 2 = EXATO (le pixels so' nas linhas do sprite 0)
  parameter S0_DOT_OFS   = -6,        // ajuste fino (pontos) do instante do flag em relacao ao pixel x+1
  parameter S0_LINE_OFS  = 0,
  parameter VBL_SKEW     = -4,
  parameter MM2_EN       = 0,
  parameter M5_EN        = 0,         // 1 = MMC5 (nes_mmc5): mapa de telas por quadrante ($5105), ExRAM como pagina 2 da RAM de nametable, preenchimento como pagina 3         // 1 = latches do MMC2/MMC4 (tiles $FD/$FE buscados pelo fundo)
  parameter OVF_OFS      = -5,        // ajuste fino (pontos do PPU) do instante em que o flag de overflow de sprites liga
  parameter CLR_SKEW     = -6,       // idem para a LIMPEZA do flag no pre-render (261,1)       // ajuste fino (pontos do PPU) do instante em que a CPU ve' o flag de vblank/NMI: calibrado contra um emulador de referencia
  parameter RD_OFS       = 2,        // ponto do ciclo de CPU em que a leitura de $2002 amostra o PPU (0..2); com 2 a corrida do vblank cai toda no ce do evento
  parameter CHR_RAM      = 0,        // 1 = CHR-RAM de 8 KB (escrita/leitura por $2007); SO' simulacao nesta fase
  parameter CHR_SIM      = 0,        // 1 = CHR-ROM de 8 KB legivel por $2007 (SO' SIMULACAO: arquivo chr.hex); 0 = leituras de CHR devolvem 0
  parameter CHR_FILE     = "chr.hex"
) (
  input             clk,
  input             rst,
  input             ce,            // 1 ciclo de CPU
  // lado CPU
  input      [1:0]  mir_mode,      // 0 uma tela (A), 1 uma tela (B), 2 vertical, 3 horizontal  FONTE: PPU_nametables / Mirroring
  input             reg_rd_nc,     // o mesmo que reg_rd mas SEM o ce (so' o dado de retorno do $2002 usa; tira o ce do caminho CPU<-PPU a 96 MHz)
  input             chr_rd_off,    // mapper 185: CHR desligado nas leituras de $2007 (barramento aberto, lido como $FF)
  input             reg_rd,        // pulso no ce em que uma leitura de $2000-$3FFF termina
  input             reg_wr,        // pulso no ce em que uma escrita termina
  input      [2:0]  reg_a,
  input      [7:0]  reg_wdata,
  output reg [7:0]  reg_rdata,     // valido durante o ciclo de leitura (combinacional a partir do estado)
  // leitura de CHR (memoria externa/sim): porta 0 = $2007; porta 1 = avaliador do sprite 0.  Dado valido 1 clk apos o endereco.
  output     [12:0] chr_a0,
  input      [7:0]  chr_d0,
  output     [12:0] chr_a1,
  input      [7:0]  chr_d1,
  input             chr_ok1,
  // portas de leitura do tradutor (nes_xlat): nametable (porta B compartilhada com o avaliador do sprite 0), OAM, paleta e CHR (porta 1, so' com xl_chr_en)
  input      [11:0] xl_nt_a,          // {pagina (0 A, 1 B, 2 ExRAM, 3 preenchimento), indice}
  // MMC5 (M5_EN): mapa de telas, preenchimento, ExRAM pela CPU ($5C00-$5FFF)
  input             m5_on,
  input      [7:0]  m5_ntmap, input [7:0] m5_fill_t, input [1:0] m5_fill_c, input [1:0] m5_exmode,
  input             m5_ex_cpu, input m5_ex_we, input [9:0] m5_ex_a,
  output     [7:0]  m5_ex_q,
  output            s0_obj,           // o avaliador do sprite 0 esta' buscando o padrao do SPRITE (conjunto A do MMC5)
  output     [7:0]  xl_nt_d,
  output            xl_nt_free,
  output reg [2:0]  a12_slot,         // MMC3: 1a vaga de sprite da linha que busca na tabela $1000 (8x16: bit 0 do tile; vagas vazias buscam $FF); FONTE: NESdev MMC3/PPU_sprite_evaluation
  output reg        a12_none,         // 1 = as 8 vagas buscam na tabela $0000 (A12 nao sobe nas buscas de sprites desta linha)
  input      [7:0]  xl_oam_a,
  output     [7:0]  xl_oam_d,
  input      [4:0]  xl_pal_a,
  output     [5:0]  xl_pal_d,
  input             xl_chr_en,
  input      [12:0] xl_chr_a,       // 1 = chr_d1 vale para o endereco chr_a1 atual (memoria externa pode demorar)
  output            nmi,
  // OAM DMA (do sistema)
  input             oam_dma_we,
  input      [7:0]  oam_dma_data,
  // eventos do barramento do PPU gerados por $2007
  output reg        ev_ppu_we,
  output reg        ev_v6,            // pulso: 2a escrita de $2006 (v trocado inteiro)
  output reg        ev_x5,            // pulso: 1a escrita de $2005 (X fino trocado na hora)
  output reg        ev_nt_same,       // a escrita de $2007 nao muda o byte da nametable (o tradutor do mapa a ignora: sem walk nem copia do mapa a toa)
  output reg [13:0] ev_ppu_addr,
  output reg [7:0]  ev_ppu_data,
  // estado exposto
  output reg [8:0]  line,
  output reg [8:0]  dot,
  output reg [16:0] pos,
  output reg [15:0] frame,
  output reg [7:0]  ctrl,
  output reg [7:0]  mask,
  output reg [14:0] v,
  output reg [14:0] t,
  output reg [2:0]  fx,
  output            rendering,
  output     [1:0]  mm_lat,           // MMC2/MMC4: latch de exibicao das tabelas $0000 (bit 0) e $1000 (bit 1): 0 = $FD, 1 = $FE
  output reg        anchor_pulse   // 1 ce depois de cruzar (linha 240, ponto 0)
);

  localparam [16:0] FRAME_LEN = 17'd89342;
  localparam [16:0] E_VBL_SET = 17'd82182 + VBL_SKEW;   // 241*341+1 (+ ajuste)
  localparam [16:0] E_VBL_CLR = 17'd89002 + CLR_SKEW;   // 261*341+1 (+ ajuste)
  localparam [16:0] E_ANCHOR  = 17'd81840;   // 240*341

  assign rendering = mask[4] | mask[3];

  reg vbl, s0, ready, odd, w;
  reg s0_pend; reg [16:0] s0_pos;
  reg [7:0] io_bus;
  reg [7:0] rbuf;
  reg [7:0] oam_addr;
  reg [7:0] oam0y, o0_t, o0_a, o0_x;

  assign nmi = vbl & ctrl[7];

  function in_win(input [16:0] p, input [16:0] e);
    reg [17:0] d;
    begin d = {1'b0, e} - {1'b0, p}; in_win = (d >= 18'd1 && d <= 18'd3); end
  endfunction
  wire ev_vbl_set = in_win(pos, E_VBL_SET);
  // Corrida de leitura de $2002 no inicio do vblank.  FONTE: PPU_frame_timing, "VBL Flag Timing": "If $2002 is read as clear one PPU clock before
  // a VBL, the flag is not set and the NMI is not generated for that frame. If $2002 is read as set on the same PPU clock or one after a VBL, the
  // flag is then cleared, but the NMI for that frame is still not generated. Reading two or more PPU clocks before/after ... behaves normally".
  // dd = (ponto da amostra) - (ponto do ajuste): -1 => le 0 e o flag nao liga; 0 ou +1 => le 1 e o flag e' zerado; <= -2 => le 0 e o flag liga (normal).
  wire [1:0]  k_set   = E_VBL_SET - pos;                 // 1..3 quando ev_vbl_set
  wire signed [3:0] dd = $signed({2'b00, RD_OFS[1:0]}) - $signed({2'b00, k_set});
  wire        rd_st   = reg_rd & (reg_a == 3'd2);
  wire        race_ret1 = (reg_rd_nc & (reg_a == 3'd2)) & ev_vbl_set & (dd >= 0);   // a leitura ve' o flag ja' ligado
  wire        race_set  = ~(rd_st & ev_vbl_set & (dd > -2)); // o ajuste do flag e' cancelado se a leitura cai em dd in {-1,0,+1}

  // ---- memories -------------------------------------------------------------------------------------------
  reg [7:0] nt_ram [0:(M5_EN ? 4095 : 2047)];
  reg [7:0] oam    [0:255];
  reg [5:0] pal    [0:31];
  reg [7:0] nt_q, oam_q, nt_q2, oam_q2;
  reg [2:0] ost; reg [5:0] on; reg [1:0] om; reg ovf;                  // (declaradas aqui: a FSM de overflow esta' mais abaixo)
  wire ovf_busy = (ost != 3'd0);
  wire [7:0] ovf_a = {on, om};
  assign chr_a0 = v[12:0];
  wire [7:0] chr_q = chr_d0;

  reg [11:0] nt_a2;
  wire       xl_nt_sel;
  reg nfq, nfa;   // a leitura da porta B foi da pagina 3 (preenchimento); e' da tabela de atributos
  wire [7:0] nt_d2 = (M5_EN && nfq) ? (nfa ? {4{m5_fill_c}} : m5_fill_t) : nt_q2;
  assign xl_nt_d = nt_d2;
  assign xl_oam_d = oam_q2;
  assign xl_pal_d = pal[xl_pal_a];
  reg [12:0] chr_a1_r;
  assign chr_a1 = xl_chr_en ? xl_chr_a : chr_a1_r;
  wire [13:0] va = v[13:0];
  wire        a10 = mir_mode[1] ? (mir_mode[0] ? va[11] : va[10]) : mir_mode[0];
  wire [1:0]  m5pg = m5_ntmap[2*va[11:10] +: 2];
  // pagina da escrita/leitura por $2007: MMC5 = quadrante; preenchimento e ExRAM fora do modo de nametable nao guardam nada
  wire        nt_keep = !(M5_EN && m5_on) || (m5pg == 2'd0) || (m5pg == 2'd1) || (m5pg == 2'd2 && !m5_exmode[1]);
  wire [11:0] nt_idx = (M5_EN && m5_on) ? {m5pg, va[9:0]} : {1'b0, a10, va[9:0]};
  wire [11:0] nt_ia  = (M5_EN && m5_ex_cpu) ? {2'b10, m5_ex_a} : nt_idx;   // porta A: a CPU em $5C00-$5FFF usa a ExRAM (nunca no mesmo ciclo que $2007)
  assign m5_ex_q = nt_q;
  wire [4:0]  pal_idx_raw = va[4:0];
  wire [4:0]  pal_idx = (pal_idx_raw[1:0] == 2'b00) ? {1'b0, pal_idx_raw[3:0]} : pal_idx_raw;   // $3F10/14/18/1C -> $3F00/04/08/0C

  // BRAM-style synchronous reads: the address is stable for >= 53 clk before the CPU samples (v/oam_addr change on ce only)
  // uma porta de escrita por memoria (necessario para o XST inferir RAMB16 e nao LUT-RAM)
  wire       nt_we  = (ce & reg_wr & (reg_a == 3'd7) & (va >= 14'h2000) & (va < 14'h3F00) & nt_keep) | (M5_EN && ce && m5_ex_we);
  wire       oam_we = ce & ((reg_wr & (reg_a == 3'd4)) | oam_dma_we);
  wire [7:0] oam_wd = oam_dma_we ? oam_dma_data : reg_wdata;
  always @(posedge clk) begin
    if (nt_we)  nt_ram[nt_ia]  <= reg_wdata;
    if (oam_we) oam[oam_addr]   <= oam_wd;
    nt_q  <= nt_ram[nt_ia];
    nt_q2 <= nt_ram[xl_nt_sel ? xl_nt_a : nt_a2];
    nfq <= (xl_nt_sel ? xl_nt_a[11:10] : nt_a2[11:10]) == 2'd3;
    nfa <= (xl_nt_sel ? xl_nt_a[9:6] : nt_a2[9:6]) == 4'hF;
    oam_q2 <= oam[ovf_busy ? ovf_a : xl_oam_a];           // a porta do tradutor so' le' depois da linha 240; a avaliacao de overflow so' nas linhas visiveis
    oam_q <= oam[oam_addr];
  end

  wire [5:0] pal_rd = pal[pal_idx];

  // ---- $2002 / read data ----------------------------------------------------------------------------------
  always @* begin
    case (reg_a)
      3'd2:    reg_rdata = {vbl | race_ret1, s0, ovf, io_bus[4:0]};   // FONTE: PPU_registers $2002 (bit 5 = overflow de sprites; ver FSM de avaliacao)
      3'd4:    reg_rdata = oam_q;
      3'd7:    reg_rdata = (va >= 14'h3F00) ? {io_bus[7:6], pal_rd} : rbuf;   // FONTE: PPU_registers $2007: leitura com buffer
      default: reg_rdata = io_bus;                           // registradores de escrita: barramento aberto
    endcase
  end

  // ---- ponto/linha ----------------------------------------------------------------------------------------
  wire [16:0] flen   = (odd & rendering) ? (FRAME_LEN - 17'd1) : FRAME_LEN;
  wire [17:0] pos_n3 = {1'b0, pos} + 18'd3;
  wire        wrap   = (pos_n3 >= {1'b0, flen});
  wire [16:0] pos_n  = wrap ? (pos_n3[16:0] - flen) : pos_n3[16:0];
  wire [9:0]  dn     = {1'b0, dot} + 10'd3;
  wire        dwrap  = (dn >= 10'd341);
  wire [8:0]  dot_n  = wrap ? pos_n[8:0] : (dwrap ? dn - 10'd341 : dn[8:0]);     // apos o wrap a linha e' 0 e pos_n < 3
  wire [8:0]  line_n = wrap ? 9'd0 : (dwrap ? line + 9'd1 : line);

  wire ev_vbl_clr = in_win(pos, E_VBL_CLR);
  wire ev_anchor  = in_win(pos, E_ANCHOR);

  // dentro da linha: janelas por ponto (mesma linha, sem wrap de ponto, pois 253..306 + 3 < 341)
  wire vis_or_pre = (line < 9'd240) | (line == 9'd261);
  wire ev_d256 = (dot >= 9'd253) & (dot <= 9'd255);       // cruza 256
  wire ev_d257 = (dot >= 9'd254) & (dot <= 9'd256);       // cruza 257
  wire ev_d304 = (line == 9'd261) & (dot >= 9'd301) & (dot <= 9'd303);   // aprox. do trecho 280..304: aplica t->v vertical no fim
  wire ev_s0   = (line_n != line) & (line_n == ({1'b0, oam0y} + 9'd1 + S0_LINE_OFS)) & (line_n < 9'd240);

  // Y increment  FONTE: PPU_scrolling, "Y increment"
  reg [14:0] vy;
  reg [4:0]  cy;
  always @* begin
    vy = v;
    if (v[14:12] != 3'd7) vy[14:12] = v[14:12] + 3'd1;
    else begin
      vy[14:12] = 3'd0;
      cy = v[9:5];
      if (cy == 5'd29)      begin vy[9:5] = 5'd0; vy[11] = ~v[11]; end
      else if (cy == 5'd31) begin vy[9:5] = 5'd0; end
      else                  vy[9:5] = cy + 5'd1;
    end
  end

  wire [14:0] inc_v = v + (ctrl[2] ? 15'd32 : 15'd1);          // FONTE: PPU_registers $2000 bit 2 (incremento de VRAM)


  // ---- avaliador exato do sprite 0 (opcao B, parte minima) ------------------------------------------------------
  // FONTE: PPU_OAM "Sprite 0 hits" (ref/web/nes_PPU_OAM.html): hit quando um pixel opaco do sprite 0 (indice de cor != 0 no padrao do CHR) cobre um pixel
  // opaco do fundo; nao ocorre com fundo ou sprites desligados, em x=0..7 se o recorte da esquerda esta' ligado (PPUMASK bit 1 ou 2 = 0), em x=255, nem
  // em pixel transparente; paleta e prioridade sao irrelevantes; "Sprite data is delayed by one scanline" (linha do sprite = Y+1+fileira).
  // Estrategia: no ponto ~258 da linha L-1 (v ja' e' o da linha L apos a copia horizontal do ponto 257), le 2 bytes de padrao do sprite e os 2 tiles de fundo que
  // cobrem as 8 colunas do sprite (2 leituras de nametable + 4 de padrao) e calcula o 1o x com pixel opaco nos dois; o flag liga quando (linha L, ponto x+1) chega.
  // FONTE: PPU_pattern_tables (endereco de padrao = tabela*$1000 + tile*16 + y fino; plano 1 em +8), PPU_scrolling (coluna/y grosso e fino de v).
  reg [7:0] sp0, sp1, ta, tb, ba0, ba1, bb0, bb1; reg s0_go;
  reg [12:0] spb_q;   // sp_base capturado NO ce do disparo (mesmos valores da condicao s0_inr); so' muda no ce -> logica lenta (timing, 2026-11-11)
  wire [8:0] lt = line + 9'd1;                                               // linha avaliada
  wire [9:0] s0_d = {1'b0, lt} - {2'b0, oam0y} - 10'd1;                      // fileira dentro do sprite (bit 9 = negativo)
  wire       s0_big = ctrl[5];
  wire       s0_inr = (s0_d[9] == 1'b0) && (s0_d < (s0_big ? 10'd16 : 10'd8)) && (lt < 9'd240);
  wire [3:0] rowv = o0_a[7] ? ((s0_big ? 4'd15 : 4'd7) - s0_d[3:0]) : s0_d[3:0];            // fileira apos espelhamento vertical
  wire [12:0] sp_base = s0_big ? ({o0_t[0], o0_t[7:1], 1'b0, 4'b0000} + (rowv[3] ? 13'd16 : 13'd0) + {10'd0, rowv[2:0]})
                               : ({ctrl[3], o0_t, 4'b0000} + {10'd0, rowv[2:0]});
  wire [5:0] col_a = {1'b0, v[4:0]} + {3'b000, ((({1'b0, o0_x}) + {6'd0, fx}) >> 3)};      // coluna de tile (bit 5 = passou para a outra nametable)
  wire [5:0] col_b = col_a + 6'd1;
  function [11:0] ntaddr(input [5:0] col);
    reg nb;
    begin nb = v[10] ^ col[5];
      if (M5_EN && m5_on) ntaddr = {m5_ntmap[2*{v[11], nb} +: 2], v[9:5], col[4:0]};
      else ntaddr = {1'b0, mir_mode[1] ? (mir_mode[0] ? v[11] : nb) : mir_mode[0], v[9:5], col[4:0]}; end
  endfunction
  // ---- MMC2/MMC4 (MM2_EN): o latch de uma tabela troca quando o PPU busca o tile $FD ou $FE dela (FONTE: NESdev MMC2, MMC4).  O espelho nao busca tiles: uma BRAM
  // propria guarda 2 bits por celula do nametable ({e' $FE, e' $FD}, atualizada nas escritas de $2007) e, no HBlank (depois da copia do ponto 257, com o Y da linha
  // seguinte ja' em v), as 34 colunas que a linha seguinte busca sao varridas na ordem.  O SNES so' troca bancos por linha: a linha usa o latch do MEIO dela (apos a
  // coluna 16; erro: tiles antes/depois de um $FD/$FE no meio da linha) e o latch real segue com o estado do fim.  Busca de sprites e leitura por $2007 nao trocam o
  // latch aqui (pendencia).
  reg [1:0] lat_t, lat_d; initial begin lat_t = 2'b00; lat_d = 2'b00; end
  assign mm_lat = lat_d;
  generate if (MM2_EN != 0) begin : g_mm2
    reg [1:0] fdm [0:2047];
    wire nw = ev_ppu_we && ev_ppu_addr >= 14'h2000 && ev_ppu_addr < 14'h3F00;
    wire na10 = mir_mode[1] ? (mir_mode[0] ? ev_ppu_addr[11] : ev_ppu_addr[10]) : mir_mode[0];
    always @(posedge clk) if (nw) fdm[{na10, ev_ppu_addr[9:0]}] <= {ev_ppu_data == 8'hFE, ev_ppu_data == 8'hFD};
    reg [5:0] k; reg run, vq, sh; reg [1:0] q; reg cur, mid;
    wire [5:0] mmc = {1'b0, v[4:0]} + k; wire [10:0] mma = ntaddr(mmc);
    always @(posedge clk) begin
      vq <= run;
      if (run) begin q <= fdm[mma[10:0]]; if (k == 6'd33) run <= 1'b0; else k <= k + 6'd1; end
      else if (ce && rendering && mask[3] && dot == 9'd270 && (line < 9'd240 || line == 9'd261)) begin run <= 1'b1; k <= 6'd0; sh <= ctrl[4]; cur <= ctrl[4] ? lat_t[1] : lat_t[0]; end
      if (vq) begin
        if (q[0]) cur <= 1'b0; else if (q[1]) cur <= 1'b1;
      end
      // fim da varredura (1 clk depois da ultima leitura)
    end
    reg [5:0] kq; always @(posedge clk) kq <= k;
    always @(posedge clk) begin
      if (vq && kq == 6'd16) mid <= q[0] ? 1'b0 : q[1] ? 1'b1 : cur;            // estado depois da coluna 16 (q = coluna kq)
      if (vq && kq == 6'd33) begin
        if (sh) begin lat_t[1] <= q[0] ? 1'b0 : q[1] ? 1'b1 : cur; lat_d[1] <= mid; end
        else    begin lat_t[0] <= q[0] ? 1'b0 : q[1] ? 1'b1 : cur; lat_d[0] <= mid; end
      end
    end
  end endgenerate
  wire [12:0] bgpat_a = {ctrl[4], ta, 1'b0, v[14:12]};                                      // tile*16 + y fino na tabela escolhida
  wire [12:0] bgpat_b = {ctrl[4], tb, 1'b0, v[14:12]};
  wire [3:0]  bxs = {1'b0, o0_x[2:0]} + {1'b0, fx};                                          // deslocamento fino 0..14 do sprite dentro dos 16 pixels de fundo
  wire [15:0] bgop = {(ba0 | ba1), (bb0 | bb1)};                                            // bit 15 = pixel mais a' esquerda do tile A
  wire [7:0]  sprow = sp0 | sp1;
  wire [7:0]  spop = o0_a[6] ? {sprow[0], sprow[1], sprow[2], sprow[3], sprow[4], sprow[5], sprow[6], sprow[7]} : sprow;   // bit 7 = coluna 0 do sprite
  // ACERTO DO SPRITE 0 EM 3 ETAPAS REGISTRADAS (timing, 2026-11-11; antes tudo combinacional ate' o s0_pos): estado 19 = fundo deslocado (bgs_r = bgop << bxs: o pixel
  // 15 - (bxs + hi) do bgop e' o bit 15 - hi do deslocado; alem dos 16 pixels buscados = 0), 20 = vetor de acertos (hitv_r), 21 = primeiro acerto (hx_r, hfound_r).
  reg [15:0] bgs_r; reg [7:0] hitv_r; reg [3:0] hx_r; reg hfound_r;
  reg [7:0] hitv; reg [3:0] hx; reg [8:0] xi; integer hi;
  always @* begin
    hitv = 8'h00;
    for (hi = 0; hi < 8; hi = hi + 1) begin
      xi = {1'b0, o0_x} + hi;
      hitv[hi] = spop[7 - hi] & bgs_r[15 - hi] & (xi < 9'd255) & ((xi >= 9'd8) | (mask[1] & mask[2])) & mask[3] & mask[4];
    end
    hx = 4'd0;
    for (hi = 7; hi >= 0; hi = hi - 1) if (hitv_r[hi]) hx = hi;
  end
  wire hfound = hfound_r;
  reg [4:0] st5;
  assign s0_obj = (st5 <= 5'd3);
  // ok do porto 1 para o avaliador do sprite 0: o nes_mem compara com o endereco REGISTRADO (1 clk de atraso) -> so' vale a partir do 2o clk depois de mudar chr_a1_r, e nunca
  // enquanto o tradutor usa o porto ou no clk em que ele o devolve (a1_new / xen_q).  Custa 1 clk por leitura; o resultado do sprite 0 nao depende do tempo.
  reg [1:0] a1_w, xen_w; initial begin a1_w = 2'd0; xen_w = 2'd0; end   // clocks de espera depois de trocar o chr_a1_r / depois de o tradutor soltar o porto
  wire ok5 = chr_ok1 & (a1_w == 2'd0) & ~xl_chr_en & (xen_w == 2'd0);
  assign xl_nt_sel = (st5 == 5'd0) && !s0_go;
  assign xl_nt_free = xl_nt_sel;
  reg s0_set_req_r;
  wire s0_set_req = s0_set_req_r & hfound;
  // lt*341 = inicio da linha avaliada = (pos - dot) + 341 (pos = linha*341 + ponto nas linhas visiveis), capturado quando o avaliador dispara (sem multiplicador)
  reg [16:0] lt341;
  always @(posedge clk) if (s0_go) lt341 <= pos - {8'd0, dot} + 17'd341;
  wire [16:0] s0_pos_new = lt341 + {13'd0, hx_r} + {9'd0, o0_x} + 17'd1 + S0_DOT_OFS;
  always @(posedge clk) begin
    if ((st5 == 5'd0 && s0_go) || st5 == 5'd2 || st5 == 5'd8 || st5 == 5'd10 || st5 == 5'd12 || st5 == 5'd14) a1_w <= 2'd2; else if (a1_w != 2'd0) a1_w <= a1_w - 2'd1;   // estes estados trocam o chr_a1_r
    if (xl_chr_en) xen_w <= 2'd2; else if (xen_w != 2'd0) xen_w <= xen_w - 2'd1;
    if (rst) begin st5 <= 5'd0; s0_set_req_r <= 1'b0; end
    else case (st5)
      5'd0:  if (s0_go) begin chr_a1_r <= spb_q; st5 <= 5'd1; end
      5'd1: if (ok5) st5 <= 5'd2;
      5'd2:  begin sp0 <= chr_d1; chr_a1_r <= spb_q + 13'd8; st5 <= 5'd3; end
      5'd3: if (ok5) st5 <= 5'd4;
      5'd4:  begin sp1 <= chr_d1; nt_a2 <= ntaddr(col_a); st5 <= 5'd5; end
      5'd5:  st5 <= 5'd6;
      5'd6:  begin ta <= nt_d2; nt_a2 <= ntaddr(col_b); st5 <= 5'd7; end
      5'd7:  st5 <= 5'd8;
      5'd8:  begin tb <= nt_d2; chr_a1_r <= bgpat_a; st5 <= 5'd9; end
      5'd9: if (ok5) st5 <= 5'd10;
      5'd10: begin ba0 <= chr_d1; chr_a1_r <= bgpat_a + 13'd8; st5 <= 5'd11; end
      5'd11: if (ok5) st5 <= 5'd12;
      5'd12: begin ba1 <= chr_d1; chr_a1_r <= bgpat_b; st5 <= 5'd13; end
      5'd13: if (ok5) st5 <= 5'd14;
      5'd14: begin bb0 <= chr_d1; chr_a1_r <= bgpat_b + 13'd8; st5 <= 5'd15; end
      5'd15: if (ok5) st5 <= 5'd16;
      5'd16: begin bb1 <= chr_d1; st5 <= 5'd19; end
      5'd19: begin bgs_r <= bgop << bxs; st5 <= 5'd20; end
      5'd20: begin hitv_r <= hitv; st5 <= 5'd21; end
      5'd21: begin hfound_r <= |hitv_r; hx_r <= hx; st5 <= 5'd17; end
      5'd17: begin s0_set_req_r <= 1'b1; st5 <= 5'd18; end                 // o pedido fica alto ATE' um ce consumi-lo (com o ce real, 1 a cada ~53 clk, um pulso de 8 clk se perdia: achado no tb_full)
      5'd18: if (ce) begin s0_set_req_r <= 1'b0; st5 <= 5'd0; end
      default: st5 <= st5 + 5'd1;
    endcase
  end
  // disparo: no ce em que o ponto passa por 258..260 da linha anterior, se a imagem esta' ligada, o flag ainda nao ligou e o sprite 0 cobre a linha seguinte
  always @(posedge clk) begin
    s0_go <= 1'b0;
    if (!rst && ce && S0_APPROX == 2 && rendering && !s0 && !s0_pend && s0_inr && (dot >= 9'd258) && (dot <= 9'd260) && (line < 9'd239) && (st5 == 5'd0)) begin
      s0_go <= 1'b1; spb_q <= sp_base;
    end
  end


  // ---- flag de overflow de sprites ($2002 bit 5) --------------------------------------------------------------
  // FONTE: NESdev wiki PPU_sprite_evaluation (copia em ref/web): em cada linha visivel a avaliacao le' a OAM nos ciclos 65..256 (um passo = 2 ciclos: leitura nos impares,
  // acao nos pares); ate' 8 sprites no alcance sao copiados; depois, so' para o flag, a avaliacao testa OAM[n][m] como Y e, se fora do alcance, incrementa n E m (o "bug" diagonal).
  // O comportamento por passo foi conferido contra um emulador de referencia (nada copiado).
  // Aqui o resultado da linha e' calculado em alguns clk logo no inicio da linha (a OAM nao muda durante a imagem) e o flag liga no ponto 66 + 2*t do passo t.
  localparam [2:0] O_IDLE = 3'd0, O_RD = 3'd1, O_EV = 3'd2, O_RW = 3'd3;   // O_RW: saida da OAM registrada (timing, 2026-11-11: BRAM -> comparacao -> on/ovf nao cabia em 1 clk)
  reg [7:0] ob_r;
  reg [5:0] ocnt; reg oinr, odone; reg [1:0] obug; reg [6:0] ot; reg a12f;
  reg ovf_arm; reg [16:0] ovf_pos; reg ovf_go; reg ovf_arm_busy;      // ovf_arm_busy = 1: a linha atual ja' foi avaliada
  wire [7:0] ob = ob_r;
  reg  [7:0] line_e; always @(posedge clk) line_e <= line[7:0];   // copia registrada da linha para o avaliador (anda a cada clk; a linha so' muda no ce e a avaliacao comeca >= 1 clk depois)
  wire [7:0] odif = line_e - ob;
  wire [7:0] odif_q = line_e - oam_q2;
  reg  orange_r;   // timing (2026-11-11): 'no alcance' calculado junto com ob_r (mesmo byte da OAM, mesma linha); antes vinha de ob_r no O_EV
  wire orange = orange_r;
  reg  [16:0] ls_q;   // inicio da linha (pos - dot), registrado no ce com os proximos valores: = pos - dot o tempo todo, sem a subtracao no caminho rapido (timing, 2026-11-11)
  reg  [16:0] ls66; always @(posedge clk) ls66 <= ls_q + 17'd66 + OVF_OFS;   // timing (2026-11-11): soma fixa registrada (ls_q so' muda no ce; a avaliacao comeca >= 3 clk depois)
  wire [16:0] ovf_pos_n = ls66 + {9'd0, ot, 1'b0};
  always @(posedge clk) begin
    ovf_go <= 1'b0;
    if (!rst && ce && rendering && (dot <= 9'd2) && (line < 9'd240) && ost == O_IDLE && !ovf_arm_busy) ovf_go <= 1'b1;
  end
  always @(posedge clk) begin
    if (rst) begin ost <= O_IDLE; ovf_arm <= 1'b0; ovf_arm_busy <= 1'b0; end
    else begin
      if (dot > 9'd8) ovf_arm_busy <= 1'b0;
      case (ost)
        O_IDLE: if (ovf_go) begin
          ost <= O_RD; on <= 6'd0; om <= 2'd0; ocnt <= 6'd0; oinr <= 1'b0; odone <= 1'b0; obug <= 2'd0; ot <= 7'd0; ovf_arm <= 1'b0; ovf_arm_busy <= 1'b1; a12f <= 1'b0;
        end
        O_RD: ost <= O_RW;                                  // leitura sincrona da OAM (1 clk)
        O_RW: begin ob_r <= oam_q2; orange_r <= (line_e >= oam_q2) && (odif_q < (ctrl[5] ? 8'd16 : 8'd8)); ost <= O_EV; end
        O_EV: begin
          if (ocnt >= 6'd32 && !a12f) begin a12f <= 1'b1; a12_none <= 1'b1; end   // 8 vagas, todas em $0000
          // passo t: byte ob = OAM[n][m]; "no alcance" (so' vale uma vez por sprite)
          if (ocnt < 6'd32) begin                           // fase de copia (8 sprites x 4 bytes)
            if (!oinr && orange && !odone) oinr <= 1'b1;
            if (oinr || (orange && !odone)) begin
              if (om == 2'd1 && !a12f && ob[0]) begin a12f <= 1'b1; a12_slot <= ocnt[4:2]; a12_none <= 1'b0; end   // byte do tile da vaga ocnt[4:2]
              ocnt <= ocnt + 6'd1; om <= om + 2'd1;
              if (om == 2'd3) begin on <= on + 6'd1; if (on == 6'd63) odone <= 1'b1; end
              if (ocnt[1:0] == 2'd3) oinr <= 1'b0;
            end else begin on <= on + 6'd1; om <= 2'd0; if (on == 6'd63) odone <= 1'b1; end
          end else if (odone) begin
            ost <= O_IDLE;
          end else if (oinr || orange) begin                // 8 achados: sprite no alcance => overflow
            oinr <= 1'b1;
            if (!ovf_arm) begin ovf_arm <= 1'b1; ovf_pos <= ovf_pos_n; end
            ost <= O_IDLE;                                  // o flag ja' esta' agendado; o resto da linha nao muda nada
          end else begin                                    // fora do alcance: o bug (n e m juntos)
            on <= on + 6'd1; om <= om + 2'd1; if (on == 6'd63) odone <= 1'b1;
          end
          ot <= ot + 7'd1;
          if ((ot == 7'd95 || (ocnt < 6'd32 && odone)) && !a12f) begin a12f <= 1'b1; a12_slot <= ocnt[4:2]; a12_none <= (ocnt >= 6'd32); end
          if (ot == 7'd95) ost <= O_IDLE;                   // fim do ciclo 256
          else if (ost == O_EV && !(ocnt >= 6'd32 && (odone || oinr || orange))) ost <= O_RD;
        end
        default: ost <= O_IDLE;
      endcase
    end
  end

  // ---- sequencial -----------------------------------------------------------------------------------------
  always @(posedge clk) begin
    ev_ppu_we <= 1'b0; ev_nt_same <= 1'b0; ev_v6 <= 1'b0; ev_x5 <= 1'b0;
    anchor_pulse <= 1'b0;
    if (rst) begin
      pos <= 17'd0; line <= 9'd0; dot <= 9'd0; frame <= 16'd0; odd <= 1'b0; ls_q <= 17'd0;
      vbl <= 1'b0; s0 <= 1'b0; ready <= 1'b0; w <= 1'b0; ovf <= 1'b0;
      ctrl <= 8'h00; mask <= 8'h00; v <= 15'd0; t <= 15'd0; fx <= 3'd0;
      io_bus <= 8'h00; rbuf <= 8'h00; oam_addr <= 8'h00; oam0y <= 8'h00;
    end else if (ce) begin
      // ----- posicao -----
      pos <= pos_n; line <= line_n; dot <= dot_n; ls_q <= pos_n - {8'd0, dot_n};
      if (wrap) begin frame <= frame + 16'd1; odd <= ~odd; end
      if (ev_anchor) anchor_pulse <= 1'b1;
      // ----- flags -----
      if (ev_vbl_clr) begin vbl <= 1'b0; s0 <= 1'b0; ready <= 1'b1; ovf <= 1'b0; end
      if (rendering && ovf_arm && in_win(pos, ovf_pos)) ovf <= 1'b1;
      if (ev_vbl_set & race_set) vbl <= 1'b1;
      if (S0_APPROX == 1 && rendering && ev_s0) s0 <= 1'b1;
      if (S0_APPROX == 2 && rendering && s0_pend && in_win(pos, s0_pos)) begin s0 <= 1'b1; s0_pend <= 1'b0; end
      if (S0_APPROX == 2 && s0_set_req) begin s0_pend <= 1'b1; s0_pos <= s0_pos_new; end
      if (ev_vbl_clr) s0_pend <= 1'b0;
      // ----- rolagem por linha (so' com imagem ligada) -----
      if (rendering && vis_or_pre) begin
        if (ev_d256) v <= vy;
        if (ev_d257) begin v[10] <= t[10]; v[4:0] <= t[4:0]; end
        if (ev_d304) begin v[14:11] <= t[14:11]; v[9:5] <= t[9:5]; end
      end
      // ----- OAM DMA -----
      if (oam_dma_we) begin
        if (oam_addr == 8'd0) oam0y <= oam_dma_data; if (oam_addr == 8'd1) o0_t <= oam_dma_data; if (oam_addr == 8'd2) o0_a <= oam_dma_data; if (oam_addr == 8'd3) o0_x <= oam_dma_data; oam_addr <= oam_addr + 8'd1;
      end
      // ----- leituras -----
      if (reg_rd) begin
        io_bus <= reg_rdata;
        case (reg_a)
          3'd2: begin if (!(ev_vbl_set & race_set)) vbl <= 1'b0; w <= 1'b0; end   // FONTE: PPU_registers: a leitura zera o flag e o latch w
          3'd4: ;
          3'd7: begin
            if (va < 14'h3F00) rbuf <= (va < 14'h2000) ? (chr_rd_off ? 8'hFF : chr_q) : nt_q;
            else rbuf <= nt_q;                                                  // FONTE: PPU_registers: sob a paleta o buffer le o nametable
            v <= inc_v;
          end
          default: ;
        endcase
      end
      // ----- escritas -----
      if (reg_wr) begin
        io_bus <= reg_wdata;
        case (reg_a)
          3'd0: if (ready) begin ctrl <= reg_wdata; t[11:10] <= reg_wdata[1:0]; end
          3'd1: if (ready) mask <= reg_wdata;
          3'd3: oam_addr <= reg_wdata;
          3'd4: begin if (oam_addr == 8'd0) oam0y <= reg_wdata; if (oam_addr == 8'd1) o0_t <= reg_wdata; if (oam_addr == 8'd2) o0_a <= reg_wdata; if (oam_addr == 8'd3) o0_x <= reg_wdata; oam_addr <= oam_addr + 8'd1; end
          3'd5: if (ready) begin
                  if (!w) begin t[4:0] <= reg_wdata[7:3]; fx <= reg_wdata[2:0]; ev_x5 <= 1'b1; end
                  else    begin t[14:12] <= reg_wdata[2:0]; t[9:5] <= reg_wdata[7:3]; end
                  w <= ~w;
                end
          3'd6: if (ready) begin
                  if (!w) begin t[13:8] <= reg_wdata[5:0]; t[14] <= 1'b0; end
                  else    begin t[7:0] <= reg_wdata; v <= {t[14:8], reg_wdata}; ev_v6 <= 1'b1; end
                  w <= ~w;
                end
          3'd7: begin
                  ev_ppu_we <= 1'b1; ev_ppu_addr <= va; ev_ppu_data <= reg_wdata; ev_nt_same <= (va >= 14'h2000) && (va < 14'h3F00) && (nt_q == reg_wdata);
                  if (va >= 14'h3F00)      pal[pal_idx] <= reg_wdata[5:0];
                  v <= inc_v;
                end
          default: ;
        endcase
      end
    end
  end
endmodule
