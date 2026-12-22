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

// BS-X satellite receiver (over-the-air program download, BSX_RX): built into the mk3
// base core and, on the mk2, only into the sd2snes_bsx variant (BSX_MK2 macro), which the
// firmware loads for BS-X carts.  The lean mk2 base core, the basex variant, the bootleg
// and the atari variant leave it out, and their view of this source is unchanged.
// Both also carry the base-unit pack write path (BSX_PACKWR: the full $C0-$DF flash window
// for the BS-X cart, its FPGA block erase, the decoupled program write into the writable pack,
// where the Town saves a dest 2/3 download; on the mk2 only in the lean variant, not over
// BASE_EXT), and the mk3 the download debug probe (BSX_DLDBG) too.
`ifndef BSX_RX
 `ifndef BOOTLEG
  `ifndef MK2
   `define BSX_RX
   `define BSX_PACKWR
   `define BSX_DLDBG
  `elsif BSX_MK2
   `define BSX_RX
   `ifndef BASE_EXT
    `define BSX_PACKWR
   `endif
  `endif
 `endif
`endif
// BSX_ERASEALL: the flash FSM flags a chip erase ($A7/$D0) on its own (bs_erase_all, read by
// the MCU via opcode 0xdd), since block 15 of a 1MB pack is a real block too.  Wherever a
// slotted .mpk runs (the mk3 base core and the mk2 basex variant), and always with BSX_PACKWR,
// which brings it to the mk2 BS-X Town core for the base-unit pack.
`ifndef BSX_ERASEALL
 `ifdef BSX_PACKWR
  `define BSX_ERASEALL
 `elsif BOOTLEG
 `elsif MK2
  `ifdef BASE_EXT
   `ifndef BSX_MK2
    `define BSX_ERASEALL
   `endif
  `endif
 `else
  `define BSX_ERASEALL
 `endif
`endif
// SFX_GAME_SLOT: outside the menu (any mapper but 7) the SFX fetcher may also take the
// cycle-END slot (free_end_sel) that the MCU and the ctx use, and counts the half-buffer
// refills it finished late (0xf7 bits 7:3).  Same scope as BSX_RX: the mk3 base core and the
// mk2 BS-X Town core; every other view of these sources is unchanged.
// The mk2 BS-X variant (BSX_MK2 on the lean base, no BASE_EXT) runs mapper 3 only: it
// leaves out the S-RTC and the .mpk slot, which no BS-X cart uses (mapper 3 never arms
// FEAT_BSSLOT).
`ifndef BSX_LEAN
 `ifdef MK2
  `ifdef BSX_MK2
   `ifndef BASE_EXT
    `define BSX_LEAN
   `endif
  `endif
 `endif
`endif
`ifndef BOOTLEG
 `ifndef MK2
  `define SFX_GAME_SLOT
 `elsif BSX_MK2
  `define SFX_GAME_SLOT
 `endif
`endif
// BOOTLEG_CHIP: the copy-protection chip of the sd2snes_bootleg variant (bootleg.v and its
// wiring in this file).  The Mk.II NES variants (sd2snes_nesmk2_*, NESMK2 macro) are built
// with BOOTLEG too, for the LoROM-only decoder of address.v and the mcu_cmd.v that goes with
// it, but carry no protection chip: the BOOTLEG blocks of this file test BOOTLEG_CHIP.
`ifdef BOOTLEG
 `ifndef NESMK2
  `ifndef SMSMK2
  `define BOOTLEG_CHIP
  `endif
 `endif
`endif
`ifdef NESMK2
 `define LEGACY_BUS_TIMING
`elsif ATARI
 `define LEGACY_BUS_TIMING
`endif
`ifdef LEGACY_BUS_TIMING
 `define LEGACY_DMA_TIMING
`elsif BSX_MK2
 `define LEGACY_DMA_TIMING
`elsif MK2
 `ifndef BOOTLEG
  `ifndef BASE_EXT
   `ifndef BSX_MK2
    `define LEGACY_DMA_TIMING
   `endif
  `endif
 `endif
`endif
`ifdef MK2
 `define LEGACY_2100_TIMING
`endif
`ifdef LEGACY_2100_TIMING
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

`define upper(i) (8*(i+1)-1)
`define lower(i) (8*(i+0)-0)

wire CLK2;

wire [7:0] spi_cmd_data;
wire [7:0] spi_param_data;
wire [7:0] spi_input_data;
wire [31:0] spi_byte_cnt;
wire [2:0] spi_bit_cnt;
wire [23:0] MCU_ADDR;
wire [2:0] MAPPER;
wire [7:0] SAVERAM_BASE;
wire [23:0] SAVERAM_MASK;
wire [23:0] ROM_MASK;
wire [23:0] ROM_MASK_B;
wire [23:0] SAVERAM_MASK_B;
wire [7:0] SD_DMA_SRAM_DATA;
wire [1:0] SD_DMA_TGT;
wire [10:0] SD_DMA_PARTIAL_START;
wire [10:0] SD_DMA_PARTIAL_END;

wire [10:0] dac_addr;
wire [2:0] dac_vol_select_out;
wire [8:0] dac_ptr_addr;

// SFX fetcher (sfxdma.v): autonomous menu-SFX playback straight from PSRAM.
wire [23:0] sfx_base_out;   // from mcu_cmd (0xfb)
wire [23:0] sfx_len_out;
wire        sfx_kick_out;
wire        sfx_disable_out;
wire        sfx_active;     // to mcu_cmd (0xf7 status)
wire        sfx_done;
`ifdef SFX_GAME_SLOT
wire [4:0]  sfx_late_cnt;   // refills that finished after the DAC entered their half (wraps), to mcu_cmd 0xf7
`endif
wire [23:0] SFX_ADDR;       // sfxdma -> PSRAM arbiter
wire        SFX_RRQ;
wire        SFX_RDY;
reg  [7:0]  SFX_DINr;       // byte returned to the fetcher
wire        sfx_dac_active; // sfxdma owns the dac_buf write port
wire        sfx_prime_hold; // hold DAC play during the initial prime
wire        sfx_dac_we;     // ACTIVE LOW
wire [10:0] sfx_dac_addr;
wire [7:0]  sfx_dac_data;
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
wire [7:0] DMA_SNES_DATA_IN;
wire [7:0] DMA_SNES_DATA_OUT;
wire [7:0] CTX_SNES_DATA_IN;

wire [14:0] bsx_regs;
wire [7:0] BSX_SNES_DATA_IN;
wire [7:0] BSX_SNES_DATA_OUT;
wire [7:0] bsx_regs_reset_bits;
wire [7:0] bsx_regs_set_bits;

wire [59:0] rtc_data;
wire [55:0] rtc_data_in;
wire [59:0] srtc_rtc_data_out;
wire [3:0] SRTC_SNES_DATA_IN;
wire [7:0] SRTC_SNES_DATA_OUT;

wire [15:0] featurebits;
`ifdef BOOTLEG_CHIP
wire [15:0] chipfeat;
`endif
wire feat_cmd_unlock = featurebits[5];
wire feat_bs_base_enable = featurebits[12];
`ifdef BSX_LEAN
wire feat_bs_slot = 1'b0;
`else
wire feat_bs_slot = featurebits[14];
`endif

wire r213f_enable;

wire [23:0] MAPPED_SNES_ADDR;
wire ROM_ADDR0;

wire [9:0] bs_page;
wire [8:0] bs_page_offset;
wire bs_page_enable;

wire [4:0] DBG_srtc_state;
wire DBG_srtc_we_rising;
wire [3:0] DBG_srtc_ptr;
wire [5:0] DBG_srtc_we_sreg;
wire [13:0] DBG_msu_address;
wire DBG_msu_reg_oe_rising;
wire DBG_msu_reg_oe_falling;
wire DBG_msu_reg_we_rising;
wire [2:0] SD_DMA_DBG_clkcnt;
wire [10:0] SD_DMA_DBG_cyclecnt;

wire [9:0] snescmd_addr_mcu;
wire [7:0] snescmd_data_out_mcu;
wire [7:0] snescmd_data_in_mcu;

wire [7:0] reg_group;
wire [7:0] reg_index;
wire [7:0] reg_value;
wire [7:0] reg_invmask;
wire       reg_we;
wire [7:0] reg_read;
reg [7:0] SNES_PARDr = 8'b11111111;
`ifdef LEGACY_2100_TIMING
reg [7:0] SNES_PAWRr = 8'b11111111;
`else
reg [8:0] SNES_PAWRr = 9'b111111111;
`endif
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
reg loop_enable = 0;
reg [7:0] loop_data = 8'h80; // BRA
// exe region
reg exe_present; initial exe_present = 0;
wire map_unlock;

reg map_Fx_rd_unlock_r; initial map_Fx_rd_unlock_r = 0;
reg map_Fx_wr_unlock_r; initial map_Fx_wr_unlock_r = 0;
reg map_Ex_rd_unlock_r; initial map_Ex_rd_unlock_r = 0;
reg map_Ex_wr_unlock_r; initial map_Ex_wr_unlock_r = 0;
reg map_snescmd_rd_unlock_r; initial map_snescmd_rd_unlock_r = 0;
reg map_snescmd_wr_unlock_r; initial map_snescmd_wr_unlock_r = 0;

reg SNES_SNOOPRD_DATA_OE = 0;
reg SNES_SNOOPWR_DATA_OE = 0;
reg SNES_SNOOPPAWR_DATA_OE = 0;
reg SNES_SNOOPPARD_DATA_OE = 0;

reg [3:0] SNES_SNOOPRD_count;
reg [3:0] SNES_SNOOPWR_count;
reg [3:0] SNES_SNOOPPAWR_count;
reg [3:0] SNES_SNOOPPARD_count;
reg [7:0] CTX_DINr;
reg       CTX_DIRr;

// early signals for snooping bus
wire SNES_PAWR_start_early = ((SNES_PAWRr[4:1] | SNES_PAWRr[5:2]) == 4'b1110);
wire SNES_RD_start_early = ((SNES_READr[6:1] | SNES_READr[7:2]) == 6'b111100);

wire [23:0] SNES_ADDR = (SNES_ADDRr[5] & SNES_ADDRr[4]);
wire [7:0] SNES_PA = (SNES_PAr[5] & SNES_PAr[4]);

wire [7:0] SNES_DATA_IN = (SNES_DATAr[3] & SNES_DATAr[2]);

`ifdef BOOTLEG_CHIP
/* KOF98 bootleg bank switch (sd2snes_bootleg/bootleg.v): while active, ROM accesses see
   A19..A16 replaced before address decoding.  Declared here because SNES_ADDR_early
   (ISE wants declare-before-use) feeds address.v.  Only ROM accesses (A15, or
   banks 40-7D/C0-FF) are remapped, so the full-address decoders for $2Axx-$2Cxx
   never see a changed bank. */
