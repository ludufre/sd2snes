// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
//
// nes_xl_tmap.v -- mantem o mapa de tiles do BG1 do SNES na PSRAM: 2 telas de 32x32 entradas de 16 bits (4 KB).  Escrito do zero.
// VERSIONADO POR QUADRO (r6): cada buffer n tem a sua copia em FB0 + n*$8000 + $2000.  O quadro em construcao (mbuf) recebe as escritas do jogo feitas durante a
// imagem; escritas no vblank (vb: do fim da area visivel ate' a linha 261) pertencem ao quadro SEGUINTE e so' marcam as 3 copias como desatualizadas; no inicio do quadro
// (fsync) a copia do buffer escolhido, se desatualizada, e' refeita por um walk completo da nametable.  mver conta as mudancas do mapa (o player so' copia o mapa quando muda).
// INCREMENTAL: cada escrita do jogo em nametable ou atributo ($2007) regrava so' as entradas afetadas; um "walk" completo refaz as 2048 entradas (boot, mudanca de
// ctrl[4] ou do espelhamento).  Fontes das regras: ver cabecalho de nes_xlat.v (NESdev PPU_attribute_tables, Mirroring/PPU_nametables; SNESdev Backgrounds).
// (m5c, 02/12/2026) PAGINAS POR LINHA (MMC5 ligado: ppl = M5_EN && m5_on): o mapa tem 4 PAGINAS FIXAS de 32x32 (8 KB em +$2000: A, B, ExRAM, preenchimento =
//   as paginas 0-3 da RAM de nametable do nes_ppu_mirror; a 3 le' o preenchimento).  Nao ha' "chave de telas": o $5105 so' decide em que pagina cai cada escrita
//   de $2007 (srcq, vivo, como o MMC5) e, por linha, qual pagina o SNES mostra (nes_xl_frame, +$1E00).  Trocar o $5105 no meio do quadro nao suja nada.
//   Escrita da CPU na ExRAM ($5C00-$5FFF) entra na fila como evento da pagina 2.  Preenchimento ($5106/$5107) mudou -> walk (pagina 3 refeita).
//   Marcas: 8 faixas de 4 linhas por pagina (33 bits: [32] = mapa inteiro).
// Entrada SNES (vhopppcc cccccccc): [8:0] = {tabela de padroes do BG, tile}, [11:10] = paleta (0..3), prioridade 0, sem flip.
`timescale 1ns / 1ps
module nes_xl_tmap #(parameter [23:0] STATIC = 24'h398000, parameter [23:0] FB0 = 24'h380000,
  parameter M5_EN = 0) (                   // MMC5: a tela s do SNES mostra a FONTE do quadrante (A, B, ExRAM ou preenchimento) escolhido pelo layout; troca de fonte = walk
  input             m5_on,
  input      [7:0]  m5_ntmap,
  input      [9:0]  m5_fill,               // {cor, tile} do preenchimento
  input             m5_exw,                // pulso: a CPU escreveu na ExRAM ($5C00-$5FFF)
  input      [9:0]  m5_exa,                // (m5c) endereco da escrita na ExRAM
  input      [7:0]  m5_exd,                // (m5c) dado
  input      [1:0]  mbuf,                  // buffer em construcao (nes_xl_frame)
  input             fsync,                 // pulso: inicio de quadro (o mbuf acabou de mudar)
  input             vb,                    // 1 = entre o fim da area visivel e a linha 261
  output reg [7:0]  mver,                  // versao do mapa
  input             mk_take,               // (pv5) pulso: o cabecalho do quadro foi travado (nes_xl_frame) -> copia o acumulador para mk_l e zera
  output reg [32:0] mk_l,                  // (pv5) marcas do quadro travado: {mapa inteiro, faixas de linhas das paginas 3, 2, 1, 0 [8 cada]} (sem ppl: so' 0 e 1)
  input             clk,
  input             rst,
  input             go,                    // conversao do CHR do boot ja' concluida
  input             ev_we,
  input      [13:0] ev_addr,
  input      [7:0]  ev_data,
  input             bgt,                   // ctrl[4]
  input      [1:0]  mir_mode,
  output reg [11:0] nt_a,                  // {pagina (0 A, 1 B, 2 ExRAM, 3 preenchimento), indice}
  input      [7:0]  nt_d,
  input             nt_free,
  output reg        rq,
  output reg [23:0] rq_a,
  output reg [15:0] rq_d,
  input             ack,
  output            idle
);
  // ---- fila de eventos (so' enderecos de nametable) ----
  wire       ppl = M5_EN && m5_on;
  reg [26:0] q [0:31];   // (m5c) bits 26:25 = pagina NA HORA DA ESCRITA (ppl: $5105 vivo naquele ciclo; ExRAM pela CPU = 2)   // {vb, mbuf, endereco, dado} DA HORA DA ESCRITA (2026-11-11: antes vb/mbuf eram lidos ao tirar da fila -> o quadro de destino dependia do atraso da PSRAM)
  reg [4:0]  qw, qr;
  wire       q_empty = (qw == qr);
  wire       q_full  = ((qw + 5'd1) == qr);
  // evento de nametable que NAO coube na fila (a PSRAM atende 1 escrita por ciclo do bus do SNES; um evento de atributo gera 16): o mapa fica defasado => walk completo
  wire       ev_nt  = ev_we && ev_addr >= 14'h2000 && ev_addr < 14'h3F00;
  wire       ev_ex  = ppl && m5_exw && !ev_nt;                       // nunca no mesmo ciclo que o $2007 (ambas sao escritas da CPU)
  wire       ev_drop = (ev_nt || ev_ex) && q_full;
  reg        flush;
  // (m5c) UMA porta de escrita com o dado ja' escolhido: com 2 escritas (if/else if) o XST nao infere a RAM distribuida e a fila vira 864 FFs + mux 32:1
  wire        q_we = (ev_nt || ev_ex) && !q_full;
  wire [26:0] q_in = ev_nt ? {srcq(mir_mode, ev_addr[11:10]), vb, mbuf, ev_addr, ev_data} : {2'd2, vb, mbuf, 4'b0010, m5_exa, m5_exd};
  always @(posedge clk) if (q_we) q[qw] <= q_in;
  always @(posedge clk) begin
    if (rst) qw <= 5'd0;
    else begin
      if (q_we) qw <= qw + 5'd1;
      if (flush) qw <= qr;
    end
  end

  function pgs(input [1:0] m, input s);                // pagina fisica guardada na tela s do SNES (FONTE: NESdev Mirroring)
    pgs = s;                                           // (pv5) SEMPRE a pagina s (tela unica incluida): o mapa nao depende do espelhamento; a troca de pagina
  endfunction                                          // da tela unica (AxROM: Battletoads ~1 vez por quadro) e' so' a escolha da tela na rolagem (nes_xl_frame)
  function pgs_old(input [1:0] m, input s);
    pgs_old = m[1] ? s : m[0];
  endfunction
  function pgn(input [1:0] m, input [1:0] nt);         // pagina fisica do nametable logico nt (0..3)
    pgn = m[1] ? (m[0] ? nt[1] : nt[0]) : m[0];
  endfunction
  // fonte (pagina de 2 bits) do quadrante logico q e da tela s do SNES.  Sem MMC5: pagina = A10 do espelhamento; tela s = pagina s.
  // PROTOTIPO m5b (02/12/2026): fonte das TELAS do SNES = $5105 e espelhamento do FIM da area visivel (vb sobe no anchor), travados 1 vez por quadro.
  //   As escritas (srcq) continuam pelo $5105 vivo (e' o que o MMC5 faz).  O SNES tem 1 mapa por quadro: no m5 de entrega cada troca do $5105 no meio do quadro
  //   (HUD $E4 -> $50 ou $00 na linha 47) mudava a chave das telas (m5_chg_q) 2 vezes por quadro -> todas as copias desatualizadas + "mapa inteiro" TODO quadro.
  //   (m5c: sem trava e sem chave -- a pagina s do SNES e' sempre a pagina fisica s)
  function [1:0] srcq(input [1:0] m, input [1:0] q);
    srcq = (M5_EN && m5_on) ? m5_ntmap[2*q +: 2] : {1'b0, pgn(m, q)};
  endfunction
  function [1:0] palof(input [7:0] attr, input [4:0] r, input [4:0] c);   // quadrante do atributo.  FONTE: NESdev PPU_attribute_tables
    case ({r[1], c[1]})
      2'b00: palof = attr[1:0]; 2'b01: palof = attr[3:2]; 2'b10: palof = attr[5:4]; default: palof = attr[7:6];
    endcase
  endfunction

  localparam [4:0]
    IDLE = 0, RD0 = 1, RD1 = 2, RD2 = 3, REQ0 = 4, REQ1 = 5,
    WK0 = 6, WK1 = 7, WK2 = 8, WKW = 9, WKN = 10,
    EV0 = 11, EV1 = 12, EVW = 13, EVWR = 14, EVWN = 15, EA0 = 16, EA1 = 17, EAN = 18;
  reg [4:0]  st, nxt, rnxt, evret;
  // (pv5) MARCACAO DO MAPA: cada escrita do jogo marca, nas telas do SNES que mostram a pagina dela, a faixa de 4 linhas e a faixa de 4 colunas de tiles
  // (atributo: o bloco 4x4 cai numa faixa so').  O player copia as faixas marcadas (linhas ou colunas, o que for menor) em vez dos 4 KB.  Mapa inteiro:
  // troca de espelhamento, fila cheia (evento perdido) ou escrita ainda na fila quando o cabecalho e' travado.
  reg [32:0] mk_a; reg mk_go;   // (pv5) so' faixas de LINHAS (o player copia faixas de linhas por DMA; colunas nao compensam)
  // synthesis translate_off

  // synthesis translate_on
  reg        walk_pend, dropq, prev_bgt; reg [1:0] prev_mir;
  // (m5c) so' o preenchimento ($5106/$5107) muda o conteudo de uma pagina inteira (a 3): walk.
  reg [9:0] m5_key; reg m5_chg_q;
  always @(posedge clk) begin
    m5_key <= m5_fill;
    m5_chg_q <= ppl && (m5_fill != m5_key);
  end
  reg [3:0]  stale; reg fs_d; reg [1:0] wb;           // copias desatualizadas; buffer do walk em curso
  wire [3:0] mhot = 4'b0001 << mbuf;
  reg  [1:0] eb;                                       // buffer em construcao na hora da escrita do evento em processamento
  wire [23:0] mbase = FB0 | bofs(eb) | 24'h002000;
  function [23:0] bofs(input [1:0] n); bofs = {6'd0, (n == 2'd3) ? 3'b100 : {1'b0, n}, 15'd0}; endfunction   // buffer n: FB0 + n*$8000 (0..2); o 4o em $3A0000 ($398000 e' a area estatica)

  reg [11:0] ra; reg [7:0] rd;
  reg [11:0] widx;                                     // {pagina, linha, coluna}; sem ppl so' paginas 0-1
  reg [13:0] ea; reg [7:0] ed;
  reg [4:0]  row, col, r0, c0;
  reg [1:0] evp, eqp;
  reg [7:0]  tile, attr;
  reg [1:0]  pal;
  reg [3:0]  ai;
  reg [1:0]  sc;
  wire [1:0] evp_n = eqp;   // (m5c) pagina do evento, gravada na fila na hora da escrita (sem MMC5: a pagina do espelhamento, como antes)
  wire [15:0] entry = {3'b000, 1'b0, pal, 2'b00, tile};          // tile de 8 bits: a tabela de padroes (0/1) e' escolhida POR LINHA via $210B (nes_xl_frame)
  assign idle = (st == IDLE) && q_empty && !walk_pend;

  always @(posedge clk) begin
    flush <= 1'b0;
    prev_bgt <= bgt; prev_mir <= mir_mode;
    fs_d <= fsync;
    if (rst) begin st <= IDLE; walk_pend <= 1'b1; dropq <= 1'b0; rq <= 1'b0; qr <= 5'd0; stale <= 4'b1111; mver <= 8'd0; mk_a <= {1'b1, 32'd0}; mk_go <= 1'b0; end
    else begin
      mk_go <= 1'b0;
      if (mk_go) begin                                          // marca a escrita tirada da fila no ciclo anterior (ea)
        if (ea[9:0] < 10'd960) mk_a[{evp_n, ea[9:7]}] <= 1'b1; else mk_a[{evp_n, ea[5:3]}] <= 1'b1;   // a pagina da escrita (nas 4) e a faixa
      end
      // synthesis translate_off
      if ((prev_mir != mir_mode) && $test$plusargs("mkdbg")) $display("# MK espelhamento %0d -> %0d", prev_mir, mir_mode);
      if (ev_drop && $test$plusargs("mkdbg")) $display("# MK fila cheia");
      if (mk_take && $test$plusargs("mkdbg")) $display("# MK take st=%0d qvazia=%0d walk_pend=%0d mk_go=%0d inteiro=%0d", st, q_empty, walk_pend, mk_go, mk_a[32]);
      // synthesis translate_on
      if (mk_take) begin
        mk_l <= {mk_a[32] | (st != IDLE) | !q_empty | walk_pend | mk_go, mk_a[31:0]};   // mk_go: escrita marcada neste mesmo ciclo -> mapa inteiro (seguro)
        mk_a <= 33'd0;
      end
      if (ev_drop) mk_a[32] <= 1'b1;   // depois do mk_take: vale para o quadro seguinte
      // (pv5) troca de espelhamento: o mapa (tela s = pagina s) nao muda -> sem walk, sem versao nova, sem 'mapa inteiro'
      if (fs_d && (stale & mhot) != 4'b0000) walk_pend <= 1'b1;
      // MMC5: a fonte das telas, o preenchimento mostrado ou a ExRAM mostrada mudou -> todas as copias desatualizadas (o walk do inicio do quadro refaz)
      if (m5_chg_q) begin stale <= 4'b1111; mk_a[32] <= 1'b1; end      // inicio de quadro: a copia do buffer escolhido esta' desatualizada
      case (st)
        IDLE: if (go) begin
          if (walk_pend) begin walk_pend <= 1'b0; flush <= 1'b1; widx <= 12'd0; wb <= mbuf; dropq <= 1'b0; if (dropq || !q_empty) begin stale <= 4'b1111; mver <= mver + 8'd1; end st <= WK0; end   // so' se houve eventos descartados (ev_drop) ou na fila as outras copias ficam desatualizadas (senao a varredura nao muda nada: sem nova versao)
          else if (!q_empty) begin
            ea <= q[qr][21:8]; ed <= q[qr][7:0]; eb <= q[qr][23:22]; eqp <= q[qr][26:25]; qr <= qr + 5'd1; mver <= mver + 8'd1; mk_go <= 1'b1;
            if (q[qr][24]) stale <= 4'b1111;                           // escrita do vblank (na hora da escrita): e' do quadro seguinte (o walk do inicio do quadro a pega)
            else begin stale <= stale | ~(4'b0001 << q[qr][23:22]); st <= EV0; end   // escrita durante a imagem: vale para o quadro que estava em construcao
          end
        end
        // ---- leitura de nametable: ra -> rd (ida e volta em 3 clk), depois nxt ----
        RD0: if (nt_free) begin nt_a <= ra; st <= RD1; end
        RD1: st <= nt_free ? RD2 : RD0;      // a porta e' dividida com o avaliador do sprite 0: se ela foi tomada neste ciclo, o dado lido seria do outro cliente => repete
        RD2: begin rd <= nt_d; st <= nxt; end
        // ---- pedido de escrita ate' o ack, depois rnxt ----
        REQ0: begin rq <= 1'b1; st <= REQ1; end
        REQ1: if (ack) begin rq <= 1'b0; st <= rnxt; end
        // ---- walk: widx = {tela, linha, coluna} ----
        WK0: begin
          row <= widx[9:5]; col <= widx[4:0];
          if (widx[9:5] >= 5'd30) begin tile <= 8'd0; pal <= 2'd0; st <= WKW; end
          else begin ra <= widx; nxt <= WK1; st <= RD0; end
        end
        WK1: begin tile <= rd; ra <= {widx[11:10], 10'h3C0 + {2'b00, row[4:2], 3'b000} + {7'b0, col[4:2]}}; nxt <= WK2; st <= RD0; end
        WK2: begin pal <= palof(rd, row, col); st <= WKW; end
        WKW: begin rq_a <= (FB0 | bofs(wb) | 24'h002000) | {11'd0, widx, 1'b0}; rq_d <= entry; rnxt <= WKN; st <= REQ0; end
        WKN: begin if (widx == (ppl ? 12'd4095 : 12'd2047)) begin st <= IDLE; stale[wb] <= 1'b0; mver <= mver + 8'd1; end else begin widx <= widx + 12'd1; st <= WK0; end end   // fim do walk: versao nova (uma copia publicada ainda desatualizada e depois atualizada precisa ser recopiada pelo player -- Contra)
        // ---- evento ----
        EV0: begin
          evp <= evp_n;
          if (ppl && evp_n == 2'd3) st <= IDLE;   // quadrante de preenchimento: a escrita nao guarda nada
          else if (ea[9:0] < 10'd960) begin                                   // tile: precisa do atributo do bloco
            row <= ea[9:5]; col <= ea[4:0]; tile <= ed;
            ra <= {evp_n, 10'h3C0 + {2'b00, ea[9:7], 3'b000} + {7'b0, ea[4:2]}}; nxt <= EV1; st <= RD0;
          end else begin                                                  // atributo k = off-960: bloco 4x4 de tiles
            attr <= ed; r0 <= {ea[5:3], 2'b00}; c0 <= {ea[2:0], 2'b00}; ai <= 4'd0; st <= EA0;
          end
        end
        EV1: begin pal <= palof(rd, row, col); evret <= IDLE; st <= EVW; end
        // (m5c) emite para a pagina evp do SNES (a pagina s do SNES e' a pagina fisica s)
        EVW: begin rq_a <= mbase | {11'd0, evp, row, col, 1'b0}; rq_d <= entry; rnxt <= evret; st <= REQ0; end
        EA0: begin
          row <= r0 + {3'b000, ai[3:2]}; col <= c0 + {3'b000, ai[1:0]};
          if ((r0 + {3'b000, ai[3:2]}) >= 5'd30) st <= EAN;
          else begin ra <= {evp, r0 + {3'b000, ai[3:2]}, c0 + {3'b000, ai[1:0]}}; nxt <= EA1; st <= RD0; end
        end
        EA1: begin tile <= rd; pal <= palof(attr, row, col); evret <= EAN; st <= EVW; end
        EAN: begin if (ai == 4'd15) st <= IDLE; else begin ai <= ai + 4'd1; st <= EA0; end end
        default: st <= IDLE;
      endcase
      if (ev_drop) begin walk_pend <= 1'b1; dropq <= 1'b1; end
    end
  end
endmodule
