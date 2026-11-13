`timescale 1 ns / 1 ns
//////////////////////////////////////////////////////////////////////////////////
// Company: Rehkopf
// Engineer: Rehkopf
//
// Create Date:    01:13:46 05/09/2009
// Design Name:
// Module Name:    address
// Project Name:
// Target Devices:
// Tool versions:
// Description: Address logic w/ SaveRAM masking
//
// Dependencies:
//
// Revision:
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
module address(
  input CLK,
  input [15:0] featurebits, // peripheral enable/disable
  input [2:0] MAPPER,       // MCU detected mapper
  input [23:0] SNES_ADDR_early,   // requested address from SNES
  input SNES_WRITE_early,
  input [7:0] SNES_PA,      // peripheral address from SNES
  input SNES_ROMSEL,        // ROMSEL from SNES
  output [23:0] ROM_ADDR,   // Address to request from SRAM0
  output ROM_HIT,           // enable SRAM0
  output IS_SAVERAM,        // address/CS mapped as SRAM?
  output IS_ROM,            // address mapped as ROM?
  output IS_WRITABLE,       // address somehow mapped as writable area?
  output IS_PATCH,          // linear address map (C0-FF, Ex/Fx)
  input [7:0] SAVERAM_BASE,
  input [23:0] SAVERAM_MASK,
  input [23:0] ROM_MASK,
  /* Sufami Turbo: Slot B is a separate minicart with its own sizes, hence its own masks. */
  input [23:0] ROM_MASK_B,
  input [23:0] SAVERAM_MASK_B,
  input  map_unlock,
  input  map_Ex_rd_unlock,
  input  map_Ex_wr_unlock,
  input  map_Fx_rd_unlock,
  input  map_Fx_wr_unlock,
  input  snescmd_unlock,
  output msu_enable,
  output dma_enable,
  output srtc_enable,
  output use_bsx,
  output bsx_tristate,
  input [14:0] bsx_regs,
  output r213f_enable,
  output r2100_hit,
  output snescmd_enable,
  output nmicmd_enable,
  output return_vector_enable,
  output branch1_enable,
  output branch2_enable,
  output branch3_enable,
  output exe_enable,
  output map_enable,
  input [8:0] bs_page_offset,
  input [9:0] bs_page,
`ifdef BSX_RX
  input bs_page_enable,
  // armed $218B/$218C reads: decode only, served from prefetch regs (not ROM_HIT)
  input bs_dl_armed_in,          // bsx: download armed on the tuned channel
  output bs_dl_data_early_hit,   // armed $218C read this cycle (serve DL_DATA_BYTEr)
  output bs_dl_pfx_early_hit     // armed $218B read this cycle (serve DL_PFX_BYTEr)
`else
  input bs_page_enable
`endif
);

/* feature bits. see src/fpga_spi.c for mapping */
parameter [3:0]
  FEAT_SRTC = 2,
  FEAT_MSU1 = 3,
  FEAT_213F = 4,
  FEAT_SNESUNLOCK = 5,
  FEAT_2100 = 6,
  FEAT_DMA1 = 11,
  FEAT_BSSLOT = 14,
  FEAT_BSLOROM = 15
;

integer i;
`ifdef BOOTLEG
// The bootleg variant decodes LoROM only: every bootleg is plain LoROM (src/bootleg.c sets
// mapper_id = 1 for each of them, and fpga_bootleg is never loaded for anything else -- the
// menu always goes back to fpga_base), so the other branches of the mapper muxes and the
// BS-X base cart logic (use_bsx -> bsx.v) fold away: ~700 FFs and ~1000 LUTs less, and with
// them the mk2 fit meets timing (the bootleg core with the full mapper set missed by 0.01 ns).
wire [7:0] MAPPER_DEC = 8'b0000_0010;
`else
reg [7:0] MAPPER_DEC; always @(posedge CLK) for (i = 0; i < 8; i = i + 1) MAPPER_DEC[i] <= (MAPPER == i);
`endif
reg [23:0] SNES_ADDR; always @(posedge CLK) SNES_ADDR <= SNES_ADDR_early;

// BS Memory Pack: 8M pack at PSRAM 0x900000 (FEAT_BSSLOT)
`ifdef MK2
 `ifndef BASE_EXT
  `define BASE_LEAN
 `endif
`endif
// The bootleg variant (sd2snes_bootleg, BOOTLEG macro) is lean on BOTH boards: every bootleg
// is plain LoROM (src/bootleg.c forces mapper 1 and clears FEAT_BSLOROM, and the pack slot is
// never armed for a cart that has an fpga_conf), so it needs none of the extensions below.
`ifdef BOOTLEG
 `ifndef BASE_LEAN
  `define BASE_LEAN
 `endif
