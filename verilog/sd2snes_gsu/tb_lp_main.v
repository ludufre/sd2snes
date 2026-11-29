`timescale 1ns / 1ps
// Testbench for the Link Play map of the gsu core on the REAL main.v (address.v, cheat.v,
// mcu_cmd.v, spi.v, sd_dma.v, dac.v, msu.v, regshadow.v as built), with stubs only for the
// vendor IPs and for the GSU (tb_lp_stubs.v: a request generator that keeps the PSRAM busy
// and checks every word it reads).  The MCU side is the real SPI protocol of the firmware
// (set address, 0x88/0x98 bursts with MCU_RDY, snescmd 0xD0/0xD2, config read 0xF9).
//
// The SNES bus runs on its own master clock (21.477 MHz, optionally detuned by +ppm) with a
// free phase against CLK2, and every timing knob of a CPU cycle is a plusarg the run script
// sweeps: +phase (ns, CLK2 vs SNES), +tad (address delay after PHI2 falls), +lo8 (master
// clocks of PHI2 low in an 8-clock cycle, 3..5), +lo6 (6-clock cycle, 2..3), +wrd (/WR after
// PHI2 rises), +wdat (write data after PHI2 rises), +ppm.
//
// Models outside the FPGA: a 70 ns asynchronous PSRAM (tAA, tWP, tAW, tDW checked on every
// write; data X until tAA after an address change), pad/board delays (+tout FPGA -> PSRAM,
// +tin PSRAM -> FPGA, +tls FPGA -> level shifter -> SNES), a bus-hold SNES data bus and the
// '245 level shifter driven by SNES_DATABUS_OE/DIR.  +tskew (ns) splits the pad delay of
// ROM_WE (tout - tskew) from the one of the address pins (ROM_ADDR/BHE/BLE: tout; a
// negative skew makes WE the slow one): the gsulp fit has STATE -> ROM_ADDR up to 20.1 ns
// against bus_busy_d -> ROM_WE from 11.7 ns, i.e. ~8.4 ns of skew at the gate opening
// (+tout=20 +tin=3 +tskew=8.4 is that fit; tout + tin <= 23 is what the GSU's own slot allows).  +tas (ns,
// default 5) is the address setup the PSRAM pins must see before WE falls on a non-MCU
// write: the PSRAM itself asks 0, the 5 ns stand for what the Spartan-3 trce leaves out
// (DCM jitter 0.75 ns p-p, clock uncertainty, board skew between the address lines and WE).  The PSRAM drives ROM_DATA with PULL
// strength, so a STRONG value on that net is always the FPGA (that is how "the FPGA drives
// ROM_DATA during a GSU/MCU read" is caught without looking inside main.v).
//
// Assertions (fail the run):
//   A1 ROM_WE low => ROM_ADDR is the translated address of the SNES write in flight (or the
//      MCU write slot) and does not move while WE is low; WE low >= tWP; tAW
//   A2 the FPGA never drives ROM_DATA while the arbiter is in a GSU or MCU read slot
//   A3 every GSU word (stub) and every MCU byte (SPI) equals the memory model
//   A4 the SNES byte on ROM_DATA is stable tDW before WE rises, and it is the right byte
//   A5 every SNES read of the window / BRAM / ROM returns the model value, stable from
//      tsu before PHI2 falls to thold after (slow 8-clock cycles; +fast=1 only reports)
//   A6 no PSRAM cell outside the window (and the MCU test area) is ever written; every
//      SNES window write lands exactly once
//   A7 the yield holds while the SNES runs code from the window: no SNES cycle gives the
//      GSU more than the two grants of the yielded scheme (SNES_PULSE_end + the
//      SNES_cycle_start one of a non-PSRAM cycle)
//   A9 no bus fight: the FPGA never drives ROM_DATA (RAM_DATA) while ROM_WE (RAM_WE) is high,
//      except the tail of up to 2 CLK2 after a write's WE rises (ROM_OE/RAM_OE are tied low,
//      so with WE high the memory drives the bus too); LPMAP builds
//   A8 bandwidth: the GSU still gets a slot at least every 17 SNES cycles while the SNES
//      runs from the window, and back-to-back slots (>= 3 in an 8-clock cycle) once the
//      16-cycle count has run out
//   plus scenario checks: map_r from SNES and MCU, the capability probe, the $2C00 twin,
//   $2DB2 never writable, cheat.v deaf to the twin during the unlock tail, the yield count.
//
// +equiv=1 (map closed): a second copy of the core from the commit before the map (main_h,
// made by tb_lp_run.sh) runs on the same stimulus and every FPGA pin is compared on every
// CLK2; with LPMAP the only allowed difference is the write gate, and only in the direction
// "the new core holds the SNES write, the old one writes" (ROM_WE high against low, ROM_DATA
// not driven against driven, while IS_PATCH and a GSU/MCU slot holds the bus); without LPMAP
// nothing may differ.

`define TB tb_lp_main

module tb_lp_main;

// ------------------------------------------------------------------ parameters
real T_CLK2, M, PHASE, TAD, WRD, WDAT, PPM, TOUT, TIN, TLS, TSKEW, TSKEW_A, TSKEW_W, T_AS;
real T_AA, T_WP, T_AW, T_DW, T_SU, T_HOLD;
integer LO8, LO6, SEED, SEED0, EQUIV, FAST, VERBOSE, NRUN, RFSH;
initial begin
`ifdef MK2
  T_CLK2 = 11.640;   // 85.91 MHz (DCM of the Mk.II)
`else
  T_CLK2 = 11.646;   // 85.87 MHz (PLL of the Mk.III)
`endif
  if (!$value$plusargs("phase=%f", PHASE)) PHASE = 0.0;
  if (!$value$plusargs("tad=%f", TAD)) TAD = 15.0;
  if (!$value$plusargs("wrd=%f", WRD)) WRD = 10.0;
  if (!$value$plusargs("wdat=%f", WDAT)) WDAT = 20.0;
  if (!$value$plusargs("ppm=%f", PPM)) PPM = 0.0;
  if (!$value$plusargs("tout=%f", TOUT)) TOUT = 8.0;
  if (!$value$plusargs("tin=%f", TIN)) TIN = 6.0;
  if (!$value$plusargs("tls=%f", TLS)) TLS = 10.0;
  if (!$value$plusargs("tskew=%f", TSKEW)) TSKEW = 0.0;
  if (!$value$plusargs("tas=%f", T_AS)) T_AS = 5.0;
  TSKEW_A = (TSKEW > 0.0) ? TSKEW : 0.0;    // how far ROM_WE runs ahead of the address pins
  TSKEW_W = -TSKEW;                         // added to tout for ROM_WE
  if (TOUT + TSKEW_W < 0.0) begin $display("tskew %0.1f > tout %0.1f", TSKEW, TOUT); $finish; end
  if (!$value$plusargs("lo8=%d", LO8)) LO8 = 4;
  if (!$value$plusargs("lo6=%d", LO6)) LO6 = 2;
  if (!$value$plusargs("seed=%d", SEED)) SEED = 1;
  SEED0 = SEED;
  if (!$value$plusargs("equiv=%d", EQUIV)) EQUIV = 0;
  if (!$value$plusargs("fast=%d", FAST)) FAST = 0;
  if (!$value$plusargs("v=%d", VERBOSE)) VERBOSE = 0;
  if (!$value$plusargs("n=%d", NRUN)) NRUN = 40;
  if (!$value$plusargs("rfsh=%d", RFSH)) RFSH = 0;
  M = 46.5614 * (1.0 + PPM * 1.0e-6);   // SNES master clock
  T_AA = 70.0; T_WP = 45.0; T_AW = 60.0; T_DW = 25.0;   // 70 ns PSRAM
  T_SU = 15.0;     // 65C816 read setup + board
  T_HOLD = 5.0;
end

// ------------------------------------------------------------------ clocks
reg CLKIN = 1'b0;
initial begin #(0.001); #(PHASE); forever #(T_CLK2 / 2.0) CLKIN = ~CLKIN; end
reg SNES_SYSCLK = 1'b0;
initial begin #(0.001); forever #(M / 2.0) SNES_SYSCLK = ~SNES_SYSCLK; end

// ------------------------------------------------------------------ DUT pins
reg  [23:0] SNES_ADDR_IN = 24'h000000;
reg         SNES_READ_IN = 1'b1, SNES_WRITE_IN = 1'b1, SNES_ROMSEL_IN = 1'b1;
reg         SNES_CPU_CLK_IN = 1'b0, SNES_REFRESH = 1'b0;
reg  [7:0]  SNES_PA_IN = 8'hFF;
reg         SNES_PARD_IN = 1'b1, SNES_PAWR_IN = 1'b1;
reg         SPI_MOSI = 1'b0, SPI_SS = 1'b1, SPI_SCK = 1'b0;
wire [3:0]  SD_DAT = 4'hF;
wire        SD_CMD, SD_CLK;
pullup(SD_CMD); pullup(SD_CLK);

// GSU stub controls (read by tb_lp_stubs.v through `TB)
reg gsu_ron = 1'b0, gsu_go = 1'b0, gsu_req_en = 1'b0, gsu_gap_rand = 1'b0;
integer gsu_seed;
initial gsu_seed = 32'h1234 ^ SEED;

`ifdef MK2
 `define ROMA_W 23
`else
 `define ROMA_W 22