wire       bootleg_rom_bank_en;
wire [3:0] bootleg_rom_bank;
wire [23:0] SNES_ADDR_early_raw = (SNES_ADDRr[3] & SNES_ADDRr[2]);
wire        SNES_ADDR_early_wram = ~SNES_ADDR_early_raw[23] & (SNES_ADDR_early_raw[22:17] == 6'b111111); // 7E-7F
wire        SNES_ADDR_early_rom  = ~SNES_ADDR_early_wram
                                 & (SNES_ADDR_early_raw[15] | SNES_ADDR_early_raw[22]);  // = /ROMSEL decode
reg  [23:0] SNES_ADDR_early; always @(posedge CLK2)
  SNES_ADDR_early <= (bootleg_rom_bank_en & SNES_ADDR_early_rom)
                     ? {SNES_ADDR_early_raw[23:20], bootleg_rom_bank, SNES_ADDR_early_raw[15:0]}
                     : SNES_ADDR_early_raw;
`else
reg  [23:0] SNES_ADDR_early; always @(posedge CLK2) SNES_ADDR_early <= (SNES_ADDRr[3] & SNES_ADDRr[2]);
`endif

wire SNES_PULSE_IN = SNES_READ_IN & SNES_WRITE_IN & ~SNES_CPU_CLK_IN;

wire SNES_PULSE_end = (SNES_PULSEr[6:1] == 6'b000011);
wire SNES_PARD_start = (SNES_PARDr[6:1] == 6'b111110);
wire SNES_PARD_end = (SNES_PARDr[6:1] == 6'b000001);
// Sample PAWR data earlier on CPU accesses, later on DMA accesses...
`ifdef LEGACY_2100_TIMING
wire SNES_PAWR_start = (SNES_PAWRr[7:1] == (({SNES_ADDR[22], SNES_ADDR[15:0]} == 17'h02100) ? 7'b1110000 : 7'b1000000));
`else
// In a DMA from WRAM, the data can settle as late as about 75 ns after /PAWR falls
wire SNES_PAWR_start = ({SNES_ADDR[22], SNES_ADDR[15:0]} == 17'h02100) ? (SNES_PAWRr[7:1] == 7'b1110000)
                                                                       : (SNES_PAWRr[8:1] == 8'b10000000);
`endif
wire SNES_PAWR_end = (SNES_PAWRr[6:1] == 6'b000001);
wire SNES_RD_start = (SNES_READr[6:1] == 6'b111110);
wire SNES_RD_end = (SNES_READr[6:1] == 6'b000001);
wire SNES_WR_start = (SNES_WRITEr[6:1] == 6'b111000);
wire SNES_WR_end = (SNES_WRITEr[6:1] == 6'b000001);
wire SNES_cycle_start = (SNES_CPU_CLKr[6:1] == 6'b000001);
wire SNES_cycle_end = (SNES_CPU_CLKr[6:1] == 6'b111110);
wire SNES_WRITE = SNES_WRITEr[2] & SNES_WRITEr[1];
wire SNES_READ = SNES_READr[2] & SNES_READr[1];
wire SNES_READ_late = SNES_READr[5] & SNES_READr[4];
wire SNES_READ_narrow = SNES_READ | SNES_READ_late;
wire SNES_CPU_CLK = SNES_CPU_CLKr[2] & SNES_CPU_CLKr[1];
wire SNES_PARD = SNES_PARDr[2] & SNES_PARDr[1];
wire SNES_PAWR = SNES_PAWRr[2] & SNES_PAWRr[1];
wire SNES_ROMSEL_EARLY = (SNES_ROMSELr[2] & SNES_ROMSELr[1]);
wire SNES_WRITE_early = SNES_WRITEr[1] & SNES_WRITEr[0];

reg SNES_SNOOPPARD_end;
reg SNES_SNOOPPAWR_end;
reg SNES_SNOOPRD_end;
reg SNES_SNOOPWR_end;
always @(posedge CLK2) begin
  if (SNES_reset_strobe) begin
    SNES_SNOOPPARD_end <= 0;
    SNES_SNOOPPAWR_end <= 0;
    SNES_SNOOPRD_end <= 0;
    SNES_SNOOPWR_end <= 0;
  end
  else begin
    SNES_SNOOPPARD_end <= SNES_SNOOPPARD_count == 4;
`ifdef LEGACY_DMA_TIMING
    SNES_SNOOPPAWR_end <= SNES_SNOOPPAWR_count == 4;
`else
    // In a DMA from WRAM, data lines falling together reach the FPGA about 75 ns after /PAWR falls
    SNES_SNOOPPAWR_end <= (SNES_SNOOPPAWR_count == 4 & SNES_READ) | (SNES_SNOOPPAWR_count == 6);
`endif
    SNES_SNOOPRD_end <= SNES_SNOOPRD_count == 4;
    SNES_SNOOPWR_end <= SNES_SNOOPWR_count == 4;
  end
end
wire SNES_ROMSEL = (SNES_ROMSELr[5] & SNES_ROMSELr[4]);

reg [7:0] BUS_DATA;

always @(posedge CLK2) begin
  if(~SNES_READ) BUS_DATA <= SNES_DATA;
  else if(~SNES_WRITE) BUS_DATA <= SNES_DATA_IN;
end

wire SD_DMA_TO_ROM;
// Bus-timing compat toggle (featurebits[13] = CFG.bus_compat, reuses the dead
// FEAT_COMBO bit).  Compat=1 restores the 56dd166-reverted pulse-end-strobe time
// sharing: releases the cart databus EARLIER (SNES_PULSE_end / SNES_READ_narrow) ->
// avoids bus contention on timing-sensitive 1-CHIP consoles (= v1.11.0 behavior, fixes games
// like DKC that hang on those units).  Standard=0 (default) keeps the current wide
// window (SNES_cycle_end / SNES_READ) that the reverting units need.
wire bus_compat    = featurebits[13];
wire free_end_sel  = bus_compat ? SNES_PULSE_end  : SNES_cycle_end;
wire SNES_READ_sel = bus_compat ? SNES_READ_narrow : SNES_READ;
wire free_slot = (free_end_sel | free_strobe) & ~SD_DMA_TO_ROM;

wire ROM_HIT;

assign DCM_RST=0;

always @(posedge CLK2) begin
  free_strobe <= 1'b0;
  if(SNES_cycle_start) free_strobe <= (~ROM_HIT | loop_enable);
end

always @(posedge CLK2) begin
  SNES_PULSEr <= {SNES_PULSEr[6:0], SNES_PULSE_IN};
  SNES_PARDr <= {SNES_PARDr[6:0], SNES_PARD_IN};
`ifdef LEGACY_2100_TIMING
  SNES_PAWRr <= {SNES_PAWRr[6:0], SNES_PAWR_IN};
`else
  SNES_PAWRr <= {SNES_PAWRr[7:0], SNES_PAWR_IN};
`endif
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

  // count of write low
  if (SNES_reset_strobe | SNES_SNOOPPAWR_end) begin
    SNES_SNOOPPAWR_count <= 0;
    SNES_SNOOPPAWR_DATA_OE <= 0;
  end
  else if (SNES_PAWR_start_early) begin
    SNES_SNOOPPAWR_count <= 1;
    SNES_SNOOPPAWR_DATA_OE <= 1;
  end
  else if (|SNES_SNOOPPAWR_count) begin
    SNES_SNOOPPAWR_count <= SNES_SNOOPPAWR_count + 1;
  end

  // count of write low
  // prioritize writes when there is a DMA from a PPU reg
  if (SNES_reset_strobe | SNES_SNOOPPARD_end | ~SNES_WRITE) begin
    SNES_SNOOPPARD_count <= 0;
    SNES_SNOOPPARD_DATA_OE <= 0;
  end
  // avoid triggering OE signals on 213f to avoid problem with region override
  // do not sniff external B-bus (>=$2184, e.g. Satellaview)
  else if (SNES_PARD_start & ~r213f_enable & (SNES_PA < 8'h84)) begin
    SNES_SNOOPPARD_count <= 1;
    SNES_SNOOPPARD_DATA_OE <= 1;
  end
  else if (|SNES_SNOOPPARD_count) begin
    SNES_SNOOPPARD_count <= SNES_SNOOPPARD_count + 1;
  end

  // count of write low
  if (SNES_reset_strobe | SNES_SNOOPWR_end) begin
    SNES_SNOOPWR_count <= 0;
    SNES_SNOOPWR_DATA_OE <= 0;
  end
  else if (SNES_WR_start) begin 
    SNES_SNOOPWR_count <= 1;
    SNES_SNOOPWR_DATA_OE <= 1;
  end
  else if (|SNES_SNOOPWR_count) begin
    SNES_SNOOPWR_count <= SNES_SNOOPWR_count + 1;
  end

  // count of write low
  if (SNES_reset_strobe | SNES_SNOOPRD_end) begin
    SNES_SNOOPRD_count <= 0;
    SNES_SNOOPRD_DATA_OE <= 0;
  end
  else if (SNES_RD_start_early) begin 
    SNES_SNOOPRD_count <= 1;
    SNES_SNOOPRD_DATA_OE <= 1;
  end
  else if (|SNES_SNOOPRD_count) begin
    SNES_SNOOPRD_count <= SNES_SNOOPRD_count + 1;
  end

end

parameter ST_IDLE        = 13'b0000000000001;
parameter ST_MCU_RD_ADDR = 13'b0000000000010;
parameter ST_MCU_RD_END  = 13'b0000000000100;
parameter ST_MCU_WR_ADDR = 13'b0000000001000;
parameter ST_MCU_WR_END  = 13'b0000000010000;
parameter ST_CTX_WR_ADDR = 13'b0000000100000;
parameter ST_CTX_WR_END  = 13'b0000001000000;
parameter ST_DMA_RD_ADDR = 13'b0000010000000;
parameter ST_DMA_RD_END  = 13'b0000100000000;
parameter ST_DMA_WR_ADDR = 13'b0001000000000;
parameter ST_DMA_WR_END  = 13'b0010000000000;
parameter ST_SFX_RD_ADDR = 13'b0100000000000; // SFX fetcher PSRAM read (lowest priority)
parameter ST_SFX_RD_END  = 13'b1000000000000;
`ifdef BSX_RX
parameter ST_DLP_RD_ADDR = 15'b010000000000000;  // BS-X download serve-byte PREFETCH read
parameter ST_DLP_RD_END  = 15'b100000000000000;
`endif

parameter SNES_DEAD_TIMEOUT = 17'd96000; // 1ms

parameter ROM_CYCLE_LEN = 4'd7;

`ifdef BSX_RX
reg [14:0] STATE;
`else
reg [12:0] STATE;
`endif
initial STATE = ST_IDLE;

assign SRTC_SNES_DATA_IN = BUS_DATA[3:0];
assign MSU_SNES_DATA_IN = BUS_DATA;
assign DMA_SNES_DATA_IN = BUS_DATA;
assign BSX_SNES_DATA_IN = BUS_DATA;
assign CTX_SNES_DATA_IN = CTX_DIRr ? CTX_DINr : SNES_DATAr[0];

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

`ifdef ATARI
// sd2snes_atari (Mk.II Atari 2600, the STorm2600 core): the audio comes from the
// TIA mix, through a26_i2s on the same MCLK/LRCK/SDOUT pins.
wire [4:0]         a26_aud_mix;
wire signed [15:0] a26_aud_sample;
assign DAC_STATUS = 1'b0;
a26_i2s snes_dac(
  .clkin(CLK2),
  .sample(a26_aud_sample),
  .sdout(DAC_SDOUT),
  .mclk_out(DAC_MCLK),
  .lrck_out(DAC_LRCK),
  .sclk_out()
);
`elsif NESMK2
// sd2snes_nesmk2_* (Mk.II NES, the STormNes core): the audio is the NES APU mix, through
// a26_i2s on the same MCLK/LRCK/SDOUT pins.
wire [4:0]         nes_aud_mix;
wire signed [15:0] nes_aud_sample;
assign DAC_STATUS = 1'b0;
a26_i2s snes_dac(
  .clkin(CLK2),
  .sample(nes_aud_sample),
  .sdout(DAC_SDOUT),
  .mclk_out(DAC_MCLK),
  .lrck_out(DAC_LRCK),
  .sclk_out()
);
`elsif SMSMK2
// sd2snes_smsmk2 (Mk.II Master System, STormSMS): the PSG through a26_i2s, as in the NES cores.
wire signed [15:0] sms_aud_sample;
assign DAC_STATUS = 1'b0;
a26_i2s snes_dac(
  .clkin(CLK2),
  .sample(sms_aud_sample),
  .sdout(DAC_SDOUT),
  .mclk_out(DAC_MCLK),
  .lrck_out(DAC_LRCK),
  .sclk_out()
);
`else
dac snes_dac(
  .clkin(CLK2),
  .sysclk(SNES_SYSCLK),
  .mclk_out(DAC_MCLK),
  .lrck_out(DAC_LRCK),
  .sdout(DAC_SDOUT),
  // dac_buf write port: the SFX fetcher takes it over while playing a menu SFX
  // (sfx_dac_active); otherwise it is the normal MCU SD-DMA feed (MSU-1 / FMV music).
  .we(sfx_dac_active ? sfx_dac_we : (SD_DMA_TGT==2'b01 ? SD_DMA_SRAM_WE : 1'b1)),
  .pgm_address(sfx_dac_active ? sfx_dac_addr : dac_addr),
  .pgm_data(sfx_dac_active ? sfx_dac_data : SD_DMA_SRAM_DATA),
  .DAC_STATUS(DAC_STATUS),
  .volume(msu_volumerq_out),
  .vol_latch(msu_volume_latch_out),
  .vol_select(dac_vol_select_out),
  .palmode(dac_palmode_out),
  // hold play (read pointer) frozen while the fetcher primes the whole 2 KB
  .play(dac_play & ~sfx_prime_hold),
  .reset(dac_reset),
  .dac_address_ext(dac_ptr_addr)
);
`endif

// Autonomous SFX fetcher: streams a one-shot PCM SFX from PSRAM into dac_buf so a
// menu blip survives long MCU-blocking SD transactions (no more "frozen loop").
sfxdma snes_sfxdma(
  .clkin(CLK2),
  .reset(SNES_reset_strobe),
  .sfx_base(sfx_base_out),
  .sfx_len(sfx_len_out),
  .kick(sfx_kick_out),
  .disable_in(sfx_disable_out),
  .DAC_STATUS(DAC_STATUS),
  .sd_dma_active(SD_DMA_TO_ROM), // feed the DAC silence (not a re-wrap buzz) while an SD->PSRAM DMA locks us out
  .BUS_RDY(SFX_RDY),
  .BUS_RRQ(SFX_RRQ),
  .ROM_ADDR(SFX_ADDR),
  .ROM_DATA_IN(SFX_DINr),
  .dac_we(sfx_dac_we),
  .dac_addr(sfx_dac_addr),
  .dac_data(sfx_dac_data),
  .dac_active(sfx_dac_active),
  .prime_hold(sfx_prime_hold),
  .active(sfx_active),
`ifdef SFX_GAME_SLOT
  .late_cnt(sfx_late_cnt),
`endif
  .done(sfx_done)
);

`ifdef BSX_LEAN
assign SRTC_SNES_DATA_OUT = 8'h00;
assign srtc_rtc_data_out = 60'h0;
wire srtc_rtc_we = 1'b0;   // no S-RTC: nothing writes the clock but the MCU
assign DBG_srtc_state = 5'h0;
assign DBG_srtc_we_rising = 1'b0;
assign DBG_srtc_ptr = 4'h0;
assign DBG_srtc_we_sreg = 6'h0;
`else
srtc snes_srtc (
  .clkin(CLK2),
  .addr_in(SNES_ADDR[0]),
  .data_in(SRTC_SNES_DATA_IN),
  .data_out(SRTC_SNES_DATA_OUT),
  .rtc_data_in(rtc_data),
  .enable(srtc_enable),
  .rtc_data_out(srtc_rtc_data_out),
  .reg_oe_falling(SNES_RD_start),
  .reg_oe_rising(SNES_RD_end),
  .reg_we_rising(SNES_WR_end),
  .rtc_we(srtc_rtc_we),
  .reset(srtc_reset),
  .srtc_state(DBG_srtc_state),
  .srtc_reg_we_rising(DBG_srtc_we_rising),
  .srtc_rtc_ptr(DBG_srtc_ptr),
  .srtc_we_sreg(DBG_srtc_we_sreg)
);
`endif

rtc snes_rtc (
  .clkin(CLKIN),
  .rtc_data(rtc_data),
  .rtc_data_in(rtc_data_in),
  .pgm_we(rtc_pgm_we),
  .rtc_data_in1(srtc_rtc_data_out),
  .we1(srtc_rtc_we)
);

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

wire [23:0] CTX_ADDR;
wire [15:0] CTX_DOUT;

ctx snes_ctx (
  .clkin(CLK2),
  .reset(SNES_reset_strobe),

  .SNES_ADDR(SNES_ADDR),
  .SNES_PA(SNES_PA),
  .SNES_RD_end_PRE(SNES_RD_end),
  .SNES_WR_end_PRE(SNES_SNOOPWR_end),
  .SNES_PARD_end_PRE(SNES_SNOOPPARD_end),
  .SNES_PAWR_end_PRE(SNES_SNOOPPAWR_end),
  .SNES_DATA_IN_PRE(CTX_SNES_DATA_IN), // needs to handle PA accesses, too

  //.OE_RD_ENABLE(ctx_rd_enable),
  .OE_WR_ENABLE(ctx_wr_enable),
  .OE_PAWR_ENABLE(ctx_pawr_enable),
  .OE_PARD_ENABLE(ctx_pard_enable),

  .BUS_WRQ(CTX_WRQ),
  .BUS_RDY(CTX_RDY),

  .snescmd_unlock(snescmd_unlock),

  .ROM_ADDR(CTX_ADDR),
  .ROM_DATA(CTX_DOUT),
  .ROM_WORD_ENABLE(CTX_WORD),
  
  .DBG(CTX_DBG)
);

wire [23:0] DMA_ADDR;
wire [15:0] DMA_DOUT;

reg [15:0] DMA_DINr;

// MCU-driven copier reg-interface wires -- declared BEFORE the dma/mcu_cmd instances
// that use them: XST (mk2/ISE) rejects an implicit net later redeclared as a wire
// ("Illegal redeclaration"), while Quartus (mk3) tolerates the reversed order.
wire [3:0] MCU_DMA_ADDR;
wire [7:0] MCU_DMA_DATA;
wire       MCU_DMA_WE;
wire       MCU_DMA_ACTIVE;
wire [1:0] DMA_BUSY;

`ifdef ATARI
// sd2snes_atari: the Atari subsystem sits where the FPGA copier was (same ports
// plus the audio outputs).  The $2020-$202F window (dma_enable) and the MCU_DMA_*
// path are its register window, the DMA_* slot carries ROM reads and
// frame-buffer writes.
a26_top snes_a26 (
  .clkin(CLK2),
  .reset(SNES_reset_strobe),
  // MCU-driven copier: when MCU_DMA_ACTIVE, the copier reg interface is fed by the
  // MCU (mcu_cmd CMD 0xd4) instead of the SNES bus, so the patcher can drive the
  // copier with the SNES held in reset (full bus bandwidth, any core).
  .enable(MCU_DMA_ACTIVE | dma_enable),

  .reg_addr(MCU_DMA_ACTIVE ? MCU_DMA_ADDR : SNES_ADDR[3:0]),
  .reg_data_in(MCU_DMA_ACTIVE ? MCU_DMA_DATA : DMA_SNES_DATA_IN),
  .reg_data_out(DMA_SNES_DATA_OUT),

  .reg_oe_falling(SNES_RD_start),
  .reg_we_rising(MCU_DMA_ACTIVE ? MCU_DMA_WE : SNES_WR_end),

  .loop_enable(DMA_LOOP_ENABLE),
  .busy(DMA_BUSY),

  .BUS_RDY(DMA_RDY),
  .BUS_RRQ(DMA_RRQ),
  .BUS_WRQ(DMA_WRQ),
  
  .ROM_ADDR(DMA_ADDR),
  .ROM_DATA_OUT(DMA_DOUT),
  .ROM_DATA_IN(DMA_DINr),
  .ROM_WORD_ENABLE(DMA_WORD),

  .aud_mix(a26_aud_mix),
  .aud_sample(a26_aud_sample)
);
`elsif NESMK2
// sd2snes_nesmk2_*: the NES sits where the FPGA copier was (same ports, plus the SNES
// master clock that paces the NES CPU, the audio, and the U511 SRAM the NES runs PRG/CHR
// from: the RAM_* pins, whose LOCs the variant's ucf.extra adds).  The $2020-$202F window
// (dma_enable) and the MCU_DMA_* path are its register window, the DMA_* slot carries the
// image copy from PSRAM and the frame-buffer writes.  NESMK2_FAM (a Verilog macro of the
// variant's project) is the mapper family of the core.  NESMK2_M5_NOFX (the m5 core only)
// turns off the mid-frame palette and the per-line grey/emphasis of its MMC5 build.
`ifdef NESMK2_M5_NOFX
nes_top #(.FAM(`NESMK2_FAM), .M5_FX(0), .CPU_SEL(1), .ILLEGAL(1)) snes_nes (
`else
nes_top #(.FAM(`NESMK2_FAM), .CPU_SEL(1), .ILLEGAL(1)) snes_nes (
`endif
  .clkin(CLK2),
  .snes_sysclk(SNES_SYSCLK),
  .reset(SNES_reset_strobe),
  .enable(MCU_DMA_ACTIVE | dma_enable),

  .reg_addr(MCU_DMA_ACTIVE ? MCU_DMA_ADDR : SNES_ADDR[3:0]),
  .reg_data_in(MCU_DMA_ACTIVE ? MCU_DMA_DATA : DMA_SNES_DATA_IN),
  .reg_data_out(DMA_SNES_DATA_OUT),

  .reg_oe_falling(SNES_RD_start),
  .reg_we_rising(MCU_DMA_ACTIVE ? MCU_DMA_WE : SNES_WR_end),

  .loop_enable(DMA_LOOP_ENABLE),
  .busy(DMA_BUSY),

  .BUS_RDY(DMA_RDY),
  .BUS_RRQ(DMA_RRQ),
  .BUS_WRQ(DMA_WRQ),

  .ROM_ADDR(DMA_ADDR),
  .ROM_DATA_OUT(DMA_DOUT),
  .ROM_DATA_IN(DMA_DINr),
  .ROM_WORD_ENABLE(DMA_WORD),

  .aud_mix(nes_aud_mix),
  .aud_sample(nes_aud_sample),

  .sram_a(RAM_ADDR),
  .sram_d(RAM_DATA),
  .sram_oe_n(RAM_OE),
  .sram_we_n(RAM_WE)
);
`elsif SMSMK2
// sd2snes_smsmk2: the Master System in place of the copier (the ports of nes_top); ROM in PSRAM
// through the DMA_* channel, WRAM and cartridge RAM in the U511 SRAM (RAM_* pins, LOCs in ucf.extra).
sms_top snes_sms (
  .clkin(CLK2),
  .snes_sysclk(SNES_SYSCLK),
  .reset(SNES_reset_strobe),
  .enable(MCU_DMA_ACTIVE | dma_enable),
  .reg_addr(MCU_DMA_ACTIVE ? MCU_DMA_ADDR : SNES_ADDR[3:0]),
  .reg_data_in(MCU_DMA_ACTIVE ? MCU_DMA_DATA : DMA_SNES_DATA_IN),
  .reg_data_out(DMA_SNES_DATA_OUT),
  .reg_oe_falling(SNES_RD_start),
  .reg_we_rising(MCU_DMA_ACTIVE ? MCU_DMA_WE : SNES_WR_end),
  .loop_enable(DMA_LOOP_ENABLE),
  .busy(DMA_BUSY),
  .BUS_RDY(DMA_RDY),
  .BUS_RRQ(DMA_RRQ),
  .BUS_WRQ(DMA_WRQ),
  .ROM_ADDR(DMA_ADDR),
  .ROM_DATA_OUT(DMA_DOUT),
  .ROM_DATA_IN(DMA_DINr),
  .ROM_WORD_ENABLE(DMA_WORD),
  .aud_mix(),
  .aud_sample(sms_aud_sample),
  .sram_a(RAM_ADDR),
  .sram_d(RAM_DATA),
  .sram_oe_n(RAM_OE),
  .sram_we_n(RAM_WE)
);
`else
dma snes_dma (
  .clkin(CLK2),
  .reset(SNES_reset_strobe & ~DMA_BUSY[0] & ~MCU_DMA_ACTIVE),
  // MCU-driven copier: when MCU_DMA_ACTIVE, the copier reg interface is fed by the
  // MCU (mcu_cmd CMD 0xd4) instead of the SNES bus, so the patcher can drive the
  // copier with the SNES held in reset (full bus bandwidth, any core).
  .enable(MCU_DMA_ACTIVE | dma_enable),

  .reg_addr(MCU_DMA_ACTIVE ? MCU_DMA_ADDR : SNES_ADDR[3:0]),
  .reg_data_in(MCU_DMA_ACTIVE ? MCU_DMA_DATA : DMA_SNES_DATA_IN),
  .reg_data_out(DMA_SNES_DATA_OUT),

  .reg_oe_falling(SNES_RD_start),
  .reg_we_rising(MCU_DMA_ACTIVE ? MCU_DMA_WE : SNES_WR_end),

  .loop_enable(DMA_LOOP_ENABLE),
  .busy(DMA_BUSY),

  .BUS_RDY(DMA_RDY),
  .BUS_RRQ(DMA_RRQ),
  .BUS_WRQ(DMA_WRQ),
  
  .ROM_ADDR(DMA_ADDR),
  .ROM_DATA_OUT(DMA_DOUT),
  .ROM_DATA_IN(DMA_DINr),
  .ROM_WORD_ENABLE(DMA_WORD)
);
`endif

// BS Memory Pack flash-erase request -> exposed in the MCU status word (mcu_cmd)
wire [1:0] bs_erase_seq;
wire [3:0] bs_erase_blk;
`ifdef BSX_ERASEALL
wire       BS_ERASE_ALL;  // bsx: the erase is a chip erase (block 15 is a real block)
`endif
`ifdef BSX_RX
wire [7:0] bs_dl_pard_data;   // LATCHED value for armed $218A/$218D reads (bsx.v)
wire bs_dl_pard_hit;
wire [16:0] bs_dl_daddr;
wire [10:0] bs_dl_pidx;
wire bs_dl_data_early_hit;    // armed $218C read decode (address.v)
wire bs_dl_pfx_early_hit;     // armed $218B read decode (address.v)
wire bs_dl_armed_dbg;         // bsx: download armed on the tuned channel
wire [9:0] bs_dl_tuned;       // bsx: the channel the Town tuned stream 0 to -> mcu_cmd 0xf8
wire bs_ext_off;
wire bs_dl_reload;            // bsx: serve pointers (re)loaded -> invalidate the prefetch
// armed $218B/$218C serve from prefetched registers: PSRAM must not be read during
// the B-bus window (other ROM-machine clients interleave and corrupt the sample).
// Both pointers advance only at the end of the consuming read, next read >=1.4us away,
// so a dedicated client prefetches the next byte and serves the window.
reg  [7:0] DL_DATA_BYTEr = 8'h00;   // prefetched next $218C data byte
reg  [7:0] DL_PFX_BYTEr  = 8'h00;   // prefetched next $218B prefix byte
reg        DL_DATA_VLDr  = 1'b0;
reg        DL_PFX_VLDr   = 1'b0;
reg [16:0] DL_DATA_TAGr  = 17'h0;   // daddr the data byte was fetched for
reg [10:0] DL_PFX_TAGr   = 11'h0;   // pidx the prefix byte was fetched for
reg [16:0] DLP_DTAG_CAPr = 17'h0;   // fetch target captured at request time
reg [10:0] DLP_PTAG_CAPr = 11'h0;
reg        DLP_RD_PENDr  = 1'b0;
reg        DLP_SELr      = 1'b0;    // in-flight fetch: 0 = data, 1 = prefix
reg        DLP_ABORTr    = 1'b0;    // reload hit mid-flight -> discard the result
reg [23:0] DLP_ROM_ADDRr = 24'h0;
reg  [7:0] DLP_DINr      = 8'h00;
reg        DL_RELOAD_dr  = 1'b0;
// BS-X over-the-air download (satellite receiver): FPGA serves the program stream
// from the ring at 0x980000; the MCU feeds fragments + polls the drain notify.
wire bs_dl_enable;          // bsx-internal decode (kept for data_ovr gating; unused here)
wire [16:0] bs_dl_offset;   // idem
wire [1:0] bs_dl_seq;       // notify -> mcu_cmd opcode 0xf8
wire [7:0] bs_dl_loads;     // fragment loads -> mcu_cmd opcode 0xf8
wire bs_dl_pend;            // a staged fragment waits -> idem
wire bs_dl_slot;            // ring slot of the loaded fragment -> idem
wire bs_dl_ptab;            // the loaded fragment's prefix table is in slot B -> prefetcher
wire bs_dl_ptsel;           // mcu_cmd -> bsx: the staged fragment brings its own prefix table
// armed by the mcu_cmd 0xdc descriptor opcode; resets to 0, so the legacy
// page/RTC/pack/erase path is unchanged until a download arms it.
wire bs_dl_arm;
wire [9:0] bs_dl_chan;
wire bs_dl_stage;
wire [16:0] bs_dl_base;
wire [15:0] bs_dl_frames;
`ifdef BSX_DLDBG
wire [15:0] bs_dl_dbg_q;    // debug probe
wire [15:0] bs_dl_dbg_sf;
wire [7:0]  bs_dl_dbg_fl;
// declared here, ahead of its use below as the bsx probe input (XST refuses a name used
// as an implicit net and declared as a reg later); without the probe it stays in the CTX block
reg [23:0] CTX_ROM_ADDRr;
`endif
`ifdef BSX_PACKWR
wire [23:0] BS_CTX_TARGET;
wire        BS_CTX_USE;
reg         BS_ERASE_ACTr  = 1'b0;
`endif
`endif
bsx snes_bsx(
  .clkin(CLK2),
  .use_bsx(use_bsx),
  .bs_slot(feat_bs_slot),
  .bs_hirom(feat_bs_slot & (MAPPER == 3'b000)), // HiROM slot -> $E0-$EF

  .pgm_we(bsx_regs_reset_we),
  .snes_addr_in(SNES_ADDR),
`ifdef BSX_DLDBG
  .mapped_addr_in(CTX_ROM_ADDRr),  // debug probe only
`endif
  .reg_data_in(BSX_SNES_DATA_IN),
  .reg_data_out(BSX_SNES_DATA_OUT),
  .reg_oe_falling(SNES_RD_start),
  .reg_oe_rising(SNES_RD_end),
  .reg_we_rising(SNES_WR_end),
  .regs_out(bsx_regs),
  .reg_reset_bits(bsx_regs_reset_bits),
  .reg_set_bits(bsx_regs_set_bits),
  .data_ovr(bsx_data_ovr),
  .flash_writable(IS_FLASHWR),
  .rtc_data_in(rtc_data[59:0]),
  .bs_page_out(bs_page), // support only page 0000-03ff
  .bs_page_enable(bs_page_enable),
  .bs_page_offset(bs_page_offset),
  .feat_bs_base_enable(feat_bs_base_enable),
  .bs_erase_seq(bs_erase_seq),
`ifdef BSX_ERASEALL
  .bs_erase_all(BS_ERASE_ALL),
`endif
`ifdef BSX_RX
  .bs_dl_armed_out(bs_dl_armed_dbg),
  .bs_dl_tuned_out(bs_dl_tuned),
  .bs_ext_off_out(bs_ext_off),
  .bs_dl_pard_data(bs_dl_pard_data),
  .bs_dl_pard_hit(bs_dl_pard_hit),
  .bs_dl_enable(bs_dl_enable),
  .bs_dl_offset(bs_dl_offset),
  .bs_dl_daddr(bs_dl_daddr),
  .bs_dl_pidx(bs_dl_pidx),
  .bs_dl_pfx_srv(DL_PFX_BYTEr),
  .bs_dl_reload(bs_dl_reload),
  .bs_dl_seq(bs_dl_seq),
  .bs_dl_loads(bs_dl_loads),
  .bs_dl_pend(bs_dl_pend),
  .bs_dl_slot(bs_dl_slot),
  .bs_dl_ptab(bs_dl_ptab),
  .bs_dl_arm(bs_dl_arm),
  .bs_dl_chan(bs_dl_chan),
  .bs_dl_stage(bs_dl_stage),
  .bs_dl_base(bs_dl_base),
  .bs_dl_frames(bs_dl_frames),
  .bs_dl_ptsel(bs_dl_ptsel),
`ifdef BSX_PACKWR
  .bs_erase_act(BS_ERASE_ACTr),
  .bs_ctx_target(BS_CTX_TARGET), // base-unit pack target computed in bsx.v from its held snes_addr
  .bs_ctx_use(BS_CTX_USE),       // 1 = this flash write is a non-slotted (broadcast) write
`endif
`ifdef BSX_DLDBG
  .bs_dl_dbg_q(bs_dl_dbg_q),
  .bs_dl_dbg_sf(bs_dl_dbg_sf),
  .bs_dl_dbg_fl(bs_dl_dbg_fl),
`endif
`endif
  .bs_erase_blk(bs_erase_blk)
);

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

reg [7:0] MCU_DINr;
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
  .saveram_base_out(SAVERAM_BASE),
  .saveram_mask_out(SAVERAM_MASK),
  .rom_mask_out(ROM_MASK),
  .rom_mask_b_out(ROM_MASK_B),
  .saveram_mask_b_out(SAVERAM_MASK_B),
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
  .bs_erase_seq(bs_erase_seq),
  .bs_erase_blk(bs_erase_blk),
`ifdef BSX_ERASEALL
  .bs_erase_all(BS_ERASE_ALL),
`endif
  .msu_status_reset_out(msu_status_reset_bits),
  .msu_status_set_out(msu_status_set_bits),
  .msu_status_reset_we(msu_status_reset_we),
  .msu_volumerq(msu_volumerq_out),
  .msu_addressrq(msu_addressrq_out),
  .msu_trackrq(msu_trackrq_out),
  .msu_ptr_out(msu_ptr_addr),
  .msu_reset_out(msu_addr_reset),
  .reg_group_out(reg_group),
  .reg_index_out(reg_index),
  .reg_value_out(reg_value),
  .reg_invmask_out(reg_invmask),
  .reg_we_out(reg_we),
  .reg_read_out(reg_read),
  //.trc_config_data_in(trc_config_data),
  .bsx_regs_set_out(bsx_regs_set_bits),
  .bsx_regs_reset_out(bsx_regs_reset_bits),
  .bsx_regs_reset_we(bsx_regs_reset_we),
`ifdef BSX_RX
  .bs_dl_arm_out(bs_dl_arm),
  .bs_dl_chan_out(bs_dl_chan),
  .bs_dl_base_out(bs_dl_base),
  .bs_dl_frames_out(bs_dl_frames),
  .bs_dl_stage_out(bs_dl_stage),
  .bs_dl_ptsel_out(bs_dl_ptsel),
  .bs_dl_seq_in(bs_dl_seq),
  .bs_dl_armed_in(bs_dl_armed_dbg),
  .bs_dl_tuned_in(bs_dl_tuned),
  .bs_ext_off_in(bs_ext_off),
  .bs_dl_loads_in(bs_dl_loads),
  .bs_dl_pend_in(bs_dl_pend),
  .bs_dl_slot_in(bs_dl_slot),
`ifdef BSX_DLDBG
  .bs_dl_dbg_q_in(bs_dl_dbg_q),
  .bs_dl_dbg_sf_in(bs_dl_dbg_sf),
  .bs_dl_dbg_fl_in(bs_dl_dbg_fl),
`endif
`endif
  .rtc_data_out(rtc_data_in),
  .rtc_pgm_we(rtc_pgm_we),
  .srtc_reset(srtc_reset),
  .featurebits_out(featurebits),
  .mcu_rrq(MCU_RRQ),
  .mcu_wrq(MCU_WRQ),
  .mcu_rq_rdy(MCU_RDY),
  .region_out(mcu_region),
`ifdef BOOTLEG_CHIP
  .chipfeat_out(chipfeat),
`endif
  .snescmd_addr_out(snescmd_addr_mcu),
  .snescmd_we_out(snescmd_we_mcu),
  .snescmd_data_out(snescmd_data_out_mcu),
  .snescmd_data_in(snescmd_data_in_mcu),
  .cheat_pgm_idx_out(cheat_pgm_idx),
  .cheat_pgm_data_out(cheat_pgm_data),
  .cheat_pgm_we_out(cheat_pgm_we),
  // MCU-driven copier
  .mcu_dma_addr_out(MCU_DMA_ADDR),
  .mcu_dma_data_out(MCU_DMA_DATA),
  .mcu_dma_we_out(MCU_DMA_WE),
  .mcu_dma_active(MCU_DMA_ACTIVE),
  .DMA_BUSY(DMA_BUSY),
  // SFX fetcher control/status
  .sfx_base_out(sfx_base_out),
  .sfx_len_out(sfx_len_out),
  .sfx_kick_out(sfx_kick_out),
  .sfx_disable_out(sfx_disable_out),
  .sfx_active(sfx_active),
`ifdef SFX_GAME_SLOT
  .sfx_late_cnt(sfx_late_cnt),
`endif
  .sfx_done(sfx_done)
);
// (MCU-driven copier reg wires MCU_DMA_*/DMA_BUSY are declared above the dma instance,
//  so ISE/XST accepts the declare-before-use order.)

address snes_addr(
  .CLK(CLK2),
  .MAPPER(MAPPER),
  .featurebits(featurebits),
  .SNES_ADDR_early(SNES_ADDR_early), // requested address from SNES
  .SNES_WRITE_early(SNES_WRITE_early),
  .SNES_PA(SNES_PA),
  .SNES_ROMSEL(SNES_ROMSEL),
  .ROM_ADDR(MAPPED_SNES_ADDR),   // Address to request from SRAM (active low)
  .ROM_HIT(ROM_HIT),     // want to access RAM0
  .IS_SAVERAM(IS_SAVERAM),
  .IS_ROM(IS_ROM),
  .IS_WRITABLE(IS_WRITABLE),
  .IS_PATCH(IS_PATCH),
  .SAVERAM_BASE(SAVERAM_BASE),
  .SAVERAM_MASK(SAVERAM_MASK),
  .ROM_MASK(ROM_MASK),
  .ROM_MASK_B(ROM_MASK_B),
  .SAVERAM_MASK_B(SAVERAM_MASK_B),
  .map_unlock(map_unlock),
  .map_Ex_rd_unlock(map_Ex_rd_unlock_r),
  .map_Ex_wr_unlock(map_Ex_wr_unlock_r),
  .map_Fx_rd_unlock(map_Fx_rd_unlock_r),
  .map_Fx_wr_unlock(map_Fx_wr_unlock_r),
  .snescmd_unlock(snescmd_unlock),
  //MSU-1
  .msu_enable(msu_enable),
  //DMA-1
  .dma_enable(dma_enable),
  //BS-X
  .use_bsx(use_bsx),
  .bsx_regs(bsx_regs),
  .bs_page_offset(bs_page_offset),
  .bs_page(bs_page),
  .bs_page_enable(bs_page_enable),
`ifdef BSX_RX
  .bs_dl_armed_in(bs_dl_armed_dbg),
  .bs_dl_data_early_hit(bs_dl_data_early_hit),
  .bs_dl_pfx_early_hit(bs_dl_pfx_early_hit),
`endif
  .bsx_tristate(bsx_tristate),
  //SRTC
  .srtc_enable(srtc_enable),
  .r213f_enable(r213f_enable),
  .r2100_hit(r2100_hit),
  .snescmd_enable(snescmd_enable),
  .nmicmd_enable(nmicmd_enable),
  .return_vector_enable(return_vector_enable),
  .branch1_enable(branch1_enable),
  .branch2_enable(branch2_enable),
  .branch3_enable(branch3_enable),
  .exe_enable(exe_enable),
  .map_enable(map_enable)
);

`ifdef BOOTLEG_CHIP
/* Bootleg copy-protection (the sd2snes_bootleg variant of this core, see its bootleg.v).
   The MCU picks the variant from the ROM CRC32 and sends it as chipfeat[2:0] (CMD 0xef)
   before the SNES leaves reset. */
wire       bootleg_rd_hit;
wire [7:0] BOOTLEG_SNES_DATA_OUT;
wire       bootleg_open_bus;

bootleg snes_bootleg(
  .clk(CLK2),
  .reset(SNES_reset_strobe),
  .variant(chipfeat[2:0]),
  .snes_addr(SNES_ADDR),
  .snes_data_in(BUS_DATA),
  .is_patch(IS_PATCH),
  .rd_strobe(SNES_RD_start),
  .wr_strobe(SNES_WR_end),
  .rd_hit(bootleg_rd_hit),
  .data_out(BOOTLEG_SNES_DATA_OUT),
  .open_bus(bootleg_open_bus),
  .rom_bank_en(bootleg_rom_bank_en),
  .rom_bank(bootleg_rom_bank)
);
`endif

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
  .SNES_rd_end_strobe(SNES_RD_end),
  .SNES_PAWR_raw(SNES_PAWR_IN), // use raw SNES_PAWR to capture on cycle_start strobe
  .snescmd_enable(snescmd_enable),
  .nmicmd_enable(nmicmd_enable),
  .return_vector_enable(return_vector_enable),
  .branch1_enable(branch1_enable),
  .branch2_enable(branch2_enable),
  .branch3_enable(branch3_enable),
  .exe_present(exe_present),
  .pad_latch(pad_latch),
  .snes_ajr(snes_ajr),
  .SNES_cycle_start(SNES_cycle_start),
  .pgm_idx(cheat_pgm_idx),
  .pgm_we(cheat_pgm_we),
  .pgm_in(cheat_pgm_data),
  .feat_cmd_unlock_in(feat_cmd_unlock),
  .data_out(cheat_data_out),
  .cheat_hit(cheat_hit),
  .snescmd_unlock(snescmd_unlock),
  .map_unlock(map_unlock)
);

wire [7:0] snescmd_dout;

parameter ST_R213F_ARMED     = 4'b0001;
parameter ST_R213F_WAITBUS   = 4'b0010;
`ifdef LEGACY_BUS_TIMING
parameter ST_R213F_OVERRIDE  = 4'b0100;
`endif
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
wire r4016_enable = {SNES_ADDR[22], SNES_ADDR[15:0]} == 17'h04016;

always @(posedge CLK2) begin
  r2100_forcewrite <= r2100_forcewrite_pre;
end
`ifndef LEGACY_2100_TIMING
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

assign SNES_DATA = (r213f_enable & ~SNES_PARD) ? (r213f_forceread ? 8'bZ : r213fr)
                   :(r2100_enable & ~SNES_PAWR & `R2100_DRIVE) ? r2100r
`ifdef MK2
                   :(((~SNES_READ & ((~SNES_SNOOPPAWR_DATA_OE & ~SNES_SNOOPPARD_DATA_OE) | ~SNES_ROMSEL_EARLY)))
`else
                   :(((~SNES_READ & ((~SNES_SNOOPPAWR_DATA_OE & ~SNES_SNOOPPARD_DATA_OE) | ~SNES_ROMSEL_EARLY | msu_enable)))
`endif
                                & ~(r2100_enable & ~SNES_PAWR & ~`R2100_DRIVE & ~IS_ROM & ~IS_WRITABLE))
                                ? (srtc_enable ? SRTC_SNES_DATA_OUT
                                  :msu_enable ? MSU_SNES_DATA_OUT
                                  :dma_enable ? DMA_SNES_DATA_OUT
`ifdef BSX_RX
                                  // armed BS-X stream regs: window-stable values ONLY --
                                  // $218A/$218D latched in bsx.v, $218B/$218C prefetched here
                                  :bs_dl_pard_hit ? bs_dl_pard_data
                                  :bs_dl_data_early_hit ? DL_DATA_BYTEr
                                  :bs_dl_pfx_early_hit ? DL_PFX_BYTEr
`endif
                                  :(bsx_data_ovr & ~IS_PATCH) ? BSX_SNES_DATA_OUT
                                  :(cheat_hit & ~feat_cmd_unlock) ? cheat_data_out
                                  // put spinloop below cheat so we don't overwrite jmp target after NMI
                                  :loop_enable ? loop_data
                                  :((snescmd_unlock | feat_cmd_unlock | map_snescmd_rd_unlock_r) & snescmd_enable) ? snescmd_dout
`ifdef BOOTLEG_CHIP
                                  :bootleg_rd_hit ? BOOTLEG_SNES_DATA_OUT
`endif
                                  :(ROM_ADDR0 ? ROM_DATA[7:0] : ROM_DATA[15:8])
                                  ) : 8'bZ;

reg [3:0] ST_MEM_DELAYr;
reg MCU_RD_PENDr = 0;
reg MCU_WR_PENDr = 0;
reg [23:0] ROM_ADDRr;

// CTX
reg CTX_WR_PENDr;
initial CTX_WR_PENDr = 0;
`ifndef BSX_DLDBG
reg [23:0] CTX_ROM_ADDRr;
`endif
initial CTX_ROM_ADDRr = 24'h0;
reg [15:0] CTX_ROM_DATAr;
initial CTX_ROM_DATAr = 16'h0000;
reg CTX_ROM_WORDr;
initial CTX_ROM_WORDr = 1'b0;


// DMA
reg DMA_WR_PENDr;
initial DMA_WR_PENDr = 0;
reg DMA_RD_PENDr;
initial DMA_RD_PENDr = 0;
reg [23:0] DMA_ROM_ADDRr;
initial DMA_ROM_ADDRr = 24'h0;
reg [15:0] DMA_ROM_DATAr;
initial DMA_ROM_DATAr = 16'h0000;
reg DMA_ROM_WORDr;
initial DMA_ROM_WORDr = 1'b0;

// SFX fetcher (read-only PSRAM master)
reg SFX_RD_PENDr;
initial SFX_RD_PENDr = 0;
reg [23:0] SFX_ROM_ADDRr;
initial SFX_ROM_ADDRr = 24'h0;

reg RQ_MCU_RDYr;
initial RQ_MCU_RDYr = 1'b1;
assign MCU_RDY = RQ_MCU_RDYr;
// CTX
reg RQ_CTX_RDYr;
initial RQ_CTX_RDYr = 1'b1;
assign CTX_RDY = RQ_CTX_RDYr;
// DMA
reg RQ_DMA_RDYr;
initial RQ_DMA_RDYr = 1'b1;
assign DMA_RDY = RQ_DMA_RDYr;
// SFX fetcher
reg RQ_SFX_RDYr;
initial RQ_SFX_RDYr = 1'b1;
assign SFX_RDY = RQ_SFX_RDYr;

wire MCU_WE_HIT = |(STATE & ST_MCU_WR_ADDR);
wire MCU_WR_HIT = |(STATE & (ST_MCU_WR_ADDR | ST_MCU_WR_END));
wire MCU_RD_HIT = |(STATE & (ST_MCU_RD_ADDR | ST_MCU_RD_END));
wire MCU_HIT = MCU_WR_HIT | MCU_RD_HIT;
// CTX
wire CTX_WE_HIT = |(STATE & ST_CTX_WR_ADDR);
wire CTX_WR_HIT = |(STATE & (ST_CTX_WR_ADDR | ST_CTX_WR_END));
wire CTX_HIT = CTX_WR_HIT;
// DMA
wire DMA_WE_HIT = |(STATE & ST_DMA_WR_ADDR);
wire DMA_WR_HIT = |(STATE & (ST_DMA_WR_ADDR | ST_DMA_WR_END));
wire DMA_RD_HIT = |(STATE & (ST_DMA_RD_ADDR | ST_DMA_RD_END));
wire DMA_HIT = DMA_WR_HIT | DMA_RD_HIT;
// SFX fetcher (read-only)
wire SFX_RD_HIT = |(STATE & (ST_SFX_RD_ADDR | ST_SFX_RD_END));
wire SFX_HIT = SFX_RD_HIT;
`ifdef BSX_RX
// BS-X download prefetch (read-only client)
wire DLP_HIT = |(STATE & (ST_DLP_RD_ADDR | ST_DLP_RD_END));
`endif

`ifdef MK2
my_dcm snes_dcm(
  .CLKIN(CLKIN),
  .CLKFX(CLK2),
  .LOCKED(DCM_LOCKED),
  .RST(DCM_RST)
);

`ifdef BSX_RX
assign ROM_ADDR  = (SD_DMA_TO_ROM) ? MCU_ADDR[23:1] : CTX_HIT ? CTX_ROM_ADDRr[23:1] : DMA_HIT ? DMA_ROM_ADDRr[23:1] : MCU_HIT ? ROM_ADDRr[23:1] : SFX_HIT ? SFX_ROM_ADDRr[23:1] : DLP_HIT ? DLP_ROM_ADDRr[23:1] : MAPPED_SNES_ADDR[23:1];
assign ROM_ADDR0 = (SD_DMA_TO_ROM) ? MCU_ADDR[0]    : CTX_HIT ? CTX_ROM_ADDRr[0]    : DMA_HIT ? DMA_ROM_ADDRr[0]    : MCU_HIT ? ROM_ADDRr[0]    : SFX_HIT ? SFX_ROM_ADDRr[0]    : DLP_HIT ? DLP_ROM_ADDRr[0]    : MAPPED_SNES_ADDR[0];
`else
assign ROM_ADDR  = (SD_DMA_TO_ROM) ? MCU_ADDR[23:1] : CTX_HIT ? CTX_ROM_ADDRr[23:1] : DMA_HIT ? DMA_ROM_ADDRr[23:1] : MCU_HIT ? ROM_ADDRr[23:1] : SFX_HIT ? SFX_ROM_ADDRr[23:1] : MAPPED_SNES_ADDR[23:1];
assign ROM_ADDR0 = (SD_DMA_TO_ROM) ? MCU_ADDR[0]    : CTX_HIT ? CTX_ROM_ADDRr[0]    : DMA_HIT ? DMA_ROM_ADDRr[0]    : MCU_HIT ? ROM_ADDRr[0]    : SFX_HIT ? SFX_ROM_ADDRr[0]    : MAPPED_SNES_ADDR[0];
`endif
//always @(posedge CLK2) ROM_ADDR_PRE <= (SD_DMA_TO_ROM) ? MCU_ADDR[23:1] : CTX_HIT ? CTX_ROM_ADDRr[23:1] : DMA_HIT ? DMA_ROM_ADDRr[23:1] : MCU_HIT ? ROM_ADDRr[23:1] : MAPPED_SNES_ADDR[23:1];
//always @(posedge CLK2) ROM_ADDR0_PRE <= (SD_DMA_TO_ROM) ? MCU_ADDR[0] : CTX_HIT ? CTX_ROM_ADDRr[0] : DMA_HIT ? DMA_ROM_ADDRr[0] : MCU_HIT ? ROM_ADDRr[0] : MAPPED_SNES_ADDR[0];

assign ROM_CE = 1'b0;

assign p113_out = 1'b0;

snescmd_buf snescmd (
  .clka(CLK2), // input clka
  .wea(SNES_WR_end & ((snescmd_unlock | feat_cmd_unlock | map_snescmd_wr_unlock_r) & snescmd_enable)), // input [0 : 0] wea
  .addra(SNES_ADDR[9:0]), // input [9 : 0] addra
  .dina(SNES_DATA), // input [7 : 0] dina
  .douta(snescmd_dout), // output [7 : 0] douta
  .clkb(CLK2), // input clkb
  .web(snescmd_we_mcu), // input [0 : 0] web
  .addrb(snescmd_addr_mcu), // input [9 : 0] addrb
  .dinb(snescmd_data_out_mcu), // input [7 : 0] dinb
  .doutb(snescmd_data_in_mcu) // output [7 : 0] doutb
);
`endif

`ifdef MK3
pll snes_pll(
  .inclk0(CLKIN),
  .c0(CLK2),
//  .c1(CLK192),
  .locked(DCM_LOCKED),
  .areset(DCM_RST)
);

wire ROM_ADDR22;
`ifdef BSX_RX
assign ROM_ADDR22 = (SD_DMA_TO_ROM) ? MCU_ADDR[1]    : CTX_HIT ? CTX_ROM_ADDRr[1]    : DMA_HIT ? DMA_ROM_ADDRr[1]    : MCU_HIT ? ROM_ADDRr[1]    : SFX_HIT ? SFX_ROM_ADDRr[1]    : DLP_HIT ? DLP_ROM_ADDRr[1]    : MAPPED_SNES_ADDR[1];
assign ROM_ADDR   = (SD_DMA_TO_ROM) ? MCU_ADDR[23:2] : CTX_HIT ? CTX_ROM_ADDRr[23:2] : DMA_HIT ? DMA_ROM_ADDRr[23:2] : MCU_HIT ? ROM_ADDRr[23:2] : SFX_HIT ? SFX_ROM_ADDRr[23:2] : DLP_HIT ? DLP_ROM_ADDRr[23:2] : MAPPED_SNES_ADDR[23:2];
assign ROM_ADDR0  = (SD_DMA_TO_ROM) ? MCU_ADDR[0]    : CTX_HIT ? CTX_ROM_ADDRr[0]    : DMA_HIT ? DMA_ROM_ADDRr[0]    : MCU_HIT ? ROM_ADDRr[0]    : SFX_HIT ? SFX_ROM_ADDRr[0]    : DLP_HIT ? DLP_ROM_ADDRr[0]    : MAPPED_SNES_ADDR[0];
`else
assign ROM_ADDR22 = (SD_DMA_TO_ROM) ? MCU_ADDR[1]    : CTX_HIT ? CTX_ROM_ADDRr[1]    : DMA_HIT ? DMA_ROM_ADDRr[1]    : MCU_HIT ? ROM_ADDRr[1]    : SFX_HIT ? SFX_ROM_ADDRr[1]    : MAPPED_SNES_ADDR[1];
assign ROM_ADDR   = (SD_DMA_TO_ROM) ? MCU_ADDR[23:2] : CTX_HIT ? CTX_ROM_ADDRr[23:2] : DMA_HIT ? DMA_ROM_ADDRr[23:2] : MCU_HIT ? ROM_ADDRr[23:2] : SFX_HIT ? SFX_ROM_ADDRr[23:2] : MAPPED_SNES_ADDR[23:2];
assign ROM_ADDR0  = (SD_DMA_TO_ROM) ? MCU_ADDR[0]    : CTX_HIT ? CTX_ROM_ADDRr[0]    : DMA_HIT ? DMA_ROM_ADDRr[0]    : MCU_HIT ? ROM_ADDRr[0]    : SFX_HIT ? SFX_ROM_ADDRr[0]    : MAPPED_SNES_ADDR[0];
`endif


assign ROM_ZZ = 1'b1;
assign ROM_1CE = ROM_ADDR22;
assign ROM_2CE = ~ROM_ADDR22;

snescmd_buf snescmd (
  .clock(CLK2), // input clka
  .wren_a(SNES_WR_end & ((snescmd_unlock | feat_cmd_unlock | map_snescmd_wr_unlock_r) & snescmd_enable)), // input [0 : 0] wea
  .address_a(SNES_ADDR[9:0]), // input [8 : 0] addra
  .data_a(SNES_DATA), // input [7 : 0] dina
  .q_a(snescmd_dout), // output [7 : 0] douta
  .wren_b(snescmd_we_mcu), // input [0 : 0] web
  .address_b(snescmd_addr_mcu), // input [9 : 0] addrb
  .data_b(snescmd_data_out_mcu), // input [7 : 0] dinb
  .q_b(snescmd_data_in_mcu) // output [7 : 0] doutb
);
`endif

// OE always active. Overridden by WE when needed.
assign ROM_OE = 1'b0;

reg[17:0] SNES_DEAD_CNTr;
initial SNES_DEAD_CNTr = 0;

`ifdef BSX_RX
// BS-X download serve-byte prefetcher. Request when the held byte isn't the next one
// consumed, commit at the fetch state's end; a reload invalidates both bytes and any
// in-flight fetch (written last to win a same-edge collision with the commit).
wire dl_data_need = bs_dl_armed_dbg & (~DL_DATA_VLDr | (DL_DATA_TAGr != bs_dl_daddr));
wire dl_pfx_need  = bs_dl_armed_dbg & (~DL_PFX_VLDr  | (DL_PFX_TAGr  != bs_dl_pidx));
always @(posedge CLK2) begin
  DL_RELOAD_dr <= bs_dl_reload;
  if (~DLP_RD_PENDr) begin
    if (dl_data_need) begin
      DLP_RD_PENDr  <= 1'b1;  DLP_SELr <= 1'b0;
      DLP_ROM_ADDRr <= 24'h980000 + {7'b0, bs_dl_daddr};
      DLP_DTAG_CAPr <= bs_dl_daddr;
    end else if (dl_pfx_need) begin
      DLP_RD_PENDr  <= 1'b1;  DLP_SELr <= 1'b1;
      DLP_ROM_ADDRr <= 24'h988100 + {7'b0, bs_dl_ptab, 16'h0} + {13'b0, bs_dl_pidx};   // the slot's table
      DLP_PTAG_CAPr <= bs_dl_pidx;
    end
  end else if (STATE & ST_DLP_RD_END) begin
    DLP_RD_PENDr <= 1'b0;
    if (~DLP_ABORTr) begin
      if (DLP_SELr) begin DL_PFX_BYTEr  <= DLP_DINr; DL_PFX_TAGr  <= DLP_PTAG_CAPr; DL_PFX_VLDr  <= 1'b1; end
      else          begin DL_DATA_BYTEr <= DLP_DINr; DL_DATA_TAGr <= DLP_DTAG_CAPr; DL_DATA_VLDr <= 1'b1; end
    end
    DLP_ABORTr <= 1'b0;
  end
  if (bs_dl_reload != DL_RELOAD_dr) begin
    DL_DATA_VLDr <= 1'b0;
    DL_PFX_VLDr  <= 1'b0;
    // ~END guard: DLP_RD_PENDr still reads 1 during a same-edge commit clear; without it
    // the abort would orphan and discard the next clean fetch.
    if (DLP_RD_PENDr & ~|(STATE & ST_DLP_RD_END)) DLP_ABORTr <= 1'b1;
  end
  // SD->ROM DMA owns the ROM_ADDR mux asynchronously: a DLP fetch overlapping it sampled
  // the SD stream, not the ring -- discard and refetch.
  if (DLP_RD_PENDr & SD_DMA_TO_ROM & ~|(STATE & ST_DLP_RD_END)) DLP_ABORTr <= 1'b1;
end

`endif

`ifdef BSX_PACKWR
// FPGA synchronous broadcast-pack erase. On a bsx erase-seq change ($D0 confirm) memset
// the target block to 0xFF word-by-word via the CTX write engine, within the flash
// busy-timer window. Base-unit pack only (~feat_bs_slot); slotted .mpk keeps the MCU
// erase. bs_erase_blk = block 0-15; BS_ERASE_ALL = chip erase (whole 1MB pack).
reg [1:0]  bs_erase_seq_d = 2'b0;
reg [23:0] BS_ERASE_PTRr  = 24'h0;
reg [23:0] BS_ERASE_TOPr  = 24'h0;
reg        CTX_OWNER_ERASEr = 1'b0;  // the in-flight CTX write is the erase's own word
reg        BS_FLWR_PENDr  = 1'b0;    // flash program byte latched, awaiting the engine
reg [23:0] BS_FLWR_ADDRr  = 24'h0;
reg [7:0]  BS_FLWR_DATAr  = 8'h00;
wire [23:0] bs_erase_blk_base = {4'h4, bs_erase_blk, 16'h0000};   // 0x400000 + blk*0x10000

// context engine request -- also reused for the BS flash program write AND the FPGA pack erase.
always @(posedge CLK2) begin
  bs_erase_seq_d <= bs_erase_seq;
  if(CTX_WRQ) begin
    CTX_WR_PENDr <= 1'b1;
    RQ_CTX_RDYr <= 1'b0;
    CTX_ROM_ADDRr <= CTX_ADDR;
    CTX_ROM_DATAr <= CTX_DOUT;
    CTX_ROM_WORDr <= CTX_WORD;
    CTX_OWNER_ERASEr <= 1'b0;
  end
  // FPGA pack-erase: write 0xFFFF word-by-word over the block. RQ_CTX_RDYr drops while
  // in flight so a ctx-snoop WRQ can't retarget the erase word; RDY reopens one cycle
  // between words so the snoop interleaves instead of starving.
  else if(BS_ERASE_ACTr & ~CTX_WR_PENDr & (BS_ERASE_PTRr != BS_ERASE_TOPr)) begin
    CTX_WR_PENDr <= 1'b1;
    RQ_CTX_RDYr <= 1'b0;
    CTX_ROM_ADDRr <= BS_ERASE_PTRr;
    CTX_ROM_DATAr <= 16'hffff;
    CTX_ROM_WORDr <= 1'b1; // word write
    CTX_OWNER_ERASEr <= 1'b1;
  end
  // BS flash program byte -- claimed from the private pend latched below (never lost).
  else if(BS_FLWR_PENDr & ~CTX_WR_PENDr) begin
    CTX_WR_PENDr <= 1'b1;
    RQ_CTX_RDYr <= 1'b0;
    CTX_ROM_ADDRr <= BS_FLWR_ADDRr;
    CTX_ROM_DATAr <= {BS_FLWR_DATAr, BS_FLWR_DATAr};
    CTX_ROM_WORDr <= 1'b0; // byte write
    CTX_OWNER_ERASEr <= 1'b0;
    BS_FLWR_PENDr <= 1'b0;
  end
  else if(STATE & ST_CTX_WR_END) begin
    CTX_WR_PENDr <= 1'b0;
    RQ_CTX_RDYr <= 1'b1;
    // advance the erase pointer only when the completed write was the erase's own,
    // else a ctx-snoop completion would skip a word without writing 0xFFFF.
    if(BS_ERASE_ACTr & CTX_OWNER_ERASEr) begin
      BS_ERASE_PTRr <= BS_ERASE_PTRr + 24'd2;
      if((BS_ERASE_PTRr + 24'd2) >= BS_ERASE_TOPr) BS_ERASE_ACTr <= 1'b0;
    end
    CTX_OWNER_ERASEr <= 1'b0;
  end
  // flash program byte capture: live SNES byte valid at WR_end. Skip $FF (flash AND
  // makes it a no-op, preserving the earlier byte, e.g. the name). WR_end is a one-cycle
  // pulse; latch into a private pend (flash bytes >=2.8us apart, single depth suffices).
  // Placed after the claim chain so a same-edge new byte wins the clear.
  if(SNES_WR_end & IS_FLASHWR & (SNES_DATA != 8'hff)) begin
    BS_FLWR_PENDr <= 1'b1;
`ifdef BSX_LEAN
    // no slotted pack in this view (feat_bs_slot = 0): every flash byte is the base unit's, and
    // the mapper's address would only add a dead (but timed) path from the address mux
    BS_FLWR_ADDRr <= BS_CTX_TARGET;
`else
    BS_FLWR_ADDRr <= BS_CTX_USE ? BS_CTX_TARGET : MAPPED_SNES_ADDR;  // broadcast: bsx-computed pack target; .mpk: original mapper
`endif
    BS_FLWR_DATAr <= SNES_DATA;
  end
  // arm the erase on a fresh erase-seq from bsx (broadcast pack only); placed last so a
  // new $D0 always restarts a full block memset.
  if((bs_erase_seq != bs_erase_seq_d) & ~feat_bs_slot) begin
    BS_ERASE_ACTr <= 1'b1;
    BS_ERASE_PTRr <= BS_ERASE_ALL ? 24'h400000 : bs_erase_blk_base;
    BS_ERASE_TOPr <= BS_ERASE_ALL ? 24'h500000 : (bs_erase_blk_base + 24'h010000);
  end
