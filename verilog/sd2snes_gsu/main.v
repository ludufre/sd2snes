`timescale 1 ns / 1 ns
//////////////////////////////////////////////////////////////////////////////////
// Company: Rehkopf
// Engineer: Rehkopf
//
// Create Date:    01:13:46 05/09/2009
// Design Name:
// Module Name:    main
// Project Name:
// Target Devices:
// Tool versions:
// Description: Master Control FSM
//
// Dependencies: address
//
// Revision:
// Revision 0.01 - File Created
// Additional Comments:
//
//////////////////////////////////////////////////////////////////////////////////
`include "config.vh"
// FX3 lives only in the gsu3 core variant (Verilog macro GSU3, set by that project's
// .xise and main.qsf), on both boards.  Without GSU3 this is the classic GSU core.
// GSU3 (the sd2snes_gsu3 variant, both boards; FX3 carts only) swaps gsu.v for the
// pipelined gsu_fx3.v and gives it the FX3 bus arbitration below.  The in-game hooks
// are off on FX3 carts (cheat.c), so the hook-side extras of this core (regshadow,
// the overlay pause) are not built there.  The Mk.II variant also drops the MSU-1
// audio DAC and register block for room on the Spartan-3 (the firmware never offers
// MSU-1 for FX3 carts on the Mk.II) and runs gsu_fx3 at half rate behind a clock
// enable: the XC3S400 cannot close its one-byte-per-clock loop at CLK2.  The 2-cycle
// paths inside the core are declared in sd2snes_gsu3/ucf.extra.
`ifdef GSU3
 `define GSU3_NOSHADOW
 `ifdef MK2
  `define GSU3_NODAC
  `define GSU3_NOMSU
  `define GSU3_HALF
 `endif
`endif
// GSU_MK2_PLAIN: the plain Mk.II fpga_gsu.bit (neither the Link Play map nor FX3).
`ifdef MK2
 `ifndef GSU3
  `ifndef LPMAP
   `define GSU_MK2_PLAIN
  `endif
 `endif
`endif
// PSRAM_RFSH (experimental, the plain Mk.II fpga_gsu.bit only): the refresh watch below.
`ifdef GSU_MK2_PLAIN
 `define PSRAM_RFSH
`endif
`ifdef GSU_LP
// gsulp (Mk.II, loaded only in the Link Play mode, where the in-game hooks, the overlay
// and the savestate are off): the Link Play map without the hook-side extras, for room
// on the Spartan-3.  No register shadow (the same cut as the gsu3 variant), no overlay
// pause; cheat.v keeps only the reset path, address.v drops the savestate window.
 `ifndef LPMAP
  GSU_LP_needs_LPMAP build_stops_here();   // unknown module: elaboration error
 `endif
 `define GSU3_NOSHADOW
`endif

`ifdef MK2
 `define R2100_DRIVE r2100_forcewrite
`else
 `define R2100_DRIVE r2100_drive
`endif
module main(
`ifdef MK2
  /* Bus 1: PSRAM, 128Mbit, 16bit, 70ns */
  output [22:0] ROM_ADDR,
  output ROM_CE,
  input MCU_OVR,
  /* debug */
  output p113_out,
`endif
`ifdef MK3
  input SNES_CIC_CLK,
  /* Bus 1: 2x PSRAM, 64Mbit, 16bit, 70ns */
  output [21:0] ROM_ADDR,
  output ROM_1CE,
  output ROM_2CE,
  output ROM_ZZ,
  /* debug */
  output PM6_out,
  output PN6_out,
  input  PT5_in,
`endif

  /* input clock */
  input CLKIN,

  /* SNES signals */
  input [23:0] SNES_ADDR_IN,
  input SNES_READ_IN,
  input SNES_WRITE_IN,
  input SNES_ROMSEL_IN,
  inout [7:0] SNES_DATA,
  input SNES_CPU_CLK_IN,
  input SNES_REFRESH,
  output SNES_IRQ,
  output SNES_DATABUS_OE,
  output SNES_DATABUS_DIR,
  input SNES_SYSCLK,

  input [7:0] SNES_PA_IN,
  input SNES_PARD_IN,
  input SNES_PAWR_IN,

  /* SRAM signals */
  inout [15:0] ROM_DATA,
  output ROM_OE,
  output ROM_WE,
  output ROM_BHE,
  output ROM_BLE,

  /* Bus 2: SRAM, 4Mbit, 8bit, 45ns */
  inout [7:0] RAM_DATA,
  output [18:0] RAM_ADDR,
  output RAM_OE,
  output RAM_WE,

  /* MCU signals */
  input SPI_MOSI,
  inout SPI_MISO,
  input SPI_SS,
  input SPI_SCK,

  output MCU_RDY,

  output DAC_MCLK,
  output DAC_LRCK,
  output DAC_SDOUT,

  /* SD signals */
  input [3:0] SD_DAT,
  inout SD_CMD,
  inout SD_CLK
);

wire CLK2;

wire dspx_dp_enable;

wire [7:0] spi_cmd_data;
wire [7:0] spi_param_data;
wire [7:0] spi_input_data;
wire [31:0] spi_byte_cnt;
wire [2:0] spi_bit_cnt;
wire [23:0] MCU_ADDR;
wire [2:0] MAPPER;
wire [23:0] SAVERAM_MASK;
wire [23:0] ROM_MASK;
wire [7:0] SD_DMA_SRAM_DATA;
wire [1:0] SD_DMA_TGT;
wire [10:0] SD_DMA_PARTIAL_START;
wire [10:0] SD_DMA_PARTIAL_END;

wire [10:0] dac_addr;
wire [2:0] dac_vol_select_out;
wire [8:0] dac_ptr_addr;
//wire [7:0] dac_volume;
wire [7:0] msu_volumerq_out;
wire [7:0] msu_status_out;
wire [31:0] msu_addressrq_out;
wire [15:0] msu_trackrq_out;
wire [13:0] msu_write_addr;
wire [13:0] msu_ptr_addr;
wire [7:0] MSU_SNES_DATA_IN;
wire [7:0] MSU_SNES_DATA_OUT;
wire [5:0] msu_status_reset_bits;
wire [5:0] msu_status_set_bits;

wire [9:0] GSU_PGM_ADDR;
wire [7:0] GSU_PGM_DATA;

wire [7:0] GSU_SNES_DATA_IN;
wire [7:0] GSU_SNES_DATA_OUT;

wire [15:0] featurebits;
wire feat_cmd_unlock = featurebits[5];

wire [23:0] MAPPED_SNES_ADDR;
wire ROM_ADDR0;

//wire [4:0] DBG_srtc_state;
//wire DBG_srtc_we_rising;
//wire [3:0] DBG_srtc_ptr;
//wire [5:0] DBG_srtc_we_sreg;
wire [13:0] DBG_msu_address;
wire DBG_msu_reg_oe_rising;
wire DBG_msu_reg_oe_falling;
wire DBG_msu_reg_we_rising;
wire [2:0] SD_DMA_DBG_clkcnt;
wire [10:0] SD_DMA_DBG_cyclecnt;

wire [15:0] dsp_feat;
`ifdef GSU3
// FX3 mode.  The gsu3 bitstream is only loaded for FX3 carts (FX3 spec carttype
// $17/$18), so the mode is a constant here.
wire IS_FX3 = 1'b1;
`endif

wire [8:0] snescmd_addr_mcu;
wire [7:0] snescmd_data_out_mcu;
wire [7:0] snescmd_data_in_mcu;

// config
wire [7:0] reg_group;
wire [7:0] reg_index;
wire [7:0] reg_value;
wire [7:0] reg_invmask;
wire       reg_we;
wire [7:0] reg_read;
// unit level configuration output
wire [7:0] gsu_config_data;

reg [7:0] SNES_PARDr = 8'b11111111;
reg [7:0] SNES_PAWRr = 8'b11111111;
reg [7:0] SNES_READr = 8'b11111111;
reg [7:0] SNES_WRITEr = 8'b11111111;
reg [7:0] SNES_CPU_CLKr = 8'b00000000;
reg [7:0] SNES_ROMSELr = 8'b11111111;
reg [7:0] SNES_PULSEr = 8'b11111111;
reg [23:0] SNES_ADDRr [6:0];
reg [7:0] SNES_PAr [6:0];
reg [7:0] SNES_DATAr [4:0];

reg SNES_DEADr = 1;
reg SNES_reset_strobe = 0;

reg free_strobe = 0;
reg ram_free_strobe = 0;

wire [23:0] SNES_ADDR = (SNES_ADDRr[5] & SNES_ADDRr[4]);
wire [7:0] SNES_PA = (SNES_PAr[5] & SNES_PAr[4]);
wire [7:0] SNES_DATA_IN = (SNES_DATAr[3] & SNES_DATAr[2]);

wire SNES_PULSE_IN = SNES_READ_IN & SNES_WRITE_IN & ~SNES_CPU_CLK_IN;