`endif

wire [`ROMA_W-1:0] ROM_ADDR;
wire ROM_WE, ROM_OE, ROM_BHE, ROM_BLE;
wire [15:0] ROM_DATA;
wire [7:0]  SNES_DATA, RAM_DATA;
wire [18:0] RAM_ADDR;
wire RAM_OE, RAM_WE, SNES_IRQ, SNES_DATABUS_OE, SNES_DATABUS_DIR, MCU_RDY, SPI_MISO;
wire DAC_MCLK, DAC_LRCK, DAC_SDOUT;
`ifdef MK2
wire ROM_CE, p113_out;
wire [22:0] waddr = ROM_ADDR;
`else
wire ROM_1CE, ROM_2CE, ROM_ZZ, PM6_out, PN6_out;
wire [22:0] waddr = {ROM_ADDR, ROM_1CE};   // ROM_1CE = byte address bit 1 (main.v ROM_ADDR22)
`endif

main dut(
`ifdef MK2
  .ROM_ADDR(ROM_ADDR), .ROM_CE(ROM_CE), .MCU_OVR(1'b1), .p113_out(p113_out),
`else
  .SNES_CIC_CLK(1'b0), .ROM_ADDR(ROM_ADDR), .ROM_1CE(ROM_1CE), .ROM_2CE(ROM_2CE), .ROM_ZZ(ROM_ZZ),
  .PM6_out(PM6_out), .PN6_out(PN6_out), .PT5_in(1'b0),
`endif
  .CLKIN(CLKIN), .SNES_ADDR_IN(SNES_ADDR_IN), .SNES_READ_IN(SNES_READ_IN),
  .SNES_WRITE_IN(SNES_WRITE_IN), .SNES_ROMSEL_IN(SNES_ROMSEL_IN), .SNES_DATA(SNES_DATA),
  .SNES_CPU_CLK_IN(SNES_CPU_CLK_IN), .SNES_REFRESH(SNES_REFRESH), .SNES_IRQ(SNES_IRQ),
  .SNES_DATABUS_OE(SNES_DATABUS_OE), .SNES_DATABUS_DIR(SNES_DATABUS_DIR),
  .SNES_SYSCLK(SNES_SYSCLK), .SNES_PA_IN(SNES_PA_IN), .SNES_PARD_IN(SNES_PARD_IN),
  .SNES_PAWR_IN(SNES_PAWR_IN), .ROM_DATA(ROM_DATA), .ROM_OE(ROM_OE), .ROM_WE(ROM_WE),
  .ROM_BHE(ROM_BHE), .ROM_BLE(ROM_BLE), .RAM_DATA(RAM_DATA), .RAM_ADDR(RAM_ADDR),
  .RAM_OE(RAM_OE), .RAM_WE(RAM_WE), .SPI_MOSI(SPI_MOSI), .SPI_MISO(SPI_MISO),
  .SPI_SS(SPI_SS), .SPI_SCK(SPI_SCK), .MCU_RDY(MCU_RDY), .DAC_MCLK(DAC_MCLK),
  .DAC_LRCK(DAC_LRCK), .DAC_SDOUT(DAC_SDOUT), .SD_DAT(SD_DAT), .SD_CMD(SD_CMD), .SD_CLK(SD_CLK)
);
// shorter "SNES dead" detection than the 1 ms of the hardware, so a reset fits the run
defparam dut.SNES_DEAD_TIMEOUT = 17'd3000;
`ifdef MK2
`ifndef LPMAP
// the plain Mk.II core has the PSRAM refresh watch (PSRAM_RFSH): the pin-for-pin equivalence
// with the old core holds with the watch kept idle; +rfsh=1 runs check the watch itself
initial begin #(0.002); if (EQUIV && !RFSH) force dut.rfsh_due = 1'b0; end
`endif
`endif
// registers the RTL leaves without an initial value (FPGA flip-flops power up 0)
initial begin
  dut.snes_spi.SSELSCKr = 3'b000;
  dut.snes_sd_dma.SD_DMA_STATUSr = 1'b0;
  dut.snes_mcu_cmd.SD_DMA_TGTr = 2'b00;
end

