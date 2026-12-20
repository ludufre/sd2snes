`timescale 1ns / 1ps
//////////////////////////////////////////////////////////////////////////////////
// Company:
// Engineer:
//
// Create Date:    21:57:50 08/25/2009
// Design Name:
// Module Name:    mcu_cmd
// Project Name:
// Target Devices:
// Tool versions:
// Description:
//
// Dependencies:
//
// Revision:
// Revision 0.01 - File Created
// Additional Comments:
//
//////////////////////////////////////////////////////////////////////////////////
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
`ifndef BOOTLEG
 `ifndef MK2
  `define SFX_GAME_SLOT
 `elsif BSX_MK2
  `define SFX_GAME_SLOT
 `endif
`endif
module mcu_cmd(
  input clk,
  input cmd_ready,
  input param_ready,
  input [7:0] cmd_data,
  input [7:0] param_data,
  output [2:0] mcu_mapper,
  output reg mcu_rrq = 0,
  output mcu_write,
  output reg mcu_wrq = 0,
  input mcu_rq_rdy,
  output [7:0] mcu_data_out,
  input [7:0] mcu_data_in,
  output [7:0] spi_data_out,
  input [31:0] spi_byte_cnt,
  input [2:0] spi_bit_cnt,
  output [23:0] addr_out,
  output [7:0]  saveram_base_out,
  output [23:0] saveram_mask_out,
  output [23:0] rom_mask_out,
  /* Sufami Turbo: the second slot is a separate cart with its own sizes, so one
     shared mask cannot describe both.  See address.v. */
  output [23:0] rom_mask_b_out,
  output [23:0] saveram_mask_b_out,

  // SD "DMA" extension
  output SD_DMA_EN,
  input SD_DMA_STATUS,
  input SD_DMA_NEXTADDR,
  input [7:0] SD_DMA_SRAM_DATA,
  input SD_DMA_SRAM_WE,
  output [1:0] SD_DMA_TGT,
  output SD_DMA_PARTIAL,
  output [10:0] SD_DMA_PARTIAL_START,
  output [10:0] SD_DMA_PARTIAL_END,
  output reg SD_DMA_START_MID_BLOCK,
  output reg SD_DMA_END_MID_BLOCK,

  // DAC
  output [10:0] dac_addr_out,
  input DAC_STATUS,
  output reg dac_play_out = 0,
  output reg dac_reset_out = 0,
  output reg [2:0] dac_vol_select_out = 3'b000,
  output reg dac_palmode_out = 0,
  output reg [8:0] dac_ptr_out = 0,

  // MSU data
  output [13:0] msu_addr_out,
  input [7:0] MSU_STATUS,
  // BS Memory Pack flash-erase request (surfaced in the GETSTATUS word)
  input [1:0] bs_erase_seq,
  input [3:0] bs_erase_blk,
`ifdef BSX_ERASEALL
  input bs_erase_all,          // the last erase was a chip erase (opcode 0xdd)
`endif
  output [5:0] msu_status_reset_out,
  output [5:0] msu_status_set_out,
  output msu_status_reset_we,
  input [31:0] msu_addressrq,
  input [15:0] msu_trackrq,
  input [7:0] msu_volumerq,
  output [13:0] msu_ptr_out,
  output msu_reset_out,
  // REG (generic)
  output [7:0] reg_group_out,
  output [7:0] reg_index_out,
  output [7:0] reg_value_out,
  output [7:0] reg_invmask_out,
  output       reg_we_out,
  output [7:0] reg_read_out,

  // BS-X
  output [7:0] bsx_regs_reset_out,
  output [7:0] bsx_regs_set_out,
  output bsx_regs_reset_we,

`ifdef BSX_RX
  // BS-X over-the-air download: descriptor (MCU->FPGA, opcode 0xdc) + drain notify, tuned
  // channel, flags, probe and fragment loads (FPGA->MCU, opcode 0xf8)
  output bs_dl_arm_out,
  output [9:0] bs_dl_chan_out,
  output [16:0] bs_dl_base_out,
  output [15:0] bs_dl_frames_out,
  output bs_dl_stage_out,
  output bs_dl_ptsel_out,        // ctl bit2: the staged fragment's prefix table is at its slot
  input [1:0] bs_dl_seq_in,
  input bs_dl_armed_in,          // the Town is tuned to the armed channel
  input [9:0] bs_dl_tuned_in,     // the channel the Town tuned stream 0 to
  input bs_ext_off_in,
  input [7:0] bs_dl_loads_in,     // fragment loads (wraps)
  input bs_dl_pend_in,            // a staged fragment waits to be loaded
  input bs_dl_slot_in,            // ring slot (base bit 16) of the loaded fragment
`ifdef BSX_DLDBG
  input [15:0] bs_dl_dbg_q_in,    // debug probe
  input [15:0] bs_dl_dbg_sf_in,
  input [7:0]  bs_dl_dbg_fl_in,
`endif
`endif

  // generic RTC
  output [55:0] rtc_data_out,
  output rtc_pgm_we,

  // S-RTC
  output srtc_reset,

  // feature enable
  output reg [15:0] featurebits_out,

  output reg region_out,
`ifdef BOOTLEG
  // chip feature word (CMD 0xef, 2 param bytes, MSB first).
  // bootleg core: chipfeat[2:0] = protection variant (see sd2snes_bootleg/bootleg.v)
  output reg [15:0] chipfeat_out = 16'h0000,
`endif
  // SNES sync/clk
  input snes_sysclk,

  // snes cmd interface
  input [7:0] snescmd_data_in,
  output reg [7:0] snescmd_data_out,
  output reg [9:0] snescmd_addr_out,
  output reg snescmd_we_out,

  // cheat configuration
  output reg [7:0] cheat_pgm_idx_out,
  output reg [31:0] cheat_pgm_data_out,
  output reg cheat_pgm_we_out,

  // MCU-driven copier (dma): the MCU writes the copier regs $2020-$2029 itself
  // (CMD 0xd4, 10 param bytes -> dma_r[0..9]) while the SNES is held in reset, then
  // polls busy (CMD 0xd5).  main.v muxes the dma reg interface on mcu_dma_active.
  output [3:0] mcu_dma_addr_out,
  output [7:0] mcu_dma_data_out,
  output reg   mcu_dma_we_out,
  output       mcu_dma_active,
  input  [1:0] DMA_BUSY,

  // SFX fetcher (autonomous menu-SFX playback from PSRAM, sfxdma.v)
  //   0xfb = play: 6 param bytes base[23:0]+len[23:0], kick on the last byte
  //   0xfc = disable (game-load gating); 0xf7 = status read {active,done}
  output reg [23:0] sfx_base_out = 0,
  output reg [23:0] sfx_len_out = 0,
  output reg        sfx_kick_out = 0,
  output reg        sfx_disable_out = 0,
  input             sfx_active,
`ifdef SFX_GAME_SLOT
  input [4:0]       sfx_late_cnt,  // 0xf7 bits 7:3
`endif
  input             sfx_done
);