end

`else
// context engine request -- also reused for the BS flash program write.
always @(posedge CLK2) begin
  if(CTX_WRQ) begin
    CTX_WR_PENDr <= 1'b1;
    RQ_CTX_RDYr <= 1'b0;
    CTX_ROM_ADDRr <= CTX_ADDR;
    CTX_ROM_DATAr <= CTX_DOUT;
    CTX_ROM_WORDr <= CTX_WORD;
  end
  // BS flash program byte: the live SNES byte is valid at WR_end.  Skip $FF (flash AND
  // makes it a no-op, so it preserves the byte the game wrote earlier, e.g. the name).
  else if(SNES_WR_end & IS_FLASHWR & (SNES_DATA != 8'hff) & ~CTX_WR_PENDr) begin
    CTX_WR_PENDr <= 1'b1;
    CTX_ROM_ADDRr <= MAPPED_SNES_ADDR;
    CTX_ROM_DATAr <= {SNES_DATA, SNES_DATA};
    CTX_ROM_WORDr <= 1'b0; // byte write
  end
  else if(STATE & ST_CTX_WR_END) begin
    CTX_WR_PENDr <= 1'b0;
    RQ_CTX_RDYr <= 1'b1;
  end
end

`endif

// MCU r/w request
always @(posedge CLK2) begin
  if(MCU_RRQ) begin
    MCU_RD_PENDr <= 1'b1;
    RQ_MCU_RDYr <= 1'b0;
    ROM_ADDRr <= MCU_ADDR;
  end else if(MCU_WRQ) begin
    MCU_WR_PENDr <= 1'b1;
    RQ_MCU_RDYr <= 1'b0;
    ROM_ADDRr <= MCU_ADDR;
  end else if(STATE & (ST_MCU_RD_END | ST_MCU_WR_END)) begin
    MCU_RD_PENDr <= 1'b0;
    MCU_WR_PENDr <= 1'b0;
    RQ_MCU_RDYr <= 1'b1;
  end