`endif
// Cartridge-specific decoder extensions: the BS Memory Pack slot and the BS-LoROM boot
// remap, the Gamars window (mapper 4) and the Sufami Turbo map (mapper 5). All of them sit
// in the SNES-address-to-ROM-address mux, the path every access takes, and with them in
// the Spartan-3 fit cannot meet the CLK2 period. So the mk2 base core is built without
// them (it then closes timing) and the mk2 variant sd2snes_basex -- this same source with
// BASE_EXT defined -- carries them; the firmware loads that one for the carts that need
// it. The mk2 BS-X variant (sd2snes_bsx, BSX_MK2) is lean as well: no BS-X cart uses them.
// The mk3 core has all of them.
// The mk2 BS-X variant also leaves out the S-RTC: no BS-X cart has one.
`ifndef BSX_LEAN
 `ifdef MK2
  `ifdef BSX_MK2
   `ifndef BASE_EXT
    `define BSX_LEAN
   `endif
  `endif
 `endif
`endif
`ifdef BASE_LEAN
wire BS_SLOT = 1'b0;
wire BSLOROM = 1'b0;
wire MAP_GAMARS = 1'b0;
wire MAP_SUFAMI = 1'b0;
`else
wire BS_SLOT = featurebits[FEAT_BSSLOT];
wire BSLOROM = featurebits[FEAT_BSLOROM];
wire MAP_GAMARS = MAPPER_DEC[3'b100];
wire MAP_SUFAMI = MAPPER_DEC[3'b101];
`endif
wire [19:0] LOROM_OFF = {SNES_ADDR[20:16], SNES_ADDR[14:0]};
wire BS_PACK_HIT    = BS_SLOT & (SNES_ADDR[23:21] == 3'b110); // LoROM pack $C0-$DF
wire BS_PACK_HIT_HI = BS_SLOT & (SNES_ADDR[23:20] == 4'he);   // HiROM pack $E0-$EF

// BS-LOROM (Derby): $80-$9F map to the upper 1MB (file $200000+), not $00-$1F
wire BSLOROM_HI = BSLOROM & (SNES_ADDR[23:21] == 3'b100); // $80-$9F only
wire [23:0] BSLOROM_ADDR = 24'h200000 + {4'b0, LOROM_OFF};

wire [23:0] SRAM_SNES_ADDR;
wire [23:0] SAVERAM_ADDR = {4'hE,1'b0,SAVERAM_BASE,11'h0};

/* currently supported mappers:
   Index     Mapper
      000      HiROM
      001      LoROM
      010      ExHiROM (48-64Mbit)
      011      BS-X
      100      Gamars Puzzle / Gamars Super DISK
      101      Sufami Turbo (Bandai BANDAI-PT-923)
      110      brainfuck interleaved 96MBit Star Ocean =)
      111      menu (ROM in upper SRAM)
*/

/* Sufami Turbo cartridge map, per the ares board database (board BANDAI-PT-923,
   ISC-licensed) cross-checked against fullsnes:

     BIOS        $00-$1f,$80-$9f : 8000-ffff   (256 KB, mirrors)
     Slot A ROM  $20-$3f,$a0-$bf : 8000-ffff
     Slot B ROM  $40-$5f,$c0-$df : 0000-ffff   (LoROM halves)
     Slot A RAM  $60-$6f,$e0-$ef : 0000-ffff
     Slot B RAM  $70-$7d,$f0-$ff : 0000-ffff

   SNES_ADDR[22:21] picks the quadrant (00 BIOS / 01 A ROM / 10 B ROM / 11 RAM)
   and, inside the RAM quadrant, SNES_ADDR[20] picks slot A (0) from slot B (1).
   The RAM windows cover the WHOLE bank -- there is deliberately no A15 guard,
   because the ST BIOS dispatches into SaveRAM below $8000.

   PSRAM layout: BIOS at 0, Slot A ROM at $100000, Slot B ROM at $700000, and the two
   SaveRAMs 512 KB apart so neither slot can alias onto the other.  SAVERAM_ADDR has
   bit 19 hardwired to 0 ({4'hE,1'b0,...}), so the Slot B base is a plain OR -- cheaper
   than a second adder on the Spartan-3. */
wire [23:0] ST_SAVERAM_B = SAVERAM_ADDR | 24'h080000;

/* HiROM:   SRAM @ Bank 0x30-0x3f, 0xb0-0xbf
            Offset 6000-7fff */

assign IS_ROM = ~SNES_ROMSEL;

// Calculate pre IS_SAVERAM to relax timing.  Uses
// early SNES_ADDR from main.
assign IS_SAVERAM_pre = (~map_unlock & SAVERAM_MASK[0])
                    &((MAPPER_DEC[3'b000]
                        || MAPPER_DEC[3'b010]
                        || MAPPER_DEC[3'b110])
                      ? (!SNES_ADDR_early[22]
                         & SNES_ADDR_early[21]
                         & &SNES_ADDR_early[14:13]
                         & !SNES_ADDR_early[15]
                        )
/*  LoROM:   SRAM @ Bank 0x70-0x7d, 0xf0-0xff
 *  Offset 0000-7fff for ROM >= 32 MBit, otherwise 0000-ffff */
                      :(MAPPER_DEC[3'b001])
                      ? (&SNES_ADDR_early[22:20]
                         & (~SNES_ROMSEL)
                         & (~SNES_ADDR_early[15] | ~ROM_MASK[21])
                        )

/*  Gamars Puzzle:
 *  special writable RAM at $31:6000-$61ff and $41:6000-$61ff.
 *  Both windows alias the same backing SaveRAM. */
                      :(MAP_GAMARS)
                      ? ((SNES_ADDR_early[23:16] == 8'h31)
                        && (SNES_ADDR_early[15:9] == 7'b0110000)
                        )

/*  BS-X: SRAM @ Bank 0x10-0x17 Offset 5000-5fff */
                      :(MAPPER_DEC[3'b011])
                      ? ((SNES_ADDR_early[23:19] == 5'b00010)
                         & (SNES_ADDR_early[15:12] == 4'b0101)
                        )
/*  Sufami Turbo: Slot A SRAM @ 0x60-0x6f (+ 0xe0-0xef), Slot B @ 0x70-0x7d (+ 0xf0-0xff),
 *  whole banks.  The outer SAVERAM_MASK[0] gate covers Slot A (always mapped); Slot B
 *  gets its own so an EMPTY slot is open bus instead of aliasing to offset 0. */
                      :(MAP_SUFAMI)
                      ? ((SNES_ADDR_early[22:21] == 2'b11)
                         & (~SNES_ROMSEL)
                         & (~SNES_ADDR_early[20] | SAVERAM_MASK_B[0])
                        )
/*  Menu mapper: 8Mbit "SRAM" @ Bank 0xf0-0xff (entire banks!) */
                      :(MAPPER_DEC[3'b111])
                      ? (&SNES_ADDR_early[23:20])
                      : 1'b0);

reg IS_SAVERAM_r; always @(posedge CLK) IS_SAVERAM_r <= IS_SAVERAM_pre;
assign IS_SAVERAM = IS_SAVERAM_r;

// give the patch free reign over $F0-$FF banks
// map_unlock: F0-FF
// map_Ex: E0-EF
// map_Fx: F0-FF
// snescmd_unlock: C0-FF
assign IS_PATCH = ( (map_unlock 
                     | (map_Fx_rd_unlock & SNES_WRITE_early)
                     | (map_Fx_wr_unlock & ~SNES_WRITE_early)
                    ) & (&SNES_ADDR[23:20])
                  )
                | ( ((map_Ex_rd_unlock & SNES_WRITE_early)
                    |(map_Ex_wr_unlock & ~SNES_WRITE_early)
                    ) & ({SNES_ADDR[23:20]} == 4'hE)
                  )
                | (snescmd_unlock & &SNES_ADDR[23:22]); // full access to C0-FF

/* BS-X has 4 MBits of extra RAM that can be mapped to various places */
// LoROM: A23 = r03/r04  A22 = r06  A21 = r05  A20 = 0    A19 = d/c
// HiROM: A23 = r03/r04  A22 = d/c  A21 = r06  A20 = r05  A19 = 0

wire [2:0] BSX_PSRAM_BANK = {bsx_regs[6], bsx_regs[5], 1'b0};
wire [2:0] SNES_PSRAM_BANK = bsx_regs[2] ? SNES_ADDR[21:19] : SNES_ADDR[22:20];
wire BSX_PSRAM_LOHI = (bsx_regs[3] & ~SNES_ADDR[23]) | (bsx_regs[4] & SNES_ADDR[23]);
reg BSX_IS_PSRAMr;
wire BSX_IS_PSRAM = BSX_IS_PSRAMr;
always @(posedge CLK) begin
  BSX_IS_PSRAMr <= BSX_PSRAM_LOHI
                     & (( IS_ROM & (SNES_PSRAM_BANK == BSX_PSRAM_BANK)
                         &(SNES_ADDR[15] | bsx_regs[2])
                         &(~(SNES_ADDR[19] & bsx_regs[2])))
                       | (bsx_regs[2]
                          ? (SNES_ADDR[22:21] == 2'b01 & SNES_ADDR[15:13] == 3'b011)
                          : (~SNES_ROMSEL & &SNES_ADDR[22:20] & ~SNES_ADDR[15]))
                       );
end

wire BSX_IS_CARTROM = ((bsx_regs[7] & (SNES_ADDR[23:22] == 2'b00))
                      |(bsx_regs[8] & (SNES_ADDR[23:22] == 2'b10)))
                      & SNES_ADDR[15];

wire BSX_HOLE_LOHI = (bsx_regs[9] & ~SNES_ADDR[23]) | (bsx_regs[10] & SNES_ADDR[23]);

wire BSX_IS_HOLE = BSX_HOLE_LOHI
                   & (bsx_regs[2] ? (SNES_ADDR[21:20] == {bsx_regs[11], 1'b0})
                                  : (SNES_ADDR[22:21] == {bsx_regs[11], 1'b0}));

assign bsx_tristate = (MAPPER_DEC[3'b011]) & ~BSX_IS_CARTROM & ~BSX_IS_PSRAM & BSX_IS_HOLE;

assign IS_WRITABLE = IS_SAVERAM
                     |IS_PATCH // allow writing of the patch region
                     |((MAPPER_DEC[3'b011]) & BSX_IS_PSRAM);

wire [23:0] BSX_ADDR = bsx_regs[2] ? {1'b0, SNES_ADDR[22:0]}
                                   : {2'b00, SNES_ADDR[22:16], SNES_ADDR[14:0]};

`ifdef BSX_RX
wire bs_stream_early = bs_dl_armed_in
                     & ~SNES_ADDR[22]
                     & (SNES_ADDR[15:8] == 8'h21)
                     & (SNES_ADDR[7:0] >= 8'h88) & (SNES_ADDR[7:0] <= 8'h9f);
wire bs_dl_data_early = bs_stream_early & (SNES_ADDR[4:0] == 5'h0c);
wire bs_dl_pfx_early  = bs_stream_early & (SNES_ADDR[4:0] == 5'h0b);
assign bs_dl_data_early_hit = bs_dl_data_early;
assign bs_dl_pfx_early_hit  = bs_dl_pfx_early;
`endif

assign SRAM_SNES_ADDR = IS_PATCH
                        ? SNES_ADDR
                        : ((MAPPER_DEC[3'b000])
                          ?(IS_SAVERAM
                            ? SAVERAM_ADDR + ({SNES_ADDR[20:16], SNES_ADDR[12:0]}
                                            & SAVERAM_MASK)
                            : BS_PACK_HIT_HI                        /* HiROM pack: $En:0000 -> bank*$10000 */
                            ? (24'h900000 + {4'h0, SNES_ADDR[19:0]})
                            : ({1'b0, SNES_ADDR[22:0]} & ROM_MASK))

                          :(MAPPER_DEC[3'b001])
                          ?(IS_SAVERAM
                            ? SAVERAM_ADDR + ({SNES_ADDR[20:16], SNES_ADDR[14:0]}
                                            & SAVERAM_MASK)
                            : BS_PACK_HIT                          /* LoROM pack: $Cn:8000 -> bank*$8000 */
                            ? (24'h900000 + {4'h0, LOROM_OFF})
                            : BSLOROM_HI
                            ? (BSLOROM_ADDR & ROM_MASK)
                            : ({1'b0, ~SNES_ADDR[23], SNES_ADDR[22:16], SNES_ADDR[14:0]}
                               & ROM_MASK))

                            /* Gamars Puzzle.
                            *
                            * ROM mapping is otherwise ordinary LoROM.
                            *
                            * $31:6000-$61ff
                            * $41:6000-$61ff
                            *
                            * both map to the same SaveRAM offsets $000-$1ff.
                            */
                          :(MAP_GAMARS)
                          ?(IS_SAVERAM
                            ? SAVERAM_ADDR
                               + ({15'b0, SNES_ADDR[8:0]} & SAVERAM_MASK)
                            : ({1'b0,
                                ~SNES_ADDR[23],
                                SNES_ADDR[22:16],
                                SNES_ADDR[14:0]}
                               & ROM_MASK))

                          :(MAPPER_DEC[3'b010])
                          ?(IS_SAVERAM
                            ? SAVERAM_ADDR + ({SNES_ADDR[20:16], SNES_ADDR[12:0]}
                                            & SAVERAM_MASK)
                            : ({1'b0, !SNES_ADDR[23], SNES_ADDR[21:0]}
                               & ROM_MASK))
                          :(MAPPER_DEC[3'b011])
                          ?(  IS_SAVERAM
                              ? SAVERAM_ADDR + {SNES_ADDR[18:16], SNES_ADDR[11:0]}
                              : BSX_IS_CARTROM
                              ? (24'h800000 + ({SNES_ADDR[22:16], SNES_ADDR[14:0]} & 24'h0fffff))
                              : BSX_IS_PSRAM
`ifdef BSX_RX
                              /* the base unit's own 512 KB PSRAM, apart from the pack copy at
                                 0x400000 (two chips on the real hardware: a dest-1 download, or
                                 the Town's cache, written here must not show up in the pack) */
                              ? (24'h500000 + (BSX_ADDR & 24'h07FFFF))
`else
                              ? (24'h400000 + (BSX_ADDR & 24'h07FFFF))
`endif
                              : bs_page_enable
                              ? (24'h900000 + {bs_page,bs_page_offset})
`ifdef BSX_RX
                              /* all pack views resolve to the one writable 0x400000 copy
                                 (the base-unit pack the Town saves a download into) */
                              : (24'h400000 + (BSX_ADDR & 24'h0fffff))
`else
                              : (BSX_ADDR & 24'h0fffff)
`endif
                           )
                           :(MAP_SUFAMI)  /* Sufami Turbo */
                           ?(IS_SAVERAM
                             ? (SNES_ADDR[20]
                                ? (ST_SAVERAM_B + ({SNES_ADDR[19:16], SNES_ADDR[15:0]}
                                                 & SAVERAM_MASK_B))
                                : (SAVERAM_ADDR + ({SNES_ADDR[19:16], SNES_ADDR[15:0]}
                                                 & SAVERAM_MASK)))
                             : (SNES_ADDR[22:21] == 2'b00)   /* ST BIOS, 256 KB */
                             ? ({4'b0, SNES_ADDR[20:16], SNES_ADDR[14:0]} & 24'h03ffff)
                             : (SNES_ADDR[22:21] == 2'b01)   /* Slot A ROM */
                             ? (24'h100000 | ({4'b0, SNES_ADDR[20:16], SNES_ADDR[14:0]}
                                            & ROM_MASK))
                             : (24'h700000 | ({4'b0, SNES_ADDR[20:16], SNES_ADDR[14:0]}
                                            & ROM_MASK_B))  /* Slot B ROM; mask 0 = empty slot */
                            )
                           :(MAPPER_DEC[3'b110])
                           ?(IS_SAVERAM
                             ? SAVERAM_ADDR + ((SNES_ADDR[14:0] - 15'h6000)
                                             & SAVERAM_MASK)
                             :(SNES_ADDR[15]
                               ?({1'b0, SNES_ADDR[23:16], SNES_ADDR[14:0]})
                               :({2'b10,
                                  SNES_ADDR[23],
                                  SNES_ADDR[21:16],
                                  SNES_ADDR[14:0]}
                                )
                              )
                            )
                           :(MAPPER_DEC[3'b111])
                           ?(IS_SAVERAM
                             ? SNES_ADDR
                             : (({1'b0, SNES_ADDR[22:0]} & ROM_MASK)
                                + 24'hC00000)
                            )
                           : 24'b0);

assign ROM_ADDR = SRAM_SNES_ADDR;

assign ROM_HIT = IS_ROM | IS_WRITABLE | bs_page_enable;

assign msu_enable = featurebits[FEAT_MSU1] & (!SNES_ADDR[22] && ((SNES_ADDR[15:0] & 16'hfff8) == 16'h2000));
assign dma_enable = (featurebits[FEAT_DMA1] | map_unlock | snescmd_unlock) & (!SNES_ADDR[22] && ((SNES_ADDR[15:0] & 16'hfff0) == 16'h2020));
/* bsx.v flash FSM: on for the BS-X base cart (mapper 3) or a slot with a pack
   (FEAT_BSSLOT, set only when a .mpk exists).  No pack -> off -> empty slot. */
assign use_bsx = (MAPPER_DEC[3'b011]) | BS_SLOT;
`ifdef BSX_LEAN
assign srtc_enable = 1'b0;
`else
assign srtc_enable = featurebits[FEAT_SRTC] & (!SNES_ADDR[22] && ((SNES_ADDR[15:0] & 16'hfffe) == 16'h2800));
`endif
assign exe_enable =                           (!SNES_ADDR[22] && ((SNES_ADDR[15:0] & 16'hffff) == 16'h2C00));
assign map_enable =                           (!SNES_ADDR[22] && ((SNES_ADDR[15:0] & 16'hffff) == 16'h2BB2));

assign r213f_enable = featurebits[FEAT_213F] & (SNES_PA == 8'h3f);
assign r2100_hit = (SNES_PA == 8'h00);

// snescmd covers $2A00-$2DFF.  This overlaps with at least one hardware cheat device address range.
// Since the mapped area starts at $2A00 which has its "offset MSB" set, it is
// mapped to block RAM "criss-cross"; e.g.
//  $2A00-$2BFF => BRAM $200-$3FF
//  $2C00-$2DFF => BRAM $000-$1FF

assign snescmd_enable = ({SNES_ADDR[22], SNES_ADDR[15:11]} == 6'b0_0010_1) && ^SNES_ADDR[10:9];
assign nmicmd_enable = (SNES_ADDR == 24'h002BF2);
assign return_vector_enable = (SNES_ADDR == 24'h002A6C);
assign branch1_enable = (SNES_ADDR == 24'h002A1F);
assign branch2_enable = (SNES_ADDR == 24'h002A59);
assign branch3_enable = (SNES_ADDR == 24'h002A5E);
endmodule