initial begin
  region_out = 0;
  SD_DMA_START_MID_BLOCK = 0;
  SD_DMA_END_MID_BLOCK = 0;
end

wire [31:0] snes_sysclk_freq;

clk_test snes_clk_test (
    .clk(clk),
    .sysclk(snes_sysclk),
    .snes_sysclk_freq(snes_sysclk_freq)
);


reg [2:0] MAPPER_BUF;
reg [23:0] ADDR_OUT_BUF;
reg [10:0] DAC_ADDR_OUT_BUF;
reg [7:0] DAC_VOL_OUT_BUF;
reg [13:0] MSU_ADDR_OUT_BUF;
reg [13:0] MSU_PTR_OUT_BUF;
reg [5:0] msu_status_set_out_buf;
reg [5:0] msu_status_reset_out_buf;
reg msu_status_reset_we_buf = 0;
reg MSU_RESET_OUT_BUF;
reg [7:0] group_out_buf; initial group_out_buf = 8'hFF;
reg [7:0] index_out_buf; initial index_out_buf = 8'hFF;
reg [7:0] value_out_buf; initial value_out_buf = 8'hFF;
reg [7:0] invmask_out_buf; initial invmask_out_buf = 8'hFF;
reg [7:0] group_read_buf; initial group_read_buf = 8'hFF;
reg [7:0] index_read_buf; initial index_read_buf = 8'hFF;
reg [7:0] temp_read_buf; initial temp_read_buf = 8'hFF;

reg reg_we_buf; initial reg_we_buf = 0;

reg [7:0] bsx_regs_set_out_buf;
reg [7:0] bsx_regs_reset_out_buf;
reg bsx_regs_reset_we_buf;
`ifdef BSX_RX
// BS-X download descriptor (opcode 0xdc)
reg [7:0]  bs_dl_ctl_buf = 0;       // bit0 = arm, bit1 = stage strobe, bit2 = per-slot prefix table
reg        bs_dl_arm_buf = 0;
reg [9:0]  bs_dl_chan_buf = 0;
reg [16:0] bs_dl_base_buf = 0;
reg [15:0] bs_dl_frames_buf = 0;
reg        bs_dl_stage_buf = 0;
reg [21:0] bs_dl_rd_lat = 0;       // opcode 0xf8: {loads, slot, pend, arm, armed, tuned} sampled once per read
`endif