end

// dma engine request
always @(posedge CLK2) begin
  if(DMA_RRQ) begin
    DMA_RD_PENDr <= 1'b1;
    RQ_DMA_RDYr <= 1'b0;
    DMA_ROM_ADDRr <= DMA_ADDR;
    DMA_ROM_WORDr <= DMA_WORD;
  end 
  else if(DMA_WRQ) begin
    DMA_WR_PENDr <= 1'b1;
    RQ_DMA_RDYr <= 1'b0;
    DMA_ROM_ADDRr <= DMA_ADDR;
    DMA_ROM_DATAr <= DMA_DOUT;
    DMA_ROM_WORDr <= DMA_WORD;
  end
  else if(STATE & (ST_DMA_RD_END | ST_DMA_WR_END)) begin
    DMA_RD_PENDr <= 1'b0;
    DMA_WR_PENDr <= 1'b0;
    RQ_DMA_RDYr <= 1'b1;
  end
end

// SFX fetcher read request (read-only; mirrors the dma read handshake)
always @(posedge CLK2) begin
  if(SFX_RRQ) begin
    SFX_RD_PENDr <= 1'b1;
    RQ_SFX_RDYr <= 1'b0;
    SFX_ROM_ADDRr <= SFX_ADDR;
  end
  else if(STATE & ST_SFX_RD_END) begin
    SFX_RD_PENDr <= 1'b0;
    RQ_SFX_RDYr <= 1'b1;
  end
