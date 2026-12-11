// The golden bridge/mapper models and the testbenches these comments cite are not part of this repository.
// Copyright (c) 2012-2013 Ludvig Strigeus
// This program is GPL Licensed. See COPYING for the full license.
//
// Vendored verbatim for sd2snes_nes (Phase -1) from strigeus/fpganes src/nes.v,
// except for this header comment block: the upstream `include "cpu.v"` /
// `include "apu.v"` / `include "ppu.v"` / `include "mmu.v"` directives were
// removed because this project's build (Makefile VSRC list, mirroring every
// other sd2snes_* core) compiles cpu.v/apu.v/ppu.v/mmu.v as separate
// translation units alongside this file instead of textually including them --
// keeping the `include`s here would double-define every module in them.

`ifndef NES_BANDAI_EEP
`ifndef NES_MMC5
`ifndef NES_FDS
`ifndef NES_NO_M1K
`define NES_BANDAI_EEP
`endif
`endif
`endif
`endif

// Sprite DMA Works as follows.
// When the CPU writes to $4014 DMA is initiated ASAP.
// DMA runs for 512 cycles, the first cycle it reads from address
// xx00 - xxFF, into a latch, and the second cycle it writes to $2004.

// Facts:
// 1) Sprite DMA always does reads on even cycles and writes on odd cycles.
// 2) There are 1-2 cycles of cpu_read=1 after cpu_read=0 until Sprite DMA starts (pause_cpu=1, aout_enable=0)
// 3) Sprite DMA reads the address value on the last clock of cpu_read=0

/*

=== DMC State Machine ===

// 
if (dmc_state == 0 && dmc_trigger && cpu_read && !odd_cycle) dmc_state <= 1;
if (dmc_state == 1) dmc_state <= (spr_state[1] ? 3 : 2);
pause_cpu = dmc_state[1] && cpu_read;
if (dmc_state == 2 && cpu_read && !odd_cycle) dmc_state <= 3;
aout_enable = (dmc_state == 3 && !odd_cycle)
dmc_ack     = (dmc_state == 3 && !odd_cycle)
read        = 1
if (dmc_state == 3 && !odd_cycle) dmc_state <= 0;

== Sprite State Machine ==
if (sprite_trigger) { sprite_dma_addr <= data_from_cpu; spr_state <= 1; }
pause_cpu = spr_state[0] && cpu_read;
if (spr_state == 1 && cpu_read && odd_cycle) spr_state <= 3;
if (spr_state == 3 && !odd_cycle) { if (dmc_state == 3) spr_state <= 1; else DO_READ; }
if (spr_state == 3 && odd_cycle) { DO_WRITE; }


// 4) If DMC interrupts Sprite, then it runs on the even cycle, and the odd cycle will be idle (pause_cpu=1, aout_enable=0)
// 5) When DMC triggers && interrupts CPU, there will be 2-3 cycles (pause_cpu=1, aout_enable=0) before DMC DMA starts.
*/


module DmaController(input clk, input ce, input reset,
                     input odd_cycle,               // Current cycle even or odd?
                     input sprite_trigger,          // Sprite DMA trigger?
                     input dmc_trigger,             // DMC DMA trigger?
                     input cpu_read,                // CPU is in a read cycle?
                     input [7:0] data_from_cpu,     // Data written by CPU?
                     input [7:0] data_from_ram,     // Data read from RAM?
                     input [15:0] dmc_dma_addr,     // DMC DMA Address
                     output [15:0] aout,            // Address to access
                     output aout_enable,            // DMA controller wants bus control
                     output read,                   // 1 = read, 0 = write
                     output [7:0] data_to_ram,      // Value to write to RAM
                     output dmc_ack,                // ACK the DMC DMA
                     output pause_cpu);             // CPU is paused
  reg dmc_state;
  reg [1:0] spr_state;
  reg [7:0] sprite_dma_lastval;
  reg [15:0] sprite_dma_addr;     // sprite dma source addr
  wire [8:0] new_sprite_dma_addr = sprite_dma_addr[7:0] + 8'h01;
  always @(posedge clk) if (reset) begin
    dmc_state <= 0;
    spr_state <= 0;    
    sprite_dma_lastval <= 0;
    sprite_dma_addr <= 0;
  end else if (ce) begin
    if (dmc_state == 0 && dmc_trigger && cpu_read && !odd_cycle) dmc_state <= 1;
    if (dmc_state == 1 && !odd_cycle) dmc_state <= 0;
    
    if (sprite_trigger) begin sprite_dma_addr <= {data_from_cpu, 8'h00}; spr_state <= 1; end
    if (spr_state == 1 && cpu_read && odd_cycle) spr_state <= 3;
    if (spr_state[1] && !odd_cycle && dmc_state == 1) spr_state <= 1;
    if (spr_state[1] && odd_cycle) sprite_dma_addr[7:0] <= new_sprite_dma_addr[7:0];
    if (spr_state[1] && odd_cycle && new_sprite_dma_addr[8]) spr_state <= 0;
    if (spr_state[1]) sprite_dma_lastval <= data_from_ram;
  end
  assign pause_cpu = (spr_state[0] || dmc_trigger) && cpu_read;
  assign dmc_ack   = (dmc_state == 1 && !odd_cycle);
  assign aout_enable = dmc_ack || spr_state[1];
  assign read = !odd_cycle;
  assign data_to_ram = sprite_dma_lastval;
  assign aout = dmc_ack ? dmc_dma_addr : !odd_cycle ? sprite_dma_addr : 16'h2004;
endmodule

// Multiplexes accesses by the PPU and the PRG into a single memory, used for both
// ROM and internal memory.
// PPU has priority, its read/write will be honored asap, while the CPU's reads
// will happen only every second cycle when the PPU is idle.
// Data read by PPU will be available on the next clock cycle.
// Data read by CPU will be available within at most 2 clock cycles.

module MemoryMultiplex(input clk, input ce,
                       input [21:0] prg_addr, input prg_read, input prg_write, input [7:0] prg_din,
                       input [21:0] chr_addr, input chr_read, input chr_write, input [7:0] chr_din,
                       // Access signals for the SRAM.
                       output [21:0] memory_addr,   // address to access
                       output memory_read_cpu,      // read into CPU latch
                       output memory_read_ppu,      // read into PPU latch
                       output memory_write,         // is a write operation
                       output [7:0] memory_dout);
  reg saved_prg_read, saved_prg_write;
  assign memory_addr = (chr_read || chr_write) ? chr_addr : prg_addr;
  assign memory_write = (chr_read || chr_write) ? chr_write : saved_prg_write;
  assign memory_read_ppu = chr_read;
  assign memory_read_cpu = !(chr_read || chr_write) && (prg_read || saved_prg_read);
  assign memory_dout = chr_write ? chr_din : prg_din;
  always @(posedge clk) if (ce) begin
    if (chr_read || chr_write) begin
      saved_prg_read <= prg_read || saved_prg_read;
      saved_prg_write <= prg_write || saved_prg_write;
    end else begin
      saved_prg_read <= 0;
      saved_prg_write <= prg_write;
    end
  end
endmodule


module NES(input clk, input reset, input ce,
           input [31:0] mapper_flags,
           output [15:0] sample, // sample generated from APU
           output [5:0] color,  // pixel generated from PPU
           output joypad_strobe,// Set to 1 to strobe joypads. Then set to zero to keep the value.
           output [1:0] joypad_clock, // Set to 1 for each joypad to clock it.
           input [1:0] joypad_data, // Data for each joypad.
           input [4:0] audio_channels, // Enabled audio channels

           
           // Access signals for the SRAM.
           output [21:0] memory_addr,   // address to access
           output memory_read_cpu,      // read into CPU latch
           input [7:0] memory_din_cpu,  // next cycle, contents of latch A (CPU's data)
           output memory_read_ppu,      // read into CPU latch
           input [7:0] memory_din_ppu,  // next cycle, contents of latch B (PPU's data)
           output memory_write,         // is a write operation
           output [7:0] memory_dout,
           
           output [8:0] cycle,
           output [8:0] scanline,
           
           output reg [31:0] dbgadr,
           output [1:0] dbgctr,

           // sd2snes: CPU debug state as real ports (Quartus cannot
           // synthesize hierarchical references like core.cpu.PC)
           output [59:0] dbg_cpu,      // {IsResetInterrupt, State, P, SP, Y, X, A, PC}
           output dbg_apu_ce,
           output dbg_pause_cpu,

           // sd2snes video-bridge Class B taps (threaded from PPU; molde dbg_cpu).
           // Registered INSIDE ppu.v (timing isolation -- see ppu.v's
           // "registered output stage"); the we strobes are ce-qualified pulses.
           output        ppu_tap_pal_we,
           output [4:0]  ppu_tap_pal_idx,
           output [5:0]  ppu_tap_pal_val,
           output [14:0] ppu_tap_loopy_t,
           output [2:0]  ppu_tap_fine_x,
           output        ppu_tap_loopy_w,   // $2005/$2006 write toggle (0 = pair complete)
           output [7:0]  ppu_tap_ppuctrl,
           output [7:0]  ppu_tap_ppumask,
           // sd2snes bridge tap: CPU-side shadow of loopy_V + write strobe.
           // The vertical half of a mid-frame split lives in V, and only a
           // $2006 pair puts it there -- a $2005 pair moves T alone.  See
           // nes_split_capture.v's _eff_t note.
           output [14:0] ppu_tap_loopy_v,
           output        ppu_tap_loopy_v_we,

           // OAM port B, lent to the video bridge (the OAM array is an M9K
           // inside the PPU; see nes_oamram in nes_bridge.v)
           input  [8:0]  oamb_a,
           input         oamb_we,
           input  [7:0]  oamb_d,
           output [7:0]  oamb_q,

           // sd2snes video-bridge Class A tap: the memory-bus WRITE, registered
           // IN-CORE.  Same 1:1 event stream as sampling ROM_BUS_WRQ on the
           // wrap side (spec SS2.1/SS12 names the bus; deviation documented):
           // memory_dout's cone includes `din`/`dbus`, combinationally
           // reachable from the RENDER pixel pipe via the $2007 palette
           // readback (see ppu.v's registered-output-stage comment) -- a
           // ~22.5ns cone that must terminate in ce-gated NES-domain registers
           // (main.sdc {*|NES:core|*} multicycle), never free-running ones.
           // 1:1 correctness: nes_wrap services every memory request BEFORE
           // pulsing ce, and MemoryMultiplex clears the request ON that ce --
           // so at each ce edge, memory_write=1 iff the just-serviced
           // transaction was a write, memory_addr/memory_dout still held.
           output reg        tapA_we,     // 1-CLK2 pulse, 1 per bus write
           output reg [21:0] tapA_addr,
           output reg [7:0]  tapA_data,

           // sd2snes video-bridge joypad taps: strobe/clock LEVELS re-registered
           // in-core under ce (joypad_strobe includes cpu_dout[0] -> same deep
           // din/dbus cone).  The bridge edge-detects the registered levels,
           // matching the canonical fpganes top-level consumer (shifts on the
           // FALLING edge of joypad_clock).
           output reg        tapJ_strobe,
           output reg [1:0]  tapJ_clock,

           // sd2snes video-bridge CHR-bank snapshot (registered in mmu.v's
           // MultiMapper; slot/bank convention documented there -- matches
           // the golden mapper model's chr_slots(), the golden's CMD_CHR_BANK
           // source.  slot0 is always present; the consumer ties s0_present=1.)
           output        chr_snap_s1_present,
           output [7:0]  chr_snap_s0_bank,
           output [7:0]  chr_snap_s1_bank,

           // sd2snes video-bridge NT-arrangement snapshot (v2.0a; registered in
           // mmu.v's MultiMapper -- the DYNAMIC mirror mode as the protocol
           // NTARR code, replacing the static mapper_flags[14] the wrap fed).
           output [1:0]  nt_snap_arr,

           // sd2snes video-bridge NT-CODE snapshot (Fase 3; registered in
           // mmu.v's MultiMapper).  Bit k = the physical CIRAM page of logical
           // nametable k -- a SUPERSET of nt_snap_arr, which collapses the four
           // pages into a 2-bit arrangement enum and cannot name the codes the
           // eight-1KB-window family reaches (mappers 95/118/154/163).
           output [3:0]  nt_snap_code,

           // sd2snes video-bridge CHR WINDOW VECTOR snapshot (v2.5; registered
           // in mmu.v's MultiMapper).  Mapper 4 / MMC3 only: the eight 1KB
           // windows the PPU sees, window k in [k*8 +: 8], already normalized
           // for chr_a12_invert and masked by the CHR size class.  `_en` says
           // the active mapper publishes it (the bridge's emission gate for
           // CMD_CHR_STATE8 $14 / CMD_CHR_SPLITS8 $15); `_flags` is the $14
           // flags byte (bit0 = CHR-RAM).
           output [63:0] chr_snap_win,
           output [7:0]  chr_snap_win_flags,
           output        chr_snap_win_en
`ifdef NES_MMC5
           // MMC5 video-bridge state (NES_MMC5 variant; see nes_m5_capture.v):
           // display-start baseline, register-write event log, count, overflow.
           , output        m5_en,
           output [175:0] m5_base,
           output [167:0] m5_ev,
           output [3:0]   m5_cnt,
           output         m5_ovf