reg [55:0] rtc_data_out_buf;
reg rtc_pgm_we_buf;

reg srtc_reset_buf;
initial srtc_reset_buf = 0;

reg [31:0] SNES_SYSCLK_FREQ_BUF;

reg [7:0] MCU_DATA_OUT_BUF;
reg [7:0] MCU_DATA_IN_BUF;
reg [2:0] mcu_nextaddr_buf;

reg [7:0] dsp_feat_tmp;
reg [7:0] feat_tmp;

wire mcu_nextaddr;

reg DAC_STATUSr;
reg SD_DMA_STATUSr;
reg [7:0] MSU_STATUSr;
reg [1:0] bs_erase_seqr;
reg [3:0] bs_erase_blkr;
`ifdef BSX_ERASEALL
reg bs_erase_allr;
`endif
reg [1:0] DMA_BUSYr;
reg sfx_activer;
reg sfx_doner;
always @(posedge clk) begin
  DAC_STATUSr <= DAC_STATUS;
  SD_DMA_STATUSr <= SD_DMA_STATUS;
  MSU_STATUSr <= MSU_STATUS;
  bs_erase_seqr <= bs_erase_seq;
  bs_erase_blkr <= bs_erase_blk;
`ifdef BSX_ERASEALL
  bs_erase_allr <= bs_erase_all;
`endif
  DMA_BUSYr <= DMA_BUSY;
  sfx_activer <= sfx_active;
  sfx_doner <= sfx_done;
end

