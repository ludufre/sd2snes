// SPDX-License-Identifier: GPL-2.0-only
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
//
// nes_sys.v -- sistema minimo do NES em simulacao/sintese: m6502n + RAM de 2 KB + PRG (mapper 0/NROM) + espelho do PPU +
// OAM DMA + captura de escritas no APU/E-S + controle 1.  Esqueleto da Fase 1 (opcao A/B): sem APU de verdade, sem mappers,
// sem CHR.  Escrito do zero a partir da NESdev wiki (copias em ref/web/); cada regra com "FONTE:".
//
// Mapa de memoria da CPU.  FONTE: CPU_memory_map (ref/web/nes_CPU_memory_map.html):
//   $0000-$07FF RAM de 2 KB, espelhada ate $1FFF;  $2000-$2007 registradores do PPU, espelhados de 8 em 8 ate $3FFF;
//   $4000-$4017 APU e E/S;  $4018-$5FFF aberto (barramento aberto);  $6000-$7FFF nao ha' RAM no NROM;  $8000-$FFFF PRG.
//   PRG de 16 KB (PRG_AW=14) aparece duas vezes ($8000 e $C000); de 32 KB (PRG_AW=15) ocupa tudo.
//
// OAM DMA.  FONTE: DMA (ref/web/nes_DMA.html): "OAM DMA halts the CPU, performs an optional alignment cycle, and then gets and
//   puts 256 times, taking 513 or 514 cycles. It attempts to halt on the first CPU cycle after the $4014 write"; "DMA can only
//   halt on CPU read cycles."  Aqui: o halt acontece no primeiro ce em que o ciclo apresentado pela CPU e' de leitura; ha' um
//   ciclo de alinhamento se a contagem de ciclos de CPU nesse instante e' PAR (paridade MEDIDA contra um emulador de referencia: um halt no ciclo
//   861337 (impar) levou 513 ciclos; ver out/nes_fase0b.txt).  A CPU nao avanca durante o DMA (ce da CPU parado); o PPU e a contagem de ciclos seguem.
//
// Controle 1 ($4016).  FONTE: Standard_controller: escrita de bit0 = strobe; enquanto 1 recarrega o registrador de deslocamento;
//   cada leitura devolve o proximo botao (A, B, Select, Start, Up, Down, Left, Right) e depois 1.  Bits 7..5 = barramento aberto
//   (aqui: $40 fixo, como o hardware com cabo de controle).
//
// Barramento aberto: leituras de enderecos sem dispositivo devolvem o ultimo byte do barramento.
//   FONTE: Open_bus_behavior.
//
// Interface de captura (para o tradutor SNES e para os testbenches):
//   cap_we/cap_addr/cap_data/cap_cyc: toda escrita da CPU em $2000-$401F (cap_cyc = ciclos de CPU contados ATE esse ciclo inclusive)
//   ev_ppu_*: toda escrita no barramento do PPU feita por $2007
`timescale 1ns / 1ps

module nes_sys #(
  parameter MAPPER      = 0,              // 0 = NROM, 1 = MMC1 (SNROM/SUROM sem CHR-ROM)
  parameter CHR_RAM     = 0,
  parameter XLAT        = 1,              // 1 = inclui o tradutor NES -> SNES (nes_xlat)
  parameter DIAG        = 1,              // 0 = sem os registradores de diagnostico dg_pc/dg_nmi/dg_s0 (core de entrega; o HUD mostra zeros)
  parameter UX_EN       = 1,              // mapper 2 (UxROM) presente
  parameter AX_EN       = 1,              // mapper 7 (AxROM) presente
  parameter CH_EN       = 0,              // mappers de banco de CHR-ROM de 8 KB: 3 (CNROM), 66 (GxROM), 11 (Color Dreams), 34 (BNROM, so' PRG de 32 KB)
  parameter M1_EN       = 0,              // mapper 1 (MMC1) + PRG-RAM de 8 KB na PSRAM (WRAM_ADDR); bancos de PRG de 6 bits (ate' 1 MB de imagem)
  parameter [23:0] WRAM_ADDR = 24'h0CA000, // endereco ABSOLUTO da PSRAM da janela da PRG-RAM (ROM_BASE + 0xC2000)
  parameter CRAM_DUAL   = 0,              // so' teste: CHR-RAM com 2 portos de leitura (sem multiplexacao no tempo)
  parameter DISC        = 0,              // 1 = familia 'discreta': mapper (0 NROM, 2 UxROM) e tamanho do PRG vem de map_sel/prg_last em tempo de execucao; CHR-ROM ou CHR-RAM em BRAM por chr_ram_rt
  parameter EXT         = 0,              // 1 = PRG/CHR vem de nes_mem (portas ext_*) em vez das matrizes internas (simulacao)
  parameter WRAM        = 0,              // 8 KB de PRG-RAM em $6000-$7FFF
  parameter PRG_AW      = 14,
  parameter PRG_FILE    = "prg.hex",
  parameter MIRROR_VERT = 0,
  parameter APU_EN      = 1,              // 2 = APU multiplexado no tempo (nes_apu_mux, menor); 1 = APU paralelo (nes_apu); 0 = sem APU (economiza ~900 LUT; para fechar timing no teste de imagem; $4015 le' 0, sem som)
  parameter CLR_SKEW    = -6,
  parameter OVF_OFS     = -5,
  parameter S0_APPROX   = 2,
  parameter S0_LINE_OFS = 0,
  parameter S0_DOT_OFS  = -6,
  parameter VBL_SKEW    = -4,
  parameter RD_OFS      = 2,
  parameter INT_PIPE    = 1,
  parameter ILLEGAL     = 1,              // 0 = opcodes ilegais viram NOP (economiza ~330 LUT; quebra os poucos jogos que os usam)
  parameter CHR_SIM     = 0,
  parameter CHR_FILE    = "chr.hex",
  parameter CPU_SEL     = 0,              // 0 = m6502n (anterior), 1 = c6502 (nova, compacta)
  parameter LOCKSTEP    = 0,              // SO' SIMULACAO: as duas CPUs lado a lado com as mesmas entradas; compara ab/we/dout/sync a cada ciclo
  parameter M3V         = 1,              // familia MMC3: 1 = MMC3 + variantes; 0 = so' MMC3 (4) e TxSROM (118) [m3k/m3r]; 2 = so' as variantes Namco 108 (206/88/154/95/76) e Taito 33/48 [m3v]
  parameter RB_EN       = 0,              // familia k1 (nes_rbk; exige CK_EN): 0 = sem; senao MASCARA de 12 bits dos mappers presentes (ver nes_rbk MSK): k1a 'h801, k1b 'h196, k1c 'h668
  parameter M3_EN       = 0,              // mapper 4 (MMC3) e derivados: PRG de 8 KB (ate' 512 KB), CHR em janelas de 1 KB (exige CK_EN), IRQ pelo A12 deduzido do PPU sombra
  parameter M5_EN       = 0,
  parameter M5_MULT     = 1,              // MMC5: multiplicador $5205/$5206 (ver nes_mmc5.v)
  parameter FX_EN       = (RB_EN == 0),   // paleta no meio do quadro e cinza/enfase por linha (padrao dos cores atuais: desligados nas familias k1/k2)
  parameter AB_EN       = (M3V != 2),     // cinza/enfase por linha (a m3v desliga)              // 1 = mapper 5 (MMC5, Fase 1: nes_mmc5; exige CK_EN)
  parameter CK_EN       = 0               // 1 = cache de bancos de CHR (CHR-ROM inteiro convertido no boot; enderecos de CHR externos de 18 bits pelos bancos de 1 KB)
) (
  input      [1:0]  psel,                 // (pc) paleta escolhida (reg 2 da janela): 0 calculada, 1 TV, 2 RGB
  input      [5:0]  ck_n8k,           // CK_EN: tamanho do CHR-ROM em unidades de 8 KB (potencia de 2)
  input             clk,
  input             rst,
  input             ce_raw,           // 1 ciclo de CPU (de nes_ce, ou de um testbench); com EXT=1 pode ser retido (stall) ate' a memoria responder
  input      [7:0]  pad1,             // A B Select Start Up Down Left Right = bits 0..7
  input      [7:0]  pad2,             // controle 2 ($4017), mesma ordem
  output reg        cap_we,
  output reg [15:0] cap_addr,
  output reg [7:0]  cap_data,
  output reg [31:0] cap_cyc,
  output            ev_ppu_we,
  output     [13:0] ev_ppu_addr,
  output     [7:0]  ev_ppu_data,
  // escritor da PSRAM do tradutor (wr = pulso de 1 clk; ww 1 = palavra, 0 = byte)
  output            xw_wr,
  output     [23:0] xw_a,
  output     [15:0] xw_d,
  output            xw_w,
  input             xw_ready,
  output            xl_conv_done,
  output     [1:0]  xl_newest,
  output     [7:0]  xl_frames,
  input             ee_pl_rst, input ee_pl_we, input [7:0] ee_pl_d,   // carga do save da EEPROM Bandai (registradores 10/11 do top)
  input             mir_dyn,          // 1 = espelhamento vertical escolhido em tempo de execucao (registrador 9 do top; NROM)
  input             lock_v,
  input             lock2_v,
  input      [1:0]  lock2_i,
  input      [1:0]  lock_i,
  output signed [15:0] aud_sample,
  output     [15:0] aud_mix_u16,
  output reg [31:0] cyc,              // ciclos de CPU decorridos (inclui os do DMA)
  output     [8:0]  ppu_line,
  output     [8:0]  ppu_dot,
  output     [15:0] ppu_frame,
  output     [14:0] ppu_v,
  output     [14:0] ppu_t,
  output     [2:0]  ppu_x,
  output     [7:0]  ppu_ctrl,
  output     [7:0]  ppu_mask,
  output            anchor_pulse,
  // memoria externa (EXT=1)
  output     [19:0] ext_prg_a,
  output            ext_prg_en,       // 1 = o endereco de PRG e' de um acesso real (a_eff[15])
  input      [7:0]  ext_prg_d,
  input             ext_prg_ok,
  output     [17:0] ext_chr_a0,
  input      [7:0]  ext_chr_d0,
  input             ext_chr_ok0,
  output     [17:0] ext_chr_a1,
  input      [7:0]  ext_chr_d1,
  input             ext_chr_ok1,
  input      [5:0]  wr_seq,
  input      [5:0]  wr_done,
  input             jrn_pop,
  input             jrn_clr,
  input             map_clr,
  output            map_dirty,
  output     [7:0]  jrn_cnt,
  output     [7:0]  jrn_lo,
  output     [7:0]  jrn_hi,
  output    [10:0]  jrn_tl,
  input      [7:0]  map_sel,          // DISC=1: numero do mapper do cabecalho (iNES)
  input      [7:0]  chr_bank_eff,     // banco efetivo (mascarado pelo tamanho do CHR): uma mudanca reconverte o CHR (nes_xl_chr)
  output reg [7:0]  chr_bank,         // CH_EN: banco de CHR de 8 KB escolhido pelo jogo (o top mascara pelo tamanho do CHR)
  input      [5:0]  prg_last,         // DISC=1: (numero de bancos de 16 KB do PRG) - 1; potencia de 2 menos 1
  output            prg_inv,          // pulso para o nes_mem: descartar o byte de PRG em cache
  input             chr_ram_rt,       // DISC=1: 1 = o jogo usa CHR-RAM (cabecalho com 0 bancos de CHR)
  output reg [31:0] stall_cycles,
  output            stall_now,
  output            dbg_sync,
  output     [15:0] dbg_ab,
  // diagnostico (so' leitura; atualizados no ce da CPU; lidos pelo SNES nos registradores 4-6, 9-13 do top)
  output reg [15:0] dg_pc,            // endereco do ultimo opcode buscado (SYNC)
  output reg [7:0]  dg_nmi,           // NMIs atendidos (leituras do vetor $FFFA)
  output reg [7:0]  dg_s0,            // {acertou no quadro anterior, acertou neste, contagem de quadros com acerto [5:0]}
  output reg [7:0]  dg_p16,           // ultimos 8 bits lidos de $4016 (o mais recente no bit 0)
  output reg [7:0]  dg_p16n,          // leituras de $4016
  output reg [7:0]  dg_p02            // ultimo valor lido de $2002
);

  // ---- CPU ------------------------------------------------------------------------------------------------
  wire [15:0] ab; wire we, sync; wire [7:0] dout;
  reg  [7:0]  cpu_din;
  wire        ppu_nmi;
  reg         cpu_ce;
  wire        apu_irq;
  wire        m3_irq;                 // IRQ do MMC3 (M3_EN)
  wire        ev_nt_same;             // escrita de nametable com o mesmo valor
  wire        ev_v6, ev_x5;           // 2a escrita de $2006 / 1a de $2005 (2a amostra da rolagem)
  wire        rb_irq;                 // IRQ da familia k1 (RB_EN)
  wire        m5_irq;                 // IRQ de linha do MMC5 (M5_EN)
  wire [5:0]  m5_b0, m5_b1, m5_b2, m5_b3; wire [63:0] m5_sa, m5_sb; wire m5_ex_cpu, m5_ex_we, m5_rdon; wire [7:0] m5_rdd, m5_ex_q, m5_ntmap, m5_fill_t;
  wire [1:0]  m5_fill_c, m5_exmode; wire s0_obj;
  wire [15:0] apu_m16; wire signed [15:0] apu_s16; wire [5:0] rb_xa; wire [1:0] mm_lat;   // mm_lat: latches do MMC2/MMC4 (espelho do PPU)
  // som extra do cartucho (VRC6, RB_EN bit 13): somado ao APU com saturacao (escala: volume 15 de um pulso do VRC6 ~ um pulso do APU no volume 15, ~650/65535 por passo)
  generate if (RB_EN[13]) begin : g_xa
    wire [16:0] xm = {1'b0, apu_m16} + rb_xa * 17'd650;
    wire signed [16:0] xs = {apu_s16[15], apu_s16} + $signed({1'b0, rb_xa * 16'd325});
    assign aud_mix_u16 = xm[16] ? 16'hFFFF : xm[15:0];
    assign aud_sample = (xs > 17'sd32767) ? 16'sd32767 : xs[15:0];
  end else begin : g_noxa
    assign aud_mix_u16 = apu_m16; assign aud_sample = apu_s16;
  end endgenerate
  wire [5:0]  rb_b0, rb_b1, rb_b2, rb_b3; wire [63:0] rb_sb; wire rb_chg, rb_ram, rb_ramok, rb_ee, rb_eed, rb_rdon, rb_ew; wire [7:0] rb_ewa, rb_ewd; wire [7:0] rb_rdd; wire [1:0] rb_mir;
  wire [2:0]  a12_slot; wire a12_none;  // PPU sombra: 1a vaga de sprite em $1000 (MMC3, 8x16)
  // ---- stall do console quando a memoria externa ainda nao entregou o dado ------------------------------------
  // O console inteiro (CPU, PPU, DMA) usa o mesmo ce; se a CPU precisa de um byte de PRG ou de um byte de CHR por $2007 que ainda nao chegou, o ce
  // fica pendente (ce_pend) ate' o dado chegar: o tempo "perdido" e' contado em stall_cycles (clk de 96 MHz).  Um ce_raw que chega com outro pendente e' perdido
  // (o console fica mais lento durante o stall; HIPOTESE: aceitavel se raro).
  wire        stall_cond;
  reg         ce_pend;
  reg         stall_r;                       // decisao registrada (1 clk): o ce so' e' bloqueado depois que o estado da memoria estabilizou; ver ucf.extra
  always @(posedge clk) stall_r <= EXT && stall_cond;
  assign stall_now = stall_r;
  wire        run_ok;                         // tradutor pronto (conversao do CHR do boot concluida)
  // Espacamento minimo entre dois ce (so' EXT): depois de um stall o ce atrasado pode ser seguido por um ce_raw quase imediato; o endereco novo de PRG/CHR ainda nao foi
  // servido pela memoria (>= 11 clk) e stall_r so' reflete a mudanca 2 clk depois => leitura de dado VELHO (achado pelo verificador de PRG do tb_full, ciclo 380326).
  // Com GAP_MIN clk de intervalo o stall ja' esta' valido quando o ce chega.  O tempo e' so' perdido (nao ha' efeito logico: o console conta ce).
  localparam GAP_MIN = 24;
  reg  [4:0]  gap;
  wire        gap_busy = EXT && (gap != 5'd0);
  wire        blk = stall_now | gap_busy;
  // ce REGISTRADO (timing, 2026-11-11): ce_n e' a decisao (antes o proprio ce, combinacional de ce_raw/ce_pend/gap/stall_r/run_ok); o ce que habilita CPU/PPU/APU/mapper e' o
  // flip-flop ce_r, 1 clk depois -> o caminho ate' os ~2000 pinos CE sai de um registrador (grupo rapido do ucf.extra).  O console inteiro anda 1 clk mais tarde; nada logico muda.
  // DIVIDA DE PULSOS (2026-11-11): um ce_raw que chegava com outro ja' pendente durante a espera de memoria era PERDIDO -> o console andava ~6% mais devagar (stall medido
  // em todos os jogos; ~56,5 quadros/s, musica ~6% grave, o player repetia 1 quadro a cada ~16).  Agora o pulso perdido vira divida (owed) e e' pago fora da espera,
  // respeitando o GAP_MIN: a ordem dos ciclos de CPU/PPU/APU nao muda (todos andam no mesmo ce), so' o espacamento; a media volta a ser a do NES.
  reg  [11:0] owed; initial owed = 12'd0;   // 12 bits: a janela do DMA do SNES (~10% do quadro) para a CPU por milhares de pulsos
  wire        ce_have = ce_raw | ce_pend;
  wire        ce_n = (ce_have | (owed != 12'd0)) & ~blk & run_ok;
  (* max_fanout = "64" *) reg ce_r; initial ce_r = 1'b0;   // replicado pela sintese (fanout de ~2000 pinos CE)
  always @(posedge clk) ce_r <= ~rst & ce_n;
  wire        ce = ce_r;
  always @(posedge clk) begin
    if (rst) begin ce_pend <= 1'b0; stall_cycles <= 32'd0; gap <= 5'd0; owed <= 12'd0; end
    else begin
      ce_pend <= (ce_raw | ce_pend) & blk;
      if (run_ok && ce_raw && ce_pend && blk) begin if (owed != 12'hFFF) owed <= owed + 12'd1; end   // pulso que se perderia: divida
      else if (ce_n && !ce_have) owed <= owed - 12'd1;                                             // ce extra pago pela divida
      if ((ce_raw | ce_pend) & stall_now) stall_cycles <= stall_cycles + 32'd1;
      if (ce_n) gap <= GAP_MIN[4:0]; else if (gap != 5'd0) gap <= gap - 5'd1;
    end
  end
  generate if (CPU_SEL == 0) begin : g_cpu0
    m6502n #(.BCD(0), .INT_PIPE(INT_PIPE), .ILLEGAL(ILLEGAL)) cpu (.clk(clk), .rst(rst), .ce(cpu_ce), .nmi(ppu_nmi), .irq(apu_irq | m3_irq | rb_irq | m5_irq),
                           .din(cpu_din), .ab(ab), .we(we), .dout(dout), .sync(sync));
  end else begin : g_cpu1
    c6502 #(.BCD(0), .INT_PIPE(INT_PIPE), .ILLEGAL(ILLEGAL), .DEC_LATE(1)) cpu (.clk(clk), .rst(rst), .ce(cpu_ce), .nmi(ppu_nmi), .irq(apu_irq | m3_irq | rb_irq | m5_irq),
                           .din(cpu_din), .ab(ab), .we(we), .dout(dout), .sync(sync));
  end endgenerate
`ifdef VERILATOR
  // LOCKSTEP (so' simulacao): a outra CPU recebe exatamente as mesmas entradas (ce, din, nmi, irq); compara o ciclo apresentado depois de cada ce
  generate if (LOCKSTEP != 0) begin : g_lock
    wire [15:0] ab2; wire we2, sync2; wire [7:0] dout2;
    if (CPU_SEL == 0) begin : g_l1
      c6502 #(.BCD(0), .INT_PIPE(INT_PIPE), .ILLEGAL(ILLEGAL), .DEC_LATE(1)) cpu2 (.clk(clk), .rst(rst), .ce(cpu_ce), .nmi(ppu_nmi), .irq(apu_irq | m3_irq | rb_irq | m5_irq), .din(cpu_din), .ab(ab2), .we(we2), .dout(dout2), .sync(sync2));
    end else begin : g_l0
      m6502n #(.BCD(0), .INT_PIPE(INT_PIPE), .ILLEGAL(ILLEGAL)) cpu2 (.clk(clk), .rst(rst), .ce(cpu_ce), .nmi(ppu_nmi), .irq(apu_irq | m3_irq | rb_irq | m5_irq), .din(cpu_din), .ab(ab2), .we(we2), .dout(dout2), .sync(sync2));
    end
    reg ce_d; integer nerr; initial nerr = 0;
    always @(posedge clk) begin
      ce_d <= cpu_ce;
      if (!rst && ce_d && (ab2 !== ab || we2 !== we || sync2 !== sync || (we && dout2 !== dout))) begin
        nerr = nerr + 1;
        if (nerr <= 20) $display("# LOCKSTEP DIFERENCA cyc=%0d: principal ab=%04X we=%b dout=%02X sync=%b | outra ab=%04X we=%b dout=%02X sync=%b", cyc, ab, we, dout, sync, ab2, we2, dout2, sync2);
      end
    end
    final $display("# LOCKSTEP RESUMO: %0d ciclos diferentes", nerr);
  end endgenerate