`ifdef MK2
wire rom_ce_n = ROM_CE;
`else
wire rom_ce_n = 1'b0;
`endif
psram_model #(.INST(0)) psr0(.waddr(waddr), .we_n(ROM_WE), .ce_n(rom_ce_n), .bhe_n(ROM_BHE), .ble_n(ROM_BLE), .data(ROM_DATA));
lshift_model #(.INST(0)) ls0(.fpga_side(SNES_DATA), .oe_n(SNES_DATABUS_OE), .dir(SNES_DATABUS_DIR));
// the GSU RAM chip is not under test: a weak keeper so RAM_DATA never floats into X
assign (weak1, weak0) RAM_DATA = 8'h00;

`ifdef EQUIV_BUILD
// ------------------------------------------------------------------ the old core
wire [`ROMA_W-1:0] H_ROM_ADDR;
wire H_ROM_WE, H_ROM_OE, H_ROM_BHE, H_ROM_BLE;
wire [15:0] H_ROM_DATA;
wire [7:0]  H_SNES_DATA, H_RAM_DATA;
wire [18:0] H_RAM_ADDR;
wire H_RAM_OE, H_RAM_WE, H_SNES_IRQ, H_SNES_DATABUS_OE, H_SNES_DATABUS_DIR, H_MCU_RDY, H_SPI_MISO;
wire H_DAC_MCLK, H_DAC_LRCK, H_DAC_SDOUT;
wire [3:0] H_SD_DAT = 4'hF;
wire H_SD_CMD, H_SD_CLK;
pullup(H_SD_CMD); pullup(H_SD_CLK);
`ifdef MK2
wire H_ROM_CE, H_p113_out;
wire [22:0] h_waddr = H_ROM_ADDR;
`else
wire H_ROM_1CE, H_ROM_2CE, H_ROM_ZZ, H_PM6_out, H_PN6_out;
wire [22:0] h_waddr = {H_ROM_ADDR, H_ROM_1CE};
`endif
main_h duth(
`ifdef MK2
  .ROM_ADDR(H_ROM_ADDR), .ROM_CE(H_ROM_CE), .MCU_OVR(1'b1), .p113_out(H_p113_out),
`else
  .SNES_CIC_CLK(1'b0), .ROM_ADDR(H_ROM_ADDR), .ROM_1CE(H_ROM_1CE), .ROM_2CE(H_ROM_2CE), .ROM_ZZ(H_ROM_ZZ),
  .PM6_out(H_PM6_out), .PN6_out(H_PN6_out), .PT5_in(1'b0),
`endif
  .CLKIN(CLKIN), .SNES_ADDR_IN(SNES_ADDR_IN), .SNES_READ_IN(SNES_READ_IN),
  .SNES_WRITE_IN(SNES_WRITE_IN), .SNES_ROMSEL_IN(SNES_ROMSEL_IN), .SNES_DATA(H_SNES_DATA),
  .SNES_CPU_CLK_IN(SNES_CPU_CLK_IN), .SNES_REFRESH(SNES_REFRESH), .SNES_IRQ(H_SNES_IRQ),
  .SNES_DATABUS_OE(H_SNES_DATABUS_OE), .SNES_DATABUS_DIR(H_SNES_DATABUS_DIR),
  .SNES_SYSCLK(SNES_SYSCLK), .SNES_PA_IN(SNES_PA_IN), .SNES_PARD_IN(SNES_PARD_IN),
  .SNES_PAWR_IN(SNES_PAWR_IN), .ROM_DATA(H_ROM_DATA), .ROM_OE(H_ROM_OE), .ROM_WE(H_ROM_WE),
  .ROM_BHE(H_ROM_BHE), .ROM_BLE(H_ROM_BLE), .RAM_DATA(H_RAM_DATA), .RAM_ADDR(H_RAM_ADDR),
  .RAM_OE(H_RAM_OE), .RAM_WE(H_RAM_WE), .SPI_MOSI(SPI_MOSI), .SPI_MISO(H_SPI_MISO),
  .SPI_SS(SPI_SS), .SPI_SCK(SPI_SCK), .MCU_RDY(H_MCU_RDY), .DAC_MCLK(H_DAC_MCLK),
  .DAC_LRCK(H_DAC_LRCK), .DAC_SDOUT(H_DAC_SDOUT), .SD_DAT(H_SD_DAT), .SD_CMD(H_SD_CMD), .SD_CLK(H_SD_CLK)
);
defparam duth.SNES_DEAD_TIMEOUT = 17'd3000;
defparam duth.snes_gsu.INST = 1;
initial begin
  duth.snes_spi.SSELSCKr = 3'b000;
  duth.snes_sd_dma.SD_DMA_STATUSr = 1'b0;
  duth.snes_mcu_cmd.SD_DMA_TGTr = 2'b00;
end
`ifdef MK2
wire h_rom_ce_n = H_ROM_CE;
`else
wire h_rom_ce_n = 1'b0;
`endif
psram_model #(.INST(1)) psr1(.waddr(h_waddr), .we_n(H_ROM_WE), .ce_n(h_rom_ce_n), .bhe_n(H_ROM_BHE), .ble_n(H_ROM_BLE), .data(H_ROM_DATA));
lshift_model #(.INST(1)) ls1(.fpga_side(H_SNES_DATA), .oe_n(H_SNES_DATABUS_OE), .dir(H_SNES_DATABUS_DIR));
assign (weak1, weak0) H_RAM_DATA = 8'h00;
`endif

// ------------------------------------------------------------------ errors
integer errors = 0, warn_tail = 0, gsu_bad_old = 0;
task err(input [8*96:1] msg);
  begin
    errors = errors + 1;
    if (errors <= 25) $display("ERROR @%0t: %0s", $realtime, msg);
    if (errors == 25) $display("... further errors not shown");
  end
endtask
// A1/A2 without LPMAP: the core of before the map has no write gate, so the R1.1 race of the
// hook window (a write to $C0-$FF as the first access with RON) is EXPECTED there; it is counted
// and shown once, and fails only a build with the gate (LPMAP).
integer n_r11_old = 0;
task err_r11(input [8*96:1] msg);
  begin
`ifdef LPMAP
    err(msg);
`else
    n_r11_old = n_r11_old + 1;
    if (n_r11_old == 1) $display("NOTE @%0t (core without the gate, R1.1): %0s", $realtime, msg);
`endif
  end
endtask
task fail_gsu(input integer inst, input [23:0] a, input w, input [15:0] got, input [15:0] exp);
  reg [8*96:1] m;
  begin
    if (inst == 1) gsu_bad_old = gsu_bad_old + 1;   // the old core: counted, it is the R1.1 race
    else begin
      $sformat(m, "A3 GSU read %06x w=%0d got %04x exp %04x", a, w, got, exp);
      err_r11(m);   // without the gate this is the R1.1 race (the GSU captures the SNES byte)
    end
  end
endtask

// ------------------------------------------------------------------ memory model
// PSRAM byte address B: word B>>1; the even byte is the word's [15:8], the odd byte [7:0]
// (main.v: odd addresses on ROM_DATA[7:0]).  Everything is a pattern except the 512 KB of
// the window ($E80000-$EFFFFF), which is RAM; the MCU test area is $EF0000-$EF00FF.
localparam [23:0] WIN_LO = 24'hE80000;
localparam [23:0] MCU_LO = 24'hEF0000;
function [15:0] pat(input [22:0] w);
  reg [31:0] h;
  begin h = {9'h0, w} * 32'h9E3779B1; pat = h[31:16] ^ h[15:0]; end
endfunction
function [15:0] gsu_expect(input [23:0] a, input w);
  reg [15:0] wd;
  begin
    wd = psr0.rd_word(a[23:1]);
    gsu_expect = a[0] ? wd : {wd[7:0], wd[15:8]};
  end
endfunction
function [7:0] mem_byte(input [23:0] b);
  reg [15:0] wd;
  begin wd = psr0.rd_word(b[23:1]); mem_byte = b[0] ? wd[7:0] : wd[15:8]; end
endfunction

// BRAM model (the 512 cells, from the SNES and the MCU)
reg [7:0] bram [0:511];
integer bi; initial for (bi = 0; bi < 512; bi = bi + 1) bram[bi] = 8'h00;

// expected commits: SNES window writes in order, MCU writes in order
reg [23:0] sq_addr [0:255]; reg [7:0] sq_data [0:255]; integer sq_head = 0, sq_tail = 0;
reg [23:0] mq_addr [0:255]; reg [7:0] mq_data [0:255]; integer mq_head = 0, mq_tail = 0;
integer n_snes_commit = 0, n_mcu_commit = 0;
task on_commit(input integer inst, input [23:0] b, input [7:0] d);
  reg [8*96:1] m;
  begin
    if (inst != 0 || EQUIV) begin end
    else if (b >= MCU_LO && b < MCU_LO + 24'h100) begin
      if (mq_head == mq_tail || mq_addr[mq_head[7:0]] !== b || mq_data[mq_head[7:0]] !== d) begin
        $sformat(m, "A6 MCU write %06x=%02x, expected %06x=%02x", b, d, mq_addr[mq_head[7:0]], mq_data[mq_head[7:0]]);
        err(m);
      end else mq_head = mq_head + 1;
      n_mcu_commit = n_mcu_commit + 1;
    end else if (b >= WIN_LO) begin
      if (sq_head == sq_tail || sq_addr[sq_head[7:0]] !== b || sq_data[sq_head[7:0]] !== d) begin
        $sformat(m, "A6/A4 window write %06x=%02x, expected %06x=%02x (queue %0d)", b, d,
                 sq_addr[sq_head[7:0]], sq_data[sq_head[7:0]], sq_tail - sq_head);
        err(m);
      end else sq_head = sq_head + 1;
      n_snes_commit = n_snes_commit + 1;
    end else begin
      $sformat(m, "A6 PSRAM write OUTSIDE the window: %06x=%02x", b, d);
      err(m);
    end
  end
endtask

// ------------------------------------------------------------------ A1/A2 on the FPGA pins
// the SNES window write in flight (set at /WR fall, cleared well after the cycle)
reg        cur_wr_valid = 1'b0;
reg [23:0] cur_wr_paddr = 24'h0;
reg [8*4:1] sv;
integer k;
function fpga_drives_rom;  // a STRONG driver on ROM_DATA is the FPGA (the PSRAM pulls)
  input dummy;
  reg [8*4:1] s; integer j; reg r;
  begin
    r = 1'b0;
    for (j = 0; j < 16; j = j + 1) begin
      $swrite(s, "%v", ROM_DATA[j]);
      if (s[8*3:8*2+1] == "S") r = 1'b1;
    end
    fpga_drives_rom = r;
  end
endfunction
wire [10:0] STATE = dut.STATE;
localparam [10:0] S_MCU_RD_ADDR = 11'b00000000010, S_MCU_RD_END = 11'b00000000100,
                  S_MCU_WR_ADDR = 11'b00000001000, S_GSU_ROM_RD_ADDR = 11'b00000100000;
integer n_gate_closed_win = 0, n_race_slots = 0;
reg [8*96:1] msg_fight;
// Upstream behaviour, not the map: when the SNES comes alive (end of reset) main.v drops an
// MCU write slot in ST_MCU_WR_ADDR straight to ST_IDLE, so WE rises on the same CLK2 edge the
// address returns to the SNES.  The slot is restarted (and lands); the cut one is counted.
real mcu_abort_at = -1.0e9;
integer n_mcu_abort = 0;
always @(posedge CLKIN) if (dut.SNES_DEADr & dut.SNES_CPU_CLKr[1] & |(dut.STATE & S_MCU_WR_ADDR)) begin
  mcu_abort_at = $realtime; n_mcu_abort = n_mcu_abort + 1;
end
reg gate_wr_prev = 1'b0, lpwin_prev = 1'b0;
integer n_gate_wr = 0;
reg fdr, fdr_ram;
real t_rom_we_rise = -1.0e9, t_ram_we_rise = -1.0e9;
integer n_fight = 0, n_fight_ram = 0;
always @(posedge ROM_WE) t_rom_we_rise = $realtime;
always @(posedge RAM_WE) t_ram_we_rise = $realtime;
function fpga_drives_ram;  // a STRONG driver on RAM_DATA is the FPGA (the testbench only keeps it weakly)
  input dummy;
  reg [8*4:1] s; integer j; reg r;
  begin
    r = 1'b0;
    for (j = 0; j < 8; j = j + 1) begin
      $swrite(s, "%v", RAM_DATA[j]);
      if (s[8*3:8*2+1] == "S") r = 1'b1;
    end
    fpga_drives_ram = r;
  end
endfunction
always @(negedge CLKIN) begin
  fdr = fpga_drives_rom(1'b0);
  fdr_ram = fpga_drives_ram(1'b0);
`ifdef LPMAP
  // A9
  if (fdr && ROM_WE === 1'b1 && !dut.SD_DMA_TO_ROM && ($realtime - t_rom_we_rise) > 2.0 * T_CLK2 + 0.5) begin
    n_fight = n_fight + 1;
    if (n_fight == 1) begin $sformat(msg_fight, "A9 bus fight: FPGA drives ROM_DATA with ROM_WE high (STATE %b)", STATE); err(msg_fight); end
  end
  if (fdr_ram && RAM_WE === 1'b1 && ($realtime - t_ram_we_rise) > 2.0 * T_CLK2 + 0.5) begin
    n_fight_ram = n_fight_ram + 1;
    if (n_fight_ram == 1) err("A9 bus fight: FPGA drives RAM_DATA with RAM_WE high");
  end
`endif
  // A2
  if (fdr && (STATE & (S_GSU_ROM_RD_ADDR | S_MCU_RD_ADDR | S_MCU_RD_END)))
    err_r11("A2 FPGA drives ROM_DATA during a GSU/MCU read slot");
  else if (fdr && ROM_WE) warn_tail = warn_tail + 1;   // write tail (pre-existing, see report)
  // A1: WE low only for the MCU write slot or the SNES window write in flight, at its address
  if (!ROM_WE && !dut.SD_DMA_TO_ROM) begin
    if (STATE & S_MCU_WR_ADDR) begin
      if ({waddr, dut.ROM_ADDR0} !== dut.ROM_ADDRr[23:0]) err("A1 MCU write: ROM_ADDR is not the MCU address");
    end else if (!cur_wr_valid) begin
      err_r11("A1 ROM_WE low with no SNES write in flight");
    end else if ({waddr, dut.ROM_ADDR0} !== cur_wr_paddr) begin
      $display("  WE low: ROM_ADDR %06x, SNES write %06x, STATE %b", {waddr, dut.ROM_ADDR0}, cur_wr_paddr, STATE);
      err_r11("A1 ROM_WE low at an address other than the SNES write");
    end
  end
`ifdef LPMAP
  if (dut.IS_PATCH & ~dut.snes_win_wr_ok) n_gate_closed_win = n_gate_closed_win + 1;
  // the R1.1 case itself: a window write already asserted (/WR low, PHI2 high) held back by a
  // GSU/MCU slot that started before the yield took effect
  if (dut.IS_LPWIN & ~dut.SNES_WRITE & dut.SNES_CPU_CLK & ~dut.snes_win_wr_ok) begin
    if (!gate_wr_prev) n_gate_wr = n_gate_wr + 1;
    gate_wr_prev = 1'b1;
  end else gate_wr_prev = 1'b0;
  // and a window read that started while a slot held ROM_ADDR (first access)
  if (dut.IS_LPWIN & ~lpwin_prev & (dut.GSU_ROM_HIT | dut.MCU_HIT)) n_race_slots = n_race_slots + 1;
  lpwin_prev = dut.IS_LPWIN;
`endif
end

// ------------------------------------------------------------------ the GSU RAM side of a single Ex bit
// With only Ex_rd a SNES write to $E0-$EF goes to the GSU RAM (RAM_WE); with only Ex_wr a
// read does.  Inside those segments (seg_ex): RAM_ADDR must not move while RAM_WE is low,
// nor on the edge RAM_WE rises (the window must not close under the write), and RAM_WE
// falls tas + tskew after the address settled (the same pad skew as the PSRAM's, at the RTL).
reg seg_ex = 1'b0, ex_mcu_stop = 1'b0, ex_mcu_done = 1'b0;
real t_ram_wef = 0.0, t_ram_ach = 0.0, t_ram_wer = 0.0;
integer n_ram_wr_ex = 0;
reg [8*96:1] msg_ram;
always @(negedge RAM_WE) begin
  t_ram_wef = $realtime;
  if (seg_ex && ($realtime - t_ram_ach) < T_AS + TSKEW_A) begin
    $sformat(msg_ram, "A1 GSU RAM WE fell %0.2f ns after the address (< tas + tskew %0.1f)", $realtime - t_ram_ach, T_AS + TSKEW_A);
    err(msg_ram);
  end
end
always @(RAM_ADDR) begin
  if (seg_ex && RAM_WE === 1'b0 && ($realtime - t_ram_wef) > 0.01) err("A1 GSU RAM address moved during RAM_WE low");
  t_ram_ach = $realtime;
end
always @(posedge RAM_WE) if (seg_ex) begin
  t_ram_wer = $realtime; n_ram_wr_ex = n_ram_wr_ex + 1;
  #(0.5);
  if (t_ram_ach >= t_ram_wer - 0.001) err("A1 GSU RAM address moved with RAM_WE rising (no hold)");
end

// ------------------------------------------------------------------ A7/A8: GSU slots per SNES cycle
// A GSU slot = a rising GSU_ROM_HIT (ROM_ADDR carries the GSU address).  Counted per SNES
// cycle (PHI2 fall to PHI2 fall at the pin) inside two segments the scenario marks:
// seg_win (the SNES runs code from the window) and seg_free (16-cycle count run out).
integer gsl_cyc = 0, gsl_max_win = 0, gsl_gap = 0, gsl_gap_max = 0, gsl_max_free = 0, gsl_win_cyc = 0;
reg seg_win = 1'b0, seg_free = 1'b0, gsu_hit_prev = 1'b0;
always @(negedge CLKIN) begin
  if (dut.GSU_ROM_HIT & ~gsu_hit_prev) gsl_cyc = gsl_cyc + 1;
  gsu_hit_prev = dut.GSU_ROM_HIT;
end
always @(negedge SNES_CPU_CLK_IN) begin
  if (seg_win) begin
    gsl_win_cyc = gsl_win_cyc + 1;
    if (gsl_cyc > gsl_max_win) gsl_max_win = gsl_cyc;
    if (gsl_cyc == 0) gsl_gap = gsl_gap + 1; else gsl_gap = 0;
    if (gsl_gap > gsl_gap_max) gsl_gap_max = gsl_gap;
  end else gsl_gap = 0;
  if (seg_free && gsl_cyc > gsl_max_free) gsl_max_free = gsl_cyc;
  gsl_cyc = 0;
end

// ------------------------------------------------------------------ SNES CPU
real t_cyc = 200.0;          // start of the next CPU cycle (PHI2 falls)
integer n_stall = 0;         // the CPU had to wait for the testbench (should stay 0)
reg snes_bg_stop = 1'b0;
reg  [7:0] cpu_wd;
reg        cpu_drv = 1'b0;
// read check carried into the next cycle (hold)
reg        hold_chk = 1'b0; reg [7:0] hold_exp; reg [23:0] hold_a;
real       min_margin_win = 1.0e9, min_margin_fast = 1.0e9, min_margin_bram = 1.0e9, min_margin_rom = 1.0e9;
integer    n_win_rd = 0, n_win_wr = 0, n_bram_rd = 0, n_rom_rd = 0, n_dma = 0;

function romsel_n_of(input [23:0] x);
  romsel_n_of = ~( (x[22] & ~(x[23:17] == 7'b0111111)) | x[15] );
endfunction
function [23:0] lp_xlat(input [23:0] x);
  lp_xlat = {x[23:20], 1'b1, x[18:0]};
endfunction

// kind: 0 = internal op, 1 = read, 2 = write, 3 = DMA A-bus read -> B-bus write (PA)
// chk:  0 = none, 1 = check the read data against exp
task cyc(input [23:0] a, input [1:0] kind, input [7:0] wd, input integer L, input [7:0] pa,
         input chk, input [7:0] exp, input integer cls);
  real t0, tend, dt; integer lo; reg [8*96:1] m; real margin;
  begin
    lo = (L == 6) ? LO6 : (L == 8 ? LO8 : 6);
    if (t_cyc < $realtime - 0.01) begin n_stall = n_stall + 1; t_cyc = $realtime; end
    t0 = t_cyc; tend = t0 + L * M;
    if (t0 > $realtime) #(t0 - $realtime);
    SNES_CPU_CLK_IN = 1'b0;
    SNES_READ_IN <= #2.0 1'b1; SNES_WRITE_IN <= #2.0 1'b1; SNES_PAWR_IN <= #2.0 1'b1;
    cpu_drv <= #8.0 1'b0;     // the CPU stops driving a write shortly after PHI2 falls
    // hold check of the previous read
    #(T_HOLD);
    if (hold_chk && ls0.sbus !== hold_exp) begin
      $sformat(m, "A5 read hold: %06x bus %02x exp %02x %0t ns after PHI2 fell", hold_a, ls0.sbus, hold_exp, T_HOLD);
      err(m);
    end
    hold_chk = 1'b0;
    #(TAD - T_HOLD);
    SNES_ADDR_IN = a; SNES_ROMSEL_IN = romsel_n_of(a); SNES_PA_IN = pa;
    // /RD with PHI2 rising (A-bus read and DMA source)
    dt = t0 + lo * M - $realtime; if (dt > 0) #(dt);
    if (kind == 1 || kind == 3) SNES_READ_IN = 1'b0;
    SNES_CPU_CLK_IN = 1'b1;
    if (kind == 2) begin
      fork
        begin #(WRD); SNES_WRITE_IN = 1'b0;
              // what the FPGA will write: the Link Play window (translated) or the hook's
              // identity window ($C0-$FF while snescmd_unlock)
              if ((a[23:20] == 4'hE) && dut_map_exwr(1'b0)) begin cur_wr_valid = 1'b1; cur_wr_paddr = lp_xlat(a); end
              else if ((a[23:22] == 2'b11) && dut.snescmd_unlock) begin cur_wr_valid = 1'b1; cur_wr_paddr = a; end
        end
        begin #(WDAT); cpu_wd = wd; cpu_drv = 1'b1; end
      join
    end
    if (kind == 3) begin #(WRD); SNES_PAWR_IN = 1'b0; end
    dt = tend - $realtime; if (dt > 0) #(dt);
    // PHI2 falls at tend: the CPU latches a read here.  The expected byte is taken now
    // (a write in the previous cycle lands ~30 ns into this one)
    if (chk && cls == 1) exp = mem_byte(lp_xlat(a));
    if (chk && cls == 2) exp = bram[a[8:0]];
    if (chk && cls == 3) exp = mem_byte(dut.MAPPED_SNES_ADDR);
    if (chk) begin
      margin = tend - ls0.t_last;
      if (ls0.sbus !== exp) begin
        $sformat(m, "A5 read %06x (cls %0d): bus %02x exp %02x", a, cls, ls0.sbus, exp);
        err(m);
      end else begin
        if (cls == 1 && L == 8 && margin < min_margin_win) min_margin_win = margin;
        if (cls == 1 && L == 6 && margin < min_margin_fast) min_margin_fast = margin;
        if (cls == 2 && margin < min_margin_bram) min_margin_bram = margin;
        if (cls == 3 && L == 8 && margin < min_margin_rom) min_margin_rom = margin;
        if (margin < T_SU && !(L == 6 && FAST)) begin
          $sformat(m, "A5 read setup %06x (cls %0d, %0d clocks): %0.1f ns < %0.1f", a, cls, L, margin, T_SU);
          err(m);
        end
      end
      hold_chk = 1'b1; hold_exp = exp; hold_a = a;
    end
    if (kind == 2 && cur_wr_valid) cur_wr_valid <= #(TOUT + 6 * T_CLK2) 1'b0;
    t_cyc = tend;
  end
endtask

function dut_map_exwr;   // $E0-$EF writable (Ex_wr)
  input dummy;
  begin
`ifdef LPMAP
    dut_map_exwr = dut.map_r[2];
`else
    dut_map_exwr = 1'b0;
`endif
  end
endfunction

// the CPU drives the SNES side of the data bus during its writes
always @(*) begin
  ls0.cpu_drv = cpu_drv; ls0.cpu_d = cpu_wd;
`ifdef EQUIV_BUILD
  ls1.cpu_drv = cpu_drv; ls1.cpu_d = cpu_wd;
`endif
end

// --- cycle helpers
reg [23:0] pc = 24'h7E2000;            // the CPU runs its code from WRAM unless told
task wram_fetch;  begin cyc(pc, 1, 8'h00, 8, 8'hFF, 0, 8'h00, 0); pc = pc + 1; end endtask
task io_cycle;    begin cyc(pc, 0, 8'h00, 6, 8'hFF, 0, 8'h00, 0); end endtask
task idle_cycles(input integer n);
  integer j;
  begin
    for (j = 0; j < n; j = j + 1) begin
      case ($random(SEED) & 3)
        0: io_cycle;
        1: cyc(24'h7E0100 + ($random(SEED) & 8'hFF), 2, $random(SEED), 8, 8'hFF, 0, 8'h00, 0); // WRAM write (stack)
        default: wram_fetch;
      endcase
    end
  end
endtask
// window access as 65816 data (8 clocks, SlowROM)
reg [23:0] wa;
task win_write(input [23:0] a, input [7:0] d);
  begin
    sq_addr[sq_tail[7:0]] = lp_xlat(a); sq_data[sq_tail[7:0]] = d; sq_tail = sq_tail + 1;
    cyc(a, 2, d, 8, 8'hFF, 0, 8'h00, 1);
    n_win_wr = n_win_wr + 1;
  end
endtask
task win_read(input [23:0] a);
  begin
    cyc(a, 1, 8'h00, FAST ? 6 : 8, 8'hFF, 1, mem_byte(lp_xlat(a)), 1);
    n_win_rd = n_win_rd + 1;
  end
endtask
function [23:0] rand_win;   // $E0-$E6 / $E8-$EE ($E7/$EF hold the MCU test area)
  input dummy;
  reg [3:0] bank; reg [31:0] r;
  begin
    r = $random(SEED);
    bank = r[18:16] == 3'd7 ? 3'd0 : r[18:16];
    rand_win = {4'hE, r[19], bank[2:0], r[15:0]};
  end
endfunction


// ------------------------------------------------------------------ MCU (SPI master)
real T_SCK = 62.5;   // 16 MHz
task spi_xfer(input [7:0] tx, output [7:0] rx);
  integer j;
  begin
    for (j = 7; j >= 0; j = j - 1) begin
      SPI_MOSI = tx[j];
      #(T_SCK / 2.0);
      rx[j] = SPI_MISO;
      SPI_SCK = 1'b1;
      #(T_SCK / 2.0);
      SPI_SCK = 1'b0;
    end
  end
endtask
// one MCU operation at a time (the scenario and the background traffic share the bus)
reg spi_lock = 1'b0;
task spi_acquire; begin while (spi_lock) #(50); spi_lock = 1'b1; end endtask
task spi_release; begin spi_lock = 1'b0; end endtask
task spi_sel;   begin SPI_SS = 1'b0; #(100); end endtask
task spi_desel; begin #(100); SPI_SS = 1'b1; #(200); end endtask
task wait_rdy;  begin #(150); while (!MCU_RDY) #(10); end endtask
reg [7:0] rx;
task mcu_set_addr(input [23:0] a);
  begin
    spi_sel; wait_rdy;
    spi_xfer(8'h00, rx); spi_xfer(a[23:16], rx); spi_xfer(a[15:8], rx); spi_xfer(a[7:0], rx);
    spi_desel;
  end
endtask
integer n_mcu_rd = 0;
task mcu_read_block(input [23:0] a, input integer n);
  integer j; reg [8*96:1] m; reg [7:0] e;
  begin
    spi_acquire;
    mcu_set_addr(a);
    spi_sel; spi_xfer(8'h88, rx);
    for (j = 0; j < n; j = j + 1) begin
      wait_rdy; spi_xfer(8'h00, rx);
      e = mem_byte(a + j);
      if (rx !== e) begin $sformat(m, "A3 MCU read %06x: %02x exp %02x", a + j, rx, e); err(m); end
      n_mcu_rd = n_mcu_rd + 1;
    end
    spi_desel;
    spi_release;
  end
endtask
// MCU reads of the GSU RAM chip ($E00000-$E7FFFF for the MCU): the chip is not modelled,
// the data is not checked; they only put RAM slots on the bus (netblk's save CRC does that)
integer n_mcu_ram_rd = 0;
task mcu_read_ram(input [23:0] a, input integer n);
  integer j;
  begin
    spi_acquire;
    mcu_set_addr(a);
    spi_sel; spi_xfer(8'h88, rx);
    for (j = 0; j < n; j = j + 1) begin wait_rdy; spi_xfer(8'h00, rx); n_mcu_ram_rd = n_mcu_ram_rd + 1; end
    spi_desel;
    spi_release;
  end
endtask
task mcu_write_block(input [23:0] a, input integer n, input [7:0] seedv);
  integer j; reg [7:0] d;
  begin
    spi_acquire;
    mcu_set_addr(a);
    spi_sel; spi_xfer(8'h98, rx);
    for (j = 0; j < n; j = j + 1) begin
      d = seedv + j * 8'h1D;
      mq_addr[mq_tail[7:0]] = a + j; mq_data[mq_tail[7:0]] = d; mq_tail = mq_tail + 1;
      spi_xfer(d, rx); wait_rdy;
    end
    spi_desel;
    spi_release;
  end
endtask
task mcu_snescmd_write(input [8:0] a, input [7:0] d);
  begin
    spi_acquire;
    spi_sel; wait_rdy;
    spi_xfer(8'hD0, rx); spi_xfer(a[7:0], rx); spi_xfer({7'h0, a[8]}, rx);
    spi_desel;
    spi_sel; spi_xfer(8'hD2, rx); spi_xfer(d, rx); spi_desel;
    bram[a] = d;
    spi_release;
  end
endtask
task mcu_cmd3(input [7:0] c, input [23:0] v);
  begin spi_acquire; spi_sel; spi_xfer(c, rx); spi_xfer(v[23:16], rx); spi_xfer(v[15:8], rx); spi_xfer(v[7:0], rx); spi_desel; spi_release; end
endtask
task mcu_cmd2(input [7:0] c, input [15:0] v);
  begin spi_acquire; spi_sel; spi_xfer(c, rx); spi_xfer(v[15:8], rx); spi_xfer(v[7:0], rx); spi_desel; spi_release; end
endtask
task mcu_config_read(input [7:0] g, input [7:0] i, output [7:0] v);
  begin spi_acquire; spi_sel; spi_xfer(8'hF9, rx); spi_xfer(g, rx); spi_xfer(i, rx); spi_xfer(8'h00, rx); spi_xfer(8'h00, v); spi_desel; spi_release; end
endtask

// ------------------------------------------------------------------ equivalence (+equiv)
`ifdef EQUIV_BUILD
function drives8; input [7:0] n_dummy; input integer which;
  reg [8*4:1] s; integer j; reg r;
  begin
    r = 0;
    for (j = 0; j < 8; j = j + 1) begin
      if (which == 0) $swrite(s, "%v", SNES_DATA[j]); else $swrite(s, "%v", H_SNES_DATA[j]);
      if (s[8*3:8*2+1] == "S") r = 1;
    end
    drives8 = r;
  end
endfunction
// per bit: 1 where the FPGA drives (STRONG); the PSRAM model only pulls
function [15:0] drives16; input integer which;
  reg [8*4:1] s; integer j; reg [15:0] r;
  begin
    r = 16'h0;
    for (j = 0; j < 16; j = j + 1) begin
      if (which == 0) $swrite(s, "%v", ROM_DATA[j]); else $swrite(s, "%v", H_ROM_DATA[j]);
      if (s[8*3:8*2+1] == "S") r[j] = 1'b1;
    end
    drives16 = r;
  end
endfunction
reg [15:0] dm0, dm1;
integer n_eq = 0, n_eq_gate = 0, n_eq_held = 0;
reg exp_diff, data_same, we_held, data_held;
always @(negedge CLKIN) if (EQUIV && !RFSH) begin
  #(0.5);   // after every same-timestep update of both copies (the compare must not race them)
`ifdef LPMAP
  exp_diff = dut.IS_PATCH & ~dut.snes_win_wr_ok;
`else
  exp_diff = 1'b0;
`endif
  n_eq = n_eq + 1;
  if (exp_diff) n_eq_gate = n_eq_gate + 1;
  if (ROM_ADDR !== H_ROM_ADDR || ROM_BHE !== H_ROM_BHE || ROM_BLE !== H_ROM_BLE || ROM_OE !== H_ROM_OE)
    err("EQ ROM_ADDR/BHE/BLE/OE differ");
  // under the gate only "the new core holds the SNES write, the old one writes" may differ
  we_held = exp_diff && ROM_WE === 1'b1 && H_ROM_WE === 1'b0;
  if (ROM_WE !== H_ROM_WE && !we_held) err(exp_diff ? "EQ ROM_WE differs under the gate (not new-holds/old-writes)" : "EQ ROM_WE differs");
  dm0 = drives16(0); dm1 = drives16(1);
  data_same = (dm0 === dm1) && ((ROM_DATA & dm0) === (H_ROM_DATA & dm1));
  // (with LPMAP also before WE opens: the new core puts the SNES byte on with PHI2, the old one
  // with /WR alone; ROM_WE high on both)
`ifdef LPMAP
  data_held = (exp_diff || (ROM_WE === 1'b1 && H_ROM_WE === 1'b1)) && dm0 === 16'h0 && dm1 !== 16'h0;
`else
  data_held = 1'b0;
`endif
  if (!data_same && !data_held) err(exp_diff ? "EQ ROM_DATA differs under the gate (not new-holds/old-drives)" : "EQ ROM_DATA drive differs");
  if (we_held || (!data_same && data_held)) n_eq_held = n_eq_held + 1;
  if (SNES_DATABUS_OE !== H_SNES_DATABUS_OE || SNES_DATABUS_DIR !== H_SNES_DATABUS_DIR) err("EQ SNES_DATABUS_OE/DIR differ");
  if (drives8(0, 0) !== drives8(0, 1) || (drives8(0, 0) && SNES_DATA !== H_SNES_DATA)) err("EQ SNES_DATA drive differs");
  if (SNES_IRQ !== H_SNES_IRQ || MCU_RDY !== H_MCU_RDY || SPI_MISO !== H_SPI_MISO) err("EQ IRQ/MCU_RDY/MISO differ");
  if (RAM_ADDR !== H_RAM_ADDR || RAM_WE !== H_RAM_WE || RAM_OE !== H_RAM_OE) err("EQ RAM pins differ");
`ifdef MK2
  if (dut.snescmd.wea !== duth.snescmd.wea || (dut.snescmd.wea && (dut.snescmd.addra !== duth.snescmd.addra || dut.snescmd.dina !== duth.snescmd.dina)))
    err("EQ BRAM SNES-port write differs");
`else
  if (dut.snescmd.wren_a !== duth.snescmd.wren_a || (dut.snescmd.wren_a && (dut.snescmd.address_a !== duth.snescmd.address_a || dut.snescmd.data_a !== duth.snescmd.data_a)))
    err("EQ BRAM SNES-port write differs");
`endif
  if (dut.snescmd_unlock !== duth.snescmd_unlock) err("EQ snescmd_unlock differs");
end
`endif

// ------------------------------------------------------------------ scenarios
reg [7:0] v;
integer it, j, nidle, n_reset = 0;
reg [8*96:1] msg;

task map_open_by_mcu(input [7:0] val);
  begin
    mcu_snescmd_write(9'h1B2, val);
    #(200);
`ifdef LPMAP
    if (dut.map_r !== val[5:0]) begin $sformat(msg, "map_r %02x after the MCU wrote %02x to $1B2", dut.map_r, val); err(msg); end
`endif
  end
endtask

// WRAM writes (the engine's RAM code area $7E2Axx, DP $00:005D, stack $00:1FF9) near and far
// from window accesses, with the GSU requesting and the MCU writing its test area meanwhile
// (mcu_background):
// none of them may reach the PSRAM (A1: ROM_WE low with no SNES write in flight), and every
// MCU write holds tas (seen on hardware)
integer n_wram_mix = 0;
task wram_mix(input win);
  // the MCU writes come from mcu_background (half of its operations are writes of its test
  // area); a second caller would share the static locals of mcu_write_block
  integer q;
  begin
    for (q = 0; q < 48; q = q + 1) begin
      if (win) begin wa = rand_win(0); if (q & 1) win_write(wa, $random(SEED)); else win_read(wa); end
      cyc(24'h7E2A40 + (q & 31), 2, $random(SEED), 8, 8'hFF, 0, 8'h00, 0);
      cyc(24'h00005D, 2, $random(SEED), 8, 8'hFF, 0, 8'h00, 0);
      cyc(24'h001FF9 - (q & 3), 2, $random(SEED), 8, 8'hFF, 0, 8'h00, 0);
      n_wram_mix = n_wram_mix + 3;
      idle_cycles((q & 2) ? 1 : 20);
    end
  end
endtask

// the MCU writes $1B2 while the SNES keeps running WRAM code
task map_set_bg(input [7:0] val);
  begin
    snes_bg_stop = 1'b0;
    fork
      begin map_open_by_mcu(val); snes_bg_stop = 1'b1; end
      while (!snes_bg_stop) idle_cycles(1);
    join
  end
endtask

// one SNES reset: PHI2 stops (the FPGA sees the SNES dead), comes back, fetches $FFFC
task snes_reset;
  begin
    if (t_cyc > $realtime) #(t_cyc - $realtime);
    SNES_CPU_CLK_IN = 1'b0;
    SNES_READ_IN <= #2.0 1'b1; SNES_WRITE_IN <= #2.0 1'b1; SNES_PAWR_IN <= #2.0 1'b1;
    cpu_drv <= #8.0 1'b0;
    #(3500 * T_CLK2);            // > SNES_DEAD_TIMEOUT with PHI2 low
    t_cyc = $realtime + 50.0;
    n_reset = n_reset + 1;
    // the 65816 reset sequence: internal cycles and three dummy stack reads, then the vector
    io_cycle; io_cycle;
    cyc(24'h000100, 1, 0, 8, 8'hFF, 0, 0, 0);
    cyc(24'h0001FF, 1, 0, 8, 8'hFF, 0, 0, 0);
    cyc(24'h0001FE, 1, 0, 8, 8'hFF, 0, 0, 0);
    cyc(24'h00FFFC, 1, 0, 8, 8'hFF, 0, 0, 0);
    cyc(24'h00FFFD, 1, 0, 8, 8'hFF, 0, 0, 0);
  end
endtask

// the reset stub's tail: the twin writes in the 72-cycle unlock countdown
task unlock_tail_checks;
  reg ce, ne, ie; reg [7:0] c1b2;
  begin
    if (dut.snescmd_unlock !== 1'b1) err("no snescmd_unlock after the reset vector");
    ce = dut.snes_cheat.cheat_enable; ne = dut.snes_cheat.nmi_enable; ie = dut.snes_cheat.irq_enable;
    c1b2 = bram[9'h1B2];
    // a jump into the window while the hook's identity map is on: the window wins
    pc = 24'hE00200;
    for (j = 0; j < 4; j = j + 1) begin win_read(pc); pc = pc + 1; end
    pc = 24'h002A7D;
    // stz $2BFD: starts the countdown (cheat.v sees $2A00-$2BFF)
    cyc(24'h002BFD, 2, 8'h00, 8, 8'hFF, 0, 0, 0); bram[9'h1FD] = 8'h00;
    // the twin writes: $2C00 <- $82 / $84 (a hook command if cheat.v saw it), $2DFD, $2DB2
    cyc(24'h002C00, 2, 8'h82, 8, 8'hFF, 0, 0, 0); bram[9'h000] = 8'h82;
    cyc(24'h002C00, 2, 8'h84, 8, 8'hFF, 0, 0, 0); bram[9'h000] = 8'h84;
    cyc(24'h002DFD, 2, 8'h33, 8, 8'hFF, 0, 0, 0); bram[9'h1FD] = 8'h33;
    cyc(24'h002DB2, 2, 8'h55, 8, 8'hFF, 0, 0, 0);      // never lands ($2DB2 guard)
    // and $2BB2 read back through the twin-free half
    cyc(24'h002BB2, 1, 0, 8, 8'hFF, 1, c1b2, 2);
    if (dut.snes_cheat.cheat_enable !== ce || dut.snes_cheat.nmi_enable !== ne || dut.snes_cheat.irq_enable !== ie)
      err("cheat.v took a twin write ($2C00) as a hook command");
    if (dut.snescmd_unlock !== 1'b1) err("unlock dropped early");
    // countdown: 72 SNES cycles after the $2BFD write the unlock drops (not earlier)
    for (j = 0; j < 60; j = j + 1) io_cycle;
    if (dut.snescmd_unlock !== 1'b1) err("unlock dropped before 72 cycles (a twin $2DFD restarted it?)");
    for (j = 0; j < 30; j = j + 1) io_cycle;
    if (dut.snescmd_unlock !== 1'b0) err("unlock still on 90 cycles after $2BFD");
`ifdef LPMAP
    if (dut.map_r !== 6'h0F) err("map_r changed across the reset / unlock tail");
`endif
    pc = 24'h7E2000;
  end
endtask

task scenarios_lp;
  begin
    // the SNES keeps running WRAM code while the MCU probes and opens the map
    snes_bg_stop = 1'b0;
    fork
      begin
        // ---- the capability probe
        mcu_config_read(8'h4C, 8'h00, v);
        if (v !== 8'h02) begin $sformat(msg, "probe $4C/0 = %02x, expected 02", v); err(msg); end
        mcu_config_read(8'h4C, 8'h01, v);
        if (v !== 8'h00) err("probe $4C/1 not 0");
        mcu_config_read(8'h03, 8'h00, v);    // gsu config group still served (stub: 0)
        // ---- map open by the MCU (as the dongle's VPUT of $2BB2)
        map_open_by_mcu(8'h0F);
        snes_bg_stop = 1'b1;
      end
      while (!snes_bg_stop) idle_cycles(1);
    join
    // ---- the GSU on, under RON, requesting without pause
    gsu_go = 1; gsu_ron = 1; gsu_req_en = 1;
    idle_cycles(30);
    // ---- WRAM writes next to window accesses, the MCU writing meanwhile (map open)
    wram_mix(1'b1);
    // ---- S1/S2: first access after > 16 idle cycles, writes and reads, read-after-write
    for (it = 0; it < NRUN; it = it + 1) begin
      idle_cycles(17 + ($random(SEED) & 15));
      wa = rand_win(0);
      case ($random(SEED) & 3)
        0, 1: begin win_write(wa, $random(SEED)); idle_cycles(1 + ($random(SEED) & 3)); win_read(wa); end
        2:    win_read(wa);
        3:    begin win_write(24'hE02103, $random(SEED)); end    // the patch's WRAM-code store
      endcase
      if (($random(SEED) & 7) == 0) gsu_ron = ~gsu_ron;          // RON flips at random
    end
    gsu_ron = 1;
    // ---- S3: the 17th cycle (16, 17 and 18 idle cycles between two window accesses)
    for (it = 15; it <= 18; it = it + 1) begin
      win_write(24'hE01000 + it, it);
      idle_cycles(it);
`ifdef LPMAP
      if (it >= 17 && dut.lp_yield_cnt !== 0) err("yield count not expired after 17 cycles");
`endif
      win_read(24'hE01000 + it);
    end
    // ---- code running from the window (opcode fetches + operands, WRAM data, internal
    //      cycles): keeps the yield.  A7: never more than the two grants of the yielded
    //      scheme in one SNES cycle; A8: a GSU slot at least every 17 SNES cycles.
    pc = 24'hE004F2;
    win_read(pc); pc = pc + 1;
    seg_win = 1'b1;
    for (it = 0; it < 60; it = it + 1) begin
      win_read(pc); pc = pc + 1;
      case ($random(SEED) & 3)
        0: io_cycle;
        1: cyc(24'h7E0100 + ($random(SEED) & 8'hFF), 1, 8'h00, 8, 8'hFF, 0, 8'h00, 0);           // WRAM data read
        2: cyc(24'h7E0100 + ($random(SEED) & 8'hFF), 2, $random(SEED), 8, 8'hFF, 0, 8'h00, 0);   // WRAM data write
        default: ;
      endcase
      if (($random(SEED) & 7) == 0) win_write(24'hE00100 + ($random(SEED) & 8'hFF), $random(SEED));
    end
    seg_win = 1'b0;
    pc = 24'h7E2000;
    if (gsl_max_win > 2) begin
      $sformat(msg, "A7 yield lost under window code: the GSU took %0d slots in one SNES cycle", gsl_max_win); err(msg);
    end
    if (gsl_gap_max > 16) begin
      $sformat(msg, "A8 the GSU went %0d SNES cycles without a slot under window code", gsl_gap_max); err(msg);
    end
    // ---- the count runs out: back-to-back slots again (8-clock WRAM cycles)
    idle_cycles(20);
    seg_free = 1'b1;
    for (it = 0; it < 12; it = it + 1) wram_fetch;
    seg_free = 1'b0;
    if (gsl_max_free < 3) begin
      $sformat(msg, "A8 the bandwidth did not come back after 16 cycles (max %0d GSU slots per 8-clock cycle)", gsl_max_free); err(msg);
    end
    // ---- S4: DMA from the window to $2118 (one byte per 8 clocks), then HDMA (1 byte per line)
    for (it = 0; it < 64; it = it + 1) begin
      cyc(24'hE30000 + it, 3, 0, 8, 8'h18, 1, mem_byte(lp_xlat(24'hE30000 + it)), 1);
      n_dma = n_dma + 1;
    end
    for (it = 0; it < 12; it = it + 1) begin
      idle_cycles(20 + ($random(SEED) & 15));
      cyc(24'hE40000 + it, 3, 0, 8, 8'h21, 1, mem_byte(lp_xlat(24'hE40000 + it)), 1);
      n_dma = n_dma + 1;
    end
    // ---- the BRAM and its twin: writes at $2C10-$2C7C and $2CD9-$2DB1, read back on both halves
    for (it = 0; it < 24; it = it + 1) begin
      j = (it < 12) ? (9'h010 + it * 9) : (9'h0D9 + (it - 12) * 17);
      v = $random(SEED);
      cyc(24'h002C00 + j, 2, v, 8, 8'hFF, 0, 0, 0); bram[j] = v;
      idle_cycles(2);
      cyc(24'h002C00 + j, 1, 0, 8, 8'hFF, 1, bram[j], 2); n_bram_rd = n_bram_rd + 1;
      cyc(24'h002A00 + j, 1, 0, 8, 8'hFF, 1, bram[j], 2); n_bram_rd = n_bram_rd + 1;
    end
    // ---- Ex_wr without Ex_rd ($07), then Ex_rd without Ex_wr ($0B) (R-3A.3): the yield and
    //      the count go by the address, so a write (resp. read) as the FIRST access after
    //      > 16 idle cycles is served as with both bits; the other direction falls on the GSU
    //      RAM mirror and never reaches the PSRAM (A1/A6)
    // (with one Ex bit the translation follows /WR: WE waits two CLK2 after it, as after a slot)
    map_set_bg(8'h07);
    seg_ex = 1'b1;
    for (it = 0; it < 8; it = it + 1) begin
      idle_cycles(17 + ($random(SEED) & 7));
      wa = rand_win(0); win_write(wa, $random(SEED));
      idle_cycles(17 + ($random(SEED) & 3));
      cyc(wa, 1, 8'h00, 8, 8'hFF, 0, 8'h00, 0);           // not readable: GSU RAM, not checked
    end
    seg_ex = 1'b0;
    map_set_bg(8'h0B);
    seg_ex = 1'b1;
    // with the MCU reading the GSU RAM meanwhile: a RAM slot granted under the write would
    // move RAM_ADDR while the SNES writes the GSU RAM
    ex_mcu_stop = 1'b0; ex_mcu_done = 1'b0;
    fork
      begin
        for (it = 0; it < 16; it = it + 1) begin
          idle_cycles(17 + ($random(SEED) & 7));
          wa = rand_win(0); win_read(wa);
          idle_cycles(17 + ($random(SEED) & 3));
          cyc(wa, 2, $random(SEED), 8, 8'hFF, 0, 8'h00, 0);   // not writable: must not land
          idle_cycles(2); win_read(wa);                         // unchanged
        end
        ex_mcu_stop = 1'b1;
        while (!ex_mcu_done) idle_cycles(1);   // the SNES runs until the last MCU read is through
      end
      begin
        while (!ex_mcu_stop) begin mcu_read_ram(24'hE00000 + ($random(SEED) & 16'hFFF0), 16); #(300); end
        ex_mcu_done = 1'b1;
      end
    join
    seg_ex = 1'b0;
    // ---- the same WRAM writes with the map closed (bench: the leak did not need the window)
    map_set_bg(8'h00);
    wram_mix(1'b0);
    map_set_bg(8'h0F);
    // $2BB2 written by the SNES (cmd_wr open): map_r follows, the cell too
    cyc(24'h002BB2, 2, 8'h0F, 8, 8'hFF, 0, 0, 0); bram[9'h1B2] = 8'h0F;
    idle_cycles(2);
`ifdef LPMAP
    if (dut.map_r !== 6'h0F) err("map_r after the SNES wrote $2BB2");
`endif
    // ---- S7: reset with the map open, the unlock tail and the twin
    snes_reset;
    unlock_tail_checks;
    // ---- after the reset the map still works
    for (it = 0; it < 8; it = it + 1) begin
      idle_cycles(18);
      wa = rand_win(0); win_write(wa, $random(SEED)); win_read(wa);
    end
  end
endtask

// equivalence stimulus (map closed): hook window by the reset unlock, ROM, BRAM, the twin
task scenarios_equiv;
  begin
    gsu_go = 1; gsu_ron = 1; gsu_req_en = 1; gsu_gap_rand = 1;
    for (it = 0; it < 3; it = it + 1) begin
      snes_reset;
      // inside the unlock: hook window ($C0-$FF identity) reads/writes, first accesses
      for (j = 0; j < NRUN; j = j + 1) begin
        idle_cycles($random(SEED) & 31);
        wa = {2'b11, $random(SEED)} & 24'hFFFFFF;
        if (wa[23:16] == 8'hE8) wa[23:16] = 8'hE9;   // off the savestate scan window
        if ($random(SEED) & 1) cyc(wa, 2, $random(SEED), 8, 8'hFF, 0, 0, 0);
        else                   cyc(wa, 1, 0, 8, 8'hFF, 0, 0, 0);
        if (($random(SEED) & 7) == 0) cyc(24'h002C00 + ($random(SEED) & 9'h1FF), 2, $random(SEED), 8, 8'hFF, 0, 0, 0);
        if (($random(SEED) & 7) == 0) cyc(24'h002A00 + ($random(SEED) & 9'h1FF), 1, 0, 8, 8'hFF, 0, 0, 0);
        if (($random(SEED) & 15) == 0) gsu_ron = ~gsu_ron;
      end
      cyc(24'h002BFD, 2, 8'h00, 8, 8'hFF, 0, 0, 0);
      // the countdown only steps on cycles without a read strobe: wait for the relock
      for (j = 0; j < 400 && dut.snescmd_unlock; j = j + 1) idle_cycles(1);
      if (dut.snescmd_unlock) err("no relock 400 cycles after $2BFD");
      idle_cycles(4);
      // outside the unlock: ROM, $E0-$EF (GSU RAM mirror), the twin, $2BB2
      for (j = 0; j < NRUN; j = j + 1) begin
        idle_cycles($random(SEED) & 7);
        wa = {$random(SEED)} & 24'hFFFFFF;
        case ($random(SEED) & 3)
          0: cyc(wa, 1, 0, 8, 8'hFF, 0, 0, 0);
          1: cyc({4'hE, wa[19:0]}, ($random(SEED) & 1) ? 2 : 1, $random(SEED), 8, 8'hFF, 0, 0, 0);
          2: cyc(24'h002C00 + wa[8:0], ($random(SEED) & 1) ? 2 : 1, $random(SEED), 8, 8'hFF, 0, 0, 0);
          3: cyc(24'h002BB2, 2, $random(SEED), 8, 8'hFF, 0, 0, 0);   // locked: ignored by both
        endcase
      end
    end
  end
endtask

// MCU traffic concurrent with the SNES: CRC-like reads of the ROM and writes to its test area
reg mcu_busy = 1'b0, mcu_stop = 1'b0, mcu_done = 1'b0;
integer n_mcu_wr_blocks = 0;
task mcu_background;
  integer r;
  begin
    while (!mcu_stop) begin
      r = $random(SEED);
      if (r[0]) mcu_read_block({3'b000, r[20:1], 1'b0} & 24'h1FFFFF, 8 + r[3:1]);
      else if (!EQUIV) begin mcu_write_block(MCU_LO + (r[11:4] & 8'hF0), 6, r[31:24]); n_mcu_wr_blocks = n_mcu_wr_blocks + 1; end
      else mcu_read_block(24'h100000 + r[15:4], 4);
      #(500 + (r[30:22] & 9'h1FF) * 4);
    end
  end
endtask

// ------------------------------------------------------------------ A10: the PSRAM refresh watch
// (PSRAM_RFSH, plain Mk.II gsu core): ROM_CE high only with the arbiter idle and no SD DMA (the
// model also fails a write that sees CE# high or CE# moving under WE# low, and floats its
// outputs with CE# high, so a broken SNES/MCU/GSU read fails A3/A5).  While the SNES is dead
// (PHI2 stopped) or runs internal cycles at one address, a pulse at least every RFSH_GAP CLK2.
integer n_rfsh = 0, rf_cnt = 0, rf_gap_max = 0, rf_gap_max_live = 0, rf_cnt_live = 0;
reg rf_valid = 1'b0, rf_valid_live = 1'b0, rf_prev = 1'b0, seg_static = 1'b0;
localparam integer RFSH_GAP = 400;
`ifdef MK2
always @(negedge CLKIN) begin
  if (ROM_CE === 1'b1 && STATE !== 11'b00000000001) err("A10 ROM_CE high during a GSU/MCU slot");
  if (ROM_CE === 1'b1 && dut.SD_DMA_TO_ROM) err("A10 ROM_CE high during SD DMA");
end
always @(posedge CLKIN) begin
  if (ROM_CE === 1'b1 && !rf_prev) n_rfsh = n_rfsh + 1;
  // dead SNES
  if (!dut.SNES_DEADr) begin rf_valid = 1'b0; rf_cnt = 0; end
  else if (ROM_CE === 1'b1 && !rf_prev) begin
    if (rf_valid && rf_cnt > rf_gap_max) rf_gap_max = rf_cnt;
    rf_valid = 1'b1; rf_cnt = 0;
  end else rf_cnt = rf_cnt + 1;
  // live SNES, internal cycles at one address (the scenario marks the segment)
  if (!seg_static) begin rf_valid_live = 1'b0; rf_cnt_live = 0; end
  else if (ROM_CE === 1'b1 && !rf_prev) begin
    if (rf_valid_live && rf_cnt_live > rf_gap_max_live) rf_gap_max_live = rf_cnt_live;
    rf_valid_live = 1'b1; rf_cnt_live = 0;
  end else rf_cnt_live = rf_cnt_live + 1;
  rf_prev = (ROM_CE === 1'b1);
end
`endif
// +rfsh=1 (with +equiv=0): plain ROM reads checked against the model (banks $00-$3F, $8000+,
// GSU RON off so the SNES owns the ROM), the GSU stub reading (A3), the MCU reading the ROM
// and writing its test area in the background (A3, A6, tas), SNES resets (PHI2 stopped for
// longer than the dead timeout), stretches of internal cycles at one address, and RON
// stretches (the GSU granted on every CLK2) with the SNES in WRAM.
task scenarios_rfsh;
  reg [31:0] rr;
  begin
    gsu_go = 1; gsu_ron = 0; gsu_req_en = 1; gsu_gap_rand = 1;
    for (it = 0; it < 3; it = it + 1) begin
      snes_reset;
      for (j = 0; j < NRUN * 4; j = j + 1) begin
        idle_cycles($random(SEED) & 3);
        rr = $random(SEED);
        wa = {2'b00, rr[21:16], 1'b1, rr[14:0]};   // banks $00-$3F, $8000-$FFFF
        cyc(wa, 1, 0, 8, 8'hFF, 1, 8'h00, 3);
        if (($random(SEED) & 3) == 0) cyc(wa + 1, 1, 0, 8, 8'hFF, 1, 8'h00, 3);
        if (($random(SEED) & 31) == 0) gsu_req_en = ~gsu_req_en;
      end
      // "STP" with PHI2 running: internal cycles at one address, the GSU idle (with the GSU
      // reading, its slots move the address anyway and the watch yields to them)
      gsu_req_en = 0;
      seg_static = 1'b1;
      for (j = 0; j < 200; j = j + 1) begin rr = $random(SEED); cyc(24'h00FFF0, 0, 8'h00, rr[0] ? 8 : 6, 8'hFF, 0, 8'h00, 0); end
      seg_static = 1'b0;
      gsu_req_en = 1;
      for (j = 0; j < 8; j = j + 1) cyc(24'h008000 + j, 1, 0, 8, 8'hFF, 1, 8'h00, 3);
      // RON: the GSU owns the ROM and gets a grant on every CLK2 (free_strobe held), the SNES runs
      // from WRAM; the pulse has to fit between two GSU slots and hold off the next one
      gsu_ron = 1; gsu_gap_rand = 1;
      idle_cycles(NRUN * 8);
      gsu_ron = 0;
      idle_cycles(4);
    end
  end
endtask

// ------------------------------------------------------------------ main sequence
initial begin
  #(1.0);
  // the CPU runs (PHI2 toggling) from the start so the FPGA leaves its "dead" state
  idle_cycles(40);
  // MCU setup as at a game load: ROM mask 2 MB, SAVERAM mask 64 KB
  snes_bg_stop = 1'b0;
  fork
    begin
      mcu_cmd3(8'h10, 24'h1FFFFF);
      mcu_cmd3(8'h20, 24'h00FFFF);
      mcu_cmd2(8'hED, 16'h0000);    // featurebits: no MSU-1, no $213F/$2100 patch, no cmd unlock
      mcu_cmd2(8'hEF, 16'h0000);    // dsp_feat (GSU speed)
      snes_bg_stop = 1'b1;
    end
    while (!snes_bg_stop) idle_cycles(1);
  join
  fork
    begin
      if (RFSH && !EQUIV) scenarios_rfsh; else if (EQUIV) scenarios_equiv; else scenarios_lp;
      mcu_stop = 1'b1;
      // the CPU keeps running until the last MCU operation is through
      while (!mcu_done) idle_cycles(1);
    end
    begin
      #(2000);
      mcu_background;
      mcu_done = 1'b1;
    end
  join
  idle_cycles(20);
  #(2000);
  // every SNES write of the window landed, every MCU write too
  if (!EQUIV && sq_head != sq_tail) begin $sformat(msg, "A6 %0d SNES window writes never landed", sq_tail - sq_head); err(msg); end
  if (!EQUIV && mq_head != mq_tail) begin $sformat(msg, "A6 %0d MCU writes never landed", mq_tail - mq_head); err(msg); end
  // the BRAM: every cell as the model ($2DB2 never written by the SNES)
  if (!EQUIV) begin
    for (bi = 0; bi < 512; bi = bi + 1)
      if (dut.snescmd.mem[bi] !== bram[bi]) begin
        $sformat(msg, "BRAM cell %03x = %02x, model %02x", bi, dut.snescmd.mem[bi], bram[bi]); err(msg);
      end
  end
  $display("RESULT %0s phase=%0.2f tad=%0.1f lo8=%0d lo6=%0d wrd=%0.1f wdat=%0.1f ppm=%0.0f seed=%0d | win rd %0d wr %0d dma %0d bram %0d | commits snes %0d mcu %0d | mcu rd %0d | gsu req %0d | resets %0d | gate-closed CLK2 %0d, writes held %0d, reads behind a slot %0d | min setup win %0.1f bram %0.1f fast %0.1f | min tas %0.1f mcu %0.1f | wram mix %0d | gsu slots/cycle win max %0d gap %0d (%0d cycles) free max %0d | ex-only ram wr %0d mcu ram rd %0d | tail %0d | stalls %0d | mcu wr cut at wake %0d | errors %0d",
           EQUIV ? "equiv" : "lp", PHASE, TAD, LO8, LO6, WRD, WDAT, PPM, SEED0, n_win_rd, n_win_wr, n_dma,
           n_bram_rd, n_snes_commit, n_mcu_commit, n_mcu_rd, dut.snes_gsu.nreq, n_reset,
           n_gate_closed_win, n_gate_wr, n_race_slots, min_margin_win, min_margin_bram, min_margin_fast, psr0.min_tas, psr0.min_tas_mcu, n_wram_mix,
           gsl_max_win, gsl_gap_max, gsl_win_cyc, gsl_max_free, n_ram_wr_ex, n_mcu_ram_rd, warn_tail, n_stall, n_mcu_abort,
           errors);
`ifdef EQUIV_BUILD
  if (EQUIV) $display("EQUIV CLK2 compared %0d, gate closed %0d, new-holds/old-writes differences %0d, old-core GSU words corrupted %0d, R1.1 events without the gate %0d", n_eq, n_eq_gate, n_eq_held, gsu_bad_old, n_r11_old);
`endif
`ifdef MK2
  if (RFSH) begin
    $display("RFSH pulses %0d (at the PSRAM %0d), longest gap with the SNES dead %0d CLK2, with internal cycles at one address %0d CLK2, min ROM read setup %0.1f ns",
             n_rfsh, psr0.n_ce_pulse, rf_gap_max, rf_gap_max_live, min_margin_rom);
    if (RFSH == 1) begin
      if (n_rfsh == 0) err("A10 no refresh pulse at all");
      if (rf_gap_max > RFSH_GAP) err("A10 refresh gap with the SNES dead too long");
      if (!EQUIV && rf_gap_max_live > RFSH_GAP) err("A10 refresh gap with the SNES at one address too long");
    end
  end
`endif
  if (errors == 0) $display("PASS"); else $display("FAIL");
  $finish;
end

// watchdog
initial begin #(20_000_000); err("watchdog"); $display("FAIL"); $finish; end

endmodule

// ====================================================================== PSRAM
module psram_model #(parameter INST = 0) (
  input [22:0] waddr,
  input we_n, input ce_n, input bhe_n, input ble_n,
  inout [15:0] data
);
reg [15:0] win [0:262143];   // PSRAM $E80000-$EFFFFF (words $740000-$77FFFF)
integer i;
initial for (i = 0; i < 262144; i = i + 1) win[i] = `TB.pat(23'h740000 + i);
function [15:0] rd_word(input [22:0] w);
  begin
    if (w >= 23'h740000 && w <= 23'h77FFFF && !`TB.EQUIV) rd_word = win[w - 23'h740000];
    else rd_word = `TB.pat(w);
  end
endfunction

// pins as the PSRAM sees them (FPGA output pads + board)
reg [22:0] a_d; reg we_d = 1'b1, bhe_d = 1'b1, ble_d = 1'b1; reg [15:0] d_d;
always @(waddr) a_d <= #(`TB.TOUT) waddr;
always @(we_n)  we_d <= #(`TB.TOUT + `TB.TSKEW_W) we_n;
always @(bhe_n) bhe_d <= #(`TB.TOUT) bhe_n;
always @(ble_n) ble_d <= #(`TB.TOUT) ble_n;
always @(data)  d_d <= #(`TB.TOUT) data;
// CE# (Mk.II: tied low upstream, pulsed by the refresh watch of PSRAM_RFSH): with CE# high
// the chip floats its outputs and ignores WE#; after CE# falls a read needs tCE (= tAA).
reg ce_d = 1'b0;
always @(ce_n) ce_d <= #(`TB.TOUT) ce_n;
real t_cef = -1.0e9;
integer n_ce_pulse = 0;
always @(negedge ce_d) t_cef = $realtime;
always @(posedge ce_d) n_ce_pulse = n_ce_pulse + 1;
always @(ce_d) if (!we_d && INST == 0 && $realtime > 100.0) `TB.err("A10 PSRAM CE# moved during WE# low");

real t_ach = 0.0, t_wef = 0.0, t_dch = 0.0;
reg [15:0] q; reg q_en = 1'b0;
assign (pull1, pull0) data = q_en ? q : 16'hzzzz;
reg [8*96:1] m;
// An MCU write slot (ST_MCU_WR_ADDR): the upstream core drops WE on the same CLK2 edge that
// puts the MCU address out (tAS = 0).  That is what corrupted the ROM on hardware with
// one gsulp fit (WE at the PSRAM before any address bit left the SNES's address), so
// with LPMAP (where main.v now waits two CLK2) an MCU write is held to tas like any other.
// Without LPMAP (and for the old core of the equivalence runs) it stays tagged and counted.
reg wef_is_mcu = 1'b0;
`ifdef LPMAP
localparam MCU_TAS_EXEMPT = (INST != 0) ? 1 : 0;
`elsif MK2
// the plain Mk.II gsu core waits the same two CLK2 (every gsu build but gsu3)
localparam MCU_TAS_EXEMPT = (INST != 0) ? 1 : 0;
`else
localparam MCU_TAS_EXEMPT = 1;
`endif
always @(negedge we_n) wef_is_mcu <= #(`TB.TOUT + `TB.TSKEW_W - 0.001) |(`TB.STATE & `TB.S_MCU_WR_ADDR);
integer n_mcu_tas0 = 0;
always @(a_d) begin
  if (!we_d && INST == 0 && $realtime > 100.0) begin
    if (($realtime - t_wef) < `TB.TSKEW_A + 0.01 && wef_is_mcu && MCU_TAS_EXEMPT) n_mcu_tas0 = n_mcu_tas0 + 1;
    else begin
      $sformat(m, "A1 PSRAM address moved during WE low (%06x)%0s", {a_d, 1'b0}, wef_is_mcu ? ", MCU write" : "");
      // an MCU write held to tas is the core's own slot, not the R1.1 race of the hook window
      if (wef_is_mcu && !MCU_TAS_EXEMPT) `TB.err(m); else `TB.err_r11(m);
    end
  end
  t_ach = $realtime;
end
always @(d_d) t_dch = $realtime;
real min_tas = 1.0e9;      // smallest address setup seen at the PSRAM pins (non-MCU writes)
real min_tas_mcu = 1.0e9;  // the same for MCU writes (LPMAP builds)
always @(negedge we_d) begin
  t_wef = $realtime;
  if (INST == 0 && $realtime > 100.0 && !(wef_is_mcu && MCU_TAS_EXEMPT)) begin
    if (wef_is_mcu) begin if ($realtime - t_ach < min_tas_mcu) min_tas_mcu = $realtime - t_ach; end
    else if ($realtime - t_ach < min_tas) min_tas = $realtime - t_ach;
    if ($realtime - t_ach < `TB.T_AS) begin
      $sformat(m, "A1 PSRAM WE fell %0.2f ns after the address settled (< tas %0.1f)%0s", $realtime - t_ach, `TB.T_AS, wef_is_mcu ? ", MCU write" : "");
      if (wef_is_mcu) `TB.err(m); else `TB.err_r11(m);
    end
  end
end
always @(posedge we_d) if ($realtime > 100.0) begin
  if (($realtime - `TB.TOUT - `TB.TSKEW_W - `TB.mcu_abort_at) < 1.0 && ($realtime - `TB.TOUT - `TB.TSKEW_W - `TB.mcu_abort_at) > -1.0) begin
    // the MCU write cut by the SNES wake-up (see mcu_abort_at): no commit, no timing check
  end else begin
  if (INST == 0) begin
    if ($realtime - t_wef < `TB.T_WP) begin $sformat(m, "A1 WE pulse %0.1f ns < tWP", $realtime - t_wef); `TB.err_r11(m); end
    if ($realtime - t_ach < `TB.T_AW) begin $sformat(m, "A1 tAW %0.1f ns", $realtime - t_ach); `TB.err_r11(m); end
    if ($realtime - t_dch < `TB.T_DW) begin $sformat(m, "A4 tDW %0.1f ns at %06x", $realtime - t_dch, {a_d, 1'b0}); `TB.err_r11(m); end
  end
  if (ce_d) begin
    if (INST == 0) `TB.err("A10 PSRAM write with CE# high (lost)");
  end else begin
  if (!ble_d) commit({a_d, 1'b1}, d_d[7:0]);
  if (!bhe_d) commit({a_d, 1'b0}, d_d[15:8]);
  end
  end
end
task commit(input [23:0] b, input [7:0] v);
  reg [15:0] w;
  begin
    if (b[23:1] >= 23'h740000 && b[23:1] <= 23'h77FFFF) begin
      w = win[b[23:1] - 23'h740000];
      if (b[0]) w[7:0] = v; else w[15:8] = v;
      win[b[23:1] - 23'h740000] = w;
    end
    `TB.on_commit(INST, b, v);
  end
endtask
// read side: X until tAA (+tin) after the address settles, then the cell
always @(a_d or we_d or ce_d) begin
  q_en <= #(`TB.TIN) we_d & ~ce_d;
  q <= #(`TB.TIN) 16'hxxxx;
  fork
    begin
      #(`TB.T_AA + `TB.TIN);
      if (we_d && !ce_d && ($realtime - t_ach >= `TB.T_AA + `TB.TIN - 0.01)
          && ($realtime - t_cef >= `TB.T_AA + `TB.TIN - 0.01)) q = rd_word(a_d);
    end
  join_none
end
endmodule

// ====================================================================== '245 + SNES bus
module lshift_model #(parameter INST = 0) (
  inout [7:0] fpga_side,
  input oe_n, input dir
);
reg cpu_drv = 1'b0; reg [7:0] cpu_d = 8'h00;
reg [7:0] sbus = 8'h00;          // the SNES side, bus hold
real t_last = 0.0;
// FPGA -> SNES (dir = 1), with the pad + shifter delay
reg [7:0] f_d; reg en_out_d = 1'b0, en_in_d = 1'b0;
always @(fpga_side) f_d <= #(`TB.TLS) fpga_side;
always @(oe_n or dir) begin
  en_out_d <= #(`TB.TLS) (~oe_n & dir);
  en_in_d  <= #(4.0) (~oe_n & ~dir);
end
reg [7:0] nxt;
always @(en_out_d or f_d or cpu_drv or cpu_d) begin
  if (en_out_d) nxt = f_d;
  else if (cpu_drv) nxt = cpu_d;
  else nxt = sbus;
  if (nxt !== sbus) begin sbus = nxt; t_last = $realtime; end
end
// SNES -> FPGA (dir = 0): the shifter drives the FPGA pins; otherwise a weak keeper
reg [7:0] keep = 8'h00;
always @(fpga_side) if (fpga_side !== 8'hzz && ^fpga_side !== 1'bx) keep <= fpga_side;
assign fpga_side = en_in_d ? sbus : 8'hzz;
assign (weak1, weak0) fpga_side = keep;
endmodule
