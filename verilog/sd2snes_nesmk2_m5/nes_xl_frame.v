// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
//
// nes_xl_frame.v -- parte POR QUADRO do tradutor NES -> SNES (triplo buffer na PSRAM): tabela de rolagem por linha (gravada durante o quadro), e no fim do quadro OAM no
// formato do SNES, paletas (CGRAM, BGR555), cabecalho, e publica o buffer.  Escrito do zero; fontes das regras no cabecalho de nes_xlat.v.
`timescale 1ns / 1ps
module nes_xl_frame #(parameter [23:0] FB0 = 24'h380000, parameter PAL_HEX = "nes_pal.hex", parameter AUX_HEX = "nes_aux.hex", parameter RC_EN = 0, parameter HX_EN = 0, parameter CK_EN = 0, parameter SL_EN = 1, parameter PL_EN = 1, parameter AB_EN = 1, parameter RS_EN = 1) (   // PL_EN: lista de trocas de paleta; AB_EN: paletas A/B + faixa B (cinza/enfase por linha); RS_EN: 2a amostra da rolagem
  input      [1:0]  psel,           // (pc) paleta escolhida: a tabela da BRAM auxiliar ($200 calculada, $240 TV, $280 RGB)
  input      [63:0] ck_sb,          // CK_EN: bancos de 1 KB das 8 janelas da tabela de padroes (janela k nos bits 8k+7:8k)
  input             ck_chg,         // CK_EN: pulso: registrador de banco de CHR escrito com valor novo
  output     [1:0]  mbuf,           // buffer em construcao (mapa versionado: nes_xl_tmap)
  output reg        fsync,          // pulso: inicio de quadro (linha 261)
  output reg        vb,             // 1 = do fim da area visivel ate' a linha 261
  input      [7:0]  mver,           // versao do mapa (vai na palavra 8 do cabecalho)
  output            mk_take,        // (pv5) pulso: cabecalho travado -> nes_xl_tmap copia as marcas do mapa para mk_l
  input      [32:0] mk_l,           // (pv5) marcas do mapa do quadro travado (palavras 12-15 do cabecalho; m5c: 4 paginas)
  input             ppl,            // (m5c) PAGINAS POR LINHA (MMC5 ligado): o mapa tem 4 paginas fixas (A, B, ExRAM, preenchimento) e cada linha diz qual mostrar
  input      [7:0]  m5_ntmap,       // (m5c) $5105 vivo (a pagina de cada quadrante na hora da linha)
  input             clk,
  input             rst,
  input             ce,
  input             go,
  input      [8:0]  line,
  input      [8:0]  dot,
  input             anchor_pulse,
  input      [7:0]  ctrl,
  input      [7:0]  mask,
  input      [14:0] v,
  input      [2:0]  fx,
  input      [1:0]  mir_mode,
  output reg [7:0]  oam_a,
  input      [7:0]  oam_d,
  output reg [4:0]  pal_a,
  input      [5:0]  pal_d,
  output reg        rq,
  output reg [23:0] rq_a,
  output reg [15:0] rq_d,
  output            rq_w,
  input             ack,
  output reg [1:0]  newest,
  output reg [7:0]  frames,
  input             lock_v,
  input             lock2_v,        // 2a trava (r6: o player trava o quadro exibido E o ja' preparado; 4 buffers)
  input      [1:0]  lock2_i,
  input      [1:0]  lock_i,
  input             ev_we,          // escrita do CPU no PPU ($2007): lista de trocas de PALETA durante a imagem
  input      [13:0] ev_addr,
  input      [7:0]  ev_data,
  input             ev_v6,          // 2a escrita de $2006 (v inteiro)
  input             ev_x5,          // 1a escrita de $2005 (X fino)
  input     [10:0]  jh              // diario de CHR-RAM: entradas empurradas ate' o fim da area visivel (vai no cabecalho do buffer)
);
  wire layoutH_now = ~mir_mode[1] | mir_mode[0];   // mapa 32x64 (telas empilhadas): espelhamento horizontal e (pv5) TELA UNICA (tela = pagina; a escolha vai no Y)
  wire ypg = mir_mode[1] ? v[11] : mir_mode[0];      // (pv5) tela do Y: v[11] (horizontal) ou a pagina da tela unica
  // uniformidade das tabelas por linha (OBJSEL / TM / TMW) nas linhas visiveis 8..232: o player so' liga o HDMA do canal quando o valor MUDA no quadro (nu_*), senao escreve o registrador uma vez no vblank
  reg [7:0] o_first, tm_first, w_first; reg nu_o, nu_t, nu_w, hf_o, hf_t, hf_w;
  reg [7:0] ctrl_l, mask_l; reg [10:0] jh_l; reg [1:0] mir_l; reg ppl_l;                 // estado do PPU no fim da area visivel (anchor), usado pelo trabalho do quadro
  wire layoutH = layoutH_now && !ppl;   // (m5c) paginas por linha: mapa sempre 64x32 ou 32x32 (o Y fica dentro da pagina: VOFS de 8 bits)
  // (m5c) PAGINAS POR LINHA: o byte do $2107 (BG1SC) de cada linha, para o HDMA do player (canal 4, +$1E00 + linha).  VRAM do mapa (palavras; o fundo do cache usa so'
  //   a metade de baixo de cada posicao de 4K palavras): A = $0800, B = $0C00, ExRAM = $2800, preenchimento = $2C00.  Linha com o quadrante q (v[11:10]) e o vizinho
  //   horizontal q^1 (o que a rolagem X mostra a direita): mesma pagina -> 32x32 nela; par {A,B} ou {ExRAM,preench.} -> 64x32 a partir da 1a do par, e o bit 8 do HOFS
  //   escolhe a metade (pagina da esquerda = 2a do par -> +256); outro par (so' o $5105 = $D8 entre os valores do CV3) -> 32x32 na pagina da esquerda (a da direita sai
  //   errada so' se a rolagem a mostrar).  FONTE: SNESdev wiki BGnSC ($2107: bits 7-2 = endereco >> 10, bits 1-0 = tamanho 0 = 32x32, 1 = 64x32); NESdev MMC5 ($5105).
  // (m5c, 03/12/2026) SEM selecao de bits com indice variavel dentro da funcao: com 'm[2*q +: 2]' sobre o ARGUMENTO da funcao, o XST (14.7) desligou a entrada
  //   ("Input <m5_ntmap> is never used", main.syr) e o scr_pg virou a constante $2C (pl = pr = 3) -- no console, todas as linhas no preenchimento vazio = fundo sumido.
  //   O Verilator simulava certo; o replay e a bancada nao podiam ver.  Agora: a pagina de cada quadrante sai de um mux explicito em fios do modulo.
  function [8:0] ppl_code(input [1:0] pl, input [1:0] pr);   // {meia do HOFS, $2107}; pl = pagina do quadrante da linha, pr = do vizinho horizontal
    begin
      if (pl == pr)                              ppl_code = {1'b0, 2'b00, pl[1], 1'b0, 1'b1, pl[0], 2'b00};
      else if (pl[1] == pr[1])                   ppl_code = {pl[0], 2'b00, pl[1], 1'b0, 1'b1, 1'b0, 2'b01};
      else                                       ppl_code = {1'b0, 2'b00, pl[1], 1'b0, 1'b1, pl[0], 2'b00};
    end
  endfunction
  wire [1:0] pv_l = (v[11:10] == 2'd0) ? m5_ntmap[1:0] : (v[11:10] == 2'd1) ? m5_ntmap[3:2] : (v[11:10] == 2'd2) ? m5_ntmap[5:4] : m5_ntmap[7:6];
  wire [1:0] pv_r = (v[11:10] == 2'd1) ? m5_ntmap[1:0] : (v[11:10] == 2'd0) ? m5_ntmap[3:2] : (v[11:10] == 2'd3) ? m5_ntmap[5:4] : m5_ntmap[7:6];   // vizinho {q[1], ~q[0]}
  wire [8:0] pc_v = ppl_code(pv_l, pv_r);          // 1a amostra (inicio da linha)
  reg  [7:0] scr_pg;
  wire layoutH_l = (~mir_l[1] | mir_l[0]) & ~ppl_l;   // (m5c) paginas por linha: 64x32

  // ---- amostras de rolagem e pedido de fim de quadro ----
  reg        scr_pend, frame_pend; reg [7:0] scr_line, scr_lm1; reg [8:0] scr_x, scr_y; reg scr_h, scr_bgt, scr_spt, scr_big; reg [1:0] scr_tm, scr_clip; reg scr_gray; reg [2:0] scr_emph; reg scr_isB; reg [3:0] stA; initial stA = 4'd0;
  reg [1:0]  wbuf;
  function [23:0] bofs(input [1:0] n); bofs = {6'd0, (n == 2'd3) ? 3'b100 : {1'b0, n}, 15'd0}; endfunction   // buffer n: FB0 + n*$8000 (0..2); o 4o em $3A0000 ($398000 e' a area estatica)
  function [1:0] pick(input [1:0] cur, input [1:0] nw, input lv, input [1:0] li, input lv2, input [1:0] li2);   // proximo buffer (4): nao o mais novo nem os travados
    reg [1:0] c1, c2, c3;
    begin
      c1 = cur + 2'd1; c2 = cur + 2'd2; c3 = cur + 2'd3;
      if (c1 != nw && !(lv && c1 == li) && !(lv2 && c1 == li2)) pick = c1;
      else if (c2 != nw && !(lv && c2 == li) && !(lv2 && c2 == li2)) pick = c2;
      else if (c3 != nw && !(lv && c3 == li) && !(lv2 && c3 == li2)) pick = c3; else pick = cur;
    end
  endfunction
  // amostra no ponto 322..324 da linha anterior: o PPU busca os 2 primeiros tiles da linha seguinte nos pontos 321..336 com o v e a tabela de padroes (ctrl[4]) vigentes
  // (FONTE: NESdev PPU_rendering / PPU_scrolling); escritas de $2000/$2005/$2006 feitas no HBlank (pontos 257..320) ja' valem
  wire samp_a = (line <= 9'd238) && (dot >= 9'd322) && (dot <= 9'd324);
  wire samp_b = (line == 9'd261) && (dot >= 9'd322) && (dot <= 9'd324);          // linha 0
  // 2a amostra (so' bancos de CHR, CK_EN): ponto 128 da linha L.  Uma troca de banco depois da 1a amostra (ponto 322 da linha L-1) e antes do ponto 128 vale para a MAIORIA dos
  // tiles da linha L (buscados nos pontos 1..256): o trecho que abre no ponto 322 da linha L comeca na linha L (e nao L+1), com os bancos do ponto 322 (troca ja' completa).
  // (A 1a versao gravava os bancos do ponto 128, no meio da troca: trechos com bancos transitorios -> cargas e quadros segurados no SMB3.)
  // FONTE: NESdev PPU_rendering (busca dos tiles: pontos 1-256 e 321-336).  Erro restante: tiles antes/depois da escrita no meio da linha (o SNES so' troca por linha).
  wire samp_c = (line <= 9'd239) && (dot >= 9'd128) && (dot <= 9'd130);
  wire scr_start, frame_start, frame_done; reg fvalid; initial fvalid = 1'b0;
  // CK_EN: lista de TRECHOS do quadro (buffer +$1C00, 16 B por trecho, ate' 8): palavra 0 = {5'b0, 8x16, tabela dos sprites, tabela do BG, linha}, palavras 1..4 = bancos
  // das janelas 0..7 (2 por palavra).  Novo trecho na linha 0 e sempre que um registrador de banco de CHR muda ou o $2000 troca de tabela (bits 3, 4, 5) entre duas linhas.
  // O player resolve cada trecho em posicoes da VRAM (cache) e monta as tabelas de HDMA por trecho.
  reg [7:0] mver_l;
  reg         bfound, bback; reg [7:0] b_first, b_back, bf_l, bb_l; reg obt, obb; reg scr_isB_d;   // faixa B de cinza/enfase (ver as paletas A/B)
  assign mbuf = wbuf;
  reg scr_seg, chg_pend, l_bgt, l_spt, l_big; reg [3:0] seg_n; reg seg_ovf; reg [4:0] seg_l; initial begin chg_pend = 1'b0; seg_n = 4'd0; seg_ovf = 1'b0; end
  reg rs_v, rs_x, rs_pend, rs_only, rs_ack; initial begin rs_v = 1'b0; rs_x = 1'b0; rs_pend = 1'b0; rs_only = 1'b0; rs_ack = 1'b0; end
  wire [5:0] cxa = {v[10], v[4:0]} - 6'd18;   // coluna do inicio da linha a partir do v do ponto 128 (2 tiles buscados antes + 16 incrementos)
  wire [1:0] qr = {v[11], cxa[5]};
  wire [1:0] pr_l = (qr == 2'd0) ? m5_ntmap[1:0] : (qr == 2'd1) ? m5_ntmap[3:2] : (qr == 2'd2) ? m5_ntmap[5:4] : m5_ntmap[7:6];
  wire [1:0] pr_r = (qr == 2'd1) ? m5_ntmap[1:0] : (qr == 2'd0) ? m5_ntmap[3:2] : (qr == 2'd3) ? m5_ntmap[5:4] : m5_ntmap[7:6];
  wire [8:0] pc_r = ppl_code(pr_l, pr_r);   // 2a amostra ($2006 no meio da linha)
  reg early, scr_early, sg_rw; reg [7:0] last_sl, sg_line; reg sg_big, sg_spt, sg_bgt; initial early = 1'b0;
  // PALETA NO MEIO DO QUADRO (FONTE: NESdev PPU_palettes; truque da cor de fundo: o jogo desliga a imagem no HBlank, escreve $3F00 e volta o v).  Cada escrita na paleta entre o
  // inicio do quadro (linha 261, ponto 322) e o fim da area visivel entra numa lista (ate' 16): linha efetiva (ponto < 128: a linha corrente; senao a seguinte), indice
  // (espelhos $3F10/14/18/1C -> $3F00/04/08/0C), cor antiga e nova.  A paleta do buffer continua sendo a do FIM do quadro: o player desfaz a lista para achar a do topo e
  // reaplica as trocas por linha (HDMA na CGRAM).  Cor antiga = copia local da paleta, atualizada a cada escrita.
  // BRAM AUXILIAR (uma RAMB16 1024x18, duas portas; no lugar de ~150 LUT de RAM distribuida): $000-$0FF por linha do NES {linha B (bit 5), paridade (4), sprites
  // contados (3:0)}; $100-$11F copia da paleta; $120-$13F lista (2 palavras por troca: {linha, indice}, {antiga, nova}).  Porta A: so' o motor (emissao).  Porta B:
  // sequenciador da paleta (copia + lista, durante a imagem) e a marca de linha B pedida pelo motor (SC4).
  // (pc) $240-$27F: paleta TV, $280-$2BF: RGB, $2C0-$2FF: a calculada de novo (a do psel; nes_aux.hex, roteiros/mk_aux_hex.py)
  // $200-$23F: paleta do NES em BGR555 (ROM, carregada do PAL_HEX); $300-$3FF: copia da OAM do fim do quadro (antes 2 BRAMs proprias: libera BRAM para a OAM do espelho do PPU)
  (* ram_style = "block" *) reg [17:0] ax [0:1023];
  initial $readmemh(AUX_HEX, ax);   // INTEIRA (1024 entradas: tools/mk_aux_hex.py); o XST ignora $readmemh com faixa (WARNING:Xst:2319) -> paleta zerada = tela preta na previa pv
  reg [9:0] aA, bA; reg [17:0] aD, bD, aQ, bQ; reg aW, bW; initial begin aW = 1'b0; bW = 1'b0; end
  always @(posedge clk) begin if (aW) ax[aA] <= aD; aQ <= ax[aA]; end
  always @(posedge clk) begin if (bW) ax[bA] <= bD; bQ <= ax[bA]; end
  reg [5:0]  pl_n, pl_l; reg [24:0] pl_e; reg plw; initial begin plw = 1'b0; pl_n = 6'd0; end
  wire [4:0] ev_pi = (ev_addr[1:0] == 2'b00) ? {1'b0, ev_addr[3:0]} : ev_addr[4:0];
  wire       ev_pw = ev_we && (ev_addr >= 14'h3F00);
  wire [7:0] ev_ln = (line == 9'd261) ? 8'd0 : (dot < 9'd128) ? line[7:0] : line[7:0] + 8'd1;
  reg  [2:0] ps; reg [4:0] p_i; reg [5:0] p_new, p_old; reg [7:0] p_ln; reg p_log; initial ps = 3'd0;
  reg        fpar = 1'b0;                    // paridade do quadro da contagem de sprites (troca no FR0)
  reg        blm_set, bl_req, bl_v, bl_s; reg [7:0] bl_ln; initial begin blm_set = 1'b0; bl_req = 1'b0; end   // bl_s: tabela dos sprites ($2000 bit 3) da linha
  always @(posedge clk) begin
    bW <= 1'b0;
    case (ps)
      3'd0: if (ev_pw) begin p_i <= ev_pi; p_new <= ev_data[5:0]; p_ln <= ev_ln; p_log <= (PL_EN != 0) && plw && go; bA <= {5'b01000, ev_pi}; ps <= 3'd1; end
            else if (bl_req) begin bA <= {2'b00, bl_ln}; bD <= {11'd0, bl_s, bl_v, fpar, 4'd0}; bW <= 1'b1; bl_req <= 1'b0; end   // bit 6: tabela dos sprites da linha   // paridade velha = contagem zerada
      3'd1: ps <= 3'd2;                                                                       // leitura da copia (cor antiga)
      3'd2: begin p_old <= bQ[5:0]; bA <= {5'b01000, p_i}; bD <= {12'd0, p_new}; bW <= 1'b1; ps <= p_log ? 3'd3 : 3'd0; end
      3'd3: if (pl_n < 6'd16) begin bA <= {5'b01001, pl_n[3:0], 1'b0}; bD <= {5'd0, p_ln, p_i}; bW <= 1'b1; ps <= 3'd4; end
            else begin pl_n <= 6'd32; ps <= 3'd0; end                                         // estouro
      default: begin bA <= bA + 10'd1; bD <= {6'd0, p_old, p_new}; bW <= 1'b1; pl_n <= pl_n + 6'd1; ps <= 3'd0; end
    endcase
    if (blm_set) begin bl_req <= 1'b1; bl_ln <= scr_line; bl_v <= scr_isB; bl_s <= scr_spt; end   // depois do case (vence o bl_req <= 0 da escrita do pedido anterior; timing: blm_set fora da habilitacao do bD)
    if (ce && go && samp_b) begin plw <= 1'b1; pl_n <= 6'd0; end
    if (anchor_pulse) begin plw <= 1'b0; pl_l <= pl_n; end
  end
  always @(posedge clk) begin
    fsync <= 1'b0;
    if (rst) begin fvalid <= 1'b0; scr_pend <= 1'b0; frame_pend <= 1'b0; wbuf <= 2'd0; newest <= 2'd0; frames <= 8'd0; vb <= 1'b0; end
    else begin
      if (anchor_pulse) vb <= 1'b1;
      if (scr_start) scr_pend <= 1'b0;
      if (frame_start) frame_pend <= 1'b0;
      if (frame_done) begin newest <= wbuf; frames <= frames + 8'd1; end
      if (RC_EN != 0) begin if (!go) fvalid <= 1'b0; else if (ce && samp_b) fvalid <= 1'b1; end      // so' publica quadros que COMECARAM com a conversao pronta (a reconversao do CHR pausa o tradutor no meio de um quadro)
      if (go && anchor_pulse && (RC_EN == 0 || fvalid)) begin frame_pend <= 1'b1; ctrl_l <= ctrl; mask_l <= mask; mir_l <= mir_mode; ppl_l <= ppl; jh_l <= jh; seg_l <= {seg_ovf, seg_n}; mver_l <= mver; bf_l <= bfound ? b_first : 8'd0; bb_l <= bback ? b_back : 8'd0; end   // anchor_pulse dura 1 clk (nao coincide com ce)
      if (ce && go) begin
        if (samp_a || samp_b) begin
          scr_pend <= 1'b1; scr_line <= samp_b ? 8'd0 : line[7:0] + 8'd1; scr_lm1 <= samp_b ? 8'hFF : line[7:0]; scr_h <= layoutH; scr_bgt <= ctrl[4]; scr_spt <= ctrl[3]; scr_big <= ctrl[5]; scr_tm <= {mask[4], mask[3]}; scr_clip <= {~mask[2], ~mask[1]}; scr_gray <= mask[0]; scr_emph <= mask[7:5];
          if (!samp_b && line[7:0] == 8'd7) stA <= {mask[0], mask[7:5]};                    // estado A = o da linha 8 (1a exibida)
          scr_isB <= (AB_EN != 0) && !samp_b && (line[7:0] >= 8'd8) && (line <= 9'd238) && ({mask[0], mask[7:5]} != stA);   // linha 'B' (cinza/enfase diferente da linha 8)
          if (ppl)          begin scr_x <= {pc_v[8], v[4:0], fx}; scr_y <= {1'b0, v[9:5], v[14:12]}; scr_pg <= pc_v[7:0]; end
          else if (layoutH) begin scr_x <= {1'b0, v[4:0], fx}; scr_y <= {ypg, v[9:5], v[14:12]}; end
          else              begin scr_x <= {v[10], v[4:0], fx}; scr_y <= {1'b0, v[9:5], v[14:12]}; end
          if (samp_b) begin wbuf <= pick(wbuf, newest, lock_v, lock_i, lock2_v, lock2_i); fsync <= 1'b1; vb <= 1'b0; end
          if (CK_EN != 0) begin
            scr_seg <= samp_b | chg_pend | ck_chg | (ctrl[4] != l_bgt) | (ctrl[3] != l_spt) | (ctrl[5] != l_big);
            scr_early <= samp_a && early && (chg_pend | ck_chg) && (ctrl[4] == l_bgt) && (ctrl[3] == l_spt) && (ctrl[5] == l_big);   // so' troca de banco: o trecho comeca 1 linha antes
            l_bgt <= ctrl[4]; l_spt <= ctrl[3]; l_big <= ctrl[5]; chg_pend <= 1'b0; early <= 1'b0;
          end
        end
      end
      if (CK_EN != 0 && ck_chg && !(ce && go && (samp_a || samp_b))) chg_pend <= 1'b1;
      if (CK_EN != 0 && ce && go && samp_c && (chg_pend || ck_chg)) early <= 1'b1;
      // 2a AMOSTRA DA ROLAGEM (ponto 128 da linha L): $2006 (v trocado) ou $2005 (X fino, vale na hora) escritos depois do ponto 322 da linha L-1 valem para a maioria dos pixels da
      // linha L (antes iam para L+1: truque do $2006 e o piso da tela-titulo do SMB3).  v: Y do proprio v (o incremento de Y so' vem no ponto 256), coluna = v - 18 tiles.
      // FONTE: NESdev PPU_scrolling (escritas no meio da linha; X fino imediato; v copiado de t na 2a escrita de $2006).
      if (RS_EN != 0 && ev_v6) rs_v <= 1'b1;
      if (RS_EN != 0 && ev_x5) rs_x <= 1'b1;
      if (ce && go && (samp_a || samp_b)) begin rs_v <= 1'b0; rs_x <= 1'b0; end
      else if (ce && go && samp_c && (rs_v || rs_x)) begin
        rs_v <= 1'b0; rs_x <= 1'b0; rs_pend <= 1'b1;
        if (rs_v) begin
          if (ppl)          begin scr_x <= {pc_r[8], cxa[4:0], fx}; scr_y <= {1'b0, v[9:5], v[14:12]}; scr_pg <= pc_r[7:0]; end
          else if (layoutH) begin scr_x <= {1'b0, cxa[4:0], fx}; scr_y <= {ypg, v[9:5], v[14:12]}; end
          else              begin scr_x <= {cxa[5], cxa[4:0], fx}; scr_y <= {1'b0, v[9:5], v[14:12]}; end
        end
        else scr_x[2:0] <= fx;
      end
      if (rs_ack) rs_pend <= 1'b0;
    end
  end

  // ---- motor ----
  localparam [5:0]
    IDLE = 0, REQ0 = 1, REQ1 = 2, SC0 = 3, SC1 = 4, SC2 = 37, SC3 = 38, SC4 = 39, SC5 = 40, SG0 = 41, SG1 = 42, SGN = 43, SC6 = 62,
    FR0 = 5, OR0 = 6, OR1 = 7, OR2 = 8, OC0 = 9, OC1 = 10, OC2 = 11, OC3 = 12, OCN = 13,
    HD0 = 14, HD1 = 15, HD2 = 16, HDN = 17, HT0 = 18, HT1 = 19, HTN = 20,
    CG0 = 21, CG1 = 22, CG2 = 23, CG3 = 24, CGN = 25, CO0 = 26, CO1 = 27, CO2 = 28, CO3 = 29, CON = 30,
    HR0 = 31, HR1 = 32, HRN = 33, PUB = 34, SN0 = 35, SN1 = 36, LN0 = 44, LN1 = 45, LN2 = 46, LN3 = 47, PL0 = 48, PL1 = 49, PL2 = 50, PL3 = 51, PL4 = 52, PLN = 53,
    LB1 = 54, LB2 = 55, LB3 = 56, PL5 = 57, PL6 = 58, PL7 = 59, PL8 = 60, CGW = 63, COW = 61;
  reg [5:0]  st;
  reg [1:0]  rs;                             // sub-sequenciador do pedido (antes estados REQ0/REQ1 + registrador do estado de retorno): 1 = sobe rq no proximo clk, 2 = espera ack.  Mesmos clocks de antes.
  reg [127:0] hx;                            // HX_EN: bit X8 de cada objeto do SNES (1 = escondido pela lateral: X = -256, fora da tela)
  reg        bytew;                          // 1 = o pedido em curso e' escrita de BYTE (so' a tabela de base de caracteres)
  assign rq_w = ~bytew;
  reg [8:0]  cnt;
  reg [5:0]  pal_sh [0:31];
  reg [7:0]  oam_q;
  reg [23:0] fb;                              // base do buffer de escrita (FB0 + wbuf*$8000); FB0 e' alinhado em $8000, entao a soma e' um OR (sem somador)
  reg [6:0]  oi; reg [14:0] oa;               // oa: deslocamento do objeto no buffer (calculado no LN0, usado no OC0)                              // objeto do SNES em escrita / sprite NES
  reg [1:0]  k; reg [7:0] s_y, s_t, s_a, s_x;
  reg [2:0]  eo;                              // emissao
  reg [4:0]  pi; reg [2:0] hn;
  wire [3:0] hw = (pi[3:0] == 4'd1) ? 4'd15 : (pi[3:0] == 4'd15) ? 4'd1 : pi[3:0];   // (pv5) ordem de escrita do cabecalho
  wire big = ctrl_l[5];
  assign scr_start  = (st == SC0) && !rs_only;
  assign frame_start = (st == FR0);
  assign frame_done = (st == PUB);
  wire [8:0] vofs_h = scr_y + 9'd7 - {1'b0, scr_line};
  wire [7:0] vofs_v = scr_y[7:0] + 8'd7 - scr_line;
  wire [15:0] vofs_c = scr_h ? {7'd0, vofs_h} : {8'd0, vofs_v};
  reg  [15:0] vofs; always @(posedge clk) vofs <= vofs_c;   // registrado (timing): usado no SC1, >= 3 clk depois do SC0; scr_* so' mudam no ce
  wire        hide  = (s_y >= 8'hEF);
  // LIMITE DE 8 SPRITES POR LINHA (SL_EN; FONTE: NESdev PPU_sprite_evaluation: em cada linha so' os 8 primeiros sprites em ordem de indice sao desenhados).  Antes de emitir o
  // sprite i (ordem 0..63 = prioridade do NES) as linhas dele sao contadas em cl[] (contador por linha; o bit 4 e' a paridade do quadro: entrada de outro quadro = 0, sem
  // limpeza).  Linha com 8 ja' contados = linha perdida.  O SNES so' esconde objeto inteiro: cada metade de 8 linhas (objeto do SNES) some se perdeu 4 ou mais linhas.
  reg  [4:0]  cl [0:255];
  reg [3:0] lr; reg [8:0] ln_r; reg [3:0] dt, db; reg sptl;
  wire        hide_t = hide | (SL_EN != 0 && dt >= 4'd4);
  wire        hide_b = hide | (SL_EN != 0 && db >= 4'd4);
  wire [7:0]  yv    = hide_t ? 8'hF0 : (s_y - 8'd7);
  // tabela de padroes dos sprites POR LINHA: o jogo troca $2000 bit 3 no meio do quadro (DuckTales: HUD com a tabela 1, jogo com a tabela 0; o sprite 0 atravessa a troca).  O SNES troca
  // a base dos nomes de objeto ($2101) por linha (HDMA canal 4, bytes SC3), exatamente como o NES busca os sprites de cada linha com o $2000 vigente (FONTE: NESdev PPU_OAM / PPUCTRL);
  // o bit de nome do objeto so' e' usado nos sprites 8x16 (tile[0] escolhe a tabela).
  // bit 0 (nome): 8x16 = tabela pelo bit 0 do tile; 8x8 = tabela dos sprites ($2000 bit 3) na 1a linha do sprite (2026-11-11: antes 0 e a tabela vinha do OBJSEL
  // escrito POR LINHA por HDMA -> riscos nos sprites no console).  Com isto o player mantem o OBJSEL FIXO ($0A: nome 0 = tabela 0 em $4000, nome 1 = tabela 1 em $6000).
  wire [7:0]  sattr = {s_a[7], s_a[6], (s_a[5] ? 2'b01 : 2'b10), obt, s_a[1:0], big ? s_t[0] : sptl};   // bit 3: paleta +4 (linha B)
  wire [7:0]  sattrb = {sattr[7:4], obb, sattr[2:0]};
  wire [7:0]  ttop  = big ? ({s_t[7:1], 1'b0} + (s_a[7] ? 8'd1 : 8'd0)) : s_t;
  wire [7:0]  tbot  = {s_t[7:1], 1'b0} + (s_a[7] ? 8'd0 : 8'd1);
  reg  [5:0]  pal_q;
  // DUAS PALETAS (r6, tons de cinza/enfase POR LINHA): A = estado ($2001 bits 0 e 7:5) da 1a linha exibida (linha 8: tm_first/w_first), em +$1320/+$1340;
  // B = estado do fim do quadro (mask_l), em +$1360/+$1380.  O player usa A no BG1/OBJ 0-3 e B no BG2/OBJ 4-7 nas linhas cujo estado (TM bit 5, TMW bits 7:5) e' o do fim.
  // Tons de cinza da paleta A: indice & $30 (FONTE: NESdev PPUMASK).  ENFASE e a paleta B (faixa de cinza/enfase) sao convertidas pelo PLAYER a partir dos indices crus
  // (+$1360 fundo, +$1380 sprites; estados A/B na palavra 11 do cabecalho): o core so' grava os indices (economia de area; a mesma tabela no player).
  wire [5:0]  cidx  = stA[3] ? {pal_q[5:4], 4'b0000} : pal_q;
  wire [15:0] pal_c = aQ[15:0];   // leitura da paleta pela porta A da BRAM auxiliar ($200 + indice)

  always @(posedge clk) begin
    rs_ack <= (st == SC0) && rs_only && (rs == 2'd0); blm_set <= 1'b0; aW <= 1'b0;
    if (rst) begin st <= IDLE; rs <= 2'd0; rq <= 1'b0; bytew <= 1'b0; nu_o <= 1'b0; nu_t <= 1'b0; nu_w <= 1'b0; hf_o <= 1'b0; hf_t <= 1'b0; hf_w <= 1'b0; end
    else if (rs == 2'd1) begin rq <= 1'b1; rs <= 2'd2; end
    else if (rs == 2'd2) begin if (ack) begin rq <= 1'b0; bytew <= 1'b0; rs <= 2'd0; end end
    else case (st)
      IDLE: if (go) begin
        if (scr_pend) begin rs_only <= 1'b0; st <= SC0; end
        else if (rs_pend) begin rs_only <= 1'b1; st <= SC0; end
        else if (frame_pend) st <= FR0;
      end
      // ---- rolagem de uma linha: 2 palavras ----
      SC0: begin rq_a <= (FB0 | bofs(wbuf)) | 24'h1400 | {14'd0, scr_line, 2'b00}; rq_d <= {7'd0, scr_x};  st <= SC1; rs <= 2'd1; end
      SC1: begin rq_a <= {rq_a[23:4], rq_a[3:1] + 3'd1, rq_a[0]}; rq_d <= vofs;  st <= rs_only ? IDLE : SC2; rs <= 2'd1; end
      // tabela de base de caracteres do BG por linha (1 byte, HDMA modo 0 em $210B): 0 = tabela de padroes 0 em VRAM $0000, 1 = tabela 1 em $2000
      SC2: begin rq_a <= (FB0 | bofs(wbuf)) | {8'd0, 8'h18, scr_line}; rq_d <= {8'd0, 3'b000, scr_bgt, 3'b000, scr_bgt}; bytew <= 1'b1;  st <= SC3; rs <= 2'd1; end   // BG1 e BG2 (linhas B de cinza/enfase) com a mesma tabela
      // OBJSEL ($2101) por linha (HDMA canal 4): $0A = base $4000 (tabela de sprites 0 do NES), $0B = base $6000 (tabela 1); intervalo 1: o bit de nome do objeto 8x16 escolhe a outra tabela
      SC3: begin rq_a <= (FB0 | bofs(wbuf)) | {8'd0, 8'h19, scr_lm1}; rq_d <= {8'd0, 7'b0000101, (scr_spt & ~scr_big)}; bytew <= 1'b1; 
        if (scr_line >= 8'd8 && scr_line <= 8'd232) begin if (!hf_o) begin o_first <= {7'b0000101, (scr_spt & ~scr_big)}; hf_o <= 1'b1; end else if ({7'b0000101, (scr_spt & ~scr_big)} != o_first) nu_o <= 1'b1; end st <= SC4; rs <= 2'd1; end   // o SNES busca os sprites da linha N+1 no fim da linha N, com o $2101 vigente: o valor da linha N+1 do NES vai no indice N
      // TM ($212C) por linha (HDMA canal 3): bit 0 = BG ligado, bit 4 = sprites ligados no $2001 desta linha (o jogo desliga o BG no meio do quadro para o HUD so' de sprites: Wizards & Warriors,
      // Battletoads); antes o TM do quadro inteiro vinha do $2001 do fim da area visivel e o fundo sumia.  FONTE: NESdev PPUMASK.
      SC4: begin rq_a <= (FB0 | bofs(wbuf)) | {8'd0, 8'h1A, scr_line}; rq_d <= {8'd0, 2'b00, scr_gray, scr_tm[1], 2'b00, scr_tm[0] & scr_isB, scr_tm[0] & ~scr_isB}; bytew <= 1'b1;  blm_set <= 1'b1;
        if (scr_line == 8'd0) begin bfound <= 1'b0; bback <= 1'b0; b_first <= 8'd0; b_back <= 8'd0; end
        else if (scr_isB && !bfound) begin bfound <= 1'b1; b_first <= scr_line; end
        else if (!scr_isB && bfound && !bback) begin bback <= 1'b1; b_back <= scr_line; end   // bit 5 (ignorado pelo $212C): tons de cinza desta linha
        if (scr_line >= 8'd8 && scr_line <= 8'd232) begin if (!hf_t) begin tm_first <= {2'b00, scr_gray, scr_tm[1], 2'b00, scr_tm[0] & scr_isB, scr_tm[0] & ~scr_isB}; hf_t <= 1'b1; end else if ({2'b00, scr_gray, scr_tm[1], 2'b00, scr_tm[0] & scr_isB, scr_tm[0] & ~scr_isB} != tm_first) nu_t <= 1'b1; end st <= SC5; rs <= 2'd1; end
      // TMW ($212E) por linha (HDMA canal 5): bit 0 = BG, bit 4 = sprites escondidos na janela 1 (colunas 0-7) quando o $2001 desliga a coluna da esquerda (bits 1 e 2 = 0).  FONTE: NESdev PPUMASK.
      SC5: begin rq_a <= (FB0 | bofs(wbuf)) | {8'd0, 8'h1B, scr_line}; rq_d <= {8'd0, scr_emph, scr_clip[1], 2'b00, scr_clip[0] & scr_isB, scr_clip[0] & ~scr_isB}; bytew <= 1'b1;  sg_rw <= scr_early; sg_line <= scr_early ? scr_line - 8'd1 : scr_line; sg_big <= scr_big; sg_spt <= scr_spt; sg_bgt <= scr_bgt;
        if (scr_line >= 8'd8 && scr_line <= 8'd232) begin if (!hf_w) begin w_first <= {scr_emph, scr_clip[1], 2'b00, scr_clip[0] & scr_isB, scr_clip[0] & ~scr_isB}; hf_w <= 1'b1; end else if ({scr_emph, scr_clip[1], 2'b00, scr_clip[0] & scr_isB, scr_clip[0] & ~scr_isB} != w_first) nu_w <= 1'b1; end st <= ppl ? SC6 : (CK_EN != 0 && scr_seg) ? SG0 : IDLE; rs <= 2'd1; end   // TMW bits 7:5 (ignorados pelo $212E): enfase de cor desta linha
      // (m5c) $2107 da linha (HDMA canal 4 do player, modo 0): +$1E00 + linha
      SC6: begin rq_a <= (FB0 | bofs(wbuf)) | {8'd0, 8'h1E, scr_line}; rq_d <= {8'd0, scr_pg}; bytew <= 1'b1;  st <= (CK_EN != 0 && scr_seg) ? SG0 : IDLE; rs <= 2'd1; end
      // ---- CK_EN: trecho novo (5 palavras) ----
      SG0: begin                                                                                     // sg_rw = 1: trecho antecipado (2a amostra): se ja' ha' trecho nessa linha, regrava o mesmo indice
        if (sg_line == 8'd0 && !sg_rw) begin seg_n <= 4'd0; seg_ovf <= 1'b0; end
        if (sg_line != 8'd0 && seg_n[3] && !(sg_rw && last_sl == sg_line)) begin seg_ovf <= 1'b1; st <= IDLE; end   // mais de 8 trechos: o ultimo se estende (o player ve' o estouro)
        else begin
          rq_a <= (FB0 | bofs(wbuf)) | 24'h001C00 | {17'd0, ((sg_line == 8'd0) ? 3'd0 : (sg_rw && last_sl == sg_line) ? seg_n[2:0] - 3'd1 : seg_n[2:0]), 4'd0};
          rq_d <= {5'd0, sg_big, sg_spt, sg_bgt, sg_line}; pi <= 5'd0;  st <= SG1; rs <= 2'd1;
        end
      end
      SG1: begin
        rq_a <= {rq_a[23:4], rq_a[3:1] + 3'd1, rq_a[0]};
        case (pi[1:0]) 2'd0: rq_d <= ck_sb[15:0]; 2'd1: rq_d <= ck_sb[31:16]; 2'd2: rq_d <= ck_sb[47:32]; default: rq_d <= ck_sb[63:48]; endcase
         st <= SGN; rs <= 2'd1;
      end
      SGN: begin if (pi[1:0] == 2'd3) begin if (!(sg_rw && last_sl == sg_line)) seg_n <= ((sg_line == 8'd0) ? 4'd0 : seg_n) + 4'd1; last_sl <= sg_line; st <= IDLE; end else begin pi <= pi + 5'd1; st <= SG1; end end
      // ---- fim de quadro: OAM ----
      FR0: begin cnt <= 9'd0; fpar <= ~fpar; st <= SN0; end
      // snapshot do OAM (256 B) e da paleta (32 x 6 bits) para sombras: o jogo muda ambos logo apos o fim da area visivel (NMI)
      SN0: begin oam_a <= cnt[7:0]; pal_a <= cnt[4:0]; if (cnt >= 9'd2 && cnt <= 9'd257) begin aA <= {2'b11, cnt[7:0] - 8'd2}; aD <= {10'd0, oam_d}; aW <= 1'b1; end if (cnt >= 9'd1 && cnt <= 9'd32) pal_sh[cnt[4:0] - 5'd1] <= pal_d; cnt <= cnt + 9'd1; if (cnt == 9'd257) st <= SN1; end
      SN1: begin fb <= FB0 | bofs(wbuf); oi <= 7'd0; k <= 2'd0; st <= OR0; end
      OR0: begin aA <= {2'b11, oi[5:0], k}; st <= OR1; end
      OR1: st <= OR2;
      OR2: begin
        case (k) 2'd0: s_y <= aQ[7:0]; 2'd1: s_t <= aQ[7:0]; 2'd2: s_a <= aQ[7:0]; default: s_x <= aQ[7:0]; endcase
        if (k == 2'd3) begin k <= 2'd0; eo <= 3'd0; st <= LN0; end else begin k <= k + 2'd1; st <= OR0; end
      end
      // contagem das linhas do sprite (limite de 8 por linha): 3 clk por linha
      LN0: begin sptl <= o_first[0]; oa <= 15'h1100 + (big ? {6'd0, oi[5:0], 3'b000} : {7'd0, oi[5:0], 2'b00}); lr <= 4'd0; dt <= 4'd0; db <= 4'd0; obt <= 1'b0; obb <= 1'b0; aA <= {2'b00, s_y + 8'd1}; st <= (AB_EN != 0 && !hide) ? LB1 : (SL_EN != 0 && !hide) ? LN1 : OC0; end
      LB1: begin aA <= {2'b00, s_y + 8'd9}; st <= LB2; end                                    // linha B do topo e da metade de baixo (paleta +4)
      LB2: begin obt <= aQ[5]; st <= LB3; end
      LB3: begin obb <= aQ[5]; st <= (SL_EN != 0) ? LN1 : OC0; end
      LN1: begin ln_r <= {1'b0, s_y} + 9'd1 + {5'd0, lr}; aA <= {2'b00, s_y + 8'd1 + {4'd0, lr}}; st <= LN2; end
      LN2: st <= LN3;                                                                          // leitura da contagem (porta A)
      LN3: begin
        if (lr == 4'd0) sptl <= aQ[6];                                                        // tabela dos sprites na 1a linha do sprite (8x8: vira o bit de nome da OAM)
        if (ln_r < 9'd240) begin
          if (aQ[4] == fpar && aQ[3]) begin if (lr[3]) db <= db + 4'd1; else dt <= dt + 4'd1; end
          else begin aD <= {11'd0, aQ[6:5], fpar, ((aQ[4] == fpar) ? aQ[3:0] : 4'd0) + 4'd1}; aW <= 1'b1; end   // mantem a tabela (bit 6) e a marca de linha B (bit 5)
        end
        if (lr == (big ? 4'd15 : 4'd7)) st <= OC0; else begin lr <= lr + 4'd1; st <= LN1; end
      end
      // emite 1 objeto (8x8) ou 2 (8x16): palavras {y,x} e {atributo,tile}
      OC0: begin hx[big ? {oi[5:0], 1'b0} : {1'b0, oi[5:0]}] <= hide_t; rq_a <= {fb[23:15], oa}; rq_d <= {yv, (HX_EN != 0 && hide_t) ? 8'h00 : s_x};  st <= OC1; rs <= 2'd1; end
      OC1: begin rq_a <= {rq_a[23:4], rq_a[3:1] + 3'd1, rq_a[0]}; rq_d <= {sattr, ttop};  st <= big ? OC2 : OCN; rs <= 2'd1; end
      OC2: begin hx[{oi[5:0], 1'b1}] <= hide_b; rq_a <= {rq_a[23:4], rq_a[3:1] + 3'd1, rq_a[0]}; rq_d <= {hide_b ? 8'hF0 : (s_y + 8'd1), (HX_EN != 0 && hide_b) ? 8'h00 : s_x};  st <= OC3; rs <= 2'd1; end
      OC3: begin rq_a <= {rq_a[23:4], rq_a[3:1] + 3'd1, rq_a[0]}; rq_d <= {sattrb, tbot};  st <= OCN; rs <= 2'd1; end
      OCN: begin
        if (oi == 7'd63) begin oi <= 7'd64; st <= big ? HT0 : HD0; end
        else begin oi <= oi + 7'd1; st <= OR0; end
      end
      // objetos 64..127 escondidos (modo 8x8): y = $F0
      HD0: begin hx[oi] <= 1'b1; rq_a <= fb | {8'd0, 8'h12, oi[5:0], 2'b00}; rq_d <= {8'hF0, 8'h00};  st <= HD1; rs <= 2'd1; end
      HD1: begin rq_a <= {rq_a[23:4], rq_a[3:1] + 3'd1, rq_a[0]}; rq_d <= 16'h0000;  st <= HDN; rs <= 2'd1; end
      HDN: begin if (oi == 7'd127) st <= HT0; else begin oi <= oi + 7'd1; st <= HD0; end end
      // tabela alta (32 B = 16 palavras) em zero: x[8] = 0, tamanho pequeno
      HT0: begin hn <= 3'd0; pi <= 5'd0; st <= HT1; end
      HT1: begin rq_a <= fb | {8'd0, 8'h13, 2'b00, pi[4:0], 1'b0}; rq_d <= (HX_EN != 0) ? {1'b0, hx[{pi[3:0], 3'd7}], 1'b0, hx[{pi[3:0], 3'd6}], 1'b0, hx[{pi[3:0], 3'd5}], 1'b0, hx[{pi[3:0], 3'd4}], 1'b0, hx[{pi[3:0], 3'd3}], 1'b0, hx[{pi[3:0], 3'd2}], 1'b0, hx[{pi[3:0], 3'd1}], 1'b0, hx[{pi[3:0], 3'd0}]} : 16'h0000;  st <= HTN; rs <= 2'd1; end
      HTN: begin if (pi == 5'd15) begin pi <= 5'd0; st <= CG0; end else begin pi <= pi + 5'd1; st <= HT1; end end
      // paleta BG: 16 palavras; indice NES = (k==0) ? 0 : 4p+k
      CG0: begin pal_q <= pal_sh[(pi[1:0] == 2'b00) ? 5'd0 : {1'b0, pi[3:2], pi[1:0]}]; st <= CG1; end
      CG1: begin aA <= {2'b10, psel, cidx}; st <= CGW; end
      CGW: st <= CG2;
      CG2: begin rq_a <= fb | (24'h1320 | {19'd0, pi[3:0], 1'b0}); rq_d <= pal_c;  st <= (AB_EN != 0) ? CG3 : CGN; rs <= 2'd1; end
      CG3: begin rq_a <= fb | (24'h1360 | {19'd0, pi[3:0], 1'b0}); rq_d <= {10'd0, pal_q};  st <= CGN; rs <= 2'd1; end   // indice cru (player: enfase/paleta B)
      CGN: begin if (pi == 5'd15) begin pi <= 5'd0; st <= CO0; end else begin pi <= pi + 5'd1; st <= CG0; end end
      // paleta OBJ: 4 paletas x 4 cores; indice NES = (k==0) ? 0 : 16+4p+k
      CO0: begin pal_q <= pal_sh[(pi[1:0] == 2'b00) ? 5'd0 : {1'b1, pi[3:2], pi[1:0]}]; st <= CO1; end
      CO1: begin aA <= {2'b10, psel, cidx}; st <= COW; end
      COW: st <= CO2;
      CO2: begin rq_a <= fb | (24'h1340 | {19'd0, pi[3:0], 1'b0}); rq_d <= pal_c;  st <= (AB_EN != 0) ? CO3 : CON; rs <= 2'd1; end
      CO3: begin rq_a <= fb | (24'h1380 | {19'd0, pi[3:0], 1'b0}); rq_d <= {10'd0, pal_q};  st <= CON; rs <= 2'd1; end
      CON: begin if (pi == 5'd15) begin pi <= 5'd0; st <= PL0; end else begin pi <= pi + 5'd1; st <= CO0; end end
      // lista de trocas de paleta: +$1D00 + 8 j: {indice, linha}, cor nova, cor antiga (BGR555 do SNES, tons de cinza do quadro aplicados)
      // lista de trocas de paleta, CRUA (o player converte as cores): +$1D00 + 4 j: {indice, linha}, {antiga, nova} (indices do NES)
      PL0: if (PL_EN == 0 || pl_l[5] || pi[4:0] == pl_l[4:0]) begin pi <= 5'd0; st <= HR0; end
           else begin aA <= {5'b01001, pi[3:0], 1'b0}; st <= PL5; end
      PL5: begin aA <= aA + 10'd1; st <= PL6; end
      PL6: begin rq_a <= fb | (24'h1D00 | {17'd0, pi[3:0], 2'b00}); rq_d <= {3'd0, aQ[4:0], aQ[12:5]};  st <= PL7; rs <= 2'd1; end
      PL7: begin rq_a <= {rq_a[23:4], rq_a[3:1] + 3'd1, rq_a[0]}; rq_d <= {2'b00, aQ[11:6], 2'b00, aQ[5:0]};  st <= PLN; rs <= 2'd1; end
      PLN: begin pi <= pi + 5'd1; st <= PL0; end
      // cabecalho
      HR0: begin
        rq_a <= fb | {19'd0, hw, 1'b0};   // (pv5) palavra hw: o contador (1) e' a ULTIMA escrita (pi = 15); a 15 vai no lugar dela
        if (hw == 4'd11) rq_d <= {4'd0, mask_l[7:5], mask_l[0], 4'd0, stA[2:0], stA[3]};        // palavra 11: estados {enfase, cinza} B (fim do quadro) e A (linha 8)
        else if (hw == 4'd10) rq_d <= {bb_l, bf_l};                                         // palavra 10: faixa B (1a linha B, 1a linha que volta a A; 0 = nenhuma)
        else if (hw == 4'd9) rq_d <= {10'd0, pl_l};                                         // palavra 9: trocas de paleta na lista (+$1D00), bit 5 = estouro
        else if (hw == 4'd12) rq_d <= {mk_l[7:0], 6'b101001, psel};                                           // (pv5) palavra 12: marcas da tela 0 {faixas de linhas, faixas de colunas}; (pc) byte baixo = $A4 + paleta (o firmware salva a escolha)
        else if (hw == 4'd13) rq_d <= {mk_l[15:8], 8'h00};                                          // (pv5) palavra 13: marcas da tela 1
        else if (hw == 4'd14) rq_d <= {1'b1, 13'd0, ppl_l, mk_l[32]};                       // (m5c) bit 1 = PAGINAS POR LINHA (+$1E00; marcas das paginas 2/3 na palavra 15)
        else if (hw == 4'd15 && ppl_l) rq_d <= {mk_l[31:24], mk_l[23:16]};                  // (m5c) palavra 15: marcas da pagina 3 (byte alto) e da 2 (byte baixo)                              // (pv5) palavra 14: bit 15 = marcas validas, bit 0 = copiar o mapa inteiro
        else if (hw[3]) rq_d <= {8'h00, mver_l};                                                 // palavra 8: versao do mapa (copia em +$2000 deste buffer)
        else case (hw[2:0])
          3'd0: rq_d <= 16'h014E;
          3'd1: rq_d <= {8'd0, frames};
          3'd2: rq_d <= {mir_l, ctrl_l[4], ctrl_l[3], mask_l[4], mask_l[3], big, layoutH_l};
          3'd3: rq_d <= {mask_l, ctrl_l};
          3'd4: rq_d <= {5'd0, jh_l};          // tiles de CHR-RAM que ja' pertencem a este quadro (o player copia so' ate' aqui antes de exibi-lo)
          3'd5: rq_d <= {o_first, 5'd0, nu_w, nu_t, nu_o};   // uniformidade e valor da linha 8 do OBJSEL
          3'd6: rq_d <= {tm_first, w_first};                 // valor da linha 8 do TM e do TMW
          3'd7: rq_d <= (CK_EN != 0) ? {8'h00, seg_l[4], 3'b000, seg_l[3:0]} : 16'h0000;   // palavra 7: trechos de bancos de CHR (bit 7 = estouro; 0 = sem cache)
          default: ;
        endcase
         st <= HRN; rs <= 2'd1;
      end
      HRN: begin if (pi[3:0] == 4'd15) st <= PUB; else begin pi <= pi + 5'd1; st <= HR0; end end   // (pv5) palavras 0-14 (12-14: marcas do mapa)
      PUB: begin nu_o <= 1'b0; nu_t <= 1'b0; nu_w <= 1'b0; hf_o <= 1'b0; hf_t <= 1'b0; hf_w <= 1'b0; st <= IDLE; end
      default: st <= IDLE;
    endcase
  end
  assign mk_take = go && anchor_pulse && (RC_EN == 0 || fvalid);   // (pv5)
endmodule