wire SNES_PULSE_end = (SNES_PULSEr[6:1] == 6'b000011);
wire SNES_PARD_start = (SNES_PARDr[6:1] == 6'b111110);
wire SNES_PARD_end = (SNES_PARDr[6:1] == 6'b000001);
// Sample PAWR data earlier on CPU accesses, later on DMA accesses...
`ifdef MK2
wire SNES_PAWR_start = (SNES_PAWRr[6:1] == (({SNES_ADDR[22], SNES_ADDR[15:0]} == 17'h02100) ? 6'b111000 : 6'b100000));
`else
// In a DMA from WRAM, the data can settle as late as about 75 ns after /PAWR falls
wire SNES_PAWR_start = ({SNES_ADDR[22], SNES_ADDR[15:0]} == 17'h02100) ? (SNES_PAWRr[6:1] == 6'b111000)
                                                                       : (SNES_PAWRr[7:1] == 7'b1000000);
`endif
wire SNES_PAWR_end = (SNES_PAWRr[6:1] == 6'b000001);
wire SNES_RD_start = (SNES_READr[6:1] == 6'b111110);
wire SNES_RD_end = (SNES_READr[6:1] == 6'b000001);
wire SNES_WR_end = (SNES_WRITEr[6:1] == 6'b000001);
wire SNES_cycle_start = (SNES_CPU_CLKr[6:1] == 6'b000001);
wire SNES_cycle_end = (SNES_CPU_CLKr[6:1] == 6'b111110);
wire SNES_WRITE = SNES_WRITEr[2] & SNES_WRITEr[1];
`ifdef LPMAP
// /WR for the rd/wr bit of the Link Play window (address.v): low from the first CLK2 that
// sees /WR low (ahead of SNES_WRITE, so the translation is in place before WE falls) until
// SNES_WRITEr[3] is high again, one CLK2 after SNES_WRITE rises (WE is high by then) and
// before SNES_ADDR moves to the next cycle.  With a single Ex bit the window opens or
// closes with /WR: if it followed /WR up as fast as down, the translation would drop on
// the edge WE rises (a hold race on the PSRAM with Ex_wr only, on the GSU RAM with Ex_rd only).
wire SNES_WRITE_early = &SNES_WRITEr[3:0];
// banks $Ex with only one of Ex_rd/Ex_wr set: the decode (window or GSU RAM mirror) waits
// for /WR, so the SNES_cycle_start grants below must not trust it (assigned further down)
wire lp_win_1bit;
`endif
wire SNES_READ = SNES_READr[2] & SNES_READr[1];
wire SNES_READ_late = SNES_READr[5] & SNES_READr[4];
wire SNES_READ_narrow = SNES_READ | SNES_READ_late;
wire SNES_CPU_CLK = SNES_CPU_CLKr[2] & SNES_CPU_CLKr[1];
wire SNES_PARD = SNES_PARDr[2] & SNES_PARDr[1];
wire SNES_PAWR = SNES_PAWRr[2] & SNES_PAWRr[1];

wire SNES_ROMSEL = (SNES_ROMSELr[5] & SNES_ROMSELr[4]);

reg [7:0] BUS_DATA;

always @(posedge CLK2) begin
  if(~SNES_READ) BUS_DATA <= SNES_DATA;
  else if(~SNES_WRITE) BUS_DATA <= SNES_DATA_IN;
end

wire SD_DMA_TO_ROM;
wire free_slot = (SNES_PULSE_end | free_strobe) & ~SD_DMA_TO_ROM;

wire ROM_HIT;
wire IS_PATCH;
wire gsu_ss_enable;
wire gsu_exec_pause;   // GSU execution freeze ($202C snapshot pause only)
wire gsu_hook_yield;   // ROM-arbiter yield while the hook may fetch from PSRAM

assign DCM_RST=0;

// gsu state
wire GSU_GO;
wire GSU_RON;
wire GSU_RAN;
wire IS_SAVERAM;

reg GSU_RONr;    initial GSU_RONr = 0;
reg GSU_RANr;    initial GSU_RANr = 0;

always @(posedge CLK2) begin
  // synchronize to the SNES cycle to avoid reading partial interrupt vector
  //if (SNES_WR_end | SNES_RD_end) begin
  if (SNES_cycle_end) begin
`ifndef GSU3
    GSU_RONr    <= GSU_RON & GSU_GO;
    GSU_RANr    <= GSU_RAN & GSU_GO;
`else
    GSU_RONr    <= GSU_RON & GSU_GO & ~IS_FX3;
    GSU_RANr    <= GSU_RAN & GSU_GO & ~IS_FX3;
`endif
  end
end

`ifdef GSU3
// FX3: the 65816 and the FX share PSRAM and FX SRAM at all times (no RON/RAN
// handover), so the FX can only use a bus in S-CPU cycles that do not.  The classic
// grants give it ONE slot per such cycle (at SNES_cycle_start), which starves the
// pipelined core.  The same decision, taken at the same point (SNES_cycle_start,
// where the decode of the current S-CPU address is trusted), opens a window in which
// the FX may take back-to-back slots until the cycle ends.  Nothing can chain into
// the next cycle, because the next window only opens at the next SNES_cycle_start.
// On the Mk.III a slot must also END inside the window (fx3_late below); on the Mk.II
// a slot started at the very end of the window runs into the next cycle by at most
// one access -- the exposure the SNES_cycle_end / SNES_PULSE_end grants already have.
reg fx3_rom_own_r; initial fx3_rom_own_r = 0;
reg fx3_ram_own_r; initial fx3_ram_own_r = 0;
always @(posedge CLK2) begin
  if (SNES_cycle_end) begin
    fx3_rom_own_r <= 1'b0;
    fx3_ram_own_r <= 1'b0;
  end
  else if (SNES_cycle_start) begin
    fx3_rom_own_r <= ~ROM_HIT | IS_SAVERAM;
    fx3_ram_own_r <= ~(ROM_HIT & IS_SAVERAM);
  end
end
`ifndef MK2
// An FX slot may only start if it ends before the S-CPU cycle does: a ROM access that
// runs past the end of the window still holds the PSRAM when the S-CPU's next cycle
// starts, and on consoles with a short bus margin the S-CPU then reads a wrong byte
// (Ultimate Doom froze at the end of a level on one Mk.III).  The budget is the
// shortest CPU-clock high phase seen on this console (SNES_cycle_start ->
// SNES_cycle_end, in CLK2; phases under 12 are ignored as glitches); a ROM access
// takes ROM_CYCLE_LEN + 3 CLK2, plus 2 of margin = 12.
reg [7:0] fx3_hi_cnt; initial fx3_hi_cnt = 8'hff;
reg [7:0] fx3_hi_min; initial fx3_hi_min = 8'hff;
always @(posedge CLK2) begin
  if (SNES_cycle_start) fx3_hi_cnt <= 8'd0;
  else if (fx3_hi_cnt != 8'hff) fx3_hi_cnt <= fx3_hi_cnt + 8'd1;
  if (SNES_cycle_end && fx3_hi_cnt >= 8'd12 && fx3_hi_cnt < fx3_hi_min) fx3_hi_min <= fx3_hi_cnt;
end
wire fx3_late = ({1'b0, fx3_hi_cnt} + 9'd12) >= {1'b0, fx3_hi_min};
wire fx3_rom_own = fx3_rom_own_r & ~SNES_cycle_end & ~fx3_late;
wire fx3_ram_own = fx3_ram_own_r & ~SNES_cycle_end & ~fx3_late;
`else
// Mk.II: the half-rate core keeps the original window (its strict timing fit was
// closed with it).
wire fx3_rom_own = fx3_rom_own_r & ~SNES_cycle_end;
wire fx3_ram_own = fx3_ram_own_r & ~SNES_cycle_end;
`endif
// FX3 also trims the FX <-> memory handshake: a read starts on the request pulse
// itself (the address register is loaded on that same edge; reads drive no strobe,
// so nothing can glitch), and RDY rises as the access completes rather than one
// cycle after.  Writes keep the extra address setup cycle.
wire fx3_fast = 1'b1;
`endif

// Provide full bandwidth if snes is not accessing the bus.
always @(posedge CLK2) begin
  if(GSU_RONr & ~gsu_hook_yield) free_strobe <= 1;  // yield to SNES while the hook runs from PSRAM
`ifdef GSU3
  else if (fx3_rom_own) free_strobe <= 1;
`endif
`ifdef LPMAP
  // a $Ex access with one Ex bit only may still turn into a window write after this point
  // (its decode follows /WR): no grant, or a GSU slot starts on the edge WE falls
  else if (SNES_cycle_start) free_strobe <= (~ROM_HIT | IS_SAVERAM) & ~lp_win_1bit;
`else
  else if (SNES_cycle_start) free_strobe <= ~ROM_HIT | IS_SAVERAM;
`endif
  else free_strobe <= 1'b0;
end

always @(posedge CLK2) begin
  SNES_PULSEr <= {SNES_PULSEr[6:0], SNES_PULSE_IN};
  SNES_PARDr <= {SNES_PARDr[6:0], SNES_PARD_IN};
  SNES_PAWRr <= {SNES_PAWRr[6:0], SNES_PAWR_IN};
  SNES_READr <= {SNES_READr[6:0], SNES_READ_IN};
  SNES_WRITEr <= {SNES_WRITEr[6:0], SNES_WRITE_IN};
  SNES_CPU_CLKr <= {SNES_CPU_CLKr[6:0], SNES_CPU_CLK_IN};
  SNES_ROMSELr <= {SNES_ROMSELr[6:0], SNES_ROMSEL_IN};
  SNES_ADDRr[6] <= SNES_ADDRr[5];
  SNES_ADDRr[5] <= SNES_ADDRr[4];
  SNES_ADDRr[4] <= SNES_ADDRr[3];
  SNES_ADDRr[3] <= SNES_ADDRr[2];
  SNES_ADDRr[2] <= SNES_ADDRr[1];
  SNES_ADDRr[1] <= SNES_ADDRr[0];
  SNES_ADDRr[0] <= SNES_ADDR_IN;
  SNES_PAr[6] <= SNES_PAr[5];
  SNES_PAr[5] <= SNES_PAr[4];
  SNES_PAr[4] <= SNES_PAr[3];
  SNES_PAr[3] <= SNES_PAr[2];
  SNES_PAr[2] <= SNES_PAr[1];
  SNES_PAr[1] <= SNES_PAr[0];
  SNES_PAr[0] <= SNES_PA_IN;
  SNES_DATAr[4] <= SNES_DATAr[3];
  SNES_DATAr[3] <= SNES_DATAr[2];
  SNES_DATAr[2] <= SNES_DATAr[1];
  SNES_DATAr[1] <= SNES_DATAr[0];
  SNES_DATAr[0] <= SNES_DATA;
end

parameter ST_IDLE            = 11'b00000000001;
parameter ST_MCU_RD_ADDR     = 11'b00000000010;
parameter ST_MCU_RD_END      = 11'b00000000100;
parameter ST_MCU_WR_ADDR     = 11'b00000001000;
parameter ST_MCU_WR_END      = 11'b00000010000;
parameter ST_GSU_ROM_RD_ADDR = 11'b00000100000;
parameter ST_GSU_ROM_RD_END  = 11'b00001000000;
parameter ST_GSU_RAM_RD_ADDR = 11'b00010000000;
parameter ST_GSU_RAM_RD_END  = 11'b00100000000;
parameter ST_GSU_RAM_WR_ADDR = 11'b01000000000;
parameter ST_GSU_RAM_WR_END  = 11'b10000000000;

`ifdef MK2
parameter SNES_DEAD_TIMEOUT = 17'd85714; // 1ms
`endif
`ifdef MK3
parameter SNES_DEAD_TIMEOUT = 17'd85867; // 1ms
`endif

parameter ROM_CYCLE_LEN = 4'd7; // Increased from 6 due to tight timing on some sd2snes.

`ifdef GSU_MK2_PLAIN
// One-hot, as XST picked for this build before the MCU write delay: left to itself it now
// picks a gray code, and the decode costs more slices than the Spartan-3 has left.
(* fsm_encoding = "one-hot" *)
`endif
reg [10:0] STATE;
initial STATE = ST_IDLE;

//assign SRTC_SNES_DATA_IN = BUS_DATA[3:0];
assign MSU_SNES_DATA_IN = BUS_DATA;
assign GSU_SNES_DATA_IN = BUS_DATA;

sd_dma snes_sd_dma(
  .CLK(CLK2),
  .SD_DAT(SD_DAT),
  .SD_CLK(SD_CLK),
  .SD_DMA_EN(SD_DMA_EN),
  .SD_DMA_STATUS(SD_DMA_STATUS),
  .SD_DMA_SRAM_WE(SD_DMA_SRAM_WE),
  .SD_DMA_SRAM_DATA(SD_DMA_SRAM_DATA),
  .SD_DMA_NEXTADDR(SD_DMA_NEXTADDR),
  .SD_DMA_PARTIAL(SD_DMA_PARTIAL),
  .SD_DMA_PARTIAL_START(SD_DMA_PARTIAL_START),
  .SD_DMA_PARTIAL_END(SD_DMA_PARTIAL_END),
  .SD_DMA_START_MID_BLOCK(SD_DMA_START_MID_BLOCK),
  .SD_DMA_END_MID_BLOCK(SD_DMA_END_MID_BLOCK),
  .DBG_cyclecnt(SD_DMA_DBG_cyclecnt),
  .DBG_clkcnt(SD_DMA_DBG_clkcnt)
);

assign SD_DMA_TO_ROM = (SD_DMA_STATUS && (SD_DMA_TGT == 2'b00));

`ifndef GSU3_NODAC
dac snes_dac(
  .clkin(CLK2),
  .sysclk(SNES_SYSCLK),
  .mclk_out(DAC_MCLK),
  .lrck_out(DAC_LRCK),
  .sdout(DAC_SDOUT),
  .we(SD_DMA_TGT==2'b01 ? SD_DMA_SRAM_WE : 1'b1),
  .pgm_address(dac_addr),
  .pgm_data(SD_DMA_SRAM_DATA),
  .DAC_STATUS(DAC_STATUS),
  .volume(msu_volumerq_out),
  .vol_latch(msu_volume_latch_out),
  .vol_select(dac_vol_select_out),
  .palmode(dac_palmode_out),
  .play(dac_play),
  .reset(dac_reset),
  .dac_address_ext(dac_ptr_addr)
);
`else
// gsu3 on the Mk.II: no MSU-1 audio.  Dropping the DAC audio path makes room for
// the FX3 core on the Spartan-3.
assign DAC_MCLK  = 1'b0;
assign DAC_LRCK  = 1'b0;
assign DAC_SDOUT = 1'b0;
assign DAC_STATUS = 1'b0;  // implicit net; the mcu_cmd status word reads it
`endif

`ifdef GSU3_NOMSU
// ...nor the MSU-1 register block: FEAT_MSU1 is never set for FX3 carts on the
// Mk.II, so msu_enable never fires and nothing reachable is lost.
assign MSU_SNES_DATA_OUT = 8'h00;
assign msu_status_out    = 8'h00;
assign msu_volumerq_out  = 8'h00;
assign msu_addressrq_out = 32'h0;
assign msu_trackrq_out   = 16'h0;
`else
msu snes_msu (
  .clkin(CLK2),
  .enable(msu_enable),
  .pgm_address(msu_write_addr),
  .pgm_data(SD_DMA_SRAM_DATA),
  .pgm_we(SD_DMA_TGT==2'b10 ? SD_DMA_SRAM_WE : 1'b1),
  .reg_addr(SNES_ADDR[2:0]),
  .reg_data_in(MSU_SNES_DATA_IN),
  .reg_data_out(MSU_SNES_DATA_OUT),
  .reg_oe_falling(SNES_RD_start),
  .reg_oe_rising(SNES_RD_end),
  .reg_we_rising(SNES_WR_end),
  .status_out(msu_status_out),
  .volume_out(msu_volumerq_out),
  .volume_latch_out(msu_volume_latch_out),
  .addr_out(msu_addressrq_out),
  .track_out(msu_trackrq_out),
  .status_reset_bits(msu_status_reset_bits),
  .status_set_bits(msu_status_set_bits),
  .status_reset_we(msu_status_reset_we),
  .msu_address_ext(msu_ptr_addr),
  .msu_address_ext_write(msu_addr_reset),
  .DBG_msu_reg_oe_rising(DBG_msu_reg_oe_rising),
  .DBG_msu_reg_oe_falling(DBG_msu_reg_oe_falling),
  .DBG_msu_reg_we_rising(DBG_msu_reg_we_rising),
  .DBG_msu_address(DBG_msu_address),
  .DBG_msu_address_ext_write_rising(DBG_msu_address_ext_write_rising)
);
`endif

spi snes_spi(
  .clk(CLK2),
  .MOSI(SPI_MOSI),
  .MISO(SPI_MISO),
  .SSEL(SPI_SS),
  .SCK(SPI_SCK),
  .cmd_ready(spi_cmd_ready),
  .param_ready(spi_param_ready),
  .cmd_data(spi_cmd_data),
  .param_data(spi_param_data),
  .endmessage(spi_endmessage),
  .startmessage(spi_startmessage),
  .input_data(spi_input_data),
  .byte_cnt(spi_byte_cnt),
  .bit_cnt(spi_bit_cnt)
);

// GSU ROM access
reg  [15:0] GSU_ROM_DINr;
wire [23:0] GSU_ROM_ADDR;
wire        GSU_ROM_WORD;

reg  [7:0]  GSU_RAM_DINr;
wire [18:0] GSU_RAM_ADDR;
wire [7:0]  GSU_RAM_DOUT;
wire        GSU_RAM_WORD;

`ifdef GSU3
// GSU (superfx), gsu3 variant: the pipelined FX3 core.
`ifdef GSU3_HALF
// half-rate core: CE on every other CLK2 edge; one-cycle strobes are stretched to
// two cycles so exactly one enabled edge sees each of them
reg gsu_ce = 1'b0;
reg gsu_rst_d = 1'b0, gsu_rd_start_d = 1'b0, gsu_wr_end_d = 1'b0;
always @(posedge CLK2) begin
  gsu_ce         <= ~gsu_ce;
  gsu_rst_d      <= SNES_reset_strobe;
  gsu_rd_start_d <= SNES_RD_start;
  gsu_wr_end_d   <= SNES_WR_end;
end
wire gsu_rst      = SNES_reset_strobe | gsu_rst_d;
wire gsu_rd_start = SNES_RD_start | gsu_rd_start_d;
wire gsu_wr_end   = SNES_WR_end   | gsu_wr_end_d;
// the core's bus requests are registers that stay up for one core cycle (two CLK2
// cycles); hand the memory FSMs a single-cycle request like full rate
wire gsu_rom_rrq_w, gsu_ram_rrq_w, gsu_ram_wrq_w;
wire GSU_ROM_RRQ = gsu_rom_rrq_w & ~gsu_ce;
wire GSU_RAM_RRQ = gsu_ram_rrq_w & ~gsu_ce;
wire GSU_RAM_WRQ = gsu_ram_wrq_w & ~gsu_ce;
`else
wire gsu_ce       = 1'b1;
wire gsu_rst      = SNES_reset_strobe;
wire gsu_rd_start = SNES_RD_start;
wire gsu_wr_end   = SNES_WR_end;
wire gsu_rom_rrq_w, gsu_ram_rrq_w, gsu_ram_wrq_w;
wire GSU_ROM_RRQ = gsu_rom_rrq_w;
wire GSU_RAM_RRQ = gsu_ram_rrq_w;
wire GSU_RAM_WRQ = gsu_ram_wrq_w;
`endif
gsu_fx3 snes_gsu (
  .RST(gsu_rst),
  .CLK(CLK2),
  .CE(gsu_ce),
  .pause(1'b0),
  .SS_EN(1'b0),

  .SAVERAM_MASK(SAVERAM_MASK),
  .ROM_MASK(ROM_MASK),

  // MMIO interface
  .ENABLE(gsu_enable),
  .SNES_RD_start(gsu_rd_start),
  .SNES_WR_start(1'b0),   // unused by the core
  .SNES_WR_end(gsu_wr_end),
  .ROM_BUS_RRQ(gsu_rom_rrq_w),
  .RAM_BUS_RRQ(gsu_ram_rrq_w),
  .RAM_BUS_WRQ(gsu_ram_wrq_w),
`else
// GSU (superfx)
gsu snes_gsu (
  .RST(SNES_reset_strobe),
  .CLK(CLK2),
  .pause(gsu_exec_pause),
  .SS_EN(gsu_ss_enable),

  .SAVERAM_MASK(SAVERAM_MASK),
  .ROM_MASK(ROM_MASK),

  // MMIO interface
  .ENABLE(gsu_enable),
  .SNES_RD_start(SNES_RD_start),
  .SNES_WR_start(SNES_WR_start),
  .SNES_WR_end(SNES_WR_end),
  .ROM_BUS_RRQ(GSU_ROM_RRQ),
  .RAM_BUS_RRQ(GSU_RAM_RRQ),
  .RAM_BUS_WRQ(GSU_RAM_WRQ),
`endif
  .SNES_ADDR(SNES_ADDR[9:0]),
  .DATA_IN(GSU_SNES_DATA_IN),
  .DATA_ENABLE(gsu_data_enable),
  .DATA_OUT(GSU_SNES_DATA_OUT),

  // ROM interface
  .ROM_BUS_RDY(GSU_ROM_RDY),
  .ROM_BUS_WORD(GSU_ROM_WORD),
  .ROM_BUS_ADDR(GSU_ROM_ADDR),
  .ROM_BUS_RDDATA(GSU_ROM_DINr),

  // RAM interface
  .RAM_BUS_RDY(GSU_RAM_RDY),
  .RAM_BUS_WORD(GSU_RAM_WORD),
  .RAM_BUS_ADDR(GSU_RAM_ADDR),
  .RAM_BUS_RDDATA(GSU_RAM_DINr),
  .RAM_BUS_WRDATA(GSU_RAM_DOUT),
  
`ifdef GSU3
  // FX3 mode
  .FX3(IS_FX3),

`endif
  // ACTIVE interface
  //.ACTIVE(GSU_ACTIVE),
  .IRQ(GSU_IRQ),
  .RON(GSU_RON),
  .RAN(GSU_RAN),
  .GO(GSU_GO),
  
  .SPEED(dsp_feat[0]),
  
  // State debug read interface
  .PGM_ADDR(GSU_PGM_ADDR), // [9:0]
  .PGM_DATA(GSU_PGM_DATA), // [7:0]

  // config
  .reg_group_in(reg_group),
  .reg_index_in(reg_index),
  .reg_value_in(reg_value),
  .reg_invmask_in(reg_invmask),
  .reg_we_in(reg_we),
  .reg_read_in(reg_read),
  .config_data_out(gsu_config_data),

  .DBG(DBG_GSU)
);

reg [7:0] MCU_DINr;
reg [7:0] MCU_ROM_DINr;
reg [7:0] MCU_RAM_DINr;
wire [7:0] MCU_DOUT;
wire [31:0] cheat_pgm_data;
wire [7:0] cheat_data_out;
wire [2:0] cheat_pgm_idx;

mcu_cmd snes_mcu_cmd(
  .clk(CLK2),
  .snes_sysclk(SNES_SYSCLK),
  .cmd_ready(spi_cmd_ready),
  .param_ready(spi_param_ready),
  .cmd_data(spi_cmd_data),
  .param_data(spi_param_data),
  .mcu_mapper(MAPPER),
  .mcu_write(MCU_WRITE),
  .mcu_data_in(MCU_DINr),
  .mcu_data_out(MCU_DOUT),
  .spi_byte_cnt(spi_byte_cnt),
  .spi_bit_cnt(spi_bit_cnt),
  .spi_data_out(spi_input_data),
  .addr_out(MCU_ADDR),
  .saveram_mask_out(SAVERAM_MASK),
  .rom_mask_out(ROM_MASK),
  .SD_DMA_EN(SD_DMA_EN),
  .SD_DMA_STATUS(SD_DMA_STATUS),
  .SD_DMA_NEXTADDR(SD_DMA_NEXTADDR),
  .SD_DMA_SRAM_DATA(SD_DMA_SRAM_DATA),
  .SD_DMA_SRAM_WE(SD_DMA_SRAM_WE),
  .SD_DMA_TGT(SD_DMA_TGT),
  .SD_DMA_PARTIAL(SD_DMA_PARTIAL),
  .SD_DMA_PARTIAL_START(SD_DMA_PARTIAL_START),
  .SD_DMA_PARTIAL_END(SD_DMA_PARTIAL_END),
  .SD_DMA_START_MID_BLOCK(SD_DMA_START_MID_BLOCK),
  .SD_DMA_END_MID_BLOCK(SD_DMA_END_MID_BLOCK),
  .dac_addr_out(dac_addr),
  .DAC_STATUS(DAC_STATUS),
  .dac_play_out(dac_play),
  .dac_reset_out(dac_reset),
  .dac_vol_select_out(dac_vol_select_out),
  .dac_palmode_out(dac_palmode_out),
  .dac_ptr_out(dac_ptr_addr),
  .msu_addr_out(msu_write_addr),
  .MSU_STATUS(msu_status_out),
  .msu_status_reset_out(msu_status_reset_bits),
  .msu_status_set_out(msu_status_set_bits),
  .msu_status_reset_we(msu_status_reset_we),
  .msu_volumerq(msu_volumerq_out),
  .msu_addressrq(msu_addressrq_out),
  .msu_trackrq(msu_trackrq_out),
  .msu_ptr_out(msu_ptr_addr),
  .msu_reset_out(msu_addr_reset),
  .gsu_addr_out(GSU_PGM_ADDR),
  .gsu_data(GSU_PGM_DATA),
  // config
  .reg_group_out(reg_group),
  .reg_index_out(reg_index),
  .reg_value_out(reg_value),
  .reg_invmask_out(reg_invmask),
  .reg_we_out(reg_we),
  .reg_read_out(reg_read),
  // vv config data in vv
  .gsu_config_data_in(gsu_config_data),
  // ^^ config data in ^^
  .featurebits_out(featurebits),
  .mcu_rrq(MCU_RRQ),
  .mcu_wrq(MCU_WRQ),
  .mcu_rq_rdy(MCU_RDY),
  .region_out(mcu_region),
  .snescmd_addr_out(snescmd_addr_mcu),
  .snescmd_we_out(snescmd_we_mcu),
  .snescmd_data_out(snescmd_data_out_mcu),
  .snescmd_data_in(snescmd_data_in_mcu),
  .cheat_pgm_idx_out(cheat_pgm_idx),
  .cheat_pgm_data_out(cheat_pgm_data),
  .cheat_pgm_we_out(cheat_pgm_we),
  .dsp_feat_out(dsp_feat)
);

`ifdef LPMAP
// Link Play map, $2BB2 (the register of sd2snes_base/main.v:1972-1973, same bits):
// {Fx_rd, Fx_wr, Ex_rd, Ex_wr, cmd_rd, cmd_wr}.  Written by the SNES (BRAM writable) and
// by the MCU (its write to BRAM cell $1B2).  Fx is kept for the bit layout but has no
// effect in this core ($F0-$FF stay GSU RAM).  Born 0: the FPGA is configured on every
// core load.  The game reads $2BB2 back from the BRAM cell, as on the other cores.
wire IS_LPWIN;
wire map_enable;
wire snescmd_enable_lo;
reg [5:0] map_r; initial map_r = 6'b0;
wire map_Ex_rd   = map_r[3];
wire map_Ex_wr   = map_r[2];
wire map_cmd_rd  = map_r[1];
wire map_cmd_wr  = map_r[0];
wire map_cmd_any = map_r[1] | map_r[0];
`endif

address snes_addr(
  .CLK(CLK2),
  .MAPPER(MAPPER),
  .featurebits(featurebits),
  .SNES_ADDR(SNES_ADDR), // requested address from SNES
  .SNES_PA(SNES_PA),
  .SNES_ROMSEL(SNES_ROMSEL),
  .ROM_ADDR(MAPPED_SNES_ADDR),   // Address to request from SRAM (active low)
  .ROM_HIT(ROM_HIT),     // want to access RAM0
  .IS_SAVERAM(IS_SAVERAM),
  .IS_ROM(IS_ROM),
  .IS_WRITABLE(IS_WRITABLE),
  .IS_PATCH(IS_PATCH),
  .gsu_ss_enable(gsu_ss_enable),
`ifdef LPMAP
  .map_Ex_rd(map_Ex_rd),
  .map_Ex_wr(map_Ex_wr),
  .map_cmd_any(map_cmd_any),
  .SNES_WRITE_early(SNES_WRITE_early),
  .IS_LPWIN(IS_LPWIN),
  .map_enable(map_enable),
  .snescmd_enable_lo(snescmd_enable_lo),
`endif
  .snescmd_unlock(snescmd_unlock),
`ifdef GSU3
  .fx3(IS_FX3),
`endif
  .SAVERAM_MASK(SAVERAM_MASK),
  .ROM_MASK(ROM_MASK),
  //MSU-1
  .msu_enable(msu_enable),
  //GSU
  .gsu_enable(gsu_enable),
  .r213f_enable(r213f_enable),
  .r2100_hit(r2100_hit),
  .snescmd_enable(snescmd_enable),
  .nmicmd_enable(nmicmd_enable),
  .return_vector_enable(return_vector_enable),
  .branch1_enable(branch1_enable),
  .branch2_enable(branch2_enable),
  .branch3_enable(branch3_enable)
);

reg pad_latch = 0;
reg [4:0] pad_cnt = 0;

reg snes_ajr = 0;

cheat snes_cheat(
  .clk(CLK2),
  .SNES_ADDR(SNES_ADDR),
  .SNES_PA(SNES_PA),
  .SNES_DATA(SNES_DATA),
  .SNES_reset_strobe(SNES_reset_strobe),
  .SNES_wr_strobe(SNES_WR_end),
  .SNES_rd_strobe(SNES_RD_start),
`ifdef LPMAP
  .snescmd_enable(snescmd_enable_lo),   // never the $2C00 twin: hook commands stay at $2A00/$2BFD
`else
  .snescmd_enable(snescmd_enable),
`endif
  .nmicmd_enable(nmicmd_enable),
  .return_vector_enable(return_vector_enable),
  .branch1_enable(branch1_enable),
  .branch2_enable(branch2_enable),
  .branch3_enable(branch3_enable),
  .pad_latch(pad_latch),
  .snes_ajr(snes_ajr),
  .SNES_cycle_start(SNES_cycle_start),
  .pgm_idx(cheat_pgm_idx),
  .pgm_we(cheat_pgm_we),
  .pgm_in(cheat_pgm_data),
  .data_out(cheat_data_out),
  .cheat_hit(cheat_hit),
  .snescmd_unlock(snescmd_unlock)
);

wire [7:0] snescmd_dout;

`ifdef LPMAP
reg snescmd_addr_map_r; always @(posedge CLK2) snescmd_addr_map_r <= (snescmd_addr_mcu == 9'h1B2);
always @(posedge CLK2) begin
`ifdef LPMAP_CHEAP
  // exploration only (fit probe): no Fx, one Ex bit
  if      (SNES_WR_end & (snescmd_unlock | feat_cmd_unlock | map_cmd_wr) & map_enable)
    map_r <= {2'b00, SNES_DATA[3] | SNES_DATA[2], 1'b0, SNES_DATA[1:0]};
  else if (snescmd_we_mcu & snescmd_addr_map_r)
    map_r <= {2'b00, snescmd_data_out_mcu[3] | snescmd_data_out_mcu[2], 1'b0, snescmd_data_out_mcu[1:0]};
`else
  if      (SNES_WR_end & (snescmd_unlock | feat_cmd_unlock | map_cmd_wr) & map_enable) map_r <= SNES_DATA[5:0];
  else if (snescmd_we_mcu & snescmd_addr_map_r)                                         map_r <= snescmd_data_out_mcu[5:0];
`endif
end
// SNES-side BRAM write enable.  The $2C00 twin of cell $1B2 ($2DB2) is not writable from
// the SNES: a write there would change the cell the game reads back as $2BB2 without
// touching map_r (the layout never uses $2DB2-$2DFF; the Link Play descriptor generator, not part of this
// repository, also refuses it).
`ifdef LPMAP_CHEAP
wire snescmd_wea = SNES_WR_end & ((snescmd_unlock | feat_cmd_unlock | map_cmd_wr) & snescmd_enable);
`else
wire lp_twin_1b2 = ~SNES_ADDR[22] & (SNES_ADDR[15:0] == 16'h2DB2);
wire snescmd_wea = SNES_WR_end & ((snescmd_unlock | feat_cmd_unlock | map_cmd_wr) & snescmd_enable) & ~lp_twin_1b2;
`endif
`endif

parameter ST_R213F_ARMED     = 4'b0001;
parameter ST_R213F_WAITBUS   = 4'b0010;
parameter ST_R213F_HOLD      = 4'b1000;

reg [7:0] r213fr;
reg r213f_forceread;
reg [2:0] r213f_delay;
reg [3:0] r213f_state;
initial r213fr = 8'h55;
initial r213f_forceread = 1;
initial r213f_state = ST_R213F_ARMED;
initial r213f_delay = 3'b001;

reg [7:0] r2100r = 0;
reg r2100_forcewrite = 0;
reg r2100_forcewrite_pre = 0;
wire [3:0] r2100_limit = featurebits[10:7];
wire [3:0] r2100_limited = (SNES_DATA[3:0] > r2100_limit) ? r2100_limit : SNES_DATA[3:0];
wire r2100_patch = featurebits[6];
wire r2100_enable = r2100_hit & (r2100_patch | ~(&r2100_limit));

wire snoop_4200_enable = {SNES_ADDR[22], SNES_ADDR[15:0]} == 17'h04200;
// regshadow write-snoop windows (see SNES_DATABUS_OE/DIR)
`ifdef GSU3_NOSHADOW
wire snoop_42xx_enable = 1'b0;
wire rs_snoop_pawr_oe  = 1'b0;
`else
wire snoop_42xx_enable = ~SNES_ADDR[22] & (SNES_ADDR[15:5] == 11'b01000010000);
wire rs_snoop_pawr_oe  = ~SNES_PAWR & (SNES_PA < 8'h40);
`endif

// In-game cheat overlay coprocessor pause ($202C bit0, same protocol as the SA-1/
// CX4 cores): freezes the GSU execution clock-enable; memory FSMs drain (gsu.v).
// This is the ONLY producer of the execution freeze -- the in-game hook itself
// yields the bus but leaves the GSU running (see gsu_hook_yield below).
`ifdef GSU_LP
wire snapshot_pause = 1'b0;   // no overlay in the Link Play mode
`else
reg snapshot_pause; initial snapshot_pause = 1'b0;
always @(posedge CLK2) begin
  if(SNES_reset_strobe)
    snapshot_pause <= 1'b0;
  else if(SNES_WR_end & ~SNES_ADDR[22] & (SNES_ADDR[15:0] == 16'h202C))
    snapshot_pause <= SNES_DATA[0];
end
`endif

// While the in-game hook executes (snescmd_unlock: vector redirect until shortly
// after hook exit) the CPU MAY fetch the savestate/overlay handler from the
// IS_PATCH window (PSRAM).  With the GSU running under RON the ROM arbiter gives
// the GSU every slot (free_strobe held 1) so an SNES-side PSRAM fetch is never
// serviced -> the handler executes garbage and the game hard-freezes (seen in HW
// when the overlay combo lands on a GSU-heavy scene).  The arbiter therefore has
// to be yielded back to the SNES while PSRAM is actually being executed.
//
// TWO SEPARATE THINGS, and only ONE of them is a hook requirement:
//
//   gsu_hook_yield -- bus priority.  Required: it is what fixes the hard-freeze.
//   gsu_exec_pause -- execution freeze ($202C only).  NOT a hook requirement.
//
// The freeze used to be driven by the hook as well (first snescmd_unlock, then the
// IS_PATCH scope below), which is inherited conservatism: the game's OWN NMI never
// stops the GSU -- the chip keeps rendering in parallel with the ISR, by design --
// and our handler is just another ISR as far as the GSU is concerned.  Stopping it
// costs a hooked frame stub (~50 SNES cycles) + handler (~95-150) + the 72-cycle
// unlock countdown ~= 220-270 CPU cycles ~= 55-75us of DEAD GSU per frame (~0.4% of
// a 16.6ms frame, ~1 scanline).  Measured on HW (Yoshi's Island 1-1, real gameplay
// with a button held so branch1 enters the handler every NMI): 52 of 105 frame
// pairs showed a +-1..2px vertical jump -- a frame-limited renderer alternating
// around its buffer-flip deadline.  Zeroing the stub-only frames (the IS_PATCH
// scoping above this) did not move that number, because with a button held the
// handler runs EVERY frame.
//
// Running instead of pausing does not give the handler's PSRAM fetches away: the
// yield puts the ROM arbiter back into its STANDARD SNES-priority scheme, which
// already is a per-access yield -- free_strobe is a one-cycle grant taken at
// SNES_PULSE_end (end of the previous SNES access, the calibrated safe point the
// base core uses for MCU traffic during game ROM reads) plus one at
// SNES_cycle_start in every cycle where the SNES is NOT hitting PSRAM
// (~ROM_HIT: WRAM, $21xx/$42xx, stack).  A granted slot drains in
// ST_MEM_DELAY (8) + RD_END (1) = 10 CLK2 ~= 116ns, ~40% of a 279ns FastROM cycle,
// so it is over long before the SNES samples its data -- the same argument as the
// single drain slot the IS_PATCH scoping already accepted, applied per cycle.  The
// GSU keeps 100% of its cache/RAM execution and roughly half its peak ROM fetch
// bandwidth instead of stopping dead.
//
// The whole stub path (nmihook / nmi_manual_read / nmi_echocmd / nmi_patches /
// nmi_exit, $002A10-$002BFD, incl. NMI_WRAM_CHEATS at $002AD8) lives in snescmd
// BRAM; it touches only $004218 / $004016, the WRAM stack and BRAM, and exits
// through jmp ($ffxx) whose vector bytes are served combinationally by the RON
// stub in the SNES_DATA mux below -- it never needs a ROM/PSRAM bus grant.  Only
// the jsl into the $C0xxxx handler does, and that fetch asserts IS_PATCH itself.
//
// So the yield arms off IS_PATCH combinationally (the very cycle that first
// addresses $C0-$FF already yields) and latches for the rest of the unlock so the
// handler keeps SNES bus priority across its non-$C0 accesses (WRAM, $21xx/$42xx,
// stack).  RON is untouched, so vector fetches still serve the RON stub and the
// game's RON-wait resolves normally.
//
// What still relies on the GSU being stopped, and why each is unaffected:
//   - overlay: writes $202C=1 as its FIRST instruction (cheatoverlay.a65), so the
//     long snapshot/list phase keeps the bespoke clock freeze it always had; only
//     the handler prologue that dispatches to it now runs with the GSU alive,
//     exactly like the game's own ISR.
//   - GSU savestate: uses run-to-stop (window $E8:00FE), requested EARLY in the
//     handler (savestate.a65 ss_gsu_early), and the freeze logic in gsu.v already
//     OVERRIDES this pause while a halt is pending so the program can reach GO=0.
//     Capture/restore run under ss_frozen_r, which holds gsu_clock_en low
//     unconditionally -- independent of this signal.
//   - window/MMIO writes (snes_writebuf_val_r & ~gsu_clock_en) are phase gates,
//     not stop gates: gsu_clock_en is a 1-in-4 enable and the write buffer is a
//     level held until consumed, so they land whether the GSU runs or not.
//   - VRAM/CGRAM snapshot readback: the GSU never writes VRAM (it plots into cart
//     RAM / ROM buffers and the game DMAs them), so a running GSU cannot dirty
//     what the overlay reads back through $2139/$213B.
reg gsu_hook_psram_r; initial gsu_hook_psram_r = 1'b0;
always @(posedge CLK2) begin
  if(~snescmd_unlock) gsu_hook_psram_r <= 1'b0;
  else if(IS_PATCH)   gsu_hook_psram_r <= 1'b1;
end
`ifdef LPMAP
// Link Play window: the same yield, but not latched for a whole session (the Doom reads
// its textures from ROM through the GSU all the time).  Every access to the window
// re-arms a count of 16 SNES cycles: code running from the window keeps the yield (no
// 65816 instruction goes 8 cycles without an opcode fetch; MVN/MVP and DMA out of the
// window touch it every iteration), code in WRAM that only reads a variable at $E0
// yields for 16 cycles and gives the bus back.  The yield and the count go by the address
// alone (any Ex bit, banks $Ex), not by IS_LPWIN: with only Ex_wr set IS_LPWIN rises with
// /WR, which is too late to keep a GSU slot from starting under a write that is the first
// access (the gate then holds most of the pulse).  The rd/wr bits only pick the
// translation (address.v).  WAI/STP executed from the window hold the yield (the descriptor
// generator keeps them out of layer code).
wire lp_win_adr = (map_Ex_rd | map_Ex_wr) & (SNES_ADDR[23:20] == 4'hE);
assign lp_win_1bit = lp_win_adr & ~(map_Ex_rd & map_Ex_wr);
`ifdef LPMAP_CHEAP
reg [3:0] lp_yield_cnt; initial lp_yield_cnt = 4'd0;
always @(posedge CLK2) begin
  if (lp_win_adr)                            lp_yield_cnt <= 4'd15;
  else if (SNES_cycle_end & |lp_yield_cnt)   lp_yield_cnt <= lp_yield_cnt - 1'b1;
end
`else
reg [4:0] lp_yield_cnt; initial lp_yield_cnt = 5'd0;
always @(posedge CLK2) begin
  if (lp_win_adr)                            lp_yield_cnt <= 5'd16;
  else if (SNES_cycle_end & |lp_yield_cnt)   lp_yield_cnt <= lp_yield_cnt - 1'b1;
end
`endif
assign gsu_hook_yield = snapshot_pause | IS_PATCH | lp_win_adr | gsu_hook_psram_r | (|lp_yield_cnt);
`else
assign gsu_hook_yield = snapshot_pause | IS_PATCH | gsu_hook_psram_r;
`endif
assign gsu_exec_pause = snapshot_pause;
wire r4016_enable = {SNES_ADDR[22], SNES_ADDR[15:0]} == 17'h04016;

always @(posedge CLK2) begin
  r2100_forcewrite <= r2100_forcewrite_pre;
end
`ifndef MK2
// a DMA write is forced from the sample on, a CPU write a clock later
wire r2100_drive = r2100_forcewrite | (r2100_forcewrite_pre & ({SNES_ADDR[22], SNES_ADDR[15:0]} != 17'h02100));
`endif

always @(posedge CLK2) begin
  if(SNES_WR_end & snoop_4200_enable) begin
    snes_ajr <= SNES_DATA[0];
  end
end

always @(posedge CLK2) begin
  if(SNES_WR_end & r4016_enable) begin
    pad_latch <= 1'b1;
    pad_cnt <= 5'h0;
  end
  if(SNES_RD_start & r4016_enable) begin
    pad_cnt <= pad_cnt + 1;
    if(&pad_cnt[3:0]) begin
      pad_latch <= 1'b0;
    end
  end
end

`ifdef GSU3_NOSHADOW
// no in-game hooks on FX3 carts (cheat.c): nothing ever reads the register shadow
wire shadow_ppu_hit = 1'b0;
wire shadow_cpu_hit = 1'b0;
wire [7:0] regshadow_dout = 8'h00;
`else
// PPU-register capture via the base ctx.v counter scheme (fire at count==4 from the
// write start).  CLK2 here is 85.9 MHz -- the same frequency where the SA-1 regshadow
// was hardware-validated (REGSHADOW_TEST) -- so the base-calibrated shift patterns
// apply.  Requires the snoop OE/DIR terms below: without them the data-bus level
// shifter stays disabled for B-bus writes to non-cart addresses and every capture
// design reads bus float (the CX4/OBC1/S-DD1 audit lesson).
wire rs_pawr_start_early = ((SNES_PAWRr[4:1] | SNES_PAWRr[5:2]) == 4'b1110);
reg [3:0] rs_pawr_cnt;   initial rs_pawr_cnt   = 0;
reg       rs_pawr_end;   initial rs_pawr_end   = 0;
reg       rs_pawr_end_r; initial rs_pawr_end_r = 0;
reg [7:0] rs_data_r;     initial rs_data_r     = 0;
always @(posedge CLK2) begin
  if (rs_pawr_end)               rs_pawr_cnt <= 0;
  else if (rs_pawr_start_early)  rs_pawr_cnt <= 1;
  else if (|rs_pawr_cnt)         rs_pawr_cnt <= rs_pawr_cnt + 1'b1;
  // In a DMA from WRAM, data lines falling together reach the FPGA about 75 ns after /PAWR falls
  rs_pawr_end   <= (rs_pawr_cnt == 4'd4 & SNES_READ) | (rs_pawr_cnt == 4'd6);
  rs_pawr_end_r <= rs_pawr_end;      // ctx.v registers the strobe once more...
  rs_data_r     <= SNES_DATAr[0];    // ...and the data tap with it (2-cyc align)
end
wire [7:0] rs_data = rs_pawr_end_r ? rs_data_r : SNES_DATA;

// In-game cheat-overlay register shadow (regshadow.v): $F90500 (PPU, stride-2 words
// = the (1st write, 2nd write) pair) / $F90700 (CPU $42xx), read through the hook
// identity window only.
wire shadow_ppu_hit = IS_PATCH & (SNES_ADDR[23:8] == 16'hF905) & ~SNES_ADDR[7];
wire shadow_cpu_hit = IS_PATCH & (SNES_ADDR[23:8] == 16'hF907) & (SNES_ADDR[7:5] == 3'b000);
wire [7:0] regshadow_dout;
// PPU pair = mem[0x00-0x7F] indexed straight by SNES_ADDR[6:0]: the even byte of a
// stride-2 entry is the 1st write, the odd byte the 2nd (double-write regs are
// reconstructed ctx.v-style inside regshadow.v).  CPU reg = mem[0x80-0x9F].
wire [8:0] regshadow_raddr = shadow_cpu_hit ? {4'b0100, SNES_ADDR[4:0]}
                                            : {2'b00,  SNES_ADDR[6:0]};
regshadow snes_regshadow(
  .clk(CLK2),
  .pawr_end(rs_pawr_end_r),
  .wr_end(SNES_WR_end),
  .snes_addr(SNES_ADDR),
  .snes_pa(SNES_PA),
  .snes_data(rs_data),
  .rd_addr(regshadow_raddr),
  .rd_data(regshadow_dout)
);
`endif

assign SNES_DATA = (r213f_enable & ~SNES_PARD) ? (r213f_forceread ? 8'bZ : r213fr)
                   :(r2100_enable & ~SNES_PAWR & `R2100_DRIVE) ? r2100r
                   :(~SNES_READ
                                & ~(r2100_enable & ~SNES_PAWR & ~`R2100_DRIVE & ~IS_ROM & ~IS_WRITABLE))
                                ? ( msu_enable ? MSU_SNES_DATA_OUT
                                  : gsu_data_enable ? GSU_SNES_DATA_OUT  // GSU MMIO read
                                  : (cheat_hit & ~feat_cmd_unlock) ? cheat_data_out
`ifdef LPMAP
                                  : ((snescmd_unlock | feat_cmd_unlock | map_cmd_rd) & snescmd_enable) ? snescmd_dout
`else
                                  : ((snescmd_unlock | feat_cmd_unlock) & snescmd_enable) ? snescmd_dout
`endif
                                  // in-game overlay register shadow read-backs: a
                                  // stride-2 entry is a PAIR, not a duplicate -- even
                                  // byte = 1st write (prev), odd byte = 2nd write
                                  // (current), reconstructed ctx.v-style in
                                  // regshadow.v.  Single-write regs store (value,
                                  // value), so the high byte is never $00.
                                  : shadow_ppu_hit ? regshadow_dout
                                  : shadow_cpu_hit ? regshadow_dout
                                  : (ROM_HIT & IS_SAVERAM) ? RAM_DATA
                                  // ~IS_PATCH: while the GSU is (frozen) running with
                                  // RON=1, plain ROM reads serve stub vector values --
                                  // the hook window must win or the overlay handler's
                                  // own code fetches and its $F2 restore-DMA reads
                                  // would all return the stub (GSU flavor of the CX4
                                  // vector-override gotcha).
                                  : (ROM_HIT & ~IS_SAVERAM & GSU_RONr & ~IS_PATCH) ? (SNES_ADDR[0] ? 8'h01 : {4'h0, (SNES_ADDR[3] & SNES_ADDR[1]), (SNES_ADDR[2] & ~^{SNES_ADDR[3],SNES_ADDR[1]}), 1'b0, SNES_ADDR[0]}) // used for interrupt vectors
                                  : (ROM_ADDR0 ? ROM_DATA[7:0] : ROM_DATA[15:8])
                                  ) : 8'bZ;

reg [3:0] ST_MEM_DELAYr;

// MCU
reg MCU_RD_PENDr = 0;
reg MCU_WR_PENDr = 0;
reg [23:0] ROM_ADDRr;

reg RQ_MCU_RDYr;
initial RQ_MCU_RDYr = 1'b1;

wire MCU_WE_HIT = |(STATE & ST_MCU_WR_ADDR);
`ifndef GSU3
// MCU write slot, address setup (seen on hardware).  Upstream drops ROM_WE on the same CLK2
// edge that puts the MCU address out (tAS = 0).  In one gsulp fit, STATE -> ROM_WE
// starts at 10.5 ns and STATE -> ROM_ADDR at 11.9 ns: WE reached the PSRAM before ANY address
// bit left the SNES's current address, and every MCU write also wrote the bus (mostly $00) at
// whatever the SNES was presenting (DP, stack, WRAM code fetches, masked to the ROM): ROM
// corrupted with the map open or closed.  WE now waits two CLK2 into the slot (6 of its 8
// CLK2 stay, 70 ns against tWP 45), as the SNES arm waits after a slot.  The MCU byte goes on
// ROM_DATA with WE, not at the slot's start: ROM_OE/ROM_CE are tied low, so with WE still
// high the PSRAM drives the bus too (bench, single-bit flips in the ROM with the USB busy).
// mcu_we_dly[1] stays 1 through ST_MCU_WR_END, so tDW (6 CLK2) and tDH are as before.
// Every gsu build but the FX3 one: the plain Mk.II fpga_gsu.bit has the same slot (its fit
// had WE 3.7 ns ahead of the address, and a Doom run outside the Link Play mode corrupted
// the ROM within minutes); the gsu3 fits were validated on hardware as they are and keep
// the old slot.
reg [1:0] mcu_we_dly; initial mcu_we_dly = 2'b00;
always @(posedge CLK2) mcu_we_dly <= {mcu_we_dly[0] & MCU_WE_HIT, MCU_WE_HIT};
`define LP_MCU_WE_OK & mcu_we_dly[1]
`else
`define LP_MCU_WE_OK
`endif
wire MCU_WR_HIT = |(STATE & (ST_MCU_WR_ADDR | ST_MCU_WR_END));
wire MCU_RD_HIT = |(STATE & (ST_MCU_RD_ADDR | ST_MCU_RD_END));
wire MCU_HIT = MCU_WR_HIT | MCU_RD_HIT;

// GSU ROM
reg GSU_ROM_RD_PENDr; initial GSU_ROM_RD_PENDr = 0;
reg GSU_ROM_WR_PENDr; initial GSU_ROM_WR_PENDr = 0;
reg [23:0] GSU_ROM_ADDRr;
reg [15:0] GSU_ROM_DATAr;
reg        GSU_ROM_WORDr;

reg RQ_GSU_ROM_RDYr; initial RQ_GSU_ROM_RDYr = 1;
assign GSU_ROM_RDY = RQ_GSU_ROM_RDYr;

wire GSU_ROM_HIT = |(STATE & ST_GSU_ROM_RD_ADDR);

`ifdef PSRAM_RFSH
// PSRAM refresh watch (Mk.II, experimental).  The Mk.II PSRAM (MT45W8MW16BGX, a DRAM with
// hidden refresh) gets ROM_CE tied low, so it only sees new accesses through address
// changes.  With the 65816 stopped (STP) and nothing else on the bus the address stays put
// for seconds and the chip loses bits (bench: 1 to 15 single-bit flips in the ROM within
// 15 s to 2 min, on any core; none with the 65816 spinning in WRAM).  The CellularRAM family
// limits the CE# low time for refresh (tCEM, a few us).  Every 256 CLK2 (~3 us) ROM_CE goes
// high for two CLK2, in a slot the arbiter grants like an MCU slot (free_slot or the SNES
// dead), only with no GSU/MCU request pending and no SD DMA, and no slot starts until CE is
// low again.  It holds the bus for less than an MCU read slot does (the address does not
// move; CE low again 2 CLK2 after the grant, tCE 70 ns), so an SNES access that survives an
// MCU slot granted at the same point survives this too.  Lowest priority: under steady GSU
// or MCU traffic the address moves anyway.
reg [7:0] rfsh_cnt;  initial rfsh_cnt  = 8'd0;
reg       rfsh_due;  initial rfsh_due  = 1'b0;
reg       rfsh_ce_r; initial rfsh_ce_r = 1'b0;   // drives ROM_CE (straight from a flip-flop)
reg       rfsh_ph;   initial rfsh_ph   = 1'b0;   // second CLK2 of the pulse
wire rfsh_go = rfsh_due & STATE[0] & (free_slot | SNES_DEADr) & ~SD_DMA_TO_ROM & ~rfsh_ce_r
             & ~GSU_ROM_RD_PENDr & ~MCU_RD_PENDr & ~MCU_WR_PENDr;
always @(posedge CLK2) begin
  rfsh_cnt  <= rfsh_cnt + 1'b1;
  if (rfsh_go) rfsh_due <= 1'b0;
  else if (&rfsh_cnt) rfsh_due <= 1'b1;
  rfsh_ce_r <= rfsh_go | (rfsh_ce_r & ~rfsh_ph);
  rfsh_ph   <= rfsh_ce_r & ~rfsh_ph;
end
`endif

`ifdef MK2
my_dcm snes_dcm(
  .CLKIN(CLKIN),
  .CLKFX(CLK2),
  .LOCKED(DCM_LOCKED),
  .RST(DCM_RST)
);

assign ROM_ADDR  = (SD_DMA_TO_ROM) ? MCU_ADDR[23:1] : GSU_ROM_HIT ? GSU_ROM_ADDRr[23:1] : MCU_HIT ? ROM_ADDRr[23:1] : MAPPED_SNES_ADDR[23:1];
assign ROM_ADDR0 = (SD_DMA_TO_ROM) ? MCU_ADDR[0]    : GSU_ROM_HIT ? GSU_ROM_ADDRr[0]    : MCU_HIT ? ROM_ADDRr[0]    : MAPPED_SNES_ADDR[0];
`ifdef PSRAM_RFSH
assign ROM_CE = rfsh_ce_r & ~SD_DMA_TO_ROM;
`else
assign ROM_CE = 1'b0;
`endif

assign p113_out = 1'b0;

snescmd_buf snescmd (
  .clka(CLK2), // input clka
`ifdef LPMAP
  .wea(snescmd_wea), // input [0 : 0] wea (map term + $2DB2 guard)
`else
  .wea(SNES_WR_end & ((snescmd_unlock | feat_cmd_unlock) & snescmd_enable)), // input [0 : 0] wea
`endif
  .addra(SNES_ADDR[8:0]), // input [8 : 0] addra
  .dina(SNES_DATA), // input [7 : 0] dina
  .douta(snescmd_dout), // output [7 : 0] douta
  .clkb(CLK2), // input clkb
  .web(snescmd_we_mcu), // input [0 : 0] web
  .addrb(snescmd_addr_mcu), // input [8 : 0] addrb
  .dinb(snescmd_data_out_mcu), // input [7 : 0] dinb
  .doutb(snescmd_data_in_mcu) // output [7 : 0] doutb
);
`endif
`ifdef MK3
pll snes_pll(
  .inclk0(CLKIN),
  .c0(CLK2),
  .locked(DCM_LOCKED),
  .areset(DCM_RST)
);

wire ROM_ADDR22;
assign ROM_ADDR22 = (SD_DMA_TO_ROM) ? MCU_ADDR[1]    : GSU_ROM_HIT ? GSU_ROM_ADDRr[1]    : MCU_HIT ? ROM_ADDRr[1]    : MAPPED_SNES_ADDR[1];
assign ROM_ADDR   = (SD_DMA_TO_ROM) ? MCU_ADDR[23:2] : GSU_ROM_HIT ? GSU_ROM_ADDRr[23:2] : MCU_HIT ? ROM_ADDRr[23:2] : MAPPED_SNES_ADDR[23:2];
assign ROM_ADDR0  = (SD_DMA_TO_ROM) ? MCU_ADDR[0]    : GSU_ROM_HIT ? GSU_ROM_ADDRr[0]    : MCU_HIT ? ROM_ADDRr[0]    : MAPPED_SNES_ADDR[0];

assign ROM_ZZ = 1'b1;
assign ROM_1CE = ROM_ADDR22;
assign ROM_2CE = ~ROM_ADDR22;

snescmd_buf snescmd (
  .clock(CLK2), // input clka
`ifdef LPMAP
  .wren_a(snescmd_wea), // input [0 : 0] wea (map term + $2DB2 guard)
`else
  .wren_a(SNES_WR_end & ((snescmd_unlock | feat_cmd_unlock) & snescmd_enable)), // input [0 : 0] wea
`endif
  .address_a(SNES_ADDR[8:0]), // input [8 : 0] addra
  .data_a(SNES_DATA), // input [7 : 0] dina
  .q_a(snescmd_dout), // output [7 : 0] douta
  .wren_b(snescmd_we_mcu), // input [0 : 0] web
  .address_b(snescmd_addr_mcu), // input [8 : 0] addrb
  .data_b(snescmd_data_out_mcu), // input [7 : 0] dinb
  .q_b(snescmd_data_in_mcu) // output [7 : 0] doutb
);
`endif

// OE always active. Overridden by WE when needed.
assign ROM_OE = 1'b0;

reg[17:0] SNES_DEAD_CNTr;
initial SNES_DEAD_CNTr = 0;

reg ROM_ADDR0_r;
always @(posedge CLK2) ROM_ADDR0_r <= ROM_ADDR0;

// MCU r/w request
always @(posedge CLK2) begin
  if(MCU_RRQ && MCU_ADDR[23:19] != 5'b11100) begin
    MCU_RD_PENDr <= 1'b1;
    RQ_MCU_RDYr <= 1'b0;
    ROM_ADDRr <= MCU_ADDR;
  end else if(MCU_WRQ && MCU_ADDR[23:19] != 5'b11100) begin
    MCU_WR_PENDr <= 1'b1;
    RQ_MCU_RDYr <= 1'b0;
    ROM_ADDRr <= MCU_ADDR;
  end else if(STATE & (ST_MCU_RD_END | ST_MCU_WR_END)) begin
    MCU_RD_PENDr <= 1'b0;
    MCU_WR_PENDr <= 1'b0;
    RQ_MCU_RDYr <= 1'b1;
  end
end

// GSU read request
always @(posedge CLK2) begin
  if(GSU_ROM_RRQ) begin
    GSU_ROM_RD_PENDr <= 1'b1;
    RQ_GSU_ROM_RDYr <= 1'b0;
    GSU_ROM_ADDRr <= GSU_ROM_ADDR;
    GSU_ROM_WORDr <= GSU_ROM_WORD;
`ifdef GSU3
  end else if(fx3_fast ? ((STATE & ST_GSU_ROM_RD_ADDR) && ST_MEM_DELAYr == 0) : (STATE & ST_GSU_ROM_RD_END)) begin
`else
  end else if(STATE & ST_GSU_ROM_RD_END) begin
`endif
    GSU_ROM_RD_PENDr <= 1'b0;
    RQ_GSU_ROM_RDYr <= 1'b1;
  end
end

always @(posedge CLK2) begin
  if(~SNES_CPU_CLKr[1]) SNES_DEAD_CNTr <= SNES_DEAD_CNTr + 1;
  else SNES_DEAD_CNTr <= 17'h0;
end

always @(posedge CLK2) begin
  SNES_reset_strobe <= 1'b0;
  if(SNES_CPU_CLKr[1]) begin
    SNES_DEADr <= 1'b0;
    if(SNES_DEADr) SNES_reset_strobe <= 1'b1;
  end
  else if(SNES_DEAD_CNTr > SNES_DEAD_TIMEOUT) SNES_DEADr <= 1'b1;
end

always @(posedge CLK2) begin
  if(SNES_DEADr & SNES_CPU_CLKr[1]) STATE <= ST_IDLE; // interrupt+restart an ongoing MCU access when the SNES comes alive
  else
  case(STATE)
    ST_IDLE: begin
      STATE <= ST_IDLE;
`ifdef PSRAM_RFSH
      if((free_slot | SNES_DEADr) & ~rfsh_ce_r) begin   // no slot while the refresh pulse holds CE high
`else
      if(free_slot | SNES_DEADr) begin
`endif
`ifdef GSU3
        if (GSU_ROM_RD_PENDr | (fx3_fast & GSU_ROM_RRQ)) begin
`else
        if (GSU_ROM_RD_PENDr) begin
`endif
          STATE <= ST_GSU_ROM_RD_ADDR;
          ST_MEM_DELAYr <= ROM_CYCLE_LEN;
        end
        else if(MCU_RD_PENDr) begin
          STATE <= ST_MCU_RD_ADDR;
          ST_MEM_DELAYr <= ROM_CYCLE_LEN;
        end
        else if(MCU_WR_PENDr) begin
          STATE <= ST_MCU_WR_ADDR;
          ST_MEM_DELAYr <= ROM_CYCLE_LEN;
        end
      end
    end
    ST_MCU_RD_ADDR: begin
      STATE <= ST_MCU_RD_ADDR;
      ST_MEM_DELAYr <= ST_MEM_DELAYr - 1;
      if(ST_MEM_DELAYr == 0) STATE <= ST_MCU_RD_END;
      MCU_ROM_DINr <= (ROM_ADDR0 ? ROM_DATA[7:0] : ROM_DATA[15:8]);
    end
    ST_MCU_WR_ADDR: begin
      STATE <= ST_MCU_WR_ADDR;
      ST_MEM_DELAYr <= ST_MEM_DELAYr - 1;
      if(ST_MEM_DELAYr == 0) STATE <= ST_MCU_WR_END;
    end
    ST_GSU_ROM_RD_ADDR: begin
      STATE <= ST_GSU_ROM_RD_ADDR;
      ST_MEM_DELAYr <= ST_MEM_DELAYr - 1;
      if(ST_MEM_DELAYr == 0) STATE <= ST_GSU_ROM_RD_END;
      GSU_ROM_DINr <= (ROM_ADDR0_r ? ROM_DATA[15:0] : {ROM_DATA[7:0],ROM_DATA[15:8]});
    end
    ST_MCU_RD_END, ST_MCU_WR_END, ST_GSU_ROM_RD_END, ST_GSU_RAM_RD_END, ST_GSU_RAM_WR_END: begin
      STATE <= ST_IDLE;
    end
  endcase
end

/***********************
 * R213F read patching *
 ***********************/
always @(posedge CLK2) begin
  case(r213f_state)
    ST_R213F_HOLD: begin
      r213f_state <= ST_R213F_HOLD;
      if(SNES_PULSE_end) begin
        r213f_forceread <= 1'b1;
        r213f_state <= ST_R213F_ARMED;
      end
    end
    ST_R213F_ARMED: begin
      r213f_state <= ST_R213F_ARMED;
      if(SNES_PARD_start & r213f_enable) begin
`ifdef MK2
        // sample and drive 2 CLK2 edges from now, 47-58 ns after /PARD falls
        // at 85.7 MHz; the S-CPU takes the data about 60 ns after /PARD falls,
        // and the Mk.II level shifter opens too slowly for one edge earlier
        r213f_delay <= 3'b001;
`else
        // sample and drive 1 CLK2 edge from now, 36-47 ns after /PARD falls
        // at 85.7 MHz; the S-CPU takes the data about 60 ns after /PARD falls,
        // and one edge earlier the data has not passed the level shifter yet
        r213f_delay <= 3'b000;
`endif
        r213f_state <= ST_R213F_WAITBUS;
      end
    end
    ST_R213F_WAITBUS: begin
      r213f_state <= ST_R213F_WAITBUS;
      r213f_delay <= r213f_delay - 1;
      if(r213f_delay == 3'b000) begin
        r213f_state <= ST_R213F_HOLD;
        r213f_forceread <= 1'b0;
        r213fr <= {SNES_DATA[7:5], mcu_region, SNES_DATA[3:0]};
      end
    end
  endcase
end

/*********************************
 * R2100 patching (experimental) *
 *********************************/
reg [3:0] r2100_bright = 0;
reg [3:0] r2100_bright_orig = 0;

always @(posedge CLK2) begin
  if(SNES_cycle_end) r2100_forcewrite_pre <= 1'b0;
  else if(SNES_PAWR_start & r2100_hit) begin
    if(r2100_patch & SNES_DATA[7]) begin
    // keep previous brightness during forced blanking so there is no DAC step
      r2100_forcewrite_pre <= 1'b1;
      r2100r <= {SNES_DATA[7], 3'b010, r2100_bright}; // 0xAx
    end else if (r2100_patch && SNES_DATA == 8'h00 && r2100r[7]) begin
    // extend forced blanking when game goes from blanking to brightness 0 (Star Fox top of screen)
      r2100_forcewrite_pre <= 1'b1;
      r2100r <= {1'b1, 3'b111, r2100_bright}; // 0xFx
    end else if (r2100_patch && SNES_DATA[3:0] < 4'h8 && r2100_bright_orig > 4'hd) begin
    // substitute big brightness changes with brightness 0 (so it is visible on 1CHIP)
      r2100_forcewrite_pre <= 1'b1;
      r2100r <= {SNES_DATA[7], 3'b011, 4'h0}; // 0x3x / 0xBx(!)
    end else if (r2100_patch | ~(&r2100_limit)) begin
    // save brightness, limit brightness
      r2100_bright <= r2100_limited;
      r2100_bright_orig <= SNES_DATA[3:0];
      if (~(&r2100_limit) && SNES_DATA[3:0] > r2100_limit) begin
        r2100_forcewrite_pre <= 1'b1;
        r2100r <= {SNES_DATA[7], 3'b100, r2100_limited}; // 0x4x / 0xCx
      end
    end
  end
end

reg MCU_WRITE_1;
always @(posedge CLK2) MCU_WRITE_1<= MCU_WRITE;

// odd addresses xxx1
// SNES->PSRAM writes used to be dropped whenever the GSU held RON (~GSU_RONr):
// a game write to ROM space is never legitimate, so the upstream gate avoids bus
// fighting.  The hook handler, however, DOES legitimately write PSRAM through the
// IS_PATCH window every hooked frame (CS_STATE/CS_INPUT_* at $FE10xx, the overlay
// scratches) -- with the gate those writes vanished silently whenever the GSU held
// GO, which is exactly the "combo only sometimes arms" class: the edge detector
// never saw its CS_INPUT_* transitions land in heavy scenes.  Resolution = the
// SA-1 write-path form after upstream 583c32fa: drive SNES_DATA onto the bus ONLY
// for IS_PATCH writes (stray game writes to ROM stay high-Z, as upstream intends;
// note ROM_WE's SNES arm only ever fired for IS_PATCH anyway, since
// IS_WRITABLE & ~IS_SAVERAM === IS_PATCH here).  The hook-scoped arbiter yield
// above keeps the GSU off the bus on every cycle that addresses the window, so
// the write cannot fight an active GSU access.
`ifdef LPMAP
// Write gate (R1.1).  The yield above is not enough for the FIRST access after the SNES
// left the window alone: with RON and no yield free_strobe is 1, so a GSU (or MCU) slot
// may start up to one CLK2 after IS_PATCH rises and holds ROM_ADDR for ~8 more CLK2
// (ROM_CYCLE_LEN).  The SNES arm of ROM_WE/ROM_DATA used to open on IS_PATCH alone:
// a window write then landed at the GSU's address (ROM corrupted), fought the PSRAM on
// ROM_DATA and fed the SNES byte to GSU_ROM_DINr.  The SNES arm now opens only with the
// bus free of GSU/MCU slots, and TWO CLK2 after the last one: ROM_ADDR goes back to the
// SNES address on the edge that ends the slot, and with one stage WE fell on the next
// edge, ~3 ns after the slowest address pin in the gsulp fit (STATE -> ROM_ADDR up to
// 20.1 ns, bus_busy_d -> ROM_WE from 11.7 ns; the Spartan-3 trce models no jitter).
// The second stage gives the address a whole CLK2 more.  The combinational
// GSU_ROM_HIT | MCU_HIT terms close the gate on the very edge a slot starts, which only
// matters for a slot starting under a window write already asserted: the yield (armed
// by the address) rules that out unless the address shows up more than ~95 ns after
// PHI2 falls, so they are a cheap guard the 65816 timing never reaches.  This applies to
// the hook window as well: it only removes a fight that was already possible with an MCU
// slot, and an MCU write is no longer cancelled by a window read in the same cycle.
reg bus_busy_d;  initial bus_busy_d  = 1'b0;
reg bus_busy_d2; initial bus_busy_d2 = 1'b0;
always @(posedge CLK2) begin
  bus_busy_d  <= GSU_ROM_HIT | MCU_HIT;
  bus_busy_d2 <= bus_busy_d;
end
wire snes_win_wr_ok = ~(GSU_ROM_HIT | MCU_HIT | bus_busy_d | bus_busy_d2);
// One Ex bit only: the decode of a $Ex write (window or GSU RAM mirror) follows /WR, so the
// translated address goes out on the CLK2 that first sees /WR low, one CLK2 before
// SNES_WRITE -- in the gsulp fit that path reaches 24.4 ns against 11.0 ns from SNES_WRITE
// to ROM_WE.  WE (PSRAM, and the GSU RAM with Ex_rd only) waits one CLK2 more there, and the
// SNES byte with it (RAM_OE is tied low: driving it earlier would fight the RAM's output).
wire lp_1bit_wr_wait = lp_win_1bit & SNES_WRITEr[2];
`define LP_WR_OK & snes_win_wr_ok & ~lp_1bit_wr_wait
`define LP_RAM_WR_OK & ~lp_1bit_wr_wait
// The SNES byte goes on ROM_DATA / RAM_DATA with the WE it belongs to, not with /WR alone:
// ROM_OE and RAM_OE are tied low, and when /WR falls with PHI2 rising SNES_WRITE is seen a
// CLK2 before SNES_CPU_CLK (which opens WE), so the FPGA fought the memory's output for a
// CLK2 (upstream, the hook path and every SAVERAM write).  SNES_CPU_CLKr[3] keeps the byte
// on for up to two CLK2 after PHI2 falls, so tDH is what it was (until SNES_WRITE rises).
`define LP_DATA_ON & (SNES_CPU_CLK | SNES_CPU_CLKr[3])
`else
`define LP_WR_OK
`define LP_RAM_WR_OK
`define LP_DATA_ON
`endif
assign ROM_DATA[7:0] = (ROM_ADDR0)
                       ?(SD_DMA_TO_ROM ? (!MCU_WRITE_1 ? MCU_DOUT : 8'bZ)
                                       : (IS_PATCH & ~SNES_WRITE `LP_DATA_ON `LP_WR_OK) ? SNES_DATA
                                       : MCU_WR_HIT `LP_MCU_WE_OK ? MCU_DOUT : 8'bZ
                        )
                       :8'bZ;

// even addresses xxx0
assign ROM_DATA[15:8] = (ROM_ADDR0)
                        ? 8'bZ
                        :(SD_DMA_TO_ROM ? (!MCU_WRITE_1 ? MCU_DOUT : 8'bZ)
                                        : (IS_PATCH & ~SNES_WRITE `LP_DATA_ON `LP_WR_OK) ? SNES_DATA
                                        : MCU_WR_HIT `LP_MCU_WE_OK ? MCU_DOUT
                                        : 8'bZ
                         );

assign ROM_WE = SD_DMA_TO_ROM
                ?MCU_WRITE
                : (ROM_HIT & IS_WRITABLE & ~IS_SAVERAM & SNES_CPU_CLK & (~GSU_RONr | IS_PATCH) `LP_WR_OK) ? SNES_WRITE
                : MCU_WE_HIT `LP_MCU_WE_OK ? 1'b0
                : 1'b1;

assign ROM_BHE =  ROM_ADDR0 && !(!SD_DMA_TO_ROM && GSU_ROM_HIT && GSU_ROM_WORDr);
assign ROM_BLE = !ROM_ADDR0 && !(!SD_DMA_TO_ROM && GSU_ROM_HIT && GSU_ROM_WORDr);

//--------------
// RAM Pipeline
//--------------
parameter ST_RAM_IDLE            = 9'b000000001;
parameter ST_RAM_MCU_RD_ADDR     = 9'b000000010;
parameter ST_RAM_MCU_RD_END      = 9'b000000100;
parameter ST_RAM_MCU_WR_ADDR     = 9'b000001000;
parameter ST_RAM_MCU_WR_END      = 9'b000010000;
parameter ST_RAM_GSU_RD_ADDR     = 9'b000100000;
parameter ST_RAM_GSU_RD_END      = 9'b001000000;
parameter ST_RAM_GSU_WR_ADDR     = 9'b010000000;
parameter ST_RAM_GSU_WR_END      = 9'b100000000;

parameter RAM_CYCLE_LEN = 4'd5;

reg [8:0] RAM_STATE; initial RAM_STATE = ST_RAM_IDLE;
reg [3:0] ST_RAM_DELAYr;

wire ram_free_slot = SNES_cycle_end | ram_free_strobe;

// Provide full bandwidth if snes is not accessing the bus.
always @(posedge CLK2) begin
  if(GSU_RANr) ram_free_strobe <= 1;
`ifdef GSU3
  else if (fx3_ram_own) ram_free_strobe <= 1;
`endif
`ifdef LPMAP
  // the same for the GSU RAM: with Ex_rd only a $Ex write turns into a GSU RAM write at /WR
  else if (SNES_cycle_start) ram_free_strobe <= (~ROM_HIT | ~IS_SAVERAM) & ~lp_win_1bit;
`else
  else if (SNES_cycle_start) ram_free_strobe <= ~ROM_HIT | ~IS_SAVERAM;
`endif
  else ram_free_strobe <= 1'b0;
end

// MCU state machine
reg MCU_RAM_RD_PENDr = 0;
reg MCU_RAM_WR_PENDr = 0;
reg [18:0] RAM_ADDRr;

reg RQ_RAM_MCU_RDYr;
initial RQ_RAM_MCU_RDYr = 1'b1;

wire MCU_RAM_WE_HIT = |(RAM_STATE & ST_RAM_MCU_WR_ADDR);
wire MCU_RAM_WR_HIT = |(RAM_STATE & (ST_RAM_MCU_WR_ADDR | ST_RAM_MCU_WR_END));
wire MCU_RAM_RD_HIT = |(RAM_STATE & (ST_RAM_MCU_RD_ADDR | ST_RAM_MCU_RD_END));
wire MCU_RAM_HIT = MCU_RAM_WR_HIT | MCU_RAM_RD_HIT;

// MCU RAM1 r/w request
always @(posedge CLK2) begin
  if(MCU_RRQ && MCU_ADDR[23:19] == 5'b11100) begin
    MCU_RAM_RD_PENDr <= 1'b1;
    RQ_RAM_MCU_RDYr <= 1'b0;
    RAM_ADDRr <= MCU_ADDR;
  end else if(MCU_WRQ && MCU_ADDR[23:19] == 5'b11100) begin
    MCU_RAM_WR_PENDr <= 1'b1;
    RQ_RAM_MCU_RDYr <= 1'b0;
    RAM_ADDRr <= MCU_ADDR;
  end else if(RAM_STATE & (ST_RAM_MCU_RD_END | ST_RAM_MCU_WR_END)) begin
    MCU_RAM_RD_PENDr <= 1'b0;
    MCU_RAM_WR_PENDr <= 1'b0;
    RQ_RAM_MCU_RDYr <= 1'b1;
  end
end

// GSU RAM
reg GSU_RAM_RD_PENDr; initial GSU_RAM_RD_PENDr = 0;
reg GSU_RAM_WR_PENDr; initial GSU_RAM_WR_PENDr = 0;
reg [18:0] GSU_RAM_ADDRr;
reg [7:0]  GSU_RAM_DATAr;
reg        GSU_RAM_WORDr;

reg RQ_GSU_RAM_RDYr; initial RQ_GSU_RAM_RDYr = 1;
assign GSU_RAM_RDY = RQ_GSU_RAM_RDYr;

wire GSU_RAM_WE_HIT = |(RAM_STATE & ST_RAM_GSU_WR_ADDR);
wire GSU_RAM_WR_HIT = |(RAM_STATE & (ST_RAM_GSU_WR_ADDR | ST_RAM_GSU_WR_END));
wire GSU_RAM_RD_HIT = |(RAM_STATE & (ST_RAM_GSU_RD_ADDR | ST_RAM_GSU_RD_END));
wire GSU_RAM_HIT    = GSU_RAM_WR_HIT | GSU_RAM_RD_HIT;

// GSU RAM1 r/w request
always @(posedge CLK2) begin
  if(GSU_RAM_RRQ) begin
    GSU_RAM_RD_PENDr <= 1'b1;
    RQ_GSU_RAM_RDYr <= 1'b0;
    GSU_RAM_ADDRr <= GSU_RAM_ADDR;
    GSU_RAM_WORDr <= GSU_RAM_WORD;
  end else if(GSU_RAM_WRQ) begin
    GSU_RAM_WR_PENDr <= 1'b1;
    RQ_GSU_RAM_RDYr <= 1'b0;
    GSU_RAM_ADDRr <= GSU_RAM_ADDR;
    GSU_RAM_WORDr <= GSU_RAM_WORD;
    GSU_RAM_DATAr <= GSU_RAM_DOUT;
`ifdef GSU3
  end else if(fx3_fast ? ((RAM_STATE & (ST_RAM_GSU_RD_ADDR | ST_RAM_GSU_WR_ADDR)) && ST_RAM_DELAYr == 0)
                       : (RAM_STATE & (ST_RAM_GSU_RD_END | ST_RAM_GSU_WR_END))) begin
`else
  end else if(RAM_STATE & (ST_RAM_GSU_RD_END | ST_RAM_GSU_WR_END)) begin
`endif
    GSU_RAM_RD_PENDr <= 1'b0;
    GSU_RAM_WR_PENDr <= 1'b0;
    RQ_GSU_RAM_RDYr <= 1'b1;
  end
end

// RAM state machine
always @(posedge CLK2) begin
  if(SNES_DEADr & SNES_CPU_CLKr[1]) RAM_STATE <= ST_RAM_IDLE; // interrupt+restart an ongoing MCU access when the SNES comes alive
  else
  case(RAM_STATE)
    ST_RAM_IDLE: begin
      if(ram_free_slot | SNES_DEADr) begin
`ifdef GSU3
        if (GSU_RAM_RD_PENDr | (fx3_fast & GSU_RAM_RRQ)) begin
`else
        if (GSU_RAM_RD_PENDr) begin
`endif
          RAM_STATE <= ST_RAM_GSU_RD_ADDR;
          ST_RAM_DELAYr <= RAM_CYCLE_LEN;
        end
        else if (GSU_RAM_WR_PENDr) begin
          RAM_STATE <= ST_RAM_GSU_WR_ADDR;
          ST_RAM_DELAYr <= RAM_CYCLE_LEN;
        end
        else if(MCU_RAM_RD_PENDr) begin
          RAM_STATE <= ST_RAM_MCU_RD_ADDR;
          ST_RAM_DELAYr <= RAM_CYCLE_LEN;
        end
        else if(MCU_RAM_WR_PENDr) begin
          RAM_STATE <= ST_RAM_MCU_WR_ADDR;
          ST_RAM_DELAYr <= RAM_CYCLE_LEN;
        end
      end
    end
    ST_RAM_MCU_RD_ADDR: begin
      ST_RAM_DELAYr <= ST_RAM_DELAYr - 1;
      if(ST_RAM_DELAYr == 0) RAM_STATE <= ST_RAM_MCU_RD_END;
      MCU_RAM_DINr <= RAM_DATA;
    end
    ST_RAM_MCU_WR_ADDR: begin
      ST_RAM_DELAYr <= ST_RAM_DELAYr - 1;
      if(ST_RAM_DELAYr == 0) RAM_STATE <= ST_RAM_MCU_WR_END;
    end
    ST_RAM_GSU_RD_ADDR: begin
      ST_RAM_DELAYr <= ST_RAM_DELAYr - 1;
      if(ST_RAM_DELAYr == 0) RAM_STATE <= ST_RAM_GSU_RD_END;
      GSU_RAM_DINr <= RAM_DATA;
    end
    ST_RAM_GSU_WR_ADDR: begin
      ST_RAM_DELAYr <= ST_RAM_DELAYr - 1;
      if(ST_RAM_DELAYr == 0) RAM_STATE <= ST_RAM_GSU_WR_END;
    end
    ST_RAM_MCU_RD_END, ST_RAM_MCU_WR_END, ST_RAM_GSU_RD_END, ST_RAM_GSU_WR_END: begin
      RAM_STATE <= ST_RAM_IDLE;
    end
  endcase
end

assign RAM_ADDR = GSU_RAM_HIT ? GSU_RAM_ADDRr[18:0] : MCU_RAM_HIT ? RAM_ADDRr[18:0] : MAPPED_SNES_ADDR[18:0];

assign RAM_DATA[7:0] = ( GSU_RAM_WR_HIT ? GSU_RAM_DATAr[7:0]
                       : (ROM_HIT & IS_SAVERAM & ~SNES_WRITE & ~GSU_RANr `LP_DATA_ON `LP_RAM_WR_OK) ? SNES_DATA
                       : MCU_RAM_WR_HIT ? MCU_DOUT
                       : 8'bZ
                       );

assign RAM_WE = ( GSU_RAM_WE_HIT ? 1'b0
                : (ROM_HIT & IS_SAVERAM & SNES_CPU_CLK & ~GSU_RANr `LP_RAM_WR_OK) ? SNES_WRITE
                : MCU_RAM_WE_HIT ? 1'b0
                : 1'b1
                );

assign RAM_OE = 1'b0;

always @(posedge CLK2) begin
  // flop data based on source
  if (STATE & ST_MCU_RD_END) begin
    MCU_DINr <= MCU_ROM_DINr;
  end
  else if (RAM_STATE & ST_RAM_MCU_RD_END) begin
    MCU_DINr <= MCU_RAM_DINr;
  end
end

assign MCU_RDY = RQ_MCU_RDYr & RQ_RAM_MCU_RDYr;

//--------------

assign SNES_DATABUS_OE = msu_enable ? 1'b0 :
                         gsu_enable & ~(SNES_READ & SNES_WRITE) ? 1'b0 :
`ifdef LPMAP
                         snescmd_enable & ~(SNES_READ & SNES_WRITE) ? ~(snescmd_unlock | feat_cmd_unlock
                                                                       | (map_cmd_wr & ~SNES_WRITE)
                                                                       | (map_cmd_rd & ~SNES_READ)) :
`else
                         snescmd_enable & ~(SNES_READ & SNES_WRITE) ? ~(snescmd_unlock | feat_cmd_unlock) :
`endif
                         (r213f_enable & !SNES_PARD) ? 1'b0 :
                         (r2100_enable & ~SNES_PAWR) ? 1'b0 :
                         // regshadow write snoop: enable the shifter (receive) during
                         // PPU B-bus writes and $42xx A-bus writes, else the snoop
                         // reads float (base does this via SNES_SNOOPPAWR_DATA_OE).
                         rs_snoop_pawr_oe ? 1'b0 :
                         (snoop_42xx_enable & ~SNES_WRITE) ? 1'b0 :
                         snoop_4200_enable ? SNES_WRITE :
                         ( (IS_ROM & SNES_ROMSEL)
                         | (!IS_ROM & !IS_SAVERAM & !IS_WRITABLE)
                         | (SNES_READ & SNES_WRITE)
                         );

/* data bus direction: 0 = SNES -> FPGA; 1 = FPGA -> SNES
 * data bus is always SNES -> FPGA to avoid fighting except when:
 *  a) the SNES wants to read
 *  b) we want to force a value on the bus
 */
// ~rs_snoop_pawr_oe | ROM_HIT | gsu_data_enable: during a snooped B-bus write the
// concurrent A-bus read (/RD low on DMA/HDMA) must NOT flip the shifter to drive --
// unless the DMA source is served by the FPGA itself: ROM/RAM/stub via ROM_HIT
// (Star Fox streams its GSU-RAM framebuffer to VRAM by DMA every frame!) and the
// GSU MMIO via gsu_data_enable (CX4 audit lesson: missing a served-source term
// makes those DMAs read float -> garbled graphics in normal gameplay).
// msu_enable: an MSU-1 video frame is a DMA from A-bus $2001 straight to $2118, so the cart has to
// drive the data bus on a READ while PAWR is low, the very cycle the PPU write snoop turns it inward.
assign SNES_DATABUS_DIR = ((~SNES_READ & (~rs_snoop_pawr_oe | ROM_HIT | gsu_data_enable | msu_enable)) | (~SNES_PARD & (r213f_enable)))
                           ? (1'b1 ^ (r213f_forceread & r213f_enable & ~SNES_PARD)
                                   ^ (r2100_enable & ~SNES_PAWR & ~`R2100_DRIVE & ~IS_ROM & ~IS_WRITABLE))
                           : ((~SNES_PAWR & r2100_enable) ? `R2100_DRIVE
                           : 1'b0);

`ifndef GSU3
assign SNES_IRQ = GSU_IRQ;
`else
// FX3 spec (hardware vs emulation): there is no FX IRQ -- end of execution is
// detected by polling R15.  Observed: SFR after STOP reads $0000 (no IRQ flag) and
// the 65816 IRQ handler never fires.
assign SNES_IRQ = GSU_IRQ & ~IS_FX3;
`endif

endmodule