end

always @(posedge CLK2) begin
  if(~SNES_CPU_CLKr[1]) SNES_DEAD_CNTr <= SNES_DEAD_CNTr + 1;
  else SNES_DEAD_CNTr <= 18'h0;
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
  CTX_DINr <= (ROM_ADDR0 ? ROM_DATA[7:0] : ROM_DATA[15:8]);
  CTX_DIRr <= SNES_DATABUS_DIR;
end

always @(posedge CLK2) begin
  if(SNES_DEADr & SNES_CPU_CLKr[1] & ~(MCU_WE_HIT | DMA_WE_HIT | CTX_WE_HIT)) STATE <= ST_IDLE;
  else
  case(STATE)
    ST_IDLE: begin
      STATE <= ST_IDLE;
      if(free_slot | SNES_DEADr) begin
`ifdef BSX_RX
        // DLP first: the download prefetch is the only latency-critical client (deadline
        // is the next armed B-bus read, ~1.4us away). One 10-cycle fetch per consumed
        // byte so it can't starve the throughput-class clients, which just slip a grant.
        if(DLP_RD_PENDr) begin
          STATE <= ST_DLP_RD_ADDR;
          ST_MEM_DELAYr <= ROM_CYCLE_LEN;
        end
        else if(CTX_WR_PENDr) begin
`else
        if(CTX_WR_PENDr) begin
