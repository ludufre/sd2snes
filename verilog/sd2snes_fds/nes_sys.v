// SPDX-License-Identifier: GPL-2.0-only
// Creditos: base sd2snes (ikari / mrehkopf); base brasileira e firmware sd2snes v1.11.2-br (ludufre); referencia tecnica: NESdev wiki; AndinhoNFS / STorm.
// Projeto: AndinhoNFS - STormNes (GPL-2.0-only)
//
// (FDS) COPIA da pv6c ALTERADA: ver docs/ORIGEM_COPIA.md.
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
  parameter CHR_RAM     = 0,
  parameter XLAT        = 1,              // 1 = inclui o tradutor NES -> SNES (nes_xlat)
  parameter DIAG        = 1,              // 0 = sem os registradores de diagnostico dg_pc/dg_nmi/dg_s0 (core de entrega; o HUD mostra zeros)
  parameter CRAM_DUAL   = 0,              // so' teste: CHR-RAM com 2 portos de leitura (sem multiplexacao no tempo)
  parameter DISC        = 0,              // (FDS) sem uso (mantido para a lista de parametros do nes_top e da bancada); CHR_RAM, CHR_SIM e CHR_FILE tambem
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
  parameter WRAM_ADDR   = 24'h0C8000      // (FDS) endereco ABSOLUTO na PSRAM do byte de imagem 0xC0000 (ROM_BASE + 0xC0000): RAM de $6000-$DFFF em +$6000..+$DFFF
) (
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
  input             mir_dyn,          // (FDS) sem uso: o espelhamento vem de $4025 bit 3 (fds_regs)
  input             fds_disk_in,      // (FDS) 1 = disco inserido (registrador 8 do top, bit 0)
  input      [1:0]  fds_lado,         // (FDS) lado pedido (registrador 8 bits 2:1); a troca passa por "sem disco" (fds_drive)
  input             fds_wprot,        // (FDS) protegido contra gravacao (registrador 8 bit 3)
  output            fds_dk_inv,       // (FDS) pulso: o drive gravou na imagem -> o nes_mem descarta o byte de disco em cache
  output     [19:0] fds_dk_a,         // (FDS) drive -> nes_mem (porta 3)
  output            fds_dk_en,
  input      [7:0]  fds_dk_d,
  input             fds_dk_ok,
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
  output            prg_inv,          // pulso para o nes_mem: descartar o byte de PRG em cache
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
  wire        fds_irq;                // (FDS) timer + byte do disco (fds_regs)
  wire        fds_rd_sel; wire [7:0] fds_rd_d;   // (FDS) leitura de $4030-$4033
  wire [7:0] fds_ctl, fds_byte, fds_wdata; wire fds_tick, fds_ready_n, fds_end, fds_dentro, fds_prot;
  wire        ev_nt_same;             // escrita de nametable com o mesmo valor
  wire        ev_v6, ev_x5;           // 2a escrita de $2006 / 1a de $2005 (2a amostra da rolagem)
  wire [15:0] apu_m16; wire signed [15:0] apu_s16;
  assign aud_mix_u16 = apu_m16; assign aud_sample = apu_s16;   // (FDS) sem som extra de cartucho
  wire [2:0]  a12_slot; wire a12_none;  // saidas do PPU sombra (usadas so' pelo MMC3; aqui sem leitor)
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
    m6502n #(.BCD(0), .INT_PIPE(INT_PIPE), .ILLEGAL(ILLEGAL)) cpu (.clk(clk), .rst(rst), .ce(cpu_ce), .nmi(ppu_nmi), .irq(apu_irq | fds_irq),
                           .din(cpu_din), .ab(ab), .we(we), .dout(dout), .sync(sync));
  end else begin : g_cpu1
    c6502 #(.BCD(0), .INT_PIPE(INT_PIPE), .ILLEGAL(ILLEGAL), .DEC_LATE(1)) cpu (.clk(clk), .rst(rst), .ce(cpu_ce), .nmi(ppu_nmi), .irq(apu_irq | fds_irq),
                           .din(cpu_din), .ab(ab), .we(we), .dout(dout), .sync(sync));
  end endgenerate