`endif
  assign dbg_sync = sync & cpu_ce;
  assign dbg_ab = ab;

  // ---- OAM DMA --------------------------------------------------------------------------------------------
  localparam [2:0] D_IDLE = 3'd0, D_ALIGN = 3'd1, D_RUN = 3'd2, D_DMC = 3'd3;
  reg [2:0]  dstate;
  reg [1:0]  dcnt;                    // ciclos do DMA do DMC (4: halt, dummy, alinhamento, leitura).  FONTE: APU_DMC "DMC DMA halts the CPU for 1-4 cycles"
  wire       dmc_req;
  wire [7:0] apu_status;
  wire [15:0] dmc_addr;
  reg        dmc_ack; reg [7:0] dmc_data;
  // dmc_req (d_pend do DMC) so' muda nos passos do motor do APU, que terminam >= 17 clk antes do ce seguinte: caminho ate' o ce coberto pelo TS_nes_e2s (grupo nes_eng, 150 ns)
  wire       dmc_start = (dstate == D_IDLE) & dmc_req & ~we & ~dmc_ack;
  reg        dpend;
  reg [7:0]  dpage;
  reg [8:0]  didx;                   // 0..511: par = get, impar = put
  reg [7:0]  dbyte;
  wire       dma_busy = (dstate != D_IDLE);
  wire       dma_start = (dstate == D_IDLE) & dpend & ~we & ~dmc_start;     // halt no primeiro ciclo de leitura
  wire [15:0] a_eff = (dstate == D_RUN) ? {dpage, didx[8:1]} : (dstate == D_DMC) ? dmc_addr : ab;
  // cpu_ce REGISTRADO junto com o ce (timing): as entradas (dstate, dpend, we, dmc_ack, ab) so' mudam no ce e o dmc_req termina >= 17 clk antes -> mesmo valor, saindo de um FF
  always @(posedge clk) cpu_ce <= ~rst & ce_n & (dstate == D_IDLE) & ~dma_start & ~dmc_start;
  // leitura de controle neste ciclo (CPU normal, CPU parada pelo DMC repetindo a leitura, ou busca do DMC com A4-A0 do DMC e A15-A5 da CPU)
  wire       rep_rd = ~we & (dmc_start | ((dstate == D_DMC) & (dcnt != 2'd2)));
  wire [4:0] j_lo = ((dstate == D_DMC) & (dcnt == 2'd2)) ? dmc_addr[4:0] : ab[4:0];
  wire       j_any = (ab[15:5] == 11'h200) & (((dstate == D_IDLE) & ~dma_start & ~dmc_start & ~we) | rep_rd | ((dstate == D_DMC) & (dcnt == 2'd2)));
  wire       j1_rd = j_any & (j_lo == 5'h16), j2_rd = j_any & (j_lo == 5'h17);
  reg        j1_q, j2_q;

  // ---- memorias (leitura sincrona; o endereco muda so' em ce e o testbench/shell espera >= 3 clk) ------------
  reg [7:0] ram [0:2047];
  localparam PRG_DEPTH = EXT ? 1 : (1 << PRG_AW);   // com EXT=1 a imagem vem da PSRAM: sem matriz interna (uma matriz de 1 MB trava o XST)
  reg [7:0] prg [0:PRG_DEPTH-1];
  reg [7:0] ram_q, prg_q_i, wram_q;
  wire [7:0] prg_q = EXT ? ext_prg_d : prg_q_i;
  reg [7:0] wram [0:8191];
  integer ri;
  initial begin
    if (!EXT) $readmemh(PRG_FILE, prg);
    for (ri = 0; ri < 2048; ri = ri + 1) ram[ri] = 8'h00;     // so' simulacao: o hardware real liga com RAM indefinida (FONTE: CPU_power_up_state)
  end
  // ---- mapper 1 (MMC1).  FONTE: NESdev MMC1 (ref/web/nes_MMC1.html): porta serial de 5 bits em $8000-$FFFF; bit 7 = reset (SR=0x10, controle |= 0x0C);
  //      na 5a escrita o registrador e' escolhido por A14:A13 ($8000 controle, $A000 CHR0, $C000 CHR1, $E000 PRG); "ignores every write after the first on
  //      consecutive cycles" (RMW); controle: bits 1:0 espelhamento (0/1 uma tela, 2 vertical, 3 horizontal), 3:2 modo PRG (0/1 32 KB; 2 primeiro 16 KB fixo
  //      em $8000; 3 ultimo 16 KB fixo em $C000), bit 4 modo CHR.  PRG bank: bits 3:0 (SUROM: bit 4 do CHR0 escolhe 256 KB).  Aqui so' PRG ate' 256 KB e CHR-RAM.
  reg [4:0] mm_sh, mm_ctrl, mm_chr0, mm_chr1, mm_prg; reg [2:0] mm_n; reg prev_wr;
  // ---- mapper 2 (UxROM).  FONTE: NESdev UxROM (ref/web/nes_UxROM.html): registrador de banco em $8000-$FFFF (4 bits bastam ate' 256 KB); $8000-$BFFF = banco
  //      selecionado de 16 KB, $C000-$FFFF = ultimo banco, fixo.  NROM (mapper 0) com 16 KB repete o mesmo banco em $C000 (plast = 0).
  // ---- mapper 7 (AxROM).  FONTE: NESdev AxROM: registrador em $8000-$FFFF; bits 2:0 = banco de 32 KB em $8000-$FFFF, bit 4 = pagina de nametable da tela unica (0/1).
  // ---- mapper 1 (MMC1).  FONTE: NESdev MMC1 (acima): modos de PRG 0/1 = 32 KB (bit 0 do banco ignorado), 2 = primeiro banco fixo em $8000 e $C000 comutavel, 3 = $8000 comutavel e
  //      ultimo banco fixo em $C000; SUROM: PRG > 256 KB, o bit 4 do registrador de CHR0 escolhe a metade de 256 KB; bit 4 do registrador de PRG = PRG-RAM desligada (MMC1B).
  localparam PB = 4;                  // bancos de 16 KB ate' 256 KB; o SUROM (512 KB) soma o bit 4 do CHR0 como A18 (prg_phys20)
  wire [7:0] msel  = DISC ? map_sel : {4'd0, MAPPER[3:0]};
  wire [PB-1:0] plast = DISC ? prg_last[PB-1:0] : ((1 << (PRG_AW - 14)) - 1);
  wire [5:0] plast6 = plast;
  wire       is_ux = (UX_EN != 0) && (msel == 8'd2);
  wire       is_ax = (AX_EN != 0) && (msel == 8'd7);
  wire       is_m1 = (M1_EN != 0) && (msel == 8'd1);
  reg is_118; always @(posedge clk) is_118 <= (msel == 8'd118);
  reg is_m3; always @(posedge clk) is_m3 <= (M3_EN != 0) && ((M3V != 2 && (msel == 8'd4 || msel == 8'd118)) || (M3V != 0 && (msel == 8'd206 || msel == 8'd88 || msel == 8'd154 || msel == 8'd95 || msel == 8'd76 || msel == 8'd33 || msel == 8'd48)));   // registrado: o mapper e' fixo no jogo (timing: decodificacao com fanout alto no caminho do PRG)
  reg is_rb; always @(posedge clk) is_rb <= (RB_EN != 0) && (msel == 8'd21 || msel == 8'd22 || msel == 8'd23 || msel == 8'd25 || msel == 8'd18 || msel == 8'd69 || msel == 8'd210 || msel == 8'd16 || msel == 8'd159 || msel == 8'd80 || msel == 8'd82 || msel == 8'd32 || msel == 8'd65 || msel == 8'd67 || msel == 8'd184 || msel == 8'd89 || msel == 8'd75 || msel == 8'd19 || (RB_EN[13] && (msel == 8'd24 || msel == 8'd26)) || (RB_EN[14] && (msel == 8'd9 || msel == 8'd10)));   // registrado: o mapper e' fixo no jogo (timing: decodificacao com fanout alto no caminho do PRG)
  reg is_m5; always @(posedge clk) is_m5 <= (M5_EN != 0) && (msel == 8'd5);   // registrado (mapper fixo no jogo)
  reg [2:0] m3_var; always @(posedge clk) m3_var <= (M3V == 0) ? 3'd0 : (msel == 8'd206) ? 3'd1 : (msel == 8'd88) ? 3'd2 : (msel == 8'd154) ? 3'd3 : (msel == 8'd95) ? 3'd4 : (msel == 8'd76) ? 3'd5 : (msel == 8'd33) ? 3'd6 : (msel == 8'd48) ? 3'd7 : 3'd0;   // registrado: o mapper e' fixo no jogo (timing: decodificacao com fanout alto no caminho do PRG)
  wire       is_cn = (CH_EN != 0) && (msel == 8'd3);
  wire       is_gx = (CH_EN != 0) && (msel == 8'd66);
  wire       is_cd = (CH_EN != 0) && (msel == 8'd11);
  wire       is_bn = (CH_EN != 0) && (msel == 8'd34);
  wire       is_70 = (CH_EN != 0) && (msel == 8'd70);
  wire       is_152 = (CH_EN != 0) && (msel == 8'd152);
  wire       is_87 = (CH_EN != 0) && (msel == 8'd87);
  wire       is_140 = (CH_EN != 0) && (msel == 8'd140);
  // Jaleco JF-17 (72) / JF-19 (92): latches pelo flanco de subida dos bits 7 (PRG) e 6 (CHR); 86: registrador em $6000 (e espelho em $E000); 180: banco em $C000, $8000 fixo no 1o;
  // 185: CNROM com protecao (heuristica do NESdev: CHR desligado nas 2 primeiras leituras de $2007).  FONTE: NESdev INES_Mapper_072/092/086/180/185
  wire       is_72 = (CH_EN != 0) && (msel == 8'd72), is_92 = (CH_EN != 0) && (msel == 8'd92), is_86 = (CH_EN != 0) && (msel == 8'd86);
  wire       is_180 = (UX_EN != 0) && (msel == 8'd180), is_93 = (UX_EN != 0) && (msel == 8'd93), is_185 = (CH_EN != 0) && (msel == 8'd185);
  reg        jl_p, jl_c; reg [1:0] c185;
  wire       is_32 = is_ax | is_gx | is_cd | is_bn | is_140 | is_86;          // PRG em bancos de 32 KB (ax_bank)
  wire       is_16 = is_ux | is_70 | is_152 | is_72 | is_93;
  wire       is_16h = is_92 | is_180;                                  // PRG: banco de 16 KB em $C000, primeiro fixo em $8000                           // PRG: banco de 16 KB em $8000, ultimo fixo em $C000 (ux_bank)
  reg  [3:0] ux_bank;
  reg  [2:0] ax_bank; reg ax_scr;
  // bancos de 16 KB de $8000 e de $C000 JA' RESOLVIDOS em registradores (mudam so' quando o jogo escreve no mapper): o endereco de PRG fica  a_eff[14] ? bank_hi : bank_lo
  // para qualquer mapper (um novo mapper so' muda esta resolucao, fora do caminho critico CPU -> PSRAM)
  reg  [PB-1:0] bank_lo, bank_hi;
  always @(posedge clk) begin
    if (is_m1) begin
      case (mm_ctrl[3:2])
        2'd0, 2'd1: begin bank_lo <= {mm_prg[3:1], 1'b0} & plast; bank_hi <= {mm_prg[3:1], 1'b1} & plast; end
        2'd2:       begin bank_lo <= 4'b0000 & plast;           bank_hi <= mm_prg[3:0] & plast; end
        default:    begin bank_lo <= mm_prg[3:0] & plast;       bank_hi <= 4'b1111 & plast; end
      endcase
    end else if (is_32) begin bank_lo <= {ax_bank, 1'b0} & plast; bank_hi <= {ax_bank, 1'b1} & plast;
    end else if (is_16) begin bank_lo <= ux_bank & plast; bank_hi <= plast;
    end else if (is_16h) begin bank_lo <= {PB{1'b0}}; bank_hi <= ux_bank & plast;
    end else begin bank_lo <= {PB{1'b0}}; bank_hi <= plast; end
  end
  // PRG-RAM em PSRAM ($6000-$7FFF)
  wire wram_en = (is_m1 && !mm_prg[4]) || is_m3 || (is_rb && rb_ramok);   // MMC5 fase 1 (so' o CV3): SEM PRG-RAM (bancada: 0 escritas em $6000-$7FFF; cabecalho sem PRG-RAM)      // MMC3: PRG-RAM sempre ligada (como os emuladores: $A001 ignorado no mapper 4, FONTE NESdev MMC3)
  wire sel_wx  = wram_en && (a_eff[15:13] == 3'b011);
  wire [PB+13:0] prg_phys = {a_eff[14] ? bank_hi : bank_lo, a_eff[13:0]};
  // PRG-RAM (M1): janela da imagem em 0xC0000 + $2000..$3FFF (banco 48 de 16 KB), acima de qualquer PRG de 256 KB + CHR
    wire [5:0] rb_bank = (a_eff[14:13] == 2'd0) ? rb_b0 : (a_eff[14:13] == 2'd1) ? rb_b1 : (a_eff[14:13] == 2'd2) ? rb_b2 : rb_b3;
  wire [5:0] m3_b0, m3_b1, m3_b2, m3_b3; wire [63:0] m3_sb; wire m3_chg, m3_mirh, m3_ram_en, m3_ram_wp, m3_1s, m3_pg;
  wire [5:0] m3_bank = (a_eff[14:13] == 2'd0) ? m3_b0 : (a_eff[14:13] == 2'd1) ? m3_b1 : (a_eff[14:13] == 2'd2) ? m3_b2 : m3_b3;
  wire [5:0] m5_bank = (a_eff[14:13] == 2'd0) ? m5_b0 : (a_eff[14:13] == 2'd1) ? m5_b1 : (a_eff[14:13] == 2'd2) ? m5_b2 : m5_b3;
  wire [19:0] prg_phys20 = ((M1_EN != 0 || M3_EN != 0 || RB_EN != 0 || M5_EN != 0) && sel_wx) ? {6'd48, a_eff[13:0]} : is_m5 ? {1'b0, m5_bank, a_eff[12:0]} : is_m3 ? {1'b0, m3_bank, a_eff[12:0]} : is_rb ? {1'b0, rb_bank, a_eff[12:0]} : {1'b0, is_m1 & prg_last[4] & mm_chr0[4], prg_phys};   // SUROM (MMC1, 512 KB): bit 4 do CHR0 = PRG A18 (FONTE: NESdev MMC1, SUROM)
  assign ext_prg_a = prg_phys20;
  assign ext_prg_en = a_eff[15] | (sel_wx & ~we);
  // 118/95: quadrantes -> modo (0/1 tela unica, 2 V, 3 H). Padrao [b,b,a,a] invertido (pagina 1 em cima) vira H comum: nao visto nos jogos (aproximacao registrada)
  wire [3:0] m3_ntq;
  wire [1:0] m3_ntm = (m3_ntq == 4'h0) ? 2'd0 : (m3_ntq == 4'hF) ? 2'd1 : (m3_ntq[0] == m3_ntq[1] && m3_ntq[2] == m3_ntq[3]) ? 2'd3 : (m3_ntq[0] == m3_ntq[2] && m3_ntq[1] == m3_ntq[3]) ? 2'd2 : 2'd3;
  // MMC5 (PROTOTIPO m5b, 02/12/2026): o mapa do SNES tem 2 telas.  Arranjo horizontal (quadrantes 0=1, 2=3, 0!=2: $50 = A em cima, B embaixo) -> mir 3 (32x64,
  // telas = quadrantes 0 e 2); o resto -> mir 2 (telas = quadrantes 0 e 1).  O m5 de entrega cortou o horizontal achando que o CV3 nao o usava, mas o CV3 grava
  // $5105 = $50 por tabela ($A16E,Y = 44 44 44 50; Y = $07EE & 3) nas areas de rolagem vertical (a escada do bloco 1-02): com o corte, $50 virava A|A.
  wire [1:0] m5_mir = (m5_ntmap[1:0] == m5_ntmap[3:2] && m5_ntmap[5:4] == m5_ntmap[7:6] && m5_ntmap[1:0] != m5_ntmap[5:4]) ? 2'd3 : 2'd2;
  wire [1:0] mir_mode = is_m5 ? m5_mir : is_rb ? rb_mir : (is_m3 && !is_118 && (m3_var == 3'd0 || m3_var >= 3'd6)) ? {1'b1, m3_mirh} : (is_m3 && m3_var == 3'd3 && m3_1s) ? {1'b0, m3_pg} :
                       (is_m3 && (m3_var == 3'd4 || is_118)) ? m3_ntm : is_m1 ? mm_ctrl[1:0] : (is_ax | is_152) ? {1'b0, ax_scr} : ((MIRROR_VERT | mir_dyn) ? 2'd2 : 2'd3);
  // escrita na PRG-RAM: 1 byte pelo escritor da PSRAM do tradutor (mesma fila de escrita do nes_mem); a leitura espera a escrita terminar (wx_busy: wr_seq/wr_done) e o byte em cache e' descartado
  reg wx_req, wx_busy; reg [12:0] wx_off; reg [7:0] wx_d; reg [5:0] wx_need;
  wire xl_wr_w, xl_w_w; wire [23:0] xl_a_w; wire [15:0] xl_d_w;
  wire wx_go = (M1_EN != 0 || M3_EN != 0 || RB_EN != 0 || M5_EN != 0) && wx_req && !xl_wr_w && xw_ready;
  wire wx_fall = wx_busy && !wx_req && ((wr_done - wx_need) < 6'd32);
  assign prg_inv = wx_go | wx_fall;
  always @(posedge clk) begin
    if (rst) begin wx_req <= 1'b0; wx_busy <= 1'b0; wx_off <= 13'd0; wx_d <= 8'd0; wx_need <= 6'd0; end
    else begin
      if (cpu_ce && we && sel_wx) begin wx_req <= 1'b1; wx_off <= ab[12:0]; wx_d <= dout; end
      else if (rb_ew) begin wx_req <= 1'b1; wx_off <= {5'd0, rb_ewa}; wx_d <= rb_ewd; end   // EEPROM Bandai: byte espelhado na janela (o firmware grava o .srm)
      if (wx_go) begin wx_req <= 1'b0; wx_need <= wr_seq + 6'd1; wx_busy <= 1'b1; end
      else if (wx_fall) wx_busy <= 1'b0;
    end
  end
  assign xw_wr = xl_wr_w | wx_go;
  assign xw_a  = wx_go ? (WRAM_ADDR + {11'd0, wx_off}) : xl_a_w;
  assign xw_d  = wx_go ? {8'd0, wx_d} : xl_d_w;
  assign xw_w  = wx_go ? 1'b0 : xl_w_w;
  always @(posedge clk) begin
    ram_q <= ram[a_eff[10:0]];
    prg_q_i <= prg[prg_phys[PRG_AW-1:0] & (PRG_DEPTH - 1)];
    wram_q <= wram[a_eff[12:0]];
  end
  always @(posedge clk) if (WRAM && cpu_ce && we && ab[15:13] == 3'b011) wram[ab[12:0]] <= dout;
  always @(posedge clk) begin
    if (rst) begin jl_p <= 1'b0; jl_c <= 1'b0; ux_bank <= 4'd0; ax_bank <= 3'd0; ax_scr <= 1'b0; chr_bank <= 8'd0; mm_sh <= 5'b10000; mm_n <= 3'd0; mm_ctrl <= 5'b01100; mm_chr0 <= 5'd0; mm_chr1 <= 5'd0; mm_prg <= 5'd0; prev_wr <= 1'b0; end
    else if (cpu_ce) begin
      prev_wr <= we;
      if (is_ux && we && ab[15]) ux_bank <= dout[3:0];
      if (is_180 && we && ab[15]) ux_bank <= {1'b0, dout[2:0]};
      if (is_93 && we && ab[15]) ux_bank <= {1'b0, dout[6:4]};       // 93 (Sunsoft-2 na placa 3R): bit 0 = CHR-RAM ligada (os jogos ligam; nao modelado)      // 180 (Crazy Climber): banco em $C000
      if (is_ax && we && ab[15]) begin ax_bank <= dout[2:0]; ax_scr <= dout[4]; end
      // CNROM: CHR[7:0]; GxROM: PRG = bits 5:4, CHR = bits 1:0; Color Dreams: PRG = bits 1:0, CHR = bits 7:4; BNROM: PRG = bits 2:0.  FONTE: NESdev (mapper 003, 066, 011, 034).  Sem conflito de barramento (como o plano da fase 3).
      // 87 e 140: registrador em $6000-$7FFF (FONTE: NESdev mapper 087: CHR = {bit 0, bit 1}; mapper 140: PRG de 32 KB = bits 5:4, CHR = bits 3:0)
      if (CH_EN != 0 && we && is_86 && (ab[15:12] == 4'h6 || ab[15:12] == 4'hE)) begin ax_bank <= {1'b0, dout[5:4]}; chr_bank <= {5'd0, dout[6], dout[1:0]}; end
      if (CH_EN != 0 && we && ab[15:13] == 3'b011) begin
        if (is_87) chr_bank <= {6'd0, dout[0], dout[1]};
        if (is_140) begin ax_bank <= {1'b0, dout[5:4]}; chr_bank <= {4'd0, dout[3:0]}; end
      end
      // 70 e 152: PRG de 16 KB = bits 6:4, CHR = bits 3:0; 152 tambem escolhe a tela unica pelo bit 7  FONTE: NESdev mapper 070/152
      if (CH_EN != 0 && we && ab[15] && (is_70 || is_152)) begin ux_bank <= {1'b0, dout[6:4]}; chr_bank <= {4'd0, dout[3:0]}; if (is_152) ax_scr <= dout[7]; end
      if (CH_EN != 0 && we && ab[15]) begin
        if (is_cn || is_185) chr_bank <= dout;
        if (is_72 || is_92) begin if (dout[7] && !jl_p) ux_bank <= dout[3:0]; if (dout[6] && !jl_c) chr_bank <= {4'd0, dout[3:0]}; jl_p <= dout[7]; jl_c <= dout[6]; end
        if (is_gx) begin ax_bank <= {1'b0, dout[5:4]}; chr_bank <= {6'd0, dout[1:0]}; end
        if (is_cd) begin ax_bank <= {1'b0, dout[1:0]}; chr_bank <= {4'd0, dout[7:4]}; end
        if (is_bn) ax_bank <= dout[2:0];
      end
      if (is_m1 && we && ab[15] && !prev_wr) begin
        if (dout[7]) begin mm_sh <= 5'b10000; mm_n <= 3'd0; mm_ctrl <= mm_ctrl | 5'b01100; end
        else if (mm_n == 3'd4) begin
          case (ab[14:13])
            2'd0: mm_ctrl <= {dout[0], mm_sh[4:1]};
            2'd1: mm_chr0 <= {dout[0], mm_sh[4:1]};
            2'd2: mm_chr1 <= {dout[0], mm_sh[4:1]};
            default: mm_prg <= {dout[0], mm_sh[4:1]};
          endcase
          mm_sh <= 5'b10000; mm_n <= 3'd0;
        end else begin mm_sh <= {dout[0], mm_sh[4:1]}; mm_n <= mm_n + 3'd1; end
      end
    end
  end
  always @(posedge clk) if (cpu_ce & we & (ab[15:13] == 3'b000)) ram[ab[10:0]] <= dout;

  // ---- decodificacao --------------------------------------------------------------------------------------
  wire sel_ram = (a_eff[15:13] == 3'b000);
  wire sel_ppu = (a_eff[15:13] == 3'b001);
  wire sel_io  = (a_eff[15:5] == 11'h200);        // $4000-$401F
  wire sel_prg = a_eff[15];
  wire sel_wram = WRAM && (a_eff[15:13] == 3'b011);
  wire [7:0] ppu_rdata;
  reg  [7:0] bus_last;
  reg  [7:0] shreg, shreg2; reg strobe;
  reg p1b0, p2b0; always @(posedge clk) begin p1b0 <= pad1[0]; p2b0 <= pad2[0]; end   // botao A registrado (vem do lado SNES, assincrono ao ciclo da CPU): tira o caminho pad -> ALU da CPU (timing)
  wire pad_bit = strobe ? p1b0 : shreg[0];
  wire pad2_bit = strobe ? p2b0 : shreg2[0];
  always @* begin
    cpu_din = bus_last;                            // barramento aberto por padrao
    if (sel_ram)      cpu_din = ram_q;
    else if (sel_ppu) cpu_din = ppu_rdata;
    else if (sel_io)  begin
      case (a_eff[4:0])
        5'h15: cpu_din = {apu_status[7:6], bus_last[5], apu_status[4:0]};   // $4015: status do APU (bit 5 = barramento aberto)
        5'h16: cpu_din = {3'b010, 4'b0000, pad_bit};
        5'h17: cpu_din = {3'b010, 4'b0000, pad2_bit};   // controle 2
        default: cpu_din = bus_last;
      endcase
    end
    else if (sel_prg || sel_wx) cpu_din = prg_q;
    else if (sel_wram) cpu_din = wram_q;
    else if (is_m5 && m5_rdon) cpu_din = m5_rdd;                                                      // MMC5: $5204-$5206, ExRAM nos modos 2/3
    else if (is_rb && rb_rdon) cpu_din = rb_rdd;                                                      // Namco 163: $4800 RAM interna, $5000/$5800 contador
    else if (is_rb && rb_ee && a_eff[15:13] == 3'b011) cpu_din = {bus_last[7:5], rb_eed, bus_last[3:0]};   // Bandai: SDA da EEPROM (bit 4), resto barramento aberto
  end

  // ---- CHR (8 KB; so' simulacao nesta fase: CHR-RAM ou CHR-ROM lido de CHR_FILE).  No desenho final vira cliente da SRAM/PSRAM. ------
  wire [12:0] chr_a0, chr_a1; reg [7:0] chr_d0_i, chr_d1_i; wire chr_busy_w;     // chr_busy_w: fila de escritas de CHR do tradutor quase cheia (backpressure da CHR-RAM)
  wire cram = DISC ? chr_ram_rt : (CHR_RAM != 0);      // jogo com CHR-RAM
  wire [7:0] chr_d0 = (EXT && !(DISC && cram)) ? ext_chr_d0 : chr_d0_i;
  wire [7:0] chr_d1 = (EXT && !(DISC && cram)) ? ext_chr_d1 : chr_d1_i;
  // CHR-RAM em BRAM com porto de leitura multiplexado: o dado de chr_a1/chr_a0 so' vale ~5 clk depois que o endereco fica estavel; chr_ok* sobe depois de 6 clk sem mudanca
  // (o avaliador do sprite 0 consome o dado 2 clk depois de apresentar o endereco: sem isto lia o dado do endereco anterior e o sprite 0 acertava linhas erradas)
  reg [12:0] a1_q; reg [2:0] st1;
  always @(posedge clk) begin
    a1_q <= chr_a1;
    st1 <= (chr_a1 != a1_q) ? 3'd0 : (st1 == 3'd7) ? st1 : st1 + 3'd1;
  end
  wire       chr_ok1 = (EXT && !(DISC && cram)) ? ext_chr_ok1 : (DISC && cram) ? (st1 >= 3'd6) : 1'b1;   // st1 conta clocks com o endereco parado; sem a comparacao viva (timing): os clientes do porto 1 ja' esperam o 1o clk (nes_xl_chr C1/C3, ppu a1_new)
  wire       chr_ok0 = (EXT && !(DISC && cram)) ? ext_chr_ok0 : 1'b1;   // $2007: o dado e' lido >= 53 clk depois do endereco (1 ciclo de CPU), sem necessidade de espera
  // ---- CK_EN: bancos de 1 KB das 8 janelas da tabela de padroes, resolvidos dos registradores do mapper (combinacional, sem registradores novos).
  //      MMC1 (FONTE: NESdev MMC1): controle bit 4 = 0 -> um banco de 8 KB (CHR0 bits 4:1); = 1 -> dois bancos de 4 KB ($0000 = CHR0, $1000 = CHR1).
  //      Bancos de 8 KB (CNROM/GxROM/...): banco efetivo (ja' mascarado no top).  Sem mapper de CHR: janelas 0..7 = bancos 0..7.
  // mascaras derivadas do tamanho (fixo por jogo) REGISTRADAS: tirar a subtracao do caminho banco -> endereco -> comparacao (timing 96 MHz)
  reg [5:0] ck_m4; reg [7:0] ck_m1k;
  always @(posedge clk) begin ck_m4 <= {ck_n8k[4:0], 1'b0} - 6'd1; ck_m1k <= {ck_n8k[4:0], 3'b000} - 8'd1; end
  wire [4:0] ck_c0 = mm_chr0 & ck_m4[4:0], ck_c1 = mm_chr1 & ck_m4[4:0];
  function [7:0] ck_bank(input [2:0] k);
    begin
      if (is_m1) ck_bank = mm_ctrl[4] ? {1'b0, (k[2] ? ck_c1 : ck_c0), k[1:0]} : {1'b0, ck_c0[4:1], k[2:0]};
      else if (is_rb) case (k) 3'd0: ck_bank = rb_sb[7:0]; 3'd1: ck_bank = rb_sb[15:8]; 3'd2: ck_bank = rb_sb[23:16]; 3'd3: ck_bank = rb_sb[31:24];
                                 3'd4: ck_bank = rb_sb[39:32]; 3'd5: ck_bank = rb_sb[47:40]; 3'd6: ck_bank = rb_sb[55:48]; default: ck_bank = rb_sb[63:56]; endcase
      else if (is_m3) case (k) 3'd0: ck_bank = m3_sb[7:0]; 3'd1: ck_bank = m3_sb[15:8]; 3'd2: ck_bank = m3_sb[23:16]; 3'd3: ck_bank = m3_sb[31:24];
                                 3'd4: ck_bank = m3_sb[39:32]; 3'd5: ck_bank = m3_sb[47:40]; 3'd6: ck_bank = m3_sb[55:48]; default: ck_bank = m3_sb[63:56]; endcase
      else if (CH_EN != 0) ck_bank = {chr_bank_eff[4:0], k[2:0]};
      else ck_bank = {5'd0, k[2:0]};
    end
  endfunction
  // MMC5: conjuntos A/B.  8x16 com a imagem ligada (FONTE: NESdev MMC5: "only when Z is set and at least one E bit is set"): fundo = B, sprites = A; senao tudo pelo A.
  // $2007 (CHR lido pela CPU): a NESdev manda usar o ultimo conjunto escrito; CORTE: sempre o A (o CV3 nao le CHR por $2007: bancada, 0 leituras em 2.000 quadros).  Para o SNES (uma lista de 8 janelas por trecho): a metade do fundo (ctrl[4]) recebe o B e a outra o A.  Aproximacao: um sprite 8x16
  // com tile na metade do fundo usaria o B (so' erra se A e B diferirem nessa metade).
  wire m5_big = ppu_ctrl[5] & (ppu_mask[3] | ppu_mask[4]);
  wire [63:0] m5_s0 = (s0_obj | ~m5_big) ? m5_sa : m5_sb;
  wire [63:0] m5_fr = m5_big ? (ppu_ctrl[4] ? {m5_sb[63:32], m5_sa[31:0]} : {m5_sa[63:32], m5_sb[31:0]}) : m5_sa;
  // trecho novo: registrador de CHR com valor novo (nes_mmc5), ou o modo 8x16 "de verdade" (8x16 com a imagem ligada) mudou; ctrl[4]/ctrl[5] o nes_xl_frame ja' ve'
  wire m5_mchg; reg m5_big_q; always @(posedge clk) m5_big_q <= m5_big;
  wire m5_chg = is_m5 && (m5_mchg || (m5_big != m5_big_q));
  wire [63:0] ck_sb = is_m5 ? m5_fr : {ck_bank(3'd7), ck_bank(3'd6), ck_bank(3'd5), ck_bank(3'd4), ck_bank(3'd3), ck_bank(3'd2), ck_bank(3'd1), ck_bank(3'd0)};
  wire [10:0] ck_src = is_m1 ? {mm_ctrl[4], mm_chr0, mm_chr1} : {3'd0, chr_bank_eff};
  reg  [10:0] ck_src_q; always @(posedge clk) ck_src_q <= ck_src;
  wire ck_chg = (CK_EN != 0) && ((ck_src != ck_src_q) || m3_chg || rb_chg || m5_chg);
  wire [4:0] xl_chr_ah; wire xl_chr_en;
  wire [7:0] ck_b0 = is_m5 ? m5_sa[8*chr_a0[12:10] +: 8] : ck_bank(chr_a0[12:10]), ck_b1 = is_m5 ? m5_s0[8*chr_a1[12:10] +: 8] : ck_bank(chr_a1[12:10]);
  assign ext_chr_a0 = (CK_EN != 0) ? {ck_b0, chr_a0[9:0]} : {5'd0, chr_a0};
  assign ext_chr_a1 = (CK_EN != 0) ? (xl_chr_en ? {xl_chr_ah, chr_a1} : {ck_b1, chr_a1[9:0]}) : {5'd0, chr_a1};
  reg [7:0] chrm [0:8191];
  integer cj;
  initial begin
    for (cj = 0; cj < 8192; cj = cj + 1) chrm[cj] = 8'h00;
    if (!CHR_RAM && CHR_SIM) $readmemh(CHR_FILE, chrm);
  end
  generate if (DISC && !CRAM_DUAL) begin : g_cram
    // CHR-RAM de 8 KB em BRAM com UM porto de leitura multiplexado no tempo (4 RAMB16 em vez de 8): as leituras de $2007 (a0) e do avaliador do sprite 0 / conversao (a1)
    // alternam a cada clk; cada uma ve' o dado ~3 clk depois (o console tem >= 53 clk por ciclo de CPU).  Escrita: toda escrita de $2007 em $0000-$1FFF.
    reg ph, ph_d; reg [7:0] rdv;
    always @(posedge clk) begin
      if (cram && ev_ppu_we && ev_ppu_addr < 14'h2000) chrm[ev_ppu_addr[12:0]] <= ev_ppu_data;
      ph <= ~ph; ph_d <= ph;
      rdv <= chrm[ph ? chr_a1 : chr_a0];
      if (ph_d) chr_d1_i <= rdv; else chr_d0_i <= rdv;
    end
  end else begin : g_nocram
    always @(posedge clk) begin
      if ((CHR_RAM || (DISC && cram)) && ev_ppu_we && ev_ppu_addr < 14'h2000) chrm[ev_ppu_addr[12:0]] <= ev_ppu_data;
      chr_d0_i <= chrm[chr_a0];
      chr_d1_i <= chrm[chr_a1];
    end
  end endgenerate

  assign stall_cond = (sel_prg & ~ext_prg_ok) | (sel_wx & ~we & (~ext_prg_ok | wx_busy | wx_req)) | (sel_wx & we & wx_req) | (sel_ppu & (a_eff[2:0] == 3'd7) & ~we & (ppu_v[13:0] < 14'h2000) & ~chr_ok0) | (DISC & cram & chr_busy_w & sel_ppu & (a_eff[2:0] == 3'd7) & we & (ppu_v[13:0] < 14'h2000));

  // ---- APU ----
  wire apu_wr = cpu_ce & we & sel_io & (ab[4:0] <= 5'h17);
  wire apu_rd = cpu_ce & ~we & sel_io & (ab[4:0] == 5'h15);
  generate if (APU_EN == 2) begin : g_apum
    nes_apu_mux apu (.clk(clk), .rst(rst), .ce(ce), .wr(apu_wr), .a(ab[4:0]), .d(dout), .rd_status(apu_rd), .par(cyc[0]), .status(apu_status), .irq(apu_irq),
               .dmc_req(dmc_req), .dmc_addr(dmc_addr), .dmc_ack(dmc_ack), .dmc_data(dmc_data), .mix_u16(apu_m16), .sample(apu_s16));
  end else if (APU_EN == 1) begin : g_apu
    nes_apu apu (.clk(clk), .rst(rst), .ce(ce), .wr(apu_wr), .a(ab[4:0]), .d(dout), .rd_status(apu_rd), .par(cyc[0]), .status(apu_status), .irq(apu_irq),
               .dmc_req(dmc_req), .dmc_addr(dmc_addr), .dmc_ack(dmc_ack), .dmc_data(dmc_data), .mix_u16(apu_m16), .sample(apu_s16));
  end else begin : g_noapu
    assign apu_status = 8'h00; assign apu_irq = 1'b0; assign dmc_req = 1'b0; assign dmc_addr = 16'd0; assign apu_m16 = 16'd0; assign apu_s16 = 16'sd0;
  end endgenerate

  // ---- tradutor NES -> SNES ----
  wire [11:0] xl_nt_a; wire [7:0] xl_nt_d; wire xl_nt_free; wire [7:0] xl_oam_a, xl_oam_d; wire [4:0] xl_pal_a; wire [5:0] xl_pal_d; wire [12:0] xl_chr_a;
  wire [8:0] ppu_line_w, ppu_dot_w;
  generate if (XLAT) begin : g_xlat
    // espelhamento para o tradutor: copia REGISTRADA (timing: mapper -> mir_mode -> mapa de tiles nao cabia em 1 clk; a troca e' vista 1 clk depois)
    reg [1:0] mir_x; always @(posedge clk) mir_x <= mir_mode;
    nes_xlat #(.RC_EN((CH_EN != 0) && (CK_EN == 0)), .CK_EN(CK_EN), .M5_EN(M5_EN), .FX(FX_EN), .AB(AB_EN)) xlat (.psel(psel), .m5_on(is_m5), .m5_ntmap(m5_ntmap), .m5_fill({m5_fill_c, m5_fill_t}), .m5_exw(cpu_ce & is_m5 & m5_ex_we), .m5_exa(ab[9:0]), .m5_exd(dout), .ck_n8k(ck_n8k), .chr_ah(xl_chr_ah), .ck_sb(ck_sb), .ck_chg(ck_chg), .wr_seq(wr_seq), .wr_done(wr_done), .jrn_pop(jrn_pop), .jrn_clr(jrn_clr), .map_clr(map_clr), .map_dirty(map_dirty), .jrn_cnt(jrn_cnt), .jrn_lo(jrn_lo), .jrn_hi(jrn_hi), .jrn_tl(jrn_tl), .chr_present(~cram), .rc_bank(chr_bank_eff), .chr_busy(chr_busy_w), .clk(clk), .rst(rst), .ce(ce), .line(ppu_line), .dot(ppu_dot), .ctrl(ppu_ctrl), .mask(ppu_mask), .v(ppu_v), .fx(ppu_x), .mir_mode(mir_x),
      .anchor_pulse(anchor_pulse), .ev_we(ev_ppu_we), .ev_v6(ev_v6), .ev_x5(ev_x5), .ev_same(ev_nt_same), .ev_addr(ev_ppu_addr), .ev_data(ev_ppu_data),
      .nt_a(xl_nt_a), .nt_d(xl_nt_d), .nt_free(xl_nt_free), .oam_a(xl_oam_a), .oam_d(xl_oam_d), .pal_a(xl_pal_a), .pal_d(xl_pal_d),
      .chr_en(xl_chr_en), .chr_a(xl_chr_a), .chr_d(chr_d1), .chr_ok(chr_ok1),
      .wr(xl_wr_w), .wa(xl_a_w), .wd(xl_d_w), .ww(xl_w_w), .wready(xw_ready), .conv_done(xl_conv_done), .newest(xl_newest), .frames(xl_frames), .lock_v(lock_v), .lock_i(lock_i), .lock2_v(lock2_v), .lock2_i(lock2_i));
    assign run_ok = xl_conv_done;
  end else begin : g_noxlat
    assign xl_wr_w = 1'b0; assign xl_a_w = 24'd0; assign xl_d_w = 16'd0; assign xl_w_w = 1'b0; assign xl_conv_done = 1'b1; assign xl_newest = 2'd0; assign xl_frames = 8'd0;
    assign chr_busy_w = 1'b0; assign map_dirty = 1'b1; assign jrn_cnt = 8'd0; assign jrn_lo = 8'd0; assign jrn_hi = 8'd0; assign jrn_tl = 11'd0; assign xl_nt_a = 11'd0; assign xl_oam_a = 8'd0; assign xl_pal_a = 5'd0; assign xl_chr_en = 1'b0; assign xl_chr_a = 13'd0;
    assign run_ok = 1'b1;
  end endgenerate

  // ---- MMC3 (M3_EN) ----
  generate if (M3_EN != 0) begin : g_m3
    reg [8:0] dot_q; reg v12_q; always @(posedge clk) begin dot_q <= ppu_dot; v12_q <= ppu_v[12]; end
    wire rend = ppu_mask[3] | ppu_mask[4];
    // copias registradas de linha/ponto para o MMC3 (o detector de A12 anda a cada clk; linha e ponto so' mudam no ce): mesma deteccao, 1 clk depois (timing)
    reg [8:0] m3_line, m3_dot; always @(posedge clk) begin m3_line <= ppu_line; m3_dot <= ppu_dot; end
    nes_mmc3 m3 (.mvar(m3_var), .n108_1s(m3_1s), .n108_pg(m3_pg), .clk(clk), .rst(rst), .cpu_ce(cpu_ce & is_m3), .ab(ab), .dout(dout), .we(we), .line(m3_line), .dot(m3_dot), .ppu_ce(ppu_dot != dot_q), .ctrl(ppu_ctrl), .mask(ppu_mask),
      .v12(ppu_v[12]), .a12_2006(!rend && ppu_v[12] && !v12_q), .a12_slot(a12_slot), .a12_none(a12_none), .prg_mask({prg_last[4:0], 1'b1}), .chr_mask(ck_m1k),
      .bank8_0(m3_b0), .bank8_1(m3_b1), .bank8_2(m3_b2), .bank8_3(m3_b3), .chr_sb(m3_sb), .chg(m3_chg), .ntq(m3_ntq), .mir_h(m3_mirh), .ram_en(m3_ram_en), .ram_wp(m3_ram_wp), .irq(m3_irq));
  end else begin : g_nom3
    assign m3_1s = 1'b0; assign m3_pg = 1'b0; assign m3_b0 = 6'd0; assign m3_b1 = 6'd0; assign m3_b2 = 6'd0; assign m3_b3 = 6'd0; assign m3_sb = 64'd0; assign m3_chg = 1'b0; assign m3_irq = 1'b0; assign m3_mirh = 1'b0; assign m3_ntq = 4'd0; assign m3_ram_en = 1'b0; assign m3_ram_wp = 1'b0;
  end endgenerate
  // ---- MMC5 (M5_EN) ----
  generate if (M5_EN != 0) begin : g_m5
    nes_mmc5 #(.MULT(M5_MULT)) m5 (.clk(clk), .rst(rst), .cpu_ce(cpu_ce & is_m5), .ab(ab), .dout(dout), .we(we), .line(ppu_line), .mask(ppu_mask), .prg_mask({prg_last[4:0], 1'b1}), .chr_mask(ck_m1k),
      .pb0(m5_b0), .pb1(m5_b1), .pb2(m5_b2), .pb3(m5_b3), .sa(m5_sa), .sb(m5_sb), .chg(m5_mchg), .nt_map(m5_ntmap), .fill_t(m5_fill_t), .fill_c(m5_fill_c),
      .ex_mode(m5_exmode), .ex_cpu(m5_ex_cpu), .ex_we(m5_ex_we), .rd_on(m5_rdon), .rd_d(m5_rdd), .ex_q(m5_ex_q), .irq(m5_irq));
  end else begin : g_nom5
    assign m5_b0 = 6'd0; assign m5_b1 = 6'd0; assign m5_b2 = 6'd0; assign m5_b3 = 6'd0; assign m5_sa = 64'd0; assign m5_sb = 64'd0;
    assign m5_ntmap = 8'd0; assign m5_fill_t = 8'd0; assign m5_fill_c = 2'd0; assign m5_exmode = 2'd0; assign m5_ex_cpu = 1'b0; assign m5_ex_we = 1'b0; assign m5_rdon = 1'b0; assign m5_rdd = 8'd0; assign m5_irq = 1'b0; assign m5_mchg = 1'b0;
  end endgenerate
  // ---- familia k1 (RB_EN) ----
  generate if (RB_EN != 0) begin : g_rb
    nes_rbk #(.MSK(RB_EN[14:0])) rb (.xa(rb_xa), .mm_lat(mm_lat), .m2_ce_i(ce & is_rb), .hmir((MIRROR_VERT | mir_dyn) ? 2'd2 : 2'd3), .clk(clk), .rst(rst), .cpu_ce_i(cpu_ce & is_rb), .ab_i(ab), .dout_i(dout), .we_i(we), .map(msel), .prg_mask({prg_last[4:0], 1'b1}), .chr_mask(ck_m1k),
      .pb0(rb_b0), .pb1(rb_b1), .pb2(rb_b2), .pb3(rb_b3), .chr_sb(rb_sb), .chg(rb_chg), .mir(rb_mir), .ram_on(rb_ram), .ram_ok(rb_ramok), .ee_on(rb_ee), .ee_do(rb_eed), .rd_on(rb_rdon), .rd_d(rb_rdd), .ee_pl_rst(ee_pl_rst), .ee_pl_we(ee_pl_we), .ee_pl_d(ee_pl_d), .ee_w(rb_ew), .ee_wa(rb_ewa), .ee_wd(rb_ewd), .irq(rb_irq));
  end else begin : g_norb
    assign rb_b0 = 6'd0; assign rb_b1 = 6'd0; assign rb_b2 = 6'd0; assign rb_b3 = 6'd0; assign rb_sb = 64'd0; assign rb_chg = 1'b0; assign rb_mir = 2'd2; assign rb_ram = 1'b0; assign rb_ramok = 1'b0; assign rb_ee = 1'b0; assign rb_eed = 1'b1; assign rb_rdon = 1'b0; assign rb_rdd = 8'h00; assign rb_ew = 1'b0; assign rb_ewa = 8'd0; assign rb_ewd = 8'd0; assign rb_irq = 1'b0; assign rb_xa = 6'd0;
  end endgenerate
  // ---- PPU ------------------------------------------------------------------------------------------------
  wire reg_rd_nc = ~we & sel_ppu & (dstate == D_IDLE);
  wire reg_rd = cpu_ce & reg_rd_nc;
  always @(posedge clk) if (rst) c185 <= 2'd0; else if (is_185 && reg_rd && a_eff[2:0] == 3'd7 && c185 != 2'd2) c185 <= c185 + 2'd1;
  wire reg_wr = cpu_ce & we & (ab[15:13] == 3'b001);
  wire oam_we = (dstate == D_RUN) & ce & didx[0];
  nes_ppu_mirror #(.M5_EN(M5_EN), .MM2_EN(RB_EN[14]), .MIRROR_VERT(MIRROR_VERT), .S0_APPROX(S0_APPROX), .S0_LINE_OFS(S0_LINE_OFS), .S0_DOT_OFS(S0_DOT_OFS), .RD_OFS(RD_OFS), .VBL_SKEW(VBL_SKEW), .CLR_SKEW(CLR_SKEW), .OVF_OFS(OVF_OFS)) ppu (
    .clk(clk), .rst(rst), .ce(ce), .a12_slot(a12_slot), .a12_none(a12_none),
    .m5_on(is_m5), .m5_ntmap(m5_ntmap), .m5_fill_t(m5_fill_t), .m5_fill_c(m5_fill_c), .m5_exmode(m5_exmode), .m5_ex_cpu(is_m5 & m5_ex_cpu), .m5_ex_we(cpu_ce & is_m5 & m5_ex_we), .m5_ex_a(ab[9:0]), .m5_ex_q(m5_ex_q), .s0_obj(s0_obj),
    .xl_nt_a(xl_nt_a), .xl_nt_d(xl_nt_d), .xl_nt_free(xl_nt_free), .xl_oam_a(xl_oam_a), .xl_oam_d(xl_oam_d), .xl_pal_a(xl_pal_a), .xl_pal_d(xl_pal_d), .xl_chr_en(xl_chr_en), .xl_chr_a(xl_chr_a),
    .mir_mode(mir_mode), .chr_a0(chr_a0), .chr_d0(chr_d0), .chr_a1(chr_a1), .chr_d1(chr_d1), .chr_ok1(chr_ok1), .reg_rd_nc(reg_rd_nc), .chr_rd_off(is_185 && c185 != 2'd2), .reg_rd(reg_rd), .reg_wr(reg_wr), .reg_a(a_eff[2:0]), .reg_wdata(dout), .reg_rdata(ppu_rdata), .nmi(ppu_nmi),
    .oam_dma_we(oam_we), .oam_dma_data(dbyte),
    .ev_ppu_we(ev_ppu_we), .ev_v6(ev_v6), .ev_x5(ev_x5), .ev_nt_same(ev_nt_same), .ev_ppu_addr(ev_ppu_addr), .ev_ppu_data(ev_ppu_data),
    .line(ppu_line), .dot(ppu_dot), .pos(), .frame(ppu_frame), .ctrl(ppu_ctrl), .mask(ppu_mask),
    .v(ppu_v), .t(ppu_t), .fx(ppu_x), .rendering(), .mm_lat(mm_lat), .anchor_pulse(anchor_pulse));

  // ---- sequencial: DMA, E/S, captura ------------------------------------------------------------------------
  always @(posedge clk) begin
    cap_we <= 1'b0;
    if (ce && dmc_ack && dstate == D_IDLE) dmc_ack <= 1'b0;
    if (rst) begin
      dmc_ack <= 1'b0; dmc_data <= 8'h00; dcnt <= 2'd0; dstate <= D_IDLE; dpend <= 1'b0; dpage <= 8'h00; didx <= 9'd0; dbyte <= 8'h00;
      bus_last <= 8'h00; j1_q <= 1'b0; j2_q <= 1'b0; shreg <= 8'h00; shreg2 <= 8'h00; strobe <= 1'b0; cyc <= 32'd0;
    end else if (ce) begin
      cyc <= cyc + 32'd1;
      if (cpu_ce) bus_last <= we ? dout : cpu_din;
      // controle 1 ($4016)
      if (cpu_ce & we & sel_io & (ab[4:0] == 5'h16)) begin
        strobe <= dout[0];
        if (dout[0]) begin shreg <= pad1; shreg2 <= pad2; end
      end
      if (strobe) begin shreg <= pad1; shreg2 <= pad2; end
      // pulso no controle = inicio de uma sequencia de leituras de $4016/$4017 (NES-001: /OE continua ativo em leituras em ciclos seguidos -> um pulso so').
      // No DMA do DMC a CPU parada repete a leitura (parada, falso, alinhamento) e o ciclo de busca usa o endereco do DMC nos bits 4-0: a leitura real
      // depois da um 2o pulso e um bit se perde (conflito DPCM x controle).  FONTE: NESdev DMA ("Register conflicts"), Standard controller
      if (ce) begin j1_q <= j1_rd; j2_q <= j2_rd; end
      if (ce & j1_rd & ~j1_q & ~strobe) shreg <= {1'b1, shreg[7:1]};
      if (ce & j2_rd & ~j2_q & ~strobe) shreg2 <= {1'b1, shreg2[7:1]};
      // captura
      if (cpu_ce & we & ((ab[15:13] == 3'b001) | (ab[15:5] == 11'h200))) begin
        cap_we <= 1'b1; cap_addr <= ab; cap_data <= dout; cap_cyc <= cyc + 32'd1;
      end
      // OAM DMA
      if (cpu_ce & we & (ab == 16'h4014)) begin dpend <= 1'b1; dpage <= dout; end
      case (dstate)
        D_IDLE: if (dmc_start) begin dstate <= D_DMC; dcnt <= 2'd0; end
                else if (dma_start) begin
                  dpend <= 1'b0; didx <= 9'd0;
                  dstate <= cyc[0] ? D_RUN : D_ALIGN;           // este ce e' o ciclo de halt; alinha se a paridade pedir
                end
        D_ALIGN: dstate <= D_RUN;
        D_DMC: begin
                  dcnt <= dcnt + 2'd1;
                  if (dcnt == 2'd2) begin dmc_data <= cpu_din; dmc_ack <= 1'b1; dstate <= D_IDLE; end   // 4o ciclo: le o byte em a_eff = dmc_addr
               end
        D_RUN: begin
                  if (!didx[0]) dbyte <= cpu_din;              // ciclo "get": le a_eff = {pagina, didx/2}
                  didx <= didx + 9'd1;
                  if (didx == 9'd511) dstate <= D_IDLE;
               end
        default: dstate <= D_IDLE;
      endcase
    end
  end

  // ---- diagnostico: o que a CPU do NES esta' fazendo (para a foto da tela no console) ---------------------------------
  generate if (DIAG) begin : g_diag
  reg dg_s0c; reg dg_fq; reg [5:0] dg_s0n; reg dg_s0c_prev_q;
  wire dg_rd = cpu_ce & ~we;
  always @(posedge clk) begin
    if (rst) begin dg_pc <= 16'h0000; dg_nmi <= 8'h00; dg_s0 <= 8'h00; dg_p16 <= 8'h00; dg_p16n <= 8'h00; dg_p02 <= 8'h00; dg_s0c <= 1'b0; dg_fq <= 1'b0; dg_s0n <= 6'd0; end
    else if (ce) begin
      if (cpu_ce & sync) dg_pc <= ab;
      if (dg_rd & (ab == 16'hFFFA)) dg_nmi <= dg_nmi + 8'd1;
      if (dg_rd & sel_io & (ab[4:0] == 5'h16)) begin dg_p16 <= {dg_p16[6:0], cpu_din[0]}; dg_p16n <= dg_p16n + 8'd1; end
      if (dg_rd & sel_ppu & (a_eff[2:0] == 3'd2)) begin dg_p02 <= ppu_rdata; if (ppu_rdata[6]) dg_s0c <= 1'b1; end
      dg_fq <= ppu_frame[0];
      if (dg_fq != ppu_frame[0]) begin        // quadro novo do PPU
        dg_s0c <= 1'b0;
        if (dg_s0c) dg_s0n <= dg_s0n + 6'd1;
      end
      dg_s0 <= {dg_s0c_prev_q, dg_s0c, dg_s0n};
    end
  end
  always @(posedge clk) if (rst) dg_s0c_prev_q <= 1'b0; else if (ce && dg_fq != ppu_frame[0]) dg_s0c_prev_q <= dg_s0c;

  end else begin : g_nodiag
    always @(posedge clk) begin dg_pc <= 16'h0000; dg_nmi <= 8'h00; dg_s0 <= 8'h00; dg_p16 <= 8'h00; dg_p16n <= 8'h00; dg_p02 <= 8'h00; end   // constantes: o XST as elimina
  end endgenerate

endmodule