`endif
`ifdef NES_FDS
           // Famicom Disk System (NES_FDS variant; see sd2snes_nes_fds/mmu_fds.v):
           // the SNES pad as the renderer writes it (NES_CTRL_P1: the low byte
           // is the NES pad, the high byte the SNES-only buttons, for the side
           // change on L), and the drive's port to the disk sides in PSRAM,
           // served by nes_wrap between the core's own accesses.
           , input  [15:0] fds_pad,
           output [19:0]  fds_dk_a,
           output         fds_dk_en,
           input  [7:0]   fds_dk_d,
           input          fds_dk_ok,
           output         fds_dw_req,
           output [19:0]  fds_dw_a,
           output [15:0]  fds_dw_d,
           output         fds_dw_w,
           input          fds_dw_busy
`endif
`ifdef NES_BANDAI_EEP
           , output [7:0] ee_ra,
           output         ee_ren,
           input  [7:0]   ee_rd,
           input          ee_rok,
           output         ee_wreq,
           output [7:0]   ee_wa,
           output [7:0]   ee_wd
`endif
           );
  reg [7:0] from_data_bus;
  wire [7:0] cpu_dout;
  wire odd_or_even; // Is this an odd or even clock cycle?

  // The CPU runs at one third the speed of the PPU.
  // CPU is clocked at cycle #2. PPU is clocked at cycle #0, #1, #2.
  // CPU does its memory I/O on cycle #0. It will be available in time for cycle #2.
  reg [1:0] cpu_cycle_counter;
  always @(posedge clk) begin
    if (reset)
      cpu_cycle_counter <= 0;
    else if (ce)
      cpu_cycle_counter <= (cpu_cycle_counter == 2) ? 0 : cpu_cycle_counter + 1;
  end

  // Sample the NMI flag on cycle #0, otherwise if NMI happens on cycle #0 or #1,
  // the CPU will use it even though it shouldn't be used until the next CPU cycle.
  wire nmi;
  reg nmi_active;
  always @(posedge clk) begin
    if (reset)
      nmi_active <= 0;
    else if (ce && cpu_cycle_counter == 0)
      nmi_active <= nmi;
  end

  wire apu_ce =        ce && (cpu_cycle_counter == 2);

  // -- CPU
  wire [15:0] cpu_addr;
  wire cpu_mr, cpu_mw;
  wire pause_cpu;
  reg apu_irq_delayed;
  reg mapper_irq_delayed;
  CPU cpu(clk, apu_ce && !pause_cpu, reset, from_data_bus, apu_irq_delayed | mapper_irq_delayed, nmi_active, cpu_dout, cpu_addr, cpu_mr, cpu_mw, dbg_cpu);
  assign dbg_apu_ce    = apu_ce;
  assign dbg_pause_cpu = pause_cpu;

  // -- DMA
  wire [15:0] dma_aout;
  wire dma_aout_enable;
  wire dma_read;
  wire [7:0] dma_data_to_ram;
  wire apu_dma_request, apu_dma_ack;
  wire [15:0] apu_dma_addr;

  // Determine the values on the bus outgoing from the CPU chip (after DMA / APU)
  wire [15:0] addr = dma_aout_enable ? dma_aout : cpu_addr;
  wire [7:0]  dbus = dma_aout_enable ? dma_data_to_ram : cpu_dout;
  wire mr_int      = dma_aout_enable ? dma_read : cpu_mr;
  wire mw_int      = dma_aout_enable ? !dma_read : cpu_mw;

  DmaController dma(clk, apu_ce, reset, 
                    odd_or_even,                    // Even or odd cycle
                    (addr == 'h4014 && mw_int),     // Sprite trigger
                    apu_dma_request,                // DMC Trigger
                    cpu_mr,                         // CPU in a read cycle?
                    cpu_dout,                       // Data from cpu
                    from_data_bus,                  // Data from RAM etc.
                    apu_dma_addr,                   // DMC addr
                    dma_aout,
                    dma_aout_enable, 
                    dma_read,
                    dma_data_to_ram,
                    apu_dma_ack,
                    pause_cpu);

  // -- Audio Processing Unit  
  wire apu_cs = addr >= 'h4000 && addr < 'h4018;
  wire [7:0] apu_dout;
  wire apu_irq;
`ifdef NES_FDS
  // FDS: the 2A03 and the disk's wave channel (mmu_fds.v) are summed below
  wire [15:0] apu_sample;
  wire [15:0] fds_sample;