`ifdef VERILATOR
  // LOCKSTEP (so' simulacao): a outra CPU recebe exatamente as mesmas entradas (ce, din, nmi, irq); compara o ciclo apresentado depois de cada ce
  generate if (LOCKSTEP != 0) begin : g_lock
    wire [15:0] ab2; wire we2, sync2; wire [7:0] dout2;
    if (CPU_SEL == 0) begin : g_l1
      c6502 #(.BCD(0), .INT_PIPE(INT_PIPE), .ILLEGAL(ILLEGAL), .DEC_LATE(1)) cpu2 (.clk(clk), .rst(rst), .ce(cpu_ce), .nmi(ppu_nmi), .irq(apu_irq | fds_irq), .din(cpu_din), .ab(ab2), .we(we2), .dout(dout2), .sync(sync2));
    end else begin : g_l0
      m6502n #(.BCD(0), .INT_PIPE(INT_PIPE), .ILLEGAL(ILLEGAL)) cpu2 (.clk(clk), .rst(rst), .ce(cpu_ce), .nmi(ppu_nmi), .irq(apu_irq | fds_irq), .din(cpu_din), .ab(ab2), .we(we2), .dout(dout2), .sync(sync2));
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
  // ---- (FDS, R1 etapa 2) logica de troca de banco dos cartuchos RETIRADA (UxROM, AxROM, MMC1, CNROM e afins, MMC3, familia k1).
  // ---- (FDS) mapa da CPU.  FONTE: NESdev FDS: $6000-$DFFF = 32 KB de RAM; $E000-$FFFF = BIOS de 8 KB; nada de banco.
  //      Na imagem da PSRAM (a partir de ROM_BASE): BIOS em 0x00000-0x01FFF; RAM em 0xC6000-0xCDFFF (= 0xC0000 + endereco da CPU, sem subtracao);
  //      o disco esticado fica entre os dois (fds_drive, etapa 4).  A RAM e' lida pelo cliente de PRG do nes_mem e escrita pela fila do tradutor (wx_*, o
  //      mesmo caminho da PRG-RAM dos mappers da pv6c): a leitura espera a escrita chegar (wx_busy) e o byte em cache e' descartado (prg_inv).
  wire sel_bios = (a_eff[15:13] == 3'b111);
  wire sel_wx   = (a_eff[15:13] == 3'b011) | (a_eff[15] & ~sel_bios);    // $6000-$DFFF
  wire [19:0] prg_phys20 = sel_bios ? {7'd0, a_eff[12:0]} : {4'hC, a_eff[15:0]};
  assign ext_prg_a = prg_phys20;
  assign ext_prg_en = sel_bios | (sel_wx & ~we);
  wire fds_mir_h;
  wire [1:0] mir_mode = fds_mir_h ? 2'd3 : 2'd2;                          // FONTE: $4025 bit 3: 0 = vertical, 1 = horizontal (2 = V, 3 = H no tradutor)
  // escrita na PRG-RAM: 1 byte pelo escritor da PSRAM do tradutor (mesma fila de escrita do nes_mem); a leitura espera a escrita terminar (wx_busy: wr_seq/wr_done) e o byte em cache e' descartado
  reg wx_req, wx_busy; reg [15:0] wx_off; reg [7:0] wx_d; reg [5:0] wx_need;
  wire xl_wr_w, xl_w_w; wire [23:0] xl_a_w; wire [15:0] xl_d_w;
  wire wx_go = wx_req && !xl_wr_w && xw_ready;
  wire wx_fall = wx_busy && !wx_req && ((wr_done - wx_need) < 6'd32);
  assign prg_inv = wx_go | wx_fall;
  always @(posedge clk) begin
    if (rst) begin wx_req <= 1'b0; wx_busy <= 1'b0; wx_off <= 16'd0; wx_d <= 8'd0; wx_need <= 6'd0; end
    else begin
      if (cpu_ce && we && sel_wx) begin wx_req <= 1'b1; wx_off <= ab; wx_d <= dout; end
      if (wx_go) begin wx_req <= 1'b0; wx_need <= wr_seq + 6'd1; wx_busy <= 1'b1; end
      else if (wx_fall) wx_busy <= 1'b0;
    end
  end
  // (FDS, marco 3) gravacao no disco: o drive (no ce) pede 1 escrita a cada >= 149 ciclos de CPU; o pedido espera aqui (wx_dreq, a cada clk como o wx_req: grupo nes_xl)
  // e entra na fila do nes_mem quando nem o tradutor nem a RAM a estao usando.  Endereco do drive = endereco na imagem: + ROM_BASE (= WRAM_ADDR - $C0000).
  wire dw_req; wire [19:0] dw_a; wire [15:0] dw_d; wire dw_w;
  reg wx_dreq; reg [19:0] wx_da; reg [15:0] wx_dd; reg wx_dw;
  wire wx_dgo = wx_dreq && !xl_wr_w && !wx_req && xw_ready;
  always @(posedge clk) begin
    if (rst) wx_dreq <= 1'b0;
    else if (ce && dw_req) begin wx_dreq <= 1'b1; wx_da <= dw_a; wx_dd <= dw_d; wx_dw <= dw_w; end
    else if (wx_dgo) wx_dreq <= 1'b0;
  end
  assign fds_dk_inv = wx_dgo;
  assign xw_wr = xl_wr_w | wx_go | wx_dgo;
  assign xw_a  = wx_go ? (WRAM_ADDR + {8'd0, wx_off}) : wx_dgo ? ((WRAM_ADDR - 24'h0C0000) + {4'd0, wx_da}) : xl_a_w;
  assign xw_d  = wx_go ? {8'd0, wx_d} : wx_dgo ? wx_dd : xl_d_w;
  assign xw_w  = wx_go ? 1'b0 : wx_dgo ? wx_dw : xl_w_w;
  always @(posedge clk) begin
    ram_q <= ram[a_eff[10:0]];
    prg_q_i <= prg[prg_phys20 & (PRG_DEPTH - 1)];
    wram_q <= wram[a_eff[12:0]];
  end
  always @(posedge clk) if (WRAM && cpu_ce && we && ab[15:13] == 3'b011) wram[ab[12:0]] <= dout;
  always @(posedge clk) if (cpu_ce & we & (ab[15:13] == 3'b000)) ram[ab[10:0]] <= dout;

  // ---- decodificacao --------------------------------------------------------------------------------------
  wire sel_ram = (a_eff[15:13] == 3'b000);
  wire sel_ppu = (a_eff[15:13] == 3'b001);
  wire sel_io  = (a_eff[15:5] == 11'h200);        // $4000-$401F
  wire sel_prg = sel_bios;                         // (FDS) leitura de PRG externo que pode parar o console: a BIOS (a RAM tem a regra propria do sel_wx)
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
    else if (fds_rd_sel) cpu_din = fds_rd_d;      // (FDS) $4030-$4033
    else if (sel_prg || sel_wx) cpu_din = prg_q;
    else if (sel_wram) cpu_din = wram_q;
  end

  // ---- CHR-RAM (8 KB em BRAM) ------
  wire [12:0] chr_a0, chr_a1; reg [7:0] chr_d0_i, chr_d1_i; wire chr_busy_w;     // chr_busy_w: fila de escritas de CHR do tradutor quase cheia (backpressure da CHR-RAM)
  // (FDS, marco 3) caminho de CHR-ROM RETIRADO: o FDS so' tem CHR-RAM (8 KB em BRAM).  Sem portas ext_chr_*, sem chr_ram_rt, sem CHR_SIM.
  wire [7:0] chr_d0 = chr_d0_i;
  wire [7:0] chr_d1 = chr_d1_i;
  // CHR-RAM em BRAM com porto de leitura multiplexado: o dado de chr_a1/chr_a0 so' vale ~5 clk depois que o endereco fica estavel; chr_ok* sobe depois de 6 clk sem mudanca
  // (o avaliador do sprite 0 consome o dado 2 clk depois de apresentar o endereco: sem isto lia o dado do endereco anterior e o sprite 0 acertava linhas erradas)
  reg [12:0] a1_q; reg [2:0] st1;
  always @(posedge clk) begin
    a1_q <= chr_a1;
    st1 <= (chr_a1 != a1_q) ? 3'd0 : (st1 == 3'd7) ? st1 : st1 + 3'd1;
  end
  wire       chr_ok1 = (st1 >= 3'd6);   // st1 conta clocks com o endereco parado; sem a comparacao viva (timing): o cliente do porto 1 (ppu a1_new) ja' espera o 1o clk
  reg [7:0] chrm [0:8191];
  integer cj;
  initial for (cj = 0; cj < 8192; cj = cj + 1) chrm[cj] = 8'h00;
  generate if (!CRAM_DUAL) begin : g_cram
    // CHR-RAM de 8 KB em BRAM com UM porto de leitura multiplexado no tempo (4 RAMB16 em vez de 8): as leituras de $2007 (a0) e do avaliador do sprite 0 / conversao (a1)
    // alternam a cada clk; cada uma ve' o dado ~3 clk depois (o console tem >= 53 clk por ciclo de CPU).  Escrita: toda escrita de $2007 em $0000-$1FFF.
    reg ph, ph_d; reg [7:0] rdv;
    always @(posedge clk) begin
      if (ev_ppu_we && ev_ppu_addr < 14'h2000) chrm[ev_ppu_addr[12:0]] <= ev_ppu_data;
      ph <= ~ph; ph_d <= ph;
      rdv <= chrm[ph ? chr_a1 : chr_a0];
      if (ph_d) chr_d1_i <= rdv; else chr_d0_i <= rdv;
    end
  end else begin : g_nocram
    always @(posedge clk) begin
      if (ev_ppu_we && ev_ppu_addr < 14'h2000) chrm[ev_ppu_addr[12:0]] <= ev_ppu_data;
      chr_d0_i <= chrm[chr_a0];
      chr_d1_i <= chrm[chr_a1];
    end
  end endgenerate

  assign stall_cond = (sel_prg & ~ext_prg_ok) | (sel_wx & ~we & (~ext_prg_ok | wx_busy | wx_req)) | (sel_wx & we & wx_req) | (chr_busy_w & sel_ppu & (a_eff[2:0] == 3'd7) & we & (ppu_v[13:0] < 14'h2000));

  // ---- (FDS) registradores do disco: tudo no ce (ver fds_regs.v) ----
  fds_regs fds (.clk(clk), .rst(rst), .ce(ce), .cpu_ce(cpu_ce), .ab(ab), .we(we), .dout(dout), .a_eff(a_eff), .bus_last(bus_last),
    .rd_sel(fds_rd_sel), .rd_d(fds_rd_d), .irq(fds_irq), .mir_h(fds_mir_h), .ctl(fds_ctl), .dio_en(), .wdata(fds_wdata),
    .byte_tick(fds_tick), .byte_d(fds_byte), .disk_in(fds_dentro), .wprot(fds_prot), .ready_n(fds_ready_n), .end_head(fds_end));   // disco/protecao efetivos: do drive
  // ---- (FDS) drive: le o lado esticado pela porta 3 do nes_mem; tudo no ce (ver fds_drive.v) ----
  fds_drive drv (.clk(clk), .rst(rst), .ce(ce), .ctl(fds_ctl), .wdata(fds_wdata), .ins_req(fds_disk_in), .lado_req(fds_lado), .wprot_in(fds_wprot),
    .dk_a(fds_dk_a), .dk_en(fds_dk_en), .dk_d(fds_dk_d), .dk_ok(fds_dk_ok), .dw_req(dw_req), .dw_a(dw_a), .dw_d(dw_d), .dw_w(dw_w), .dw_busy(wx_dreq),
    .byte_tick(fds_tick), .byte_d(fds_byte), .ready_n(fds_ready_n), .end_head(fds_end), .disk_in(fds_dentro), .wprot(fds_prot),
    .estado(), .pos(), .atrasos(), .perdas(), .lado_at(), .sujo(), .ngrav());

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
  wire [10:0] xl_nt_a; wire [7:0] xl_nt_d; wire xl_nt_free; wire [7:0] xl_oam_a, xl_oam_d; wire [4:0] xl_pal_a; wire [5:0] xl_pal_d;
  wire [8:0] ppu_line_w, ppu_dot_w;
  generate if (XLAT) begin : g_xlat
    // espelhamento para o tradutor: copia REGISTRADA (timing: mapper -> mir_mode -> mapa de tiles nao cabia em 1 clk; a troca e' vista 1 clk depois)
    reg [1:0] mir_x; always @(posedge clk) mir_x <= mir_mode;
    nes_xlat #(.RC_EN(0), .CK_EN(0), .FX(1), .AB(1)) xlat (.ck_n8k(6'd0), .chr_ah(), .ck_sb(64'd0), .ck_chg(1'b0), .wr_seq(wr_seq), .wr_done(wr_done), .jrn_pop(jrn_pop), .jrn_clr(jrn_clr), .map_clr(map_clr), .map_dirty(map_dirty), .jrn_cnt(jrn_cnt), .jrn_lo(jrn_lo), .jrn_hi(jrn_hi), .jrn_tl(jrn_tl), .rc_bank(8'd0), .chr_busy(chr_busy_w), .clk(clk), .rst(rst), .ce(ce), .line(ppu_line), .dot(ppu_dot), .ctrl(ppu_ctrl), .mask(ppu_mask), .v(ppu_v), .fx(ppu_x), .mir_mode(mir_x),
      .anchor_pulse(anchor_pulse), .ev_we(ev_ppu_we), .ev_v6(ev_v6), .ev_x5(ev_x5), .ev_same(ev_nt_same), .ev_addr(ev_ppu_addr), .ev_data(ev_ppu_data),
      .nt_a(xl_nt_a), .nt_d(xl_nt_d), .nt_free(xl_nt_free), .oam_a(xl_oam_a), .oam_d(xl_oam_d), .pal_a(xl_pal_a), .pal_d(xl_pal_d),
      .wr(xl_wr_w), .wa(xl_a_w), .wd(xl_d_w), .ww(xl_w_w), .wready(xw_ready), .conv_done(xl_conv_done), .newest(xl_newest), .frames(xl_frames), .lock_v(lock_v), .lock_i(lock_i), .lock2_v(lock2_v), .lock2_i(lock2_i));
    assign run_ok = xl_conv_done;
  end else begin : g_noxlat
    assign xl_wr_w = 1'b0; assign xl_a_w = 24'd0; assign xl_d_w = 16'd0; assign xl_w_w = 1'b0; assign xl_conv_done = 1'b1; assign xl_newest = 2'd0; assign xl_frames = 8'd0;
    assign chr_busy_w = 1'b0; assign map_dirty = 1'b1; assign jrn_cnt = 8'd0; assign jrn_lo = 8'd0; assign jrn_hi = 8'd0; assign jrn_tl = 11'd0; assign xl_nt_a = 11'd0; assign xl_oam_a = 8'd0; assign xl_pal_a = 5'd0;
    assign run_ok = 1'b1;
  end endgenerate

  // ---- PPU ------------------------------------------------------------------------------------------------
  wire reg_rd_nc = ~we & sel_ppu & (dstate == D_IDLE);
  wire reg_rd = cpu_ce & reg_rd_nc;
  wire reg_wr = cpu_ce & we & (ab[15:13] == 3'b001);
  wire oam_we = (dstate == D_RUN) & ce & didx[0];
  nes_ppu_mirror #(.MM2_EN(0), .MIRROR_VERT(MIRROR_VERT), .S0_APPROX(S0_APPROX), .S0_LINE_OFS(S0_LINE_OFS), .S0_DOT_OFS(S0_DOT_OFS), .RD_OFS(RD_OFS), .VBL_SKEW(VBL_SKEW), .CLR_SKEW(CLR_SKEW), .OVF_OFS(OVF_OFS)) ppu (
    .clk(clk), .rst(rst), .ce(ce), .a12_slot(a12_slot), .a12_none(a12_none),
    .xl_nt_a(xl_nt_a), .xl_nt_d(xl_nt_d), .xl_nt_free(xl_nt_free), .xl_oam_a(xl_oam_a), .xl_oam_d(xl_oam_d), .xl_pal_a(xl_pal_a), .xl_pal_d(xl_pal_d), .xl_chr_en(1'b0), .xl_chr_a(13'd0),   // (FDS) o tradutor nao le CHR (so' CHR-RAM)
   
    .mir_mode(mir_mode), .chr_a0(chr_a0), .chr_d0(chr_d0), .chr_a1(chr_a1), .chr_d1(chr_d1), .chr_ok1(chr_ok1), .reg_rd_nc(reg_rd_nc), .chr_rd_off(1'b0), .reg_rd(reg_rd), .reg_wr(reg_wr), .reg_a(a_eff[2:0]), .reg_wdata(dout), .reg_rdata(ppu_rdata), .nmi(ppu_nmi),
    .oam_dma_we(oam_we), .oam_dma_data(dbyte),
    .ev_ppu_we(ev_ppu_we), .ev_v6(ev_v6), .ev_x5(ev_x5), .ev_nt_same(ev_nt_same), .ev_ppu_addr(ev_ppu_addr), .ev_ppu_data(ev_ppu_data),
    .line(ppu_line), .dot(ppu_dot), .pos(), .frame(ppu_frame), .ctrl(ppu_ctrl), .mask(ppu_mask),
    .v(ppu_v), .t(ppu_t), .fx(ppu_x), .rendering(), .mm_lat(), .anchor_pulse(anchor_pulse));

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
