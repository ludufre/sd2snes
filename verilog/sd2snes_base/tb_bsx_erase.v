`timescale 1ns/1ps
// tb_bsx_erase: the flash erase tracking of bsx.v (BSX_ERASEALL).  A 1MB pack has 16 blocks of
// 64KB, so all 16 values of bs_erase_blk are real blocks and only a chip erase ($A7/$D0) may
// say "whole pack" (bs_erase_all).  Block 15 used to read as a chip erase: in main.v for the
// base-unit pack ($CF:0000, the last page of a 2nd 512KB program, wiped mid-download) and in
// the firmware for a slotted .mpk (a save into block 15 wiped the other 15 blocks).
//
// Cases: the slotted .mpk, LoROM (block k = $C0+2k:8000) and HiROM (block k = $E0+k:0000), and
// with BSX_PACKWR (mk3) the base-unit pack ($C0+k:0000).  Each: the 16 block erases come out as
// blk=k, all=0; a chip erase as blk=f, all=1; a block erase after it clears all again.
//
// Run (bsx.v FIRST: it sets the BSX_* macros), one per view:
//   iverilog -g2005 -DMK3 -o tb_bsx_erase bsx.v tb_bsx_erase.v && vvp tb_bsx_erase
//   iverilog -g2005 -DMK2 -DBASE_EXT -o tb_bsx_erase bsx.v tb_bsx_erase.v && vvp tb_bsx_erase
// -DOLD_RULE checks the old rule instead (all = blk == 4'hf): it must FAIL on block 15.
module tb;
reg clk=0; always #5 clk=~clk;
reg rd_start=0, rd_end=0, wr_end=0;
reg [23:0] addr=0; reg [7:0] wdata=0; wire [7:0] rdata;
reg slot=0, hirom=0, base_en=0;
wire [1:0] seq; wire [3:0] blk; wire all;
`ifdef OLD_RULE
assign all = (blk == 4'hf);
`endif
bsx dut(
  .clkin(clk),
  .reg_oe_falling(rd_start),
  .reg_oe_rising(rd_end),
  .reg_we_rising(wr_end),
  .snes_addr_in(addr),
`ifdef BSX_DLDBG
  .mapped_addr_in(24'h0),
`endif
  .reg_data_in(wdata),
  .reg_data_out(rdata),
  .reg_reset_bits(8'h00),
  .reg_set_bits(8'h00),
  .regs_out(),
  .pgm_we(1'b0),
  .use_bsx(1'b1),
  .bs_slot(slot),
  .bs_hirom(hirom),
  .data_ovr(),
  .flash_writable(),
  .rtc_data_in(60'h0),
  .bs_page_out(),
  .bs_page_enable(),
  .bs_page_offset(),
  .feat_bs_base_enable(base_en),
  .bs_erase_seq(seq),
`ifdef BSX_ERASEALL
`ifndef OLD_RULE
  .bs_erase_all(all),
`endif
`endif
`ifdef BSX_RX
  .bs_dl_armed_out(),
  .bs_dl_tuned_out(),
  .bs_dl_pard_data(),
  .bs_dl_pard_hit(),
  .bs_dl_enable(),
  .bs_dl_offset(),
  .bs_dl_daddr(),
  .bs_dl_pidx(),
  .bs_dl_pfx_srv(),
  .bs_dl_reload(),
  .bs_dl_seq(),
  .bs_dl_loads(),
  .bs_dl_pend(),
  .bs_dl_slot(),
  .bs_dl_ptab(),
  .bs_dl_arm(),
  .bs_dl_chan(),
  .bs_dl_stage(1'b0),
  .bs_dl_base(17'h0),
  .bs_dl_frames(16'h0),
  .bs_dl_ptsel(1'b0),
`ifdef BSX_PACKWR
  .bs_erase_act(1'b0),
  .bs_ctx_target(),
  .bs_ctx_use(),
`endif
`ifdef BSX_DLDBG
  .bs_dl_dbg_q(),
  .bs_dl_dbg_sf(),
  .bs_dl_dbg_fl(),
`endif
`endif
  .bs_erase_blk(blk)
);
task wr(input [23:0] a, input [7:0] d); begin
  @(negedge clk); addr=a; wdata=d; repeat(3) @(negedge clk); wr_end=1; @(negedge clk); wr_end=0; repeat(3) @(negedge clk);
end endtask
integer errors=0, k; reg [1:0] s0;
task erase_check(input [23:0] page, input [3:0] eblk, input eall); begin
  s0=seq; wr(page, 8'h20); wr(page, 8'hD0);
  if(seq==s0) begin $display("FAIL page %06X: no erase", page); errors=errors+1; end
  else if(blk!==eblk || all!==eall) begin $display("FAIL page %06X: blk=%h all=%b (want %h/%b)", page, blk, all, eblk, eall); errors=errors+1; end
  else $display("ok   page %06X: blk=%h all=%b", page, blk, all);
end endtask
// pack layout: block k at base + k*step; the command port (chip erase) at cport
task pack_check(input [8*12-1:0] name, input [23:0] base, input [23:0] step, input [23:0] cport); begin
  $display("-- %0s", name);
  for(k=0;k<16;k=k+1) erase_check(base + k*step, k[3:0], 1'b0);
  s0=seq; wr(cport, 8'hA7); wr(cport, 8'hD0);
  if(seq==s0 || blk!==4'hf || all!==1'b1) begin $display("FAIL chip erase: blk=%h all=%b", blk, all); errors=errors+1; end
  else $display("ok   chip erase: blk=f all=1");
  erase_check(base + 3*step, 4'h3, 1'b0);           // a block erase after a chip erase clears the flag
  erase_check(base + 15*step, 4'hf, 1'b0);
end endtask
initial begin
`ifndef BSX_ERASEALL
  $display("RESULT: FAIL (needs a view with BSX_ERASEALL: -DMK3 or -DMK2 -DBASE_EXT)"); $finish;
`endif
  repeat(5) @(negedge clk);
  slot=1; hirom=0; base_en=0;
  pack_check("slot LoROM", 24'hC08000, 24'h020000, 24'hC00000);
  slot=1; hirom=1; base_en=0;
  pack_check("slot HiROM", 24'hE00000, 24'h010000, 24'hE00000);
`ifdef BSX_PACKWR
  slot=0; hirom=0; base_en=1;
  wr(24'h0C5000, 8'h80); wr(24'h0E5000, 8'h00);   // MCC $0C = flash write enable, $0E = commit
  pack_check("base-unit", 24'hC00000, 24'h010000, 24'hC00000);
`endif
  if(errors) $display("RESULT: %0d FAIL", errors); else $display("RESULT: PASS");
  $finish;
end
endmodule
