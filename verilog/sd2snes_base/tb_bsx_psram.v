`timescale 1ns / 1ps
// Testbench for the BS-X base unit's PSRAM mapping in address.v (mapper 3).
//
// The base unit has two RAM chips: the 512 KB PSRAM (BSX_IS_PSRAM, where the Town keeps its
// working copies and a dest-1 download lands) and the Memory Pack.  With the receiver
// (BSX_RX) every pack view resolves to the one writable copy at 0x400000, so the PSRAM must
// live elsewhere (0x500000): the SAME SNES address has to resolve to two different regions
// depending only on the MCC register that maps the PSRAM there.  Without the receiver the
// mapping is the old one (PSRAM 0x400000, pack at its ROM staging), kept as it was.
//
// Run (address.v FIRST: it sets the BSX_* macros), one per view:
//   iverilog -g2005 -DMK3 -o tb_bsx_psram address.v tb_bsx_psram.v && vvp tb_bsx_psram
//   iverilog -g2005 -DMK2 -DBSX_MK2 -o tb_bsx_psram address.v tb_bsx_psram.v && vvp tb_bsx_psram
//   iverilog -g2005 -DMK2 -DBASE_EXT -o tb_bsx_psram address.v tb_bsx_psram.v && vvp tb_bsx_psram   (no receiver)
module tb_bsx_psram;

reg clk = 0;
always #5 clk = ~clk;

reg  [23:0] a = 24'h0;
reg  [14:0] regs = 15'h0;
wire [23:0] rom_addr;
wire        rom_hit, is_writable;

address dut(
  .CLK(clk), .featurebits(16'h0), .MAPPER(3'b011), .SNES_ADDR_early(a), .SNES_WRITE_early(1'b1),
  .SNES_PA(8'h00), .SNES_ROMSEL(~a[22] & ~a[15]), .ROM_ADDR(rom_addr), .ROM_HIT(rom_hit),
  .IS_SAVERAM(), .IS_ROM(), .IS_WRITABLE(is_writable), .IS_PATCH(),
  .SAVERAM_BASE(8'h00), .SAVERAM_MASK(24'h007fff), .ROM_MASK(24'h0fffff),
  .ROM_MASK_B(24'h0), .SAVERAM_MASK_B(24'h0),
  .map_unlock(1'b0), .map_Ex_rd_unlock(1'b0), .map_Ex_wr_unlock(1'b0),
  .map_Fx_rd_unlock(1'b0), .map_Fx_wr_unlock(1'b0), .snescmd_unlock(1'b0),
  .msu_enable(), .dma_enable(), .srtc_enable(), .use_bsx(), .bsx_tristate(), .bsx_regs(regs),
  .r213f_enable(), .r2100_hit(), .snescmd_enable(), .nmicmd_enable(), .return_vector_enable(),
  .branch1_enable(), .branch2_enable(), .branch3_enable(), .exe_enable(), .map_enable(),
  .bs_page_offset(9'h0), .bs_page(10'h0),
`ifdef BSX_RX
  .bs_page_enable(1'b0), .bs_dl_armed_in(1'b0), .bs_dl_data_early_hit(), .bs_dl_pfx_early_hit()
`else
  .bs_page_enable(1'b0)
`endif
);

integer errors = 0;
reg [23:0] got_psram, got_pack;

task probe(input [23:0] addr, input [14:0] r, output [23:0] res);
  begin
    @(posedge clk) begin a <= addr; regs <= r; end
    repeat (4) @(posedge clk);   // SNES_ADDR and BSX_IS_PSRAM are registered
    res = rom_addr;
  end
endtask

// MCC: bit2 = the mode where A21..A19 pick the PSRAM bank, bit4 = PSRAM in $80-$FF,
// bits 6/5 = the PSRAM bank (0 here)
localparam [14:0] R_PSRAM = 15'h0014;
localparam [14:0] R_PACK  = 15'h0004;

task check(input [23:0] addr);
  begin
    probe(addr, R_PSRAM, got_psram);
    if (!is_writable) begin errors = errors + 1; $display("ERROR: %06x as PSRAM is not writable", addr); end
    probe(addr, R_PACK, got_pack);
`ifdef BSX_RX
    if (got_psram !== (24'h500000 | (addr & 24'h07ffff)) || got_pack !== (24'h400000 | (addr & 24'h0fffff))) begin
`else
    if (got_psram !== (24'h400000 | (addr & 24'h07ffff))) begin
`endif
      errors = errors + 1;
      $display("ERROR: SNES %06x: PSRAM -> %06x, pack -> %06x", addr, got_psram, got_pack);
    end else
      $display("  SNES %06x: PSRAM -> %06x, pack -> %06x", addr, got_psram, got_pack);
  end
endtask

initial begin
  repeat (4) @(posedge clk);
  check(24'hc01234);
  check(24'hc07fdc);   // the program header the BIOS checks
  check(24'hc6ffff);
`ifdef BSX_RX
  if (got_psram[23:20] == got_pack[23:20]) begin errors = errors + 1; $display("ERROR: PSRAM and pack share a region"); end
`endif
  if (errors == 0) $display("PASS");
  else $display("FAIL (%0d errors)", errors);
  $finish;
end

endmodule
