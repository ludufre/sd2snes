// FX3 lives only in the gsu3 core variant (Verilog macro GSU3, set by that project's
// .xise and main.qsf), on both boards.  Without GSU3 this is the classic GSU core.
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
module address(
  input CLK,
  input [15:0] featurebits, // peripheral enable/disable
  input [2:0] MAPPER,       // MCU detected mapper
  input [23:0] SNES_ADDR,   // requested address from SNES
  input [7:0] SNES_PA,      // peripheral address from SNES
  input SNES_ROMSEL,        // ROMSEL from SNES
  output [23:0] ROM_ADDR,   // Address to request from SRAM0
  output ROM_HIT,           // enable SRAM0
  output IS_SAVERAM,        // address/CS mapped as SRAM?
  output IS_ROM,            // address mapped as ROM?
  output IS_WRITABLE,       // address somehow mapped as writable area?
  output IS_PATCH,          // hook identity window active ($C0-FF while unlocked)
  output gsu_ss_enable,     // savestate scan window ($E8:00xx while unlocked; active on mk2 AND mk3)
  input [23:0] SAVERAM_MASK,
  input [23:0] ROM_MASK,
  output msu_enable,
  output r213f_enable,
  output r2100_hit,
  output snescmd_enable,
  output nmicmd_enable,
  output return_vector_enable,
  output branch1_enable,
  output branch2_enable,
  output branch3_enable,
  output gsu_enable,
`ifdef LPMAP
  // Link Play map (sd2snes_base's $2BB2, gsu flavour): see the block below
  input  map_Ex_rd,         // $2BB2 bit 3: $E0-$EF readable
  input  map_Ex_wr,         // $2BB2 bit 2: $E0-$EF writable
  input  map_cmd_any,       // $2BB2 bit 1|0: the snescmd BRAM (and its $2C00 twin) mapped
  input  SNES_WRITE_early,  // /WR a few CLK2 ahead of SNES_ADDR (picks the rd/wr bit)
  output IS_LPWIN,          // the Link Play window is addressed this cycle
  output map_enable,        // $2BB2
  output snescmd_enable_lo, // $2A00-$2BFF only: what cheat.v decodes its commands from
`endif
`ifndef GSU3
  input  snescmd_unlock     // snescmd region unlocked (gates the hook window)
`else
  input  snescmd_unlock,    // snescmd region unlocked (gates the hook window)
  input  fx3                // FX3 mode (a constant 1 in the gsu3 variant): register window + memory map
`endif
);

parameter [2:0]
  //FEAT_DSPX = 0,
  //FEAT_ST0010 = 1,
  //FEAT_SRTC = 2,
  FEAT_MSU1 = 3,
  FEAT_213F = 4,
  FEAT_2100 = 6
;

wire [23:0] SRAM_SNES_ADDR;

assign IS_ROM = ~SNES_ROMSEL;

// In-game hook identity window: while the snescmd region is unlocked, map all of
// $C0-$FF 1:1 to PSRAM (handler code at $C0xxxx, scratch/shadows in $F2-$FF).
// FX3 maps $C0-$FF as the upper half of its linear 4MB ROM (game code lives
// there: e.g. a boot-time jml into bank $CB), so the hook window must not
// capture those reads in FX3 mode -- in-game hooks are not supported on FX3.
`ifdef GSU3
 `ifdef LPMAP
  // the FX3 maps $C0-$FF as ROM: the Link Play window has no place in the gsu3 variant
  LPMAP_is_not_supported_with_GSU3 build_stops_here();   // unknown module: elaboration error
 `endif
`endif

`ifdef LPMAP
// Link Play window (sd2snes_base/address.v:266-273, $E0-$EF part only).  The game sees
// 512 KB at $E0-$EF that live in PSRAM $E8-$EF (bit 19 forced, below): $E0-$E7 of the
// 65816 is PSRAM $E8-$EF, and $E8-$EF mirrors it.  The MCU (USB) reaches the same bytes
// at $E80000-$EFFFFF, since $E00000-$E7FFFF is the GSU RAM chip for it (main.v).  The
// window wins over the hook's identity map ($C0-$FF while snescmd_unlock), so a jump
// into $E0 in the reset stub's unlock tail does not land on the identity PSRAM.  $F0-$FF
// stay mirrors of the GSU RAM (the Fx bits are kept by main.v but have no effect here).
`ifdef LPMAP_CHEAP
// exploration only (fit probe): one Ex bit, no rd/wr split
assign IS_LPWIN = map_Ex_rd & (SNES_ADDR[23:20] == 4'hE);
`else
assign IS_LPWIN = ((map_Ex_rd & SNES_WRITE_early) | (map_Ex_wr & ~SNES_WRITE_early))
                  & (SNES_ADDR[23:20] == 4'hE);
`endif
assign IS_PATCH = IS_LPWIN | (snescmd_unlock & &SNES_ADDR[23:22]);
`else
`ifndef GSU3
assign IS_PATCH = snescmd_unlock & &SNES_ADDR[23:22];
`else
assign IS_PATCH = snescmd_unlock & &SNES_ADDR[23:22] & ~fx3;
`endif
`endif

// Savestate scan window: $E8:0000-00FF while unlocked (inside IS_PATCH; the
// main.v data mux gives the window priority over the PSRAM serve, mirroring
// the SA-1 core's sa1_ss_enable).
// MEASUREMENT: scan window active on mk2 too (fit probe for full savestate)
`ifdef GSU_LP
// gsulp (Mk.II, Link Play mode only): no savestate
assign gsu_ss_enable = 1'b0;
`else
assign gsu_ss_enable = snescmd_unlock & (SNES_ADDR[23:16] == 8'hE8) & ~|SNES_ADDR[15:8];
`endif

// ~IS_PATCH: the GSU map places SAVERAM at 60-7D/E0-FF -- banks $E0-$FF overlap the
// hook window, and without the gate the overlay's PSRAM scratch reads/writes would
// hit the GSU cart RAM instead (the identity window must win while unlocked).
// FX3 mode: the FX SRAM is ONLY banks $70-$71 (full 64K each) and the classic
// $6000-$7FFF cart-RAM window does not exist (observed behavior: open bus).
// Everything else in $60-$7D/$E0-$FF becomes plain ROM, which is what gives the
// 65816 its 4MB linear map through SRAM_SNES_ADDR below.  Side effect on banks
// $72-$7D: they serve ROM at $320000+ (mirroring $F2-$FD); the FX3 spec leaves
// $72-$7D undefined.
assign IS_SAVERAM = ~IS_PATCH & SAVERAM_MASK[0]
`ifndef GSU3
                    & ( // 60-7D/E0-FF:0000-FFFF
`else
                    & ( // 60-7D/E0-FF:0000-FFFF (FX3: only 70-71:0000-FFFF)
`endif
                        ( &SNES_ADDR[22:21]
                        & ~SNES_ROMSEL
`ifdef GSU3
                        & (~fx3 | (~SNES_ADDR[23] & (SNES_ADDR[22:17] == 6'b111000)))
`endif
                        )
`ifndef GSU3
                        // 00-3F/80-BF:6000-7FFF
`else
                        // 00-3F/80-BF:6000-7FFF (not present in FX3)
`endif
                      | ( ~SNES_ADDR[22]
                        & ~SNES_ADDR[15]
                        & &SNES_ADDR[14:13]
`ifdef GSU3
                        & ~fx3
`endif
                        )
                      );

assign IS_WRITABLE = IS_SAVERAM | IS_PATCH;

// GSU has a weird hybrid of Lo and Hi ROM formats.
// TODO: add programmable address map
assign SRAM_SNES_ADDR = IS_PATCH
`ifdef LPMAP
                        // hook window: identity-map $C0-$FF (handler code + scratch);
                        // Link Play window: $E0-$EF -> PSRAM $E8-$EF (bit 19 set)
                        ? {SNES_ADDR[23:20], SNES_ADDR[19] | IS_LPWIN, SNES_ADDR[18:0]}
`else
                        // hook window: identity-map $C0-$FF (handler code + scratch)
                        ? SNES_ADDR
`endif
                        : (IS_SAVERAM
                         // 60-7D/E0-FF:0000-FFFF or 00-3F/80-BF:6000-7FFF (first 8K mirror)
                         ? (24'hE00000 + ((SNES_ADDR[22] ? SNES_ADDR[16:0] : SNES_ADDR[12:0]) & SAVERAM_MASK))
                         // 40-5F/C0-DF:0000-FFFF or 00-3F/80-BF:8000-FFFF
                         : ((SNES_ADDR[22] ? {2'b00, SNES_ADDR[21:0]} : {2'b00, SNES_ADDR[22:16], SNES_ADDR[14:0]}) & ROM_MASK)
                         );

assign ROM_ADDR = SRAM_SNES_ADDR;

assign ROM_HIT = IS_ROM | IS_WRITABLE;

assign msu_enable = featurebits[FEAT_MSU1] & (!SNES_ADDR[22] && ((SNES_ADDR[15:0] & 16'hfff8) == 16'h2000));
assign r213f_enable = featurebits[FEAT_213F] & (SNES_PA == 8'h3f);
assign r2100_hit = (SNES_PA == 8'h00);
`ifdef LPMAP
// The 512 B BRAM shows at $2A00-$2BFF (as always) and, with a cmd bit of $2BB2 set, also
// at $2C00-$2DFF (the same cells: the BRAM address is SNES_ADDR[8:0]).  cheat.v gets the
// original half only, or a write to $2C00/$2DFD in the unlock tail after reset would be
// taken as a hook command.
assign snescmd_enable_lo = ({SNES_ADDR[22], SNES_ADDR[15:9]} == 8'b0_0010101);
assign snescmd_enable = snescmd_enable_lo
                      | (map_cmd_any & ({SNES_ADDR[22], SNES_ADDR[15:9]} == 8'b0_0010110));
// $2BB2 only (sd2snes_base/address.v:448); $2DB2 is a twin cell, never the register
assign map_enable = ~SNES_ADDR[22] & (SNES_ADDR[15:0] == 16'h2BB2);
`else
assign snescmd_enable = ({SNES_ADDR[22], SNES_ADDR[15:9]} == 8'b0_0010101);
`endif
assign nmicmd_enable = (SNES_ADDR == 24'h002BF2);
assign return_vector_enable = (SNES_ADDR == 24'h002A6C);
assign branch1_enable = (SNES_ADDR == 24'h002A1F);
assign branch2_enable = (SNES_ADDR == 24'h002A59);
assign branch3_enable = (SNES_ADDR == 24'h002A5E);
// 00-3F/80-BF:3000-32FF gsu registers.  TODO: some emulators go to $34FF???
`ifndef GSU3
assign gsu_enable = (!SNES_ADDR[22] && ({SNES_ADDR[15:10],2'h0} == 8'h30)) && (SNES_ADDR[9:8] != 2'h3);
`else
// FX3 (FX3 spec, registers at $007000): the window moves to 00-3F/80-BF:7000-7FFF
// and mirrors every $400 (observed behavior -- $7400/$7800/$7C00 are live for read
// AND write).  Within each $400: $000-$0FF registers, $100-$2FF cache RAM,
// $300-$3FF reads $00 -- the last quarter is NOT excluded here (unlike the classic
// window) because gsu.v only sees SNES_ADDR[9:0] and decodes it internally.
assign gsu_enable = (!SNES_ADDR[22] && (fx3 ? (SNES_ADDR[15:12] == 4'h7)
                                            : (({SNES_ADDR[15:10],2'h0} == 8'h30) && (SNES_ADDR[9:8] != 2'h3))));
`endif

endmodule