`endif
  APU apu(clk, apu_ce, reset,
          addr[4:0], dbus, apu_dout, 
          mw_int && apu_cs, mr_int && apu_cs,
          audio_channels,
`ifdef NES_FDS
          apu_sample,
`else
          sample,
`endif
          apu_dma_request,
          apu_dma_ack,
          apu_dma_addr,
          from_data_bus,
          odd_or_even,
          apu_irq);

  // Joypads are mapped into the APU's range.
  wire joypad1_cs = (addr == 'h4016);
  wire joypad2_cs = (addr == 'h4017);
  assign joypad_strobe = (joypad1_cs && mw_int && cpu_dout[0]);
  assign joypad_clock =  {joypad2_cs && mr_int, joypad1_cs && mr_int};

      
  // -- PPU
  // PPU _reads_ need to happen on the same cycle the cpu runs on, to guarantee we
  // see proper values of register $2002.
  wire mr_ppu     = mr_int && (cpu_cycle_counter == 2);
  wire mw_ppu     = mw_int && (cpu_cycle_counter == 0);
  wire ppu_cs = addr >= 'h2000 && addr < 'h4000;
  wire [7:0] ppu_dout;           // Data from PPU to CPU
  wire chr_read, chr_write;      // If PPU reads/writes from VRAM
  wire [13:0] chr_addr;          // Address PPU accesses in VRAM
  wire [7:0] chr_from_ppu;       // Data from PPU to VRAM
  wire [7:0] chr_to_ppu;
  wire [19:0] mapper_ppu_flags;  // PPU flags for mapper cheating
  PPU ppu(clk, ce, reset, color, dbus, ppu_dout, addr[2:0],
          ppu_cs && mr_ppu, ppu_cs && mw_ppu,
          nmi,
          chr_read, chr_write, chr_addr, chr_to_ppu, chr_from_ppu,
          scanline, cycle, mapper_ppu_flags,
          ppu_tap_pal_we, ppu_tap_pal_idx, ppu_tap_pal_val,
          ppu_tap_loopy_t, ppu_tap_fine_x, ppu_tap_loopy_w, ppu_tap_ppuctrl, ppu_tap_ppumask,
          ppu_tap_loopy_v, ppu_tap_loopy_v_we,
          oamb_a, oamb_we, oamb_d, oamb_q);

  // -- Memory mapping logic
  wire [15:0] prg_addr = addr;
  wire [7:0] prg_din = dbus;
  wire prg_read = mr_int && (cpu_cycle_counter == 0) && !apu_cs && !ppu_cs;
  wire prg_write = mw_int && (cpu_cycle_counter == 0) && !apu_cs && !ppu_cs;
  wire prg_allow, vram_a10, vram_ce, chr_allow;
  wire [21:0] prg_linaddr, chr_linaddr;
  wire [7:0] prg_dout_mapper, chr_from_ppu_mapper;
  wire cart_ce = (cpu_cycle_counter == 0) && ce;
  wire mapper_irq;
  wire has_chr_from_ppu_mapper;
  MultiMapper multi_mapper(clk, cart_ce, ce, reset, mapper_ppu_flags, mapper_flags,
                           prg_addr, prg_linaddr, prg_read, prg_write, prg_din, prg_dout_mapper, from_data_bus, prg_allow,
                           chr_read, chr_addr, chr_linaddr, chr_from_ppu_mapper, has_chr_from_ppu_mapper, chr_allow, vram_a10, vram_ce, mapper_irq,
                           chr_snap_s1_present, chr_snap_s0_bank, chr_snap_s1_bank,
                           chr_snap_win, chr_snap_win_flags, chr_snap_win_en, nt_snap_arr,
                           nt_snap_code
`ifdef NES_MMC5
                           , chr_write, chr_from_ppu, apu_ce && !pause_cpu, m5_en, m5_base, m5_ev, m5_cnt, m5_ovf
`endif
`ifdef NES_FDS
                           , fds_pad, fds_sample,
                           fds_dk_a, fds_dk_en, fds_dk_d, fds_dk_ok,
                           fds_dw_req, fds_dw_a, fds_dw_d, fds_dw_w, fds_dw_busy
`endif
`ifdef NES_BANDAI_EEP
                           , ee_ra, ee_ren, ee_rd, ee_rok, ee_wreq, ee_wa, ee_wd
`endif
                           );
`ifdef NES_FDS
  // The mix, registered on the CPU cycle like the APU's own lookup: half of the
  // 17-bit sum, so the loudest FDS note (about 2.4 times a full 2A03 square,
  // NESdev "FDS audio") on top of loud 2A03 music never wraps.  The whole FDS
  // core is therefore 6 dB below the NES cores (nes_wrap's gain is shared).
  reg [15:0] fds_mix;
  wire [16:0] fds_sum = {1'b0, apu_sample} + {1'b0, fds_sample};
  always @(posedge clk) if (reset) fds_mix <= 16'd0; else if (apu_ce) fds_mix <= fds_sum[16:1];
  assign sample = fds_mix;
`endif
  assign chr_to_ppu = has_chr_from_ppu_mapper ? chr_from_ppu_mapper : memory_din_ppu;
                             
  // Mapper IRQ seems to be delayed by one PPU clock.   
  // APU IRQ seems delayed by one APU clock.
  always @(posedge clk) if (reset) begin
    mapper_irq_delayed <= 0;
    apu_irq_delayed <= 0;
  end else begin
    if (ce)
      mapper_irq_delayed <= mapper_irq;
    if (apu_ce)
      apu_irq_delayed <= apu_irq;
  end
   
  // -- Multiplexes CPU and PPU accesses into one single RAM
  MemoryMultiplex mem(clk, ce, prg_linaddr, prg_read && prg_allow, prg_write && prg_allow, prg_din, 
                               chr_linaddr, chr_read,              chr_write && (chr_allow || vram_ce), chr_from_ppu,
                               memory_addr, memory_read_cpu, memory_read_ppu, memory_write, memory_dout);

  always @* begin
    if (apu_cs) begin
      if (joypad1_cs)
        from_data_bus = {7'b0100000, joypad_data[0]};
      else if (joypad2_cs)
        from_data_bus = {7'b0100000, joypad_data[1]};
      else
        from_data_bus = apu_dout;
    end else if (ppu_cs) begin
      from_data_bus = ppu_dout;
    end else if (prg_allow) begin
      from_data_bus = memory_din_cpu;
    end else begin
      from_data_bus = prg_dout_mapper;
    end
  end

  // sd2snes video-bridge taps: registered output stage (see port comments).
  // Single always block (one driver per reg -- a known gotcha, two always
  // blocks on the same reg simulate but do not synthesize).
  initial begin
    tapA_we = 0;
    tapJ_strobe = 0;
    tapJ_clock = 0;
  end
  always @(posedge clk) begin
    tapA_we <= ce && memory_write;
    if (ce) begin
      tapA_addr   <= memory_addr;
      tapA_data   <= memory_dout;
      // tapJ_strobe is the REAL 2A03 OUT0 latch, not fpganes's joypad_strobe
      // PULSE: the upstream wire is only high during the $4016 write cycle,
      // so a game that leaves strobe high and keeps reading would see the
      // shift register advance instead of continuous reload (real-NES strobe
      // semantics: OUT0 level held until the next write; every read returns
      // the A bit while high).  Latch the written bit here -- caught by the
      // strobe-high series of a joypad testbench; the core itself never
      // consumes joypad_strobe, so upstream behavior is untouched.
      if (joypad1_cs && mw_int) tapJ_strobe <= cpu_dout[0];
      tapJ_clock  <= joypad_clock;
    end
  end

endmodule
