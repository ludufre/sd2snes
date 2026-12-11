// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
//
// nes_rbk.v -- familia "k1" de mappers com bancos por REGISTRADOR (PRG em janelas de 8 KB, CHR em 8 bancos de 1 KB pelo cache CK, espelhamento de 4 modos e um
// contador de IRQ de 16 bits): VRC2/VRC4 (21, 22, 23, 25), Jaleco SS88006 (18), Sunsoft FME-7 (69), Namco 175/340 (210), Bandai FCG/LZ93D50 (16, 159; sem a EEPROM).
// Escrito do zero.  FONTE: NESdev wiki (resumos em ref/web/nota_familia_k1.md): VRC2_and_VRC4, VRC_IRQ, INES_Mapper_018, Sunsoft_FME-7, INES_Mapper_210, INES_Mapper_016.
`timescale 1ns / 1ps
module nes_rbk #(parameter [14:0] MSK = 15'h1FFF) (   // MSK: mappers presentes neste core (bit 0 VRC2/4, 1 Jaleco 18, 2 FME-7, 3 Namco 210, 4 Bandai, 5 Taito X1, 6 Irem G-101, 7 Irem H3001, 8 Sunsoft-3, 9 Sunsoft-1, 10 Sunsoft-2, 11 VRC1, 12 Namco 163, 13 VRC6, 14 MMC2/MMC4)
  input             clk, input rst, input cpu_ce_i,
  input      [15:0] ab_i, input [7:0] dout_i, input we_i,
  input      [7:0]  map,                  // numero do mapper (iNES)
  input             m2_ce_i,                // todo ciclo de CPU, inclusive os parados por DMA de OAM/DMC (M2 continua no cartucho): contadores de IRQ por ciclo
  input      [1:0]  hmir,                 // espelhamento do cabecalho (2 V, 3 H): valor inicial (184, Namco 175 e os sem registrador de espelhamento)
  input      [5:0]  prg_mask,             // bancos de 8 KB - 1
  input      [7:0]  chr_mask,             // bancos de 1 KB - 1
  output reg [5:0]  pb0, output reg [5:0] pb1, output reg [5:0] pb2, output reg [5:0] pb3,   // bancos de 8 KB em $8000/$A000/$C000/$E000
  output     [63:0] chr_sb,
  output reg        chg,
  output reg [1:0]  mir,                  // 0 = tela A, 1 = tela B, 2 = vertical, 3 = horizontal (codificacao do mir_mode)
  output reg        ram_on,               // $6000-$7FFF e' PRG-RAM (FME-7: so' com o comando 8 em RAM e ligada)
  output            ee_on,                // Bandai com EEPROM: leitura de $6000-$7FFF devolve ee_do no bit 4
  output            ee_do,
  input             ee_pl_rst, input ee_pl_we, input [7:0] ee_pl_d,   // carga do save da EEPROM (player, CPU parada)
  output            ee_w, output [7:0] ee_wa, output [7:0] ee_wd,     // espelho da EEPROM na janela de PRG-RAM (save no cartao)
  output            ram_ok,               // a CPU pode usar a PRG-RAM no endereco atual (Taito X1: chaves por trecho)
  output            rd_on,                // leitura vinda do mapper ($4800-$5FFF do Namco 163)
  output     [7:0]  rd_d,
  output            irq,
  input      [1:0]  mm_lat,               // MMC2/MMC4: latches de exibicao (nes_ppu_mirror)
  output     [5:0]  xa                    // som extra do cartucho (VRC6: 0..61)
);
  // (r6, 2026-11-11) sem o estagio de 1 clk nas entradas: ele existia porque o ce combinacional atravessava a decodificacao; com o cpu_ce REGISTRADO no nes_sys o estado
  // do mapper atualiza no proprio ce (como o MMC1/MMC3 do nes_sys) e o modulo volta a ser logica lenta (so' muda no ce) para o ucf.extra.
  wire cpu_ce = cpu_ce_i, we = we_i, m2_ce = m2_ce_i; wire [15:0] ab = ab_i; wire [7:0] dout = dout_i;
  // decodificacao do mapper REGISTRADA (fixo no jogo; timing)
  reg b153, ob;   // (k1g) Bandai 153: LZ93D50 + WRAM; ob = banco externo de 256 KB (bit 0 de $8000-$8003). FONTE: https://www.nesdev.org/wiki/INES_Mapper_153
  reg vrc, jal, fme, nam, ban, tx, irm, ih3, s3, s1, s2, v1, n63, v6, mm; reg xinv;   // Konami VRC2/4, Jaleco SS88006, Sunsoft FME-7, Namco 175/340, Bandai, Taito X1-005/X1-017, Irem G-101, Irem H3001, Sunsoft-3/-1/-2, VRC1
  always @(posedge clk) begin
    vrc <= MSK[0] && ((map == 8'd21) || (map == 8'd22) || (map == 8'd23) || (map == 8'd25));
    jal <= MSK[1] && (map == 8'd18); fme <= MSK[2] && (map == 8'd69); nam <= MSK[3] && (map == 8'd210); ban <= MSK[4] && ((map == 8'd16) || (map == 8'd159) || (map == 8'd153)); b153 <= MSK[4] && (map == 8'd153);
    tx <= MSK[5] && ((map == 8'd80) || (map == 8'd82)); irm <= MSK[6] && (map == 8'd32);
    ih3 <= MSK[7] && (map == 8'd65); s3 <= MSK[8] && (map == 8'd67); s1 <= MSK[9] && (map == 8'd184); s2 <= MSK[10] && (map == 8'd89); v1 <= MSK[11] && (map == 8'd75); n63 <= MSK[12] && (map == 8'd19); v6 <= MSK[13] && ((map == 8'd24) || (map == 8'd26)); mm <= MSK[14] && ((map == 8'd9) || (map == 8'd10));
  end
  reg s3t, s3w; reg [4:0] v1c0, v1c1; reg vrc2a; always @(posedge clk) vrc2a <= (map == 8'd22);
  // ---- VRC: indice do registrador conforme a fiacao (os dois mapeamentos do mesmo mapper sao aceitos juntos) ----
  wire [1:0] vix = (map == 8'd21) ? {ab[2] | ab[7], ab[1] | ab[6]} : (map == 8'd22) ? {ab[0], ab[1]} :
                   (map == 8'd23) ? {ab[1] | ab[3], ab[0] | ab[2]} : {ab[0] | ab[2], ab[1] | ab[3]};
  wire [1:0] v6i = (map == 8'd26) ? {ab[0], ab[1]} : ab[1:0];   // VRC6: registrador 0..3 (26 = A0/A1 trocados)
  reg [4:0] mfd0, mfe0, mfd1, mfe1; reg [1:0] mlq;   // MMC2/MMC4
  reg [63:0] cbv;                           // 8 bancos de CHR de 1 KB (vetor plano: escritas por habilitacao, sem indice variavel -- o XST estourava a memoria com o vetor indexado)
  reg [5:0] p0, p1, p2; reg vmode;          // PRG: 3 bancos de 8 KB (Bandai: 16 KB em p0)
  reg [3:0] fcmd; reg [7:0] f8;             // FME-7: comando, banco de $6000
  reg [15:0] cnt, lat; reg cen, ien, ipend; reg [3:0] jsz; reg vA, vE, vM; reg [8:0] pre;
  integer i; reg tick;
  wire w = cpu_ce & we;
  reg [7:0] nqv; reg [6:0] c63a; reg c63i; reg [7:0] c63m [0:127];   // Namco 163: quadrantes, endereco e RAM interna de 128 bytes
  wire rd_c = cpu_ce & ~we;
  always @(posedge clk) if (w && n63 && ab[15:11] == 5'b01001) c63m[c63a] <= dout;
  wire [7:0] c63q = c63m[c63a];
  // Taito X1: RAM so' com a chave (FONTE: NESdev INES_Mapper_080/082). X1-017: leitura de RAM desligada = 0 (pull-down do ASIC).  X1-005: 128 B em $7F00 (espelho $7F80 nao modelado)
  reg xk7, xk8, xk9, xk80;
  reg x17; always @(posedge clk) x17 <= tx && (map == 8'd82);   // registrado como as outras decodificacoes do mapper (fixo no jogo; timing)
  wire x17r = ab_i[15:13] == 3'b011 && (ab_i[12:11] == 2'b00 || ab_i[12:11] == 2'b01 || ab_i[12:10] == 3'b100);
  wire x17ok = (ab_i[12:11] == 2'b00 && xk7) || (ab_i[12:11] == 2'b01 && xk8) || (ab_i[12:10] == 3'b100 && xk9);
  assign ram_ok = tx ? (x17 ? (x17r && x17ok) : (ab_i[15:8] == 8'h7F && xk80)) : ram_on;
  assign rd_on = (n63 && (ab_i[15:11] == 5'b01001 || ab_i[15:11] == 5'b01010 || ab_i[15:11] == 5'b01011)) || (x17 && x17r && !x17ok);
  assign rd_d = x17 ? 8'h00 : (ab_i[15:11] == 5'b01001) ? c63q : (ab_i[15:11] == 5'b01010) ? cnt[7:0] : {cen, cnt[14:8]};
  // ---- escritas nos bancos de CHR: habilitacao por banco (nibble baixo/alto) e valor ----
  wire [7:0] wl, wh; wire [63:0] wv;
  genvar q;
  generate for (q = 0; q < 8; q = q + 1) begin : gw
    wire [2:0] K = q;
    wire hv = w && ab[15] && vrc && ab[14:12] >= 3'd3 && ab[14:12] <= 3'd6 && {ab[13:12] - 2'd3, vix[1]} == K;      // VRC: nibble
    wire hj = w && ab[15] && jal && ab[14:12] >= 3'd2 && ab[14:12] <= 3'd5 && {ab[13:12] - 2'd2, ab[1]} == K;      // Jaleco: nibble
    wire hf = (w && fme && ab[15:13] == 3'b101 && !fcmd[3] && fcmd[2:0] == K) || (w && nam && ab[15] && !ab[14] && ab[13:11] == K) ||
              (w && (irm || ih3) && ab[15] && ab[14:12] == 3'b011 && ab[2:0] == K) || (w && n63 && ab[15:14] == 2'b10 && ab[13:11] == K) ||
              (w && ban && ((map == 8'd16 && ab[15:13] == 3'b011) || ab[15]) && !ab[3] && ab[2:0] == K) ||
              (w && tx && ab[15:4] == 12'h7EF && ab[3:0] >= 4'h2 && ab[3:0] <= 4'h5 && K[2] && (ab[1:0] - 2'd2) == K[1:0]);   // byte inteiro = dout
    wire ht = w && tx && ab[15:4] == 12'h7EF && ab[3:1] == 3'b000 && !K[2] && ab[0] == K[1];                        // Taito X1: 2 KB
    wire h3 = w && s3 && ab[15] && ab[11] && !ab[14] && ab[13:12] == K[2:1];                                       // Sunsoft-3: 2 KB
    wire h1 = w && s1 && ab[15:13] == 3'b011, h2 = w && s2 && ab[15];
    wire h6 = w && v6 && (ab[15:12] == 4'hD || ab[15:12] == 4'hE) && {ab[13], v6i} == K;                            // VRC6: CHR 1 KB, byte inteiro
    wire full = hf | ht | h3 | h1 | h2 | v1 | h6;
    assign wl[q] = full | (hv & !vix[0]) | (hj & !ab[0]);
    assign wh[q] = full | (hv & vix[0]) | (hj & ab[0]);
    assign wv[8*q +: 8] = v1 ? (K[2] ? {1'b0, v1c1, K[1:0]} : {1'b0, v1c0, K[1:0]}) :
                          h2 ? {1'b0, dout[7], dout[2:0], K} :
                          h1 ? (K[2] ? {3'd1, dout[5:4], K[1:0]} : {3'd0, dout[2:0], K[1:0]}) :
                          h3 ? {dout[6:0], K[0]} : ht ? {dout[7:1], K[0]} : (hf | h6) ? dout : {dout[3:0], dout[3:0]};
  end endgenerate
  always @(posedge clk) begin
    chg <= 1'b0;
    if (rst) begin
      cbv <= 64'd0; ob <= 1'b0;
      p0 <= 6'd0; p1 <= 6'd1; p2 <= 6'd0; mfd0 <= 5'd0; mfe0 <= 5'd0; mfd1 <= 5'd0; mfe1 <= 5'd0; mlq <= 2'b00; vmode <= 1'b0; xinv <= 1'b0; s3t <= 1'b0; s3w <= 1'b0; v1c0 <= 5'd0; v1c1 <= 5'd0; mir <= hmir; fcmd <= 4'd0; f8 <= 8'd0; ram_on <= tx | (MSK[14] && map == 8'd10);   // MMC4: PRG-RAM em $6000.  Taito X1: RAM sempre ligada (as chaves $A3/$CA/$69/$84 nao sao verificadas)
      cnt <= 16'd0; lat <= 16'd0; cen <= 1'b0; ien <= 1'b0; ipend <= 1'b0; jsz <= 4'd0; vA <= 1'b0; vE <= 1'b0; vM <= 1'b0; pre <= 9'd341; xk7 <= 1'b0; xk8 <= 1'b0; xk9 <= 1'b0; xk80 <= 1'b0; nqv <= 8'h44; c63a <= 7'd0; c63i <= 1'b0;
    end else begin
      // ---------------- escritas e IRQ: uma cadeia if/else por mapper (o mapper e' fixo; cada registrador vira um mux simples entre mappers -- antes o XST montava cadeias de prioridade enormes: mir 873 LUT, cnt ~1500) ----
      // ciclo com escrita num registrador de IRQ: o contador nao conta (a escrita carrega/reconhece; contar no mesmo ciclo re-marcava o IRQ: Jajamaru, mapper 18)
      tick = m2_ce && !(w && ((jal && ab[15:12] == 4'hF) || (ban && (ab[15] || map == 8'd16) && (ab[3:0] == 4'hA || ab[3:0] == 4'hB || ab[3:0] == 4'hC)) || (ih3 && ab[15:12] == 4'h9) || (s3 && ab[15] && (ab[14:12] == 3'b100 || ab[14:12] == 3'b101)) || (fme && ab[15:13] == 3'b101 && fcmd >= 4'hD) || (n63 && ab[15:12] == 4'h5)));
      if (vrc) begin
        if (w && ab[15] && vrc) begin
          case (ab[14:12])
            3'b000: p0 <= {1'b0, dout[4:0]};                                                    // $8000
            3'b001: if (vix == 2'd2 && map != 8'd22) begin ram_on <= dout[0]; vmode <= dout[1]; end    // $9002 (VRC4)
                    else if (vix == 2'd0) mir <= (map == 8'd22) ? (dout[0] ? 2'd3 : 2'd2) :
                         (dout[1:0] == 2'd0) ? 2'd2 : (dout[1:0] == 2'd1) ? 2'd3 : (dout[1:0] == 2'd2) ? 2'd0 : 2'd1;
            3'b010: p1 <= {1'b0, dout[4:0]};                                                    // $A000
            3'b111: case (vix)                                                                  // $F000-$F003: IRQ
                      2'd0: lat[3:0] <= dout[3:0];
                      2'd1: lat[7:4] <= dout[3:0];
                      2'd2: begin ipend <= 1'b0; vA <= dout[0]; vE <= dout[1]; vM <= dout[2]; pre <= 9'd341; if (dout[1]) cnt[7:0] <= lat[7:0]; end
                      default: begin ipend <= 1'b0; vE <= vA; end
                    endcase
            default: begin                                                                      // $B000-$E003: CHR (low/high)
              chg <= 1'b1;
            end
          endcase
        end
        if (tick) begin
            if (vrc && vE) begin
              if (vM || pre <= 9'd3) begin
                if (!vM) pre <= pre + 9'd338;           // 341 - 3
                if (cnt[7:0] == 8'hFF) begin cnt[7:0] <= lat[7:0]; ipend <= 1'b1; end else cnt[7:0] <= cnt[7:0] + 8'd1;
              end else pre <= pre - 9'd3;
            end
        end
      end
      else if (v6) begin                                                                       // Konami VRC6 (FONTE: NESdev VRC6)
        if (w && ab[15]) begin
          case (ab[14:12])
            3'b000: begin p0 <= {dout[3:0], 1'b0}; p1 <= {dout[3:0], 1'b1}; end                 // $8000: 16 KB
            3'b011: if (v6i == 2'd3) begin ram_on <= dout[7];                                    // $B003: espelhamento (modo de CHR 0) e PRG-RAM
                      mir <= (dout[3:2] == 2'd0) ? 2'd2 : (dout[3:2] == 2'd1) ? 2'd3 : (dout[3:2] == 2'd2) ? 2'd0 : 2'd1; end
            3'b100: p2 <= {1'b0, dout[4:0]};                                                     // $C000: 8 KB
            3'b101, 3'b110: chg <= 1'b1;                                                         // $D000-$E003: CHR
            3'b111: case (v6i)                                                                   // $F000-$F002: IRQ (o mesmo do VRC4)
                      2'd0: lat[7:0] <= dout;
                      2'd1: begin ipend <= 1'b0; vA <= dout[0]; vE <= dout[1]; vM <= dout[2]; pre <= 9'd341; if (dout[1]) cnt[7:0] <= lat[7:0]; end
                      2'd2: begin ipend <= 1'b0; vE <= vA; end
                      default: ;
                    endcase
            default: ;
          endcase
        end
        if (tick && vE) begin
          if (vM || pre <= 9'd3) begin
            if (!vM) pre <= pre + 9'd338;
            if (cnt[7:0] == 8'hFF) begin cnt[7:0] <= lat[7:0]; ipend <= 1'b1; end else cnt[7:0] <= cnt[7:0] + 8'd1;
          end else pre <= pre - 9'd3;
        end
      end
      else if (mm) begin                                                                       // MMC2 (9) / MMC4 (10) (FONTE: NESdev MMC2, MMC4)
        if (w && ab[15]) case (ab[14:12])
          3'b010: p0 <= {2'b00, dout[3:0]};                                                      // $A000: PRG (9: 8 KB; 10: 16 KB)
          3'b011: begin mfd0 <= dout[4:0]; chg <= 1'b1; end                                      // $B000-$E000: CHR 4 KB
          3'b100: begin mfe0 <= dout[4:0]; chg <= 1'b1; end
          3'b101: begin mfd1 <= dout[4:0]; chg <= 1'b1; end
          3'b110: begin mfe1 <= dout[4:0]; chg <= 1'b1; end
          3'b111: mir <= dout[0] ? 2'd3 : 2'd2;                                                  // $F000
          default: ;
        endcase
        mlq <= mm_lat; if (mm_lat != mlq) chg <= 1'b1;
      end
      else if (jal) begin
        if (w && ab[15] && jal) begin
          case ({ab[14:12], ab[1:0]})
            5'b000_00: p0[3:0] <= dout[3:0]; 5'b000_01: p0[5:4] <= dout[1:0];
            5'b000_10: p1[3:0] <= dout[3:0]; 5'b000_11: p1[5:4] <= dout[1:0];
            5'b001_00: p2[3:0] <= dout[3:0]; 5'b001_01: p2[5:4] <= dout[1:0];
            5'b001_10: ram_on <= dout[0];
            5'b110_00: lat[3:0] <= dout[3:0]; 5'b110_01: lat[7:4] <= dout[3:0]; 5'b110_10: lat[11:8] <= dout[3:0]; 5'b110_11: lat[15:12] <= dout[3:0];
            5'b111_00: begin cnt <= lat; ipend <= 1'b0; end
            5'b111_01: begin cen <= dout[0]; jsz <= dout[3:0]; ipend <= 1'b0; end
            5'b111_10: mir <= (dout[1:0] == 2'd0) ? 2'd3 : (dout[1:0] == 2'd1) ? 2'd2 : (dout[1:0] == 2'd2) ? 2'd0 : 2'd1;
            default: if (ab[14:12] >= 3'b010 && ab[14:12] <= 3'b101) begin
              chg <= 1'b1;
            end
          endcase
        end
        if (tick) begin
            if (jal && cen) begin
              if (jsz[3]) begin cnt[3:0] <= cnt[3:0] - 4'd1; if (cnt[3:0] == 4'd0) ipend <= 1'b1; end
              else if (jsz[2]) begin cnt[7:0] <= cnt[7:0] - 8'd1; if (cnt[7:0] == 8'd0) ipend <= 1'b1; end
              else if (jsz[1]) begin cnt[11:0] <= cnt[11:0] - 12'd1; if (cnt[11:0] == 12'd0) ipend <= 1'b1; end
              else begin cnt <= cnt - 16'd1; if (cnt == 16'd0) ipend <= 1'b1; end
            end
        end
      end
      else if (fme) begin
        if (w && fme && ab[15:13] == 3'b100) fcmd <= dout[3:0];
        if (w && fme && ab[15:13] == 3'b101) begin
          case (fcmd)
            4'h8: begin f8 <= dout; ram_on <= dout[6] & dout[7]; end
            4'h9: p0 <= dout[5:0]; 4'hA: p1 <= dout[5:0]; 4'hB: p2 <= dout[5:0];
            4'hC: mir <= (dout[1:0] == 2'd0) ? 2'd2 : (dout[1:0] == 2'd1) ? 2'd3 : (dout[1:0] == 2'd2) ? 2'd0 : 2'd1;
            4'hD: begin cen <= dout[7]; ien <= dout[0]; ipend <= 1'b0; end
            4'hE: cnt[7:0] <= dout; 4'hF: cnt[15:8] <= dout;
            default: chg <= 1'b1;
          endcase
        end
        if (tick) begin
            if (fme && cen) begin cnt <= cnt - 16'd1; if (cnt == 16'd0 && ien) ipend <= 1'b1; end
        end
      end
      else if (nam) begin
        if (w && nam && ab[15]) begin
          if (ab[14:13] != 2'b11 && !ab[14]) chg <= 1'b1;       // $8000-$BFFF
          else if (ab[14:11] == 4'b1000) ram_on <= dout[0];                                     // $C000 (175)
          else if (ab[14:11] == 4'b1100) begin p0 <= dout[5:0]; if (dout[7:6] != 2'd0) mir <= (dout[7:6] == 2'd0) ? 2'd0 : (dout[7:6] == 2'd1) ? 2'd2 : (dout[7:6] == 2'd2) ? 2'd1 : 2'd3; end
          else if (ab[14:11] == 4'b1101) p1 <= dout[5:0];
          else if (ab[14:11] == 4'b1110) p2 <= dout[5:0];
        end
      end
      else if (tx) begin
        if (w && tx && ab[15:4] == 12'h7EF) begin                                                // Taito X1: $7EF0-$7EFF
          case (ab[3:0])
            4'h0, 4'h1: chg <= 1'b1;   // 2 KB (bit 0 ignorado)
            4'h2, 4'h3, 4'h4, 4'h5: chg <= 1'b1;
            4'h6: begin mir <= dout[0] ? 2'd3 : 2'd2; if (map == 8'd82) begin xinv <= dout[1]; chg <= 1'b1; end end
            // PRG: X1-005 (80) em pares $7EFA/B, $7EFC/D, $7EFE/F; X1-017 (82) em sequencia $7EFA, $7EFB, $7EFC com o banco nos bits 5:2 (FONTE: NESdev INES_Mapper_080/082)
            4'hA: p0 <= (map == 8'd82) ? {2'b00, dout[5:2]} : dout[5:0];
            4'hB: if (map == 8'd82) p1 <= {2'b00, dout[5:2]}; else p0 <= dout[5:0];
            4'hC: if (map == 8'd82) p2 <= {2'b00, dout[5:2]}; else p1 <= dout[5:0];
            4'hD: if (map != 8'd82) p1 <= dout[5:0];
            4'hE, 4'hF: if (map != 8'd82) p2 <= dout[5:0];
            4'h7: if (map == 8'd82) xk7 <= (dout == 8'hCA); else mir <= dout[0] ? 2'd3 : 2'd2;   // 82: chave da RAM $6000-$67FF; 80: espelho de $7EF6
            4'h8: if (map == 8'd82) xk8 <= (dout == 8'h69); else xk80 <= (dout == 8'hA3);       // 82: $6800-$6FFF; 80: RAM interna $7F00-$7FFF
            4'h9: if (map == 8'd82) xk9 <= (dout == 8'h84); else xk80 <= (dout == 8'hA3);       // 82: $7000-$73FF; 80: espelho de $7EF8
            default: ;
          endcase
        end
      end
      else if (irm) begin
        if (w && irm && ab[15]) begin                                                             // Irem G-101
          case (ab[14:12])
            3'b000: p0 <= {1'b0, dout[4:0]};
            3'b001: begin mir <= dout[0] ? 2'd3 : 2'd2; vmode <= dout[1]; end
            3'b010: p1 <= {1'b0, dout[4:0]};
            3'b011: chg <= 1'b1;
            default: ;
          endcase
        end
      end
      else if (ih3) begin
        if (w && ih3 && ab[15]) begin                                                             // Irem H3001
          case (ab[14:12])
            3'b000: p0 <= dout[5:0];
            3'b001: case (ab[2:0])
                      3'd0: vmode <= dout[7];
                      3'd1: mir <= (dout[7:6] == 2'b00) ? 2'd2 : (dout[7:6] == 2'b10) ? 2'd3 : 2'd0;
                      3'd3: begin cen <= dout[7]; ipend <= 1'b0; end
                      3'd4: begin cnt <= lat; ipend <= 1'b0; end
                      3'd5: lat[15:8] <= dout;
                      3'd6: lat[7:0] <= dout;
                      default: ;
                    endcase
            3'b010: p1 <= dout[5:0];
            3'b011: chg <= 1'b1;
            default: ;
          endcase
        end
        if (tick) begin
            if (ih3 && cen && cnt != 16'd0) begin cnt <= cnt - 16'd1; if (cnt == 16'd1) ipend <= 1'b1; end      // para em 0
        end
      end
      else if (s3) begin
        if (w && s3 && ab[15]) begin                                                              // Sunsoft-3
          if (!ab[11]) ipend <= 1'b0;
          else case (ab[14:12])
            3'b000, 3'b001, 3'b010, 3'b011: chg <= 1'b1;
            3'b100: begin if (!s3t) cnt[15:8] <= dout; else cnt[7:0] <= dout; s3t <= ~s3t; end
            3'b101: begin cen <= dout[4]; s3t <= 1'b0; end
            3'b110: mir <= (dout[1:0] == 2'd0) ? 2'd2 : (dout[1:0] == 2'd1) ? 2'd3 : (dout[1:0] == 2'd2) ? 2'd0 : 2'd1;
            default: begin p0 <= {1'b0, dout[3:0], 1'b0}; end
          endcase
        end
        if (tick) begin
            if (s3 && cen) begin cnt <= cnt - 16'd1; if (cnt == 16'd0) begin s3w <= 1'b1; cen <= 1'b0; end end   // $0000 -> $FFFF: IRQ e para
            if (s3 && s3w) begin s3w <= 1'b0; ipend <= 1'b1; end                       // a linha de IRQ sobe no ciclo seguinte ao da volta (medido x emulador de referencia: Fantasy Zone II)
        end
      end
      else if (s1) begin
        if (w && s1 && ab[15:13] == 3'b011) begin                                                 // Sunsoft-1 ($6000-$7FFF)
          chg <= 1'b1;
        end
      end
      else if (s2) begin
        if (w && s2 && ab[15]) begin                                                              // Sunsoft-2 (mapper 89)
          p0 <= {1'b0, dout[6:4], 1'b0}; mir <= dout[3] ? 2'd1 : 2'd0; chg <= 1'b1;
        end
      end
      else if (v1) begin
        if (w && v1 && ab[15]) begin                                                              // VRC1
          case (ab[14:12])
            3'b000: p0 <= {2'b00, dout[3:0]};
            3'b001: begin mir <= dout[0] ? 2'd3 : 2'd2; v1c0[4] <= dout[1]; v1c1[4] <= dout[2]; chg <= 1'b1; end
            3'b010: p1 <= {2'b00, dout[3:0]};
            3'b100: p2 <= {2'b00, dout[3:0]};
            3'b110: begin v1c0[3:0] <= dout[3:0]; chg <= 1'b1; end
            3'b111: begin v1c1[3:0] <= dout[3:0]; chg <= 1'b1; end
            default: ;
          endcase
        end
      end
      else if (n63) begin                                                                       // Namco 163 (19)
        if (w && ab[15:14] == 2'b10) chg <= 1'b1;                                               // $8000-$BFFF: CHR 1 KB (valores >= $E0 como CHR-RAM interna: nao modelado)
        if (w && ab[15:13] == 3'b110) case (ab[12:11])
          2'd0: nqv[1:0] <= {dout < 8'hE0, dout[0]}; 2'd1: nqv[3:2] <= {dout < 8'hE0, dout[0]};
          2'd2: nqv[5:4] <= {dout < 8'hE0, dout[0]}; default: nqv[7:6] <= {dout < 8'hE0, dout[0]};
        endcase   // $C000-$D800: quadrante (>= $E0 CIRAM; senao CHR-ROM: nao modelado, vira a pagina do bit 0)
        if (w && ab[15:11] == 5'b11100) p0 <= dout[5:0];
        if (w && ab[15:11] == 5'b11101) p1 <= dout[5:0];
        if (w && ab[15:11] == 5'b11110) p2 <= dout[5:0];
        if (w && ab[15:11] == 5'b11111) begin c63a <= dout[6:0]; c63i <= dout[7]; end
        if (w && ab[15:11] == 5'b01001) begin c63a <= c63a + {6'd0, c63i}; end                // $4800: RAM interna (escrita no porto abaixo)
        if (rd_c && ab[15:11] == 5'b01001) c63a <= c63a + {6'd0, c63i};
        if (w && ab[15:11] == 5'b01010) begin cnt[7:0] <= dout; ipend <= 1'b0; end
        if (w && ab[15:11] == 5'b01011) begin cnt[14:8] <= dout[6:0]; cen <= dout[7]; ipend <= 1'b0; end
        ram_on <= 1'b1;
        mir <= (nqv[0] == nqv[2] && nqv[2] == nqv[4] && nqv[4] == nqv[6]) ? {1'b0, nqv[0]} : (nqv[0] == nqv[2] && nqv[4] == nqv[6]) ? 2'd3 : 2'd2;
        if (tick && cen && cnt[14:0] != 15'h7FFF) begin cnt[14:0] <= cnt[14:0] + 15'd1; if (cnt[14:0] == 15'h7FFE) ipend <= 1'b1; end   // sobe ate' $7FFF, IRQ e para
      end
      else if (ban) begin
        if (w && ban && ((map == 8'd16 && ab[15:13] == 3'b011) || ab[15])) begin                // FCG-1/2 em $6000, LZ93D50 em $8000 (mapper 16 sem submapper: os dois)
          if (b153 && ab[3:2] == 2'b00) ob <= dout[0];                                          // (k1g) 153: "Select 256 KiB outer PRG-ROM bank" (xxxx xxxP)
          case (ab[3:0])
            4'h8: p0 <= {1'b0, dout[3:0], 1'b0};
            4'h9: mir <= (dout[1:0] == 2'd0) ? 2'd2 : (dout[1:0] == 2'd1) ? 2'd3 : (dout[1:0] == 2'd2) ? 2'd0 : 2'd1;
            4'hA: begin cen <= dout[0]; ipend <= 1'b0; if (ab[15]) cnt <= lat; end
            4'hB: if (ab[15]) lat[7:0] <= dout; else cnt[7:0] <= dout;
            4'hC: if (ab[15]) lat[15:8] <= dout; else cnt[15:8] <= dout;
            4'hD: if (b153) ram_on <= dout[5];                                                   // (k1g) 153: "PRG-RAM Chip Enable (1=Enable)" ..E. ....
            4'hE, 4'hF: ;
            default: chg <= 1'b1;
          endcase
        end
        if (tick) begin
            if (ban && cen) begin if (cnt == 16'd0) ipend <= 1'b1; cnt <= cnt - 16'd1; end   // lote 4: "decreases on every M2 cycle. When it holds a value of zero, an IRQ is generated" FONTE: https://www.nesdev.org/wiki/INES_Mapper_016 (o contador nao para em 0: da' a volta para $FFFF)
        end
      end
      for (i = 0; i < 8; i = i + 1) begin if (wl[i]) cbv[8*i +: 4] <= wv[8*i +: 4]; if (wh[i]) cbv[8*i+4 +: 4] <= wv[8*i+4 +: 4]; end
    end
  end
  assign irq = ipend;
`ifdef RBDBG
  integer m2n = 0; reg ip_q = 1'b0;
  always @(posedge clk) begin
    if (m2_ce) m2n <= m2n + 1;
    ip_q <= ipend;
    if (w && ab[15] && (s3 || ih3)) $display("RBW m2=%0d %04X %02X cnt=%04X cen=%b", m2n, ab, dout, cnt, cen);
    if (ipend && !ip_q) $display("RBI m2=%0d", m2n);
  end