`endif
          STATE <= ST_CTX_WR_ADDR;
          ST_MEM_DELAYr <= ROM_CYCLE_LEN;
        end
        else if(MCU_RD_PENDr) begin
          STATE <= ST_MCU_RD_ADDR;
          ST_MEM_DELAYr <= ROM_CYCLE_LEN;
        end else if(MCU_WR_PENDr) begin
          STATE <= ST_MCU_WR_ADDR;
          ST_MEM_DELAYr <= ROM_CYCLE_LEN;
        end
        else if(DMA_RD_PENDr) begin
          STATE <= ST_DMA_RD_ADDR;
          ST_MEM_DELAYr <= ROM_CYCLE_LEN;
        end
        else if(DMA_WR_PENDr) begin
          STATE <= ST_DMA_WR_ADDR;
          ST_MEM_DELAYr <= ROM_CYCLE_LEN;
        end
        // SFX fetcher: LOWEST priority + free_strobe (non-ROM) cycles only.  It must
        // never out-steal the live SNES's own PSRAM fetches -- promoting it above
        // MCU/DMA made it grab free_strobe slots aggressively during navigation and
        // collided with the menu's opcode fetches -> hard freeze.  Lowest priority
        // keeps the collision rate to the safe/observed level.  When a nav SFX would
        // overlap a heavy MCU PSRAM burst (e.g. the cover reload on Game-Info exit) and
        // get starved, that is avoided MENU-SIDE by firing the SFX AFTER the burst
        // (snes/gameinfo.a65 gms_cancel), NOT by giving the fetcher more bus priority.
`ifdef SFX_GAME_SLOT
        // In a game (any mapper but the menu's 7) the fetcher may also take the cycle-END slot
        // (free_end_sel), the one the MCU and the ctx have always used in games: one access
        // that ends before the S-CPU's next data phase, still after every other client.  A game
        // that idles on ROM (WAI or a wait loop in ROM, the BS-X BIOS and programs run from
        // the pack) leaves too few non-ROM cycles for the 88 KB/s a radio ring needs and the
        // DAC replays its stale halves ("half speed").  The menu keeps the free_strobe-only
        // rule above: there the fetcher competes with the menu's own code in PSRAM.
        else if(SFX_RD_PENDr && (free_strobe | (MAPPER != 3'b111))) begin
`else
        else if(SFX_RD_PENDr && free_strobe) begin
`endif
          STATE <= ST_SFX_RD_ADDR;
          ST_MEM_DELAYr <= ROM_CYCLE_LEN;
        end
      end
    end
    ST_MCU_RD_ADDR: begin
      STATE <= ST_MCU_RD_ADDR;
      ST_MEM_DELAYr <= ST_MEM_DELAYr - 1;
      if(ST_MEM_DELAYr == 0) STATE <= ST_MCU_RD_END;
      MCU_DINr <= (ROM_ADDR0 ? ROM_DATA[7:0] : ROM_DATA[15:8]);
    end
    ST_MCU_WR_ADDR: begin
      STATE <= ST_MCU_WR_ADDR;
      ST_MEM_DELAYr <= ST_MEM_DELAYr - 1;
      if(ST_MEM_DELAYr == 0) STATE <= ST_MCU_WR_END;
    end
    ST_CTX_WR_ADDR: begin
      STATE <= ST_CTX_WR_ADDR;
      ST_MEM_DELAYr <= ST_MEM_DELAYr - 1;
      if(ST_MEM_DELAYr == 0) STATE <= ST_CTX_WR_END;
    end
    ST_DMA_RD_ADDR: begin
      STATE <= ST_DMA_RD_ADDR;
      ST_MEM_DELAYr <= ST_MEM_DELAYr - 1;
      if(ST_MEM_DELAYr == 0) STATE <= ST_DMA_RD_END;
      // FIXME: seems like the lower byte is the upper byte (BIG ENDIAN)?  Maybe a bug in the DMA addressing logic.
      DMA_DINr <= (ROM_ADDR0 ? ROM_DATA : {ROM_DATA[7:0],ROM_DATA[15:8]});
    end
    ST_DMA_WR_ADDR: begin
      STATE <= ST_DMA_WR_ADDR;
      ST_MEM_DELAYr <= ST_MEM_DELAYr - 1;
      if(ST_MEM_DELAYr == 0) STATE <= ST_DMA_WR_END;
    end
    ST_SFX_RD_ADDR: begin
      STATE <= ST_SFX_RD_ADDR;
      ST_MEM_DELAYr <= ST_MEM_DELAYr - 1;
      if(ST_MEM_DELAYr == 0) STATE <= ST_SFX_RD_END;
      // byte read, same select convention as the SNES/MCU read path
      SFX_DINr <= (ROM_ADDR0 ? ROM_DATA[7:0] : ROM_DATA[15:8]);
    end
`ifdef BSX_RX
    ST_DLP_RD_ADDR: begin
      STATE <= ST_DLP_RD_ADDR;
      ST_MEM_DELAYr <= ST_MEM_DELAYr - 1;
      if(ST_MEM_DELAYr == 0) STATE <= ST_DLP_RD_END;
      DLP_DINr <= (ROM_ADDR0 ? ROM_DATA[7:0] : ROM_DATA[15:8]);
    end
    ST_MCU_RD_END, ST_MCU_WR_END, ST_CTX_WR_END, ST_DMA_RD_END, ST_DMA_WR_END, ST_SFX_RD_END, ST_DLP_RD_END: begin
`else
    ST_MCU_RD_END, ST_MCU_WR_END, ST_CTX_WR_END, ST_DMA_RD_END, ST_DMA_WR_END, ST_SFX_RD_END: begin
`endif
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
        // sample and drive 2 CLK2 edges from now, 42-52 ns after /PARD falls
        // at 96 MHz; the S-CPU takes the data about 60 ns after /PARD falls
        r213f_delay <= 3'b001;
        r213f_state <= ST_R213F_WAITBUS;
      end
    end
    ST_R213F_WAITBUS: begin
      r213f_state <= ST_R213F_WAITBUS;
      r213f_delay <= r213f_delay - 1;
      if(r213f_delay == 3'b000) begin
`ifdef LEGACY_BUS_TIMING
        r213f_state <= ST_R213F_OVERRIDE;
`else
        r213f_state <= ST_R213F_HOLD;
        r213f_forceread <= 1'b0;
`endif
        r213fr <= {SNES_DATA[7:5], mcu_region, SNES_DATA[3:0]};
      end
    end
`ifdef LEGACY_BUS_TIMING
    ST_R213F_OVERRIDE: begin
      r213f_state <= ST_R213F_HOLD;
      r213f_forceread <= 1'b0;
    end
`endif
  endcase
end

/*********************************
 * R2100 patching (experimental) *
 *********************************/
reg [3:0] r2100_bright = 0;
reg [3:0] r2100_bright_orig = 0;

always @(posedge CLK2) begin
  if(SNES_PULSE_end) r2100_forcewrite_pre <= 1'b0;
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

always @(posedge CLK2) begin
  MCU_WRITE_1<= MCU_WRITE;
end

assign ROM_DATA[7:0] = (ROM_ADDR0 || (!SD_DMA_TO_ROM && CTX_HIT && CTX_ROM_WORDr) || (!SD_DMA_TO_ROM && DMA_HIT && DMA_ROM_WORDr))
                       ?(SD_DMA_TO_ROM ? (!MCU_WRITE_1 ? MCU_DOUT : 8'bZ)
                                       : CTX_WR_HIT ? CTX_ROM_DATAr[15:8]
                                       : DMA_WR_HIT ? DMA_ROM_DATAr[15:8]
                                       : (ROM_HIT & ~loop_enable & ~SNES_WRITE) ? SNES_DATA
                                       : MCU_WR_HIT ? MCU_DOUT : 8'bZ
                        )
                       :8'bZ;

assign ROM_DATA[15:8] = ROM_ADDR0 ? 8'bZ
                        :(SD_DMA_TO_ROM ? (!MCU_WRITE_1 ? MCU_DOUT : 8'bZ)
                                        : CTX_WR_HIT ? CTX_ROM_DATAr[7:0]
                                        : DMA_WR_HIT ? DMA_ROM_DATAr[7:0]
                                        : (ROM_HIT & ~loop_enable & ~SNES_WRITE) ? SNES_DATA
                                        : MCU_WR_HIT ? MCU_DOUT
                                        : 8'bZ
                         );

assign ROM_WE = SD_DMA_TO_ROM
                ? MCU_WRITE
                : CTX_WE_HIT ? 1'b0
                : DMA_WE_HIT ? 1'b0
                // flash program writes (IS_FLASHWR) are done by the CTX path above, not here
`ifdef BSX_PACKWR
                // ~IS_FLASHWR guards a base-unit pack address that also satisfies IS_WRITABLE
                // (BSX_IS_PSRAM) from firing this synchronous write with the stale pre-WR_end
                // byte and clobbering the decoupled CTX write.
                : (ROM_HIT & ~loop_enable & IS_WRITABLE & ~IS_FLASHWR & SNES_CPU_CLK) ? SNES_WRITE
`else
                : (ROM_HIT & ~loop_enable & IS_WRITABLE & SNES_CPU_CLK) ? SNES_WRITE
`endif
                : MCU_WE_HIT ? 1'b0
                : 1'b1;

assign ROM_BHE = ROM_ADDR0;
assign ROM_BLE = ~ROM_ADDR0 & ~(~SD_DMA_TO_ROM & CTX_HIT & CTX_ROM_WORDr) & ~(~SD_DMA_TO_ROM & DMA_HIT & DMA_ROM_WORDr);

reg ReadOrWrite_r; always @(posedge CLK2) ReadOrWrite_r <= ~(SNES_READr[1] & SNES_READr[0] & SNES_WRITEr[1] & SNES_WRITEr[0]);

assign SNES_DATABUS_OE =
`ifdef BOOTLEG_CHIP
                         bootleg_open_bus ? 1'b1 :   // protection "open bus" windows
                         (bootleg_rd_hit & ReadOrWrite_r) ? 1'b0 :   // incl. non-ROM port 6xxx
`endif
                         (msu_enable & ReadOrWrite_r) ? 1'b0 :
                         (dma_enable & ReadOrWrite_r) ? 1'b0 :
                         (loop_enable & ~SNES_READ_sel) ? 1'b0 :
                         (bsx_data_ovr & ~IS_PATCH & ReadOrWrite_r) ? 1'b0 :
                         (srtc_enable & ReadOrWrite_r) ? 1'b0 :
                         (snescmd_enable & ReadOrWrite_r) ? (~(snescmd_unlock | feat_cmd_unlock | (map_snescmd_wr_unlock_r & ~SNES_WRITE) | (map_snescmd_rd_unlock_r & ~SNES_READ_sel))) :
`ifdef BSX_RX
                         ((bs_page_enable | bs_dl_data_early_hit | bs_dl_pfx_early_hit | bs_dl_pard_hit) & ~SNES_READ_sel) ? 1'b0 :
`else
                         (bs_page_enable & ~SNES_READ_sel) ? 1'b0 :
`endif
                         (r213f_enable & ~SNES_PARD) ? 1'b0 :
                         (r2100_enable & ~SNES_PAWR) ? 1'b0 :
                         (snoop_4200_enable & ~SNES_WRITE) ? 1'b0 :
                         (ctx_wr_enable & SNES_SNOOPWR_DATA_OE) ? 1'b0 :
                         (ctx_pawr_enable & SNES_SNOOPPAWR_DATA_OE)? 1'b0 :
                         (ctx_pard_enable & SNES_SNOOPPARD_DATA_OE)? 1'b0 :
                         ((IS_ROM & SNES_ROMSEL)
                          |(!IS_ROM & !IS_SAVERAM & !IS_WRITABLE & !IS_FLASHWR)
                          |(SNES_READ_sel & SNES_WRITE)
                          | bsx_tristate
                         );

/* data bus direction: 0 = SNES -> FPGA; 1 = FPGA -> SNES
 * data bus is always SNES -> FPGA to avoid fighting except when:
 *  a) the SNES wants to read
 *  b) we want to force a value on the bus
 */
`ifdef MK2
assign SNES_DATABUS_DIR = ((~SNES_READ & ((~SNES_SNOOPPAWR_DATA_OE & ~SNES_SNOOPPARD_DATA_OE) | ROM_HIT)) | (~SNES_PARD & (r213f_enable)))
`else
assign SNES_DATABUS_DIR = ((~SNES_READ & ((~SNES_SNOOPPAWR_DATA_OE & ~SNES_SNOOPPARD_DATA_OE) | ROM_HIT | msu_enable)) | (~SNES_PARD & (r213f_enable)))
`endif
                           ? (1'b1 ^ (r213f_forceread & r213f_enable & ~SNES_PARD)
                                   ^ (r2100_enable & ~SNES_PAWR & ~`R2100_DRIVE & ~IS_ROM & ~IS_WRITABLE))
                           : ((~SNES_PAWR & r2100_enable) ? `R2100_DRIVE
                           : 1'b0);

assign SNES_IRQ = 1'b0;

// Detect writes and handle dynamic NMI hook and address map unlock registers.
reg snescmd_addr_exe_r; always @(posedge CLK2) snescmd_addr_exe_r <= {2'b11,snescmd_addr_mcu} == 12'hC00;
reg snescmd_addr_map_r; always @(posedge CLK2) snescmd_addr_map_r <= {2'b10,snescmd_addr_mcu} == 12'hBB2;

always @(posedge CLK2) begin 
  // dynamic NMI hook enable/disable detected on writes to $2C00 from either SNES or MCU
  if      (SNES_WR_end & (snescmd_unlock | feat_cmd_unlock | map_snescmd_wr_unlock_r) & exe_enable) exe_present <= (SNES_DATA != 0) ? 1 : 0;
  // snescmd_addr_mcu is 10 bits.  $2C00 is inteleaved with $2A00 such that $2C00 comes first at 0
  else if (snescmd_we_mcu & snescmd_addr_exe_r)                                                     exe_present <= (snescmd_data_out_mcu != 0) ? 1 : 0;
  
  // address map unlock detected on writes from either SNES or MCU
  if      (SNES_WR_end & (snescmd_unlock | feat_cmd_unlock | map_snescmd_wr_unlock_r) & map_enable) {map_Fx_rd_unlock_r,map_Fx_wr_unlock_r,map_Ex_rd_unlock_r,map_Ex_wr_unlock_r,map_snescmd_rd_unlock_r,map_snescmd_wr_unlock_r} <= SNES_DATA;
  else if (snescmd_we_mcu & snescmd_addr_map_r)                                                     {map_Fx_rd_unlock_r,map_Fx_wr_unlock_r,map_Ex_rd_unlock_r,map_Ex_wr_unlock_r,map_snescmd_rd_unlock_r,map_snescmd_wr_unlock_r} <= snescmd_data_out_mcu;
end

// spin loop state machine
// This is used to put the SNES into a spin loop.  It replaces the current instruction fetch with a branch
// to itself.  Upon release it lets the SNES fetch.  Currently, it's only used to increase DMA bandwidth
reg loop_state;
initial loop_state = 0;
parameter [`upper(2):0] loop_code = { 8'h80, 8'hFE }; // BRA $FE

always @(posedge CLK2) begin

  if (!loop_enable) begin
    loop_enable <= DMA_LOOP_ENABLE;
  end
  else begin
    case (loop_state)
      0: begin
        if (SNES_RD_end) begin
          loop_state <= 1;
          loop_data <= loop_code[`upper(0):`lower(0)];
        end
      end
      1: begin
        if (SNES_RD_end) begin
          loop_state <= 0;
          loop_data <= loop_code[`upper(1):`lower(1)];
          loop_enable <= DMA_LOOP_ENABLE;
        end
      end
    endcase
  end

end

`ifdef MK2_DEBUG
wire [35:0] CONTROL;

wire [7:0] TRIG0w = {
  SNES_READ_IN,
  SNES_WRITE_IN,
  SNES_CPU_CLK_IN,
  SNES_READ,
  SNES_WRITE,
  SNES_CPU_CLK,
  SNES_DATABUS_OE,
  SNES_DATABUS_DIR
};

wire [31:0] TRIG1w = {
  SNES_ADDR_IN,
  SNES_DATA_IN
};

wire [40:0] TRIG2w = {
  SNES_ADDR,
  SNES_DATA,
  BUS_DATA
};

wire [3:0] TRIG3w = {
  SNES_cycle_start,
  SNES_RD_start,
  SNES_RD_end,
  SNES_WR_end
};

wire [25:0] TRIG4w = {
  ROM_WE,
  ROM_BHE,
  ROM_BLE,
  ROM_ADDR
};

reg [7:0] TRIG0;
reg [31:0] TRIG1;
reg [40:0] TRIG2;
reg [3:0] TRIG3;
reg [25:0] TRIG4;

always @(posedge CLK2) begin
	TRIG0 <= TRIG0w;
	TRIG1 <= TRIG1w;
	TRIG2 <= TRIG2w;
	TRIG3 <= TRIG3w;
	TRIG4 <= TRIG4w;
end

chipscope_icon snes_icon (
    .CONTROL0(CONTROL) // INOUT BUS [35:0]
);

chipscope_ila snes_ila (
    .CONTROL(CONTROL), // INOUT BUS [35:0]
    .CLK(CLK2), // IN
    .TRIG0(TRIG0), // IN BUS [7:0]
    .TRIG1(TRIG1), // IN BUS [31:0]
    .TRIG2(TRIG2), // IN BUS [39:0]
    .TRIG3(TRIG3), // IN BUS [3:0]
    .TRIG4(TRIG4) // IN BUS [25:0]
);
`endif

`ifdef MK3
// The 8-bit SRAM (battery-backed; CE# is low whenever the board has power)
// isn't used by this core. Left undriven, its pins would be tied to GND:
// WE# and OE# low at address 0 overwrite that byte while the core runs,
// and when the FPGA is unconfigured the address lines rise on the weak
// pull-ups ahead of WE#, writing more bytes on the way. Hold WE# and OE#
// high and the address at the pull-ups' 7FFFFh, so that neither
// configuration edge moves a pin.
assign RAM_WE = 1'b1;
assign RAM_OE = 1'b1;
assign RAM_ADDR = 19'h7ffff;
`endif

endmodule