// MCU-driven copier register write (muxed into dma by main.v on mcu_dma_active)
reg [3:0] mcu_dma_addr_buf;
reg [7:0] mcu_dma_data_buf;
assign mcu_dma_addr_out = mcu_dma_addr_buf;
assign mcu_dma_data_out = mcu_dma_data_buf;
assign mcu_dma_active   = (cmd_data[7:0] == 8'hd4);

reg SD_DMA_PARTIALr;
assign SD_DMA_PARTIAL = SD_DMA_PARTIALr;

reg SD_DMA_ENr;
assign SD_DMA_EN = SD_DMA_ENr;

reg [1:0] SD_DMA_TGTr;
assign SD_DMA_TGT = SD_DMA_TGTr;

reg [10:0] SD_DMA_PARTIAL_STARTr;
reg [10:0] SD_DMA_PARTIAL_ENDr;
assign SD_DMA_PARTIAL_START = SD_DMA_PARTIAL_STARTr;
assign SD_DMA_PARTIAL_END = SD_DMA_PARTIAL_ENDr;

reg [7:0]  SAVERAM_BASE; initial SAVERAM_BASE = 0;
reg [23:0] SAVERAM_MASK;
reg [23:0] ROM_MASK;
/* Sufami Turbo Slot B.  Power-up 0 is the "empty slot" encoding: address.v gates the
   window on SAVERAM_MASK_B[0], and a zero ROM mask collapses onto the first byte. */
reg [23:0] ROM_MASK_B; initial ROM_MASK_B = 0;
reg [23:0] SAVERAM_MASK_B; initial SAVERAM_MASK_B = 0;

assign spi_data_out = MCU_DATA_IN_BUF;

initial begin
  ADDR_OUT_BUF = 0;
  DAC_ADDR_OUT_BUF = 0;
  MSU_ADDR_OUT_BUF = 0;
  SD_DMA_ENr = 0;
  MAPPER_BUF = 1;
  SD_DMA_PARTIALr = 0;
end

// command interpretation
always @(posedge clk) begin
  snescmd_we_out <= 1'b0;
  cheat_pgm_we_out <= 1'b0;
  mcu_dma_we_out <= 1'b0;
  dac_reset_out <= 1'b0;
  MSU_RESET_OUT_BUF <= 1'b0;
  sfx_kick_out <= 1'b0;
  sfx_disable_out <= 1'b0;

  if (cmd_ready) begin
    case (cmd_data[7:4])
      4'h3: // select mapper
        MAPPER_BUF <= cmd_data[2:0];
      4'h4: begin// SD DMA
        SD_DMA_ENr <= 1;
        SD_DMA_TGTr <= cmd_data[1:0];
        SD_DMA_PARTIALr <= cmd_data[2];
      end
      4'h8: SD_DMA_TGTr <= 2'b00;
      4'h9: SD_DMA_TGTr <= 2'b00; // cmd_data[1:0]; // not implemented
//      4'hE:
//      select memory unit
    endcase
  end else if (param_ready) begin
    casex (cmd_data[7:0])
      8'h1x:
        case (spi_byte_cnt)
          32'h2:
            ROM_MASK[23:16] <= param_data;
          32'h3:
            ROM_MASK[15:8] <= param_data;
          32'h4:
            ROM_MASK[7:0] <= param_data;
        endcase
      8'h2x:
        case (spi_byte_cnt)
          32'h2:
            if   (cmd_data[0]) SAVERAM_BASE[7:0] <= param_data;
            else               SAVERAM_MASK[23:16] <= param_data;
          32'h3:
            SAVERAM_MASK[15:8] <= param_data;
          32'h4:
            SAVERAM_MASK[7:0] <= param_data;
        endcase
      8'h4x:
        SD_DMA_ENr <= 1'b0;
      8'h6x:
        case (spi_byte_cnt)
          32'h2: begin
            SD_DMA_START_MID_BLOCK <= param_data[7];
            SD_DMA_PARTIAL_STARTr[10:9] <= param_data[1:0];
          end
          32'h3:
            SD_DMA_PARTIAL_STARTr[8:0] <= {param_data, 1'b0};
          32'h4: begin
            SD_DMA_END_MID_BLOCK <= param_data[7];
            SD_DMA_PARTIAL_ENDr[10:9] <= param_data[1:0];
          end
          32'h5:
            SD_DMA_PARTIAL_ENDr[8:0] <= {param_data, 1'b0};
        endcase
      8'h9x:
        MCU_DATA_OUT_BUF <= param_data;
      8'hd0:
        case (spi_byte_cnt)
          32'h2:
            snescmd_addr_out[7:0] <= param_data;
          32'h3:
            snescmd_addr_out[9:8] <= param_data[1:0];
        endcase
      8'hd1:
        snescmd_addr_out <= snescmd_addr_out + 1;
      8'hd2: begin
        case (spi_byte_cnt)
          32'h2:
            snescmd_we_out <= 1'b1;
          32'h3:
            snescmd_addr_out <= snescmd_addr_out + 1;
        endcase
        snescmd_data_out <= param_data;
      end
      8'hd3: begin
        case (spi_byte_cnt)
          32'h2:
            cheat_pgm_idx_out <= param_data[2:0];
          32'h3:
            cheat_pgm_data_out[31:24] <= param_data;
          32'h4:
            cheat_pgm_data_out[23:16] <= param_data;
          32'h5:
            cheat_pgm_data_out[15:8] <= param_data;
          32'h6: begin
            cheat_pgm_data_out[7:0] <= param_data;
            cheat_pgm_we_out <= 1'b1;
          end
        endcase
      end
      8'hd4: begin
        // MCU copier op: 10 param bytes (spi_byte_cnt 2..11) -> dma_r[0..9].
        // mcu_dma_active muxes these onto the copier reg port in main.v; dma_r[9]
        // (last, with opcode|trig) starts the engine.  The MCU then polls 0xd5.
        if (spi_byte_cnt >= 32'h2 && spi_byte_cnt <= 32'hb) begin
          mcu_dma_addr_buf <= spi_byte_cnt[3:0] - 4'h2;
          mcu_dma_data_buf <= param_data;
          mcu_dma_we_out   <= 1'b1;
        end
      end
      /* Sufami Turbo Slot B masks, 3 param bytes MSB first, same shape as the SPC7110
         core's 0xd7/0xd8.  Cores that do not decode them drop the bytes. */
      8'hd9:
        case (spi_byte_cnt)
          32'h2:
            ROM_MASK_B[23:16] <= param_data;
          32'h3:
            ROM_MASK_B[15:8] <= param_data;
          32'h4:
            ROM_MASK_B[7:0] <= param_data;
        endcase
      8'hda:
        case (spi_byte_cnt)
          32'h2:
            SAVERAM_MASK_B[23:16] <= param_data;
          32'h3:
            SAVERAM_MASK_B[15:8] <= param_data;
          32'h4:
            SAVERAM_MASK_B[7:0] <= param_data;
        endcase
      8'he0:
        case (spi_byte_cnt)
          32'h2: begin
            msu_status_set_out_buf <= param_data[5:0];
          end
          32'h3: begin
            msu_status_reset_out_buf <= param_data[5:0];
            msu_status_reset_we_buf <= 1'b1;
          end
          32'h4:
            msu_status_reset_we_buf <= 1'b0;
        endcase
      8'he1: // pause DAC
        dac_play_out <= 1'b0;
      8'he2: // resume DAC
        dac_play_out <= 1'b1;
      8'he3: // reset DAC (set DAC playback address = 0)
        case (spi_byte_cnt)
          32'h2:
            dac_ptr_out[8] <= param_data[0];
          32'h3: begin
            dac_ptr_out[7:0] <= param_data;
            dac_reset_out <= 1'b1; // reset by default value, see above
          end
        endcase
      8'he4: // reset MSU read buffer pointer
        case (spi_byte_cnt)
          32'h2: begin
            MSU_PTR_OUT_BUF[13:8] <= param_data[5:0];
            MSU_PTR_OUT_BUF[7:0] <= 8'h0;
          end
          32'h3: begin
            MSU_PTR_OUT_BUF[7:0] <= param_data;
            MSU_RESET_OUT_BUF <= 1'b1;
          end
        endcase
      8'he5:
        case (spi_byte_cnt)
          32'h2:
            rtc_data_out_buf[55:48] <= param_data;
          32'h3:
            rtc_data_out_buf[47:40] <= param_data;
          32'h4:
            rtc_data_out_buf[39:32] <= param_data;
          32'h5:
            rtc_data_out_buf[31:24] <= param_data;
          32'h6:
            rtc_data_out_buf[23:16] <= param_data;
          32'h7:
            rtc_data_out_buf[15:8] <= param_data;
          32'h8: begin
            rtc_data_out_buf[7:0] <= param_data;
            rtc_pgm_we_buf <= 1'b1;
          end
          32'h9:
            rtc_pgm_we_buf <= 1'b0;
        endcase
      8'he6:
        case (spi_byte_cnt)
          32'h2: begin
            bsx_regs_set_out_buf <= param_data[7:0];
          end
          32'h3: begin
            bsx_regs_reset_out_buf <= param_data[7:0];
            bsx_regs_reset_we_buf <= 1'b1;
          end
          32'h4:
            bsx_regs_reset_we_buf <= 1'b0;
        endcase
`ifdef BSX_RX
      8'hdc:   // BS-X download descriptor (base/frames set before the stage strobe)
        case (spi_byte_cnt)
          32'h2: bs_dl_ctl_buf        <= param_data;         // bit0=arm, bit1=stage, bit2=per-slot prefix table
          32'h3: bs_dl_chan_buf[7:0]  <= param_data;
          32'h4: bs_dl_chan_buf[9:8]  <= param_data[1:0];
          32'h5: bs_dl_base_buf[7:0]  <= param_data;
          32'h6: bs_dl_base_buf[15:8] <= param_data;
          32'h7: bs_dl_base_buf[16]    <= param_data[0];
          32'h8: bs_dl_frames_buf[7:0] <= param_data;        // 22-byte frames (16-bit: 32KB DG = 1490)
          32'h9: bs_dl_frames_buf[15:8]<= param_data;
          32'ha: begin
            bs_dl_arm_buf   <= bs_dl_ctl_buf[0];
            bs_dl_stage_buf <= bs_dl_ctl_buf[1];             // pulse (rising) when staging
          end
          32'hb: bs_dl_stage_buf <= 1'b0;                    // clear the strobe
        endcase
`endif
      8'he7:
        case (spi_byte_cnt)
          32'h2: begin
            srtc_reset_buf <= 1'b1;
          end
          32'h3: begin
            srtc_reset_buf <= 1'b0;
          end
        endcase
      8'hec:
        begin // set DAC properties
          dac_vol_select_out <= param_data[2:0];
          dac_palmode_out <= param_data[7];
        end
      8'hed:
        case (spi_byte_cnt)
          32'h2: feat_tmp <= param_data;
          32'h3: featurebits_out <= {feat_tmp, param_data};
        endcase
      8'hee:
        region_out <= param_data[0];
`ifdef BOOTLEG
      8'hef:
        case (spi_byte_cnt)
          32'h2: dsp_feat_tmp <= param_data;
          32'h3: chipfeat_out <= {dsp_feat_tmp, param_data};
        endcase
`endif
      8'hfa: // handles all group, index, value, invmask writes.  unit is responsible for decoding group for match
        case (spi_byte_cnt)
          32'h2: begin
            group_out_buf <= param_data;
          end
          32'h3: begin
            index_out_buf <= param_data;
          end
          32'h4: begin
            value_out_buf <= param_data;
          end
          32'h5: begin
            invmask_out_buf <= param_data;
            reg_we_buf <= 1;
          end
          32'h6: begin
            reg_we_buf <= 0;
            group_out_buf <= 8'hFF;
            index_out_buf <= 8'hFF;
            value_out_buf <= 8'hFF;
            invmask_out_buf <= 8'hFF;
          end
        endcase
      8'hfb: // SFX play: PSRAM base[23:0] + body len[23:0]; kick on the last byte
        case (spi_byte_cnt)
          32'h2: sfx_base_out[23:16] <= param_data;
          32'h3: sfx_base_out[15:8]  <= param_data;
          32'h4: sfx_base_out[7:0]   <= param_data;
          32'h5: sfx_len_out[23:16]  <= param_data;
          32'h6: sfx_len_out[15:8]   <= param_data;
          32'h7: begin
            sfx_len_out[7:0] <= param_data;
            sfx_kick_out <= 1'b1;   // base/len fully latched this edge -> start
          end
        endcase
      8'hfc: // SFX disable (abort + release DAC port; game-load gating)
        sfx_disable_out <= 1'b1;
    endcase
  end
end

always @(posedge clk) begin
  if(param_ready && cmd_data[7:4] == 4'h0)  begin
    case (cmd_data[1:0])
      2'b01: begin
        case (spi_byte_cnt)
          32'h2: begin
            DAC_ADDR_OUT_BUF[10:8] <= param_data[2:0];
            DAC_ADDR_OUT_BUF[7:0] <= 8'b0;
          end
          32'h3:
            DAC_ADDR_OUT_BUF[7:0] <= param_data;
        endcase
      end
      2'b10: begin
        case (spi_byte_cnt)
          32'h2: begin
            MSU_ADDR_OUT_BUF[13:8] <= param_data[5:0];
            MSU_ADDR_OUT_BUF[7:0] <= 8'b0;
          end
          32'h3:
            MSU_ADDR_OUT_BUF[7:0] <= param_data;
        endcase
      end
      default:
        case (spi_byte_cnt)
          32'h2: begin
            ADDR_OUT_BUF[23:16] <= param_data;
            ADDR_OUT_BUF[15:0] <= 16'b0;
          end
          32'h3:
            ADDR_OUT_BUF[15:8] <= param_data;
          32'h4:
            ADDR_OUT_BUF[7:0] <= param_data;
        endcase
    endcase
  end else if (SD_DMA_NEXTADDR | (mcu_nextaddr & (cmd_data[7:5] == 3'h4)
                               && (cmd_data[3])
                               && (spi_byte_cnt >= (32'h1+cmd_data[4])))
  ) begin
    case (SD_DMA_TGTr)
      2'b00: ADDR_OUT_BUF <= ADDR_OUT_BUF + 1;
      2'b01: DAC_ADDR_OUT_BUF <= DAC_ADDR_OUT_BUF + 1;
      2'b10: MSU_ADDR_OUT_BUF <= MSU_ADDR_OUT_BUF + 1;
    endcase
  end
end

// value fetch during last SPI bit
always @(posedge clk) begin
  if (cmd_data[7:4] == 4'h8 && mcu_nextaddr)
    MCU_DATA_IN_BUF <= mcu_data_in;
  else if (cmd_ready | param_ready /* bit_cnt == 7 */) begin
    if (cmd_data[7:4] == 4'hA)
      MCU_DATA_IN_BUF <= snescmd_data_in;
    if (cmd_data[7:0] == 8'hF0)
      MCU_DATA_IN_BUF <= 8'hA5;
    else if (cmd_data[7:0] == 8'hF1)
      case (spi_byte_cnt[0])
        1'b1: // buffer status (1st byte): bits4-3 = erase seq, bits2-0 = block[2:0]
          MCU_DATA_IN_BUF <= {SD_DMA_STATUSr, DAC_STATUSr, MSU_STATUSr[7], bs_erase_seqr, bs_erase_blkr[2:0]};
        1'b0: // control status (2nd byte): bit7 = erase block[3]
          MCU_DATA_IN_BUF <= {bs_erase_blkr[3], MSU_STATUSr[6:0]};
      endcase
    else if (cmd_data[7:0] == 8'hF2)
      case (spi_byte_cnt)
        32'h1:
          MCU_DATA_IN_BUF <= msu_addressrq[31:24];
        32'h2:
          MCU_DATA_IN_BUF <= msu_addressrq[23:16];
        32'h3:
          MCU_DATA_IN_BUF <= msu_addressrq[15:8];
        32'h4:
          MCU_DATA_IN_BUF <= msu_addressrq[7:0];
      endcase
    else if (cmd_data[7:0] == 8'hF3)
      case (spi_byte_cnt)
        32'h1:
          MCU_DATA_IN_BUF <= msu_trackrq[15:8];
        32'h2:
          MCU_DATA_IN_BUF <= msu_trackrq[7:0];
      endcase
    else if (cmd_data[7:0] == 8'hF4)
      MCU_DATA_IN_BUF <= msu_volumerq;
`ifdef BSX_ERASEALL
    else if (cmd_data[7:0] == 8'hDD)
      case (spi_byte_cnt[0])
        1'b1: // signature: a core without this opcode leaves the 0xF0 echo (0xA5)
          MCU_DATA_IN_BUF <= 8'hB5;
        1'b0: // bit2 = the last erase was a chip erase, bits1-0 = erase seq (as in 0xF1)
          MCU_DATA_IN_BUF <= {5'b0, bs_erase_allr, bs_erase_seqr};
      endcase
`endif
`ifdef BSX_RX
    else if (cmd_data[7:0] == 8'hf8)
      case (spi_byte_cnt)                          // BS-X download drain notify + debug probe
        32'h1: begin                                // byte1: drain seq
          MCU_DATA_IN_BUF <= {6'b0, bs_dl_seq_in};
          bs_dl_rd_lat <= {bs_dl_loads_in, bs_dl_slot_in, bs_dl_pend_in,
                           bs_dl_arm_buf, bs_dl_armed_in, bs_dl_tuned_in};  // one coherent sample
        end
        32'h2: MCU_DATA_IN_BUF <= bs_dl_rd_lat[7:0];             // byte2: tuned channel lo
        32'h3: MCU_DATA_IN_BUF <= {bs_ext_off_in, 5'b0, bs_dl_rd_lat[9:8]};     // byte3: tuned channel hi
        // byte4: bit0 tuned to the armed channel, bit1 armed, bit2 a fragment is staged and
        // not yet loaded, bit3 the ring slot of the loaded fragment, bit7 = byte10 is the load
        // counter (an older core answers bits 7-2 as zero and byte10 as zero)
        32'h4: MCU_DATA_IN_BUF <= {1'b1, 3'b0, bs_dl_rd_lat[13:10]};
`ifdef BSX_DLDBG
        32'h5: MCU_DATA_IN_BUF <= bs_dl_dbg_q_in[7:0];
        32'h6: MCU_DATA_IN_BUF <= bs_dl_dbg_q_in[15:8];
        32'h7: MCU_DATA_IN_BUF <= bs_dl_dbg_sf_in[7:0];
        32'h8: MCU_DATA_IN_BUF <= bs_dl_dbg_sf_in[15:8];
        32'h9: MCU_DATA_IN_BUF <= bs_dl_dbg_fl_in;
`endif
        32'ha: MCU_DATA_IN_BUF <= bs_dl_rd_lat[21:14];           // byte10: fragment loads
        default: MCU_DATA_IN_BUF <= 8'h00;           // bytes 5-9 without the probe
      endcase
`endif
    else if (cmd_data[7:0] == 8'hFE)
      case (spi_byte_cnt)
        32'h1:
          SNES_SYSCLK_FREQ_BUF <= snes_sysclk_freq;
        32'h2:
          MCU_DATA_IN_BUF <= SNES_SYSCLK_FREQ_BUF[31:24];
        32'h3:
          MCU_DATA_IN_BUF <= SNES_SYSCLK_FREQ_BUF[23:16];
        32'h4:
          MCU_DATA_IN_BUF <= SNES_SYSCLK_FREQ_BUF[15:8];
        32'h5:
          MCU_DATA_IN_BUF <= SNES_SYSCLK_FREQ_BUF[7:0];
      endcase
    else if (cmd_data[7:0] == 8'hFF)
      MCU_DATA_IN_BUF <= param_data;
    else if (cmd_data[7:0] == 8'hD1)
      MCU_DATA_IN_BUF <= snescmd_data_in;
    else if (cmd_data[7:0] == 8'hd5)   // MCU copier busy poll: bit0 = copier running
      MCU_DATA_IN_BUF <= {6'b0, DMA_BUSYr};
    else if (cmd_data[7:0] == 8'hf7)   // SFX fetcher status: bit1 = active, bit0 = done
`ifdef BSX_MK2
      MCU_DATA_IN_BUF <= {sfx_late_cnt, 1'b1, sfx_activer, sfx_doner};   // bits 7:3: late refills (wraps); bit2: mono
`elsif BOOTLEG
      MCU_DATA_IN_BUF <= {6'b0, sfx_activer, sfx_doner};
`elsif BASE_EXT
      MCU_DATA_IN_BUF <= {6'b0, sfx_activer, sfx_doner};
`elsif SFX_GAME_SLOT
      MCU_DATA_IN_BUF <= {sfx_late_cnt, 1'b1, sfx_activer, sfx_doner};   // bits 7:3: late refills (wraps); bit2: mono
`else
      MCU_DATA_IN_BUF <= {5'b0, 1'b1, sfx_activer, sfx_doner};   // bit2: plays mono bodies (sfxdma.v)
`endif
    else if (cmd_data[7:0] == 8'hF9)
      case (spi_byte_cnt)
        32'h2: begin
          group_read_buf <= param_data;
        end
        32'h3: begin
          index_read_buf <= param_data;
        end
        32'h4: begin
          //if (group_read_buf == 8'h01) MCU_DATA_IN_BUF <= trc_config_data_in;
          //else
            MCU_DATA_IN_BUF <= 0;
        end
      endcase
    else if (cmd_data[7:0] == 8'hF0)
      MCU_DATA_IN_BUF <= 8'hA5;
  end
end

// nextaddr pulse generation
always @(posedge clk) begin
  mcu_nextaddr_buf <= {mcu_nextaddr_buf[1:0], mcu_rq_rdy};
end

always @(posedge clk) begin
  mcu_rrq <= 1'b0;
  if((param_ready | cmd_ready) && cmd_data[7:4] == 4'h8) begin
    mcu_rrq <= 1'b1;
  end
end

always @(posedge clk) begin
  mcu_wrq <= 1'b0;
  if(param_ready && cmd_data[7:4] == 4'h9) begin
    mcu_wrq <= 1'b1;
  end
end

// trigger for nextaddr
assign mcu_nextaddr = mcu_nextaddr_buf == 2'b01;

assign mcu_write = SD_DMA_STATUS
                   ?(SD_DMA_TGTr == 2'b00
                     ? SD_DMA_SRAM_WE
                     : 1'b1
                    )
                   : 1'b1;

assign addr_out = ADDR_OUT_BUF;
assign dac_addr_out = DAC_ADDR_OUT_BUF;
assign msu_addr_out = MSU_ADDR_OUT_BUF;
assign msu_status_reset_we = msu_status_reset_we_buf;
assign msu_status_reset_out = msu_status_reset_out_buf;
assign msu_status_set_out = msu_status_set_out_buf;
assign msu_reset_out = MSU_RESET_OUT_BUF;
assign msu_ptr_out = MSU_PTR_OUT_BUF;

assign bsx_regs_reset_we = bsx_regs_reset_we_buf;
assign bsx_regs_reset_out = bsx_regs_reset_out_buf;
assign bsx_regs_set_out = bsx_regs_set_out_buf;
`ifdef BSX_RX
assign bs_dl_arm_out    = bs_dl_arm_buf;
assign bs_dl_chan_out   = bs_dl_chan_buf;
assign bs_dl_base_out   = bs_dl_base_buf;
assign bs_dl_frames_out = bs_dl_frames_buf;
assign bs_dl_stage_out  = bs_dl_stage_buf;
assign bs_dl_ptsel_out  = bs_dl_ctl_buf[2];   // held through the stage strobe, like base/frames
`endif

assign rtc_data_out = rtc_data_out_buf;
assign rtc_pgm_we = rtc_pgm_we_buf;

assign srtc_reset = srtc_reset_buf;

assign mcu_data_out = SD_DMA_STATUS ? SD_DMA_SRAM_DATA : MCU_DATA_OUT_BUF;
assign mcu_mapper = MAPPER_BUF;
assign rom_mask_out = ROM_MASK;
assign rom_mask_b_out = ROM_MASK_B;
assign saveram_mask_b_out = SAVERAM_MASK_B;
assign saveram_mask_out = SAVERAM_MASK;
assign saveram_base_out = SAVERAM_BASE;

assign reg_group_out = group_out_buf;
assign reg_index_out = index_out_buf;
assign reg_value_out = value_out_buf;
assign reg_invmask_out = invmask_out_buf;
assign reg_we_out = reg_we_buf;
assign reg_read_out = index_read_buf;

assign DBG_mcu_nextaddr = mcu_nextaddr;
endmodule