`endif
  // ---- EEPROM serial Bandai (16: 24C02; 159: X24C01) ----
  assign ee_on = ban & ~b153;   // (k1g) 153 nao tem EEPROM: $6000-$7FFF e' a WRAM
  generate if (MSK[4]) begin : g_ee
  reg c01_q; always @(posedge clk) c01_q <= (map == 8'd159);   // registrado: fixo no jogo (timing)
  nes_eep ee (.clk(clk), .rst(rst), .ce(m2_ce), .c01(c01_q), .wr(w && ban && ab[15] && ab[3:0] == 4'hD), .d(dout), .sda_o(ee_do), .pl_rst(ee_pl_rst), .pl_we(ee_pl_we), .pl_d(ee_pl_d), .ew(ee_w), .ewa(ee_wa), .ewd(ee_wd));
  end else begin : g_noee
    assign ee_do = 1'b1; assign ee_w = 1'b0; assign ee_wa = 8'd0; assign ee_wd = 8'd0;
  end endgenerate
  // ---- som do VRC6 ----
  generate if (MSK[13]) begin : g_v6s
    nes_vrc6snd v6s (.clk(clk), .rst(rst), .ce(m2_ce && v6), .wr(w && v6 && (ab[15:12] == 4'h9 || ab[15:12] == 4'hA || (ab[15:12] == 4'hB && v6i != 2'd3))),
                     .reg_g((ab[15:12] == 4'h9) ? 2'd0 : (ab[15:12] == 4'hA) ? 2'd1 : (ab[15:12] == 4'hB) ? 2'd2 : 2'd3), .reg_i(v6i), .d(dout), .out(xa));
  end else begin : g_nov6s
    assign xa = 6'd0;
  end endgenerate
  // ---- PRG resolvido (8 KB) ----
  always @(posedge clk) begin
    if (s1) begin pb0 <= 6'd0 & prg_mask; pb1 <= 6'd1 & prg_mask; pb2 <= 6'd2 & prg_mask; pb3 <= 6'd3 & prg_mask; end
    else if (mm) begin if (map == 8'd10) begin pb0 <= {p0[4:0], 1'b0} & prg_mask; pb1 <= {p0[4:0], 1'b1} & prg_mask; end else begin pb0 <= p0 & prg_mask; pb1 <= (prg_mask - 6'd2); end pb2 <= (prg_mask - 6'd1); pb3 <= prg_mask; end
    else if (v6) begin pb0 <= p0 & prg_mask; pb1 <= p1 & prg_mask; pb2 <= p2 & prg_mask; pb3 <= prg_mask; end
    else if (vrc || irm || ih3) begin pb0 <= (vmode ? (prg_mask - 6'd1) : p0) & prg_mask; pb1 <= p1 & prg_mask; pb2 <= (vmode ? p0 : (prg_mask - 6'd1)) & prg_mask; pb3 <= prg_mask; end
    else if (b153) begin pb0 <= {ob, p0[4:0]} & prg_mask; pb1 <= {ob, p0[4:1], 1'b1} & prg_mask; pb2 <= {ob, 5'b11110} & prg_mask; pb3 <= {ob, 5'b11111} & prg_mask; end   // (k1g) 153: $C000 = ultimo banco do bloco de 256 KB
    else if (ban || s3 || s2) begin pb0 <= p0 & prg_mask; pb1 <= (p0 | 6'd1) & prg_mask; pb2 <= (prg_mask - 6'd1); pb3 <= prg_mask; end
    else begin pb0 <= p0 & prg_mask; pb1 <= p1 & prg_mask; pb2 <= p2 & prg_mask; pb3 <= prg_mask; end
  end
  // ---- CHR: 8 bancos de 1 KB (VRC2a: banco >> 1) ----
  genvar g;
  generate for (g = 0; g < 8; g = g + 1) begin : gc
    wire [2:0] G = g;                         // (o XST nao aceita selecao de bit num genvar)
    wire [4:0] m4k = G[2] ? (mm_lat[1] ? mfe1 : mfd1) : (mm_lat[0] ? mfe0 : mfd0);
    assign chr_sb[8*g +: 8] = mm ? ({1'b0, m4k, G[1:0]} & chr_mask) : ((vrc2a ? {1'b0, cbv[8*g+1 +: 7]} : (xinv ? cbv[8*(g ^ 4) +: 8] : cbv[8*g +: 8])) & chr_mask);
  end endgenerate
endmodule
