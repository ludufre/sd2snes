`timescale 1ns / 1ps
// Testbench for the delivery RATE of the BS-X satellite receiver in bsx.v (BSX_RX): how many
// 22-byte frames the Town BIOS gets per VBlank.
//
// The Town reads the stream once per frame, in one batch: $218A (count, clamped to 20 at
// $80C30B; bit 7 aborts), count x $218B, $218D, 22*count x $218C.  So the frames per VBlank
// are the frames the receiver has advertised when that $218A read comes, and that is the
// pacer's cap.  The real satellite delivers ~28 KB/s (bsnes bsx_base.cpp), i.e. ~21 frames
// per frame, which the BIOS clamps to 20.
//
// The host keeps the next fragment staged (Link 0.13.1+, as tb_bsx_ahead.v), with full
// SatellaWave data groups of 32 KB (1490 frames), one poll per VBlank.  Checks: every data
// group byte-exact and in order; $218A never above 20 nor with bit 7; every batch is 20
// frames except the tail of a fragment; at most one empty poll per fragment (the poll whose
// $218A read loads the staged one); no drain notify after the first request (the host was
// always in time); after the Town skips polls the advertise is still 20 (no overrun); and
// the rate, at 60.0988 Hz, is at least 25 KB/s (it was 10.5 KB/s with the old cap of 8:
// -DOLD_RATE asserts that number instead, to check this bench against the old core).
//
// Run (bsx.v FIRST), one per view:
//   iverilog -g2005 -DMK3 -o tb_bsx_rate bsx.v mcu_cmd.v clk_test.v tb_bsx_rate.v && vvp tb_bsx_rate
//   iverilog -g2005 -DMK2 -DBSX_MK2 -o tb_bsx_rate bsx.v mcu_cmd.v clk_test.v tb_bsx_rate.v && vvp tb_bsx_rate
module tb_bsx_rate;

reg clk = 0;
always #5 clk = ~clk;

reg rd_start = 0, rd_end = 0, wr_end = 0;
reg [23:0] addr = 24'h000000;
reg [7:0]  wdata = 8'h00;
wire [7:0] rdata;

localparam [9:0] CHAN = 10'h125;   // the program channel
localparam [9:0] DIRCH = 10'h124;  // the Directory channel
wire        dl_arm, dl_stage, dl_ptsel;
wire [9:0]  dl_chan, dl_tuned;
wire [16:0] dl_base, dl_daddr;
wire [15:0] dl_frames;
wire [1:0]  dl_seq;
wire [7:0]  dl_loads;
wire        dl_pend, dl_slot, dl_ptab;
wire [10:0] dl_pidx;
wire [7:0]  pard_data;
wire        pard_hit, dl_armed;

reg [7:0] ring [0:131071];
`ifndef PAGEQ
 `define PAGEQ 8'h00
`endif
reg [7:0] page [0:511];             // the program channel's page in the window
wire       pg_en;
wire [9:0] pg_out;
wire [8:0] pg_off;
// main.v: the prefix of the loaded fragment comes from its slot's table when it brought one
wire [7:0] pfx_srv = ring[{dl_ptab, 16'h8100} + {6'h0, dl_pidx}];

bsx dut(
  .clkin(clk), .reg_oe_falling(rd_start), .reg_oe_rising(rd_end), .reg_we_rising(wr_end),
  .snes_addr_in(addr),
`ifdef BSX_DLDBG
  .mapped_addr_in(24'h0),
`endif
  .reg_data_in(wdata), .reg_data_out(rdata), .reg_reset_bits(8'h00), .reg_set_bits(8'h00),
  .regs_out(), .pgm_we(1'b0), .use_bsx(1'b1), .bs_slot(1'b0), .bs_hirom(1'b0), .data_ovr(),
  .flash_writable(), .rtc_data_in(60'h0), .bs_page_out(pg_out), .bs_page_enable(pg_en), .bs_page_offset(pg_off),
  .feat_bs_base_enable(1'b1), .bs_erase_seq(),
  .bs_dl_armed_out(dl_armed), .bs_dl_tuned_out(dl_tuned), .bs_dl_pard_data(pard_data),
  .bs_dl_pard_hit(pard_hit), .bs_dl_enable(), .bs_dl_offset(), .bs_dl_daddr(dl_daddr),
  .bs_dl_pidx(dl_pidx), .bs_dl_pfx_srv(pfx_srv), .bs_dl_reload(), .bs_dl_seq(dl_seq),
  .bs_dl_loads(dl_loads), .bs_dl_pend(dl_pend), .bs_dl_slot(dl_slot), .bs_dl_ptab(dl_ptab),
  .bs_dl_arm(dl_arm), .bs_dl_chan(dl_chan), .bs_dl_stage(dl_stage), .bs_dl_base(dl_base),
  .bs_dl_frames(dl_frames), .bs_dl_ptsel(dl_ptsel),
`ifdef BSX_PACKWR
  .bs_erase_act(1'b0), .bs_ctx_target(), .bs_ctx_use(),
`endif
`ifdef BSX_DLDBG
  .bs_dl_dbg_q(), .bs_dl_dbg_sf(), .bs_dl_dbg_fl(),
`endif
  .bs_erase_blk()
);

integer errors = 0;

// ---------------------------------------------------------------- MCU side (mcu_cmd.v)
reg        cmd_ready = 0, param_ready = 0;
reg [7:0]  cmd_data = 0, param_data = 0;
reg [31:0] spi_byte_cnt = 0;
wire [7:0] spi_out;

mcu_cmd mcu(
  .clk(clk), .cmd_ready(cmd_ready), .param_ready(param_ready), .cmd_data(cmd_data),
  .param_data(param_data), .spi_data_out(spi_out), .spi_byte_cnt(spi_byte_cnt),
  .spi_bit_cnt(3'b000), .mcu_rq_rdy(1'b0), .mcu_data_in(8'h00),
  .bs_dl_arm_out(dl_arm), .bs_dl_chan_out(dl_chan), .bs_dl_base_out(dl_base),
  .bs_dl_frames_out(dl_frames), .bs_dl_stage_out(dl_stage), .bs_dl_ptsel_out(dl_ptsel),
  .bs_dl_seq_in(dl_seq), .bs_dl_armed_in(dl_armed), .bs_dl_tuned_in(dl_tuned),
  .bs_dl_loads_in(dl_loads), .bs_dl_pend_in(dl_pend), .bs_dl_slot_in(dl_slot)
`ifdef BSX_DLDBG
 ,.bs_dl_dbg_q_in(16'h0), .bs_dl_dbg_sf_in(16'h0), .bs_dl_dbg_fl_in(8'h0)
`endif
);

task spi_strobe(input is_cmd, input [7:0] d, input [31:0] cnt);
  begin
    @(posedge clk) begin
      spi_byte_cnt <= cnt;
      if (is_cmd) begin cmd_data <= d; cmd_ready <= 1; end
      else begin param_data <= d; param_ready <= 1; end
    end
    @(posedge clk) begin cmd_ready <= 0; param_ready <= 0; end
    repeat (2) @(posedge clk);
  end
endtask

task mcu_dl_set(input [7:0] ctl, input [9:0] chan, input [16:0] base, input [15:0] frames);
  begin
    spi_strobe(1, 8'hdc, 1);
    spi_strobe(0, ctl, 2);
    spi_strobe(0, chan[7:0], 3);
    spi_strobe(0, {6'b0, chan[9:8]}, 4);
    spi_strobe(0, base[7:0], 5);
    spi_strobe(0, base[15:8], 6);
    spi_strobe(0, {7'b0, base[16]}, 7);
    spi_strobe(0, frames[7:0], 8);
    spi_strobe(0, frames[15:8], 9);
    spi_strobe(0, 8'h00, 10);
    spi_strobe(0, 8'h00, 11);
    spi_byte_cnt <= 0;
  end
endtask

// fpga_bs_dl_status(): opcode 0xf8, then 10 bytes (BSX_DL_FPGA_BYTES)
reg [7:0] rd_b [1:10];
task mcu_dl_read;
  integer k;
  begin
    spi_strobe(1, 8'hf8, 1);
    rd_b[1] = spi_out;
    for (k = 2; k <= 10; k = k + 1) begin
      spi_strobe(0, 8'h00, k);
      rd_b[k] = spi_out;
    end
    spi_byte_cnt <= 0;
  end
endtask

// ---------------------------------------------------------------- fragments
localparam NFRAG = 4;
localparam FLEN  = 32768;           // one SatellaWave data group
reg [7:0] frag_mem [0:NFRAG*FLEN-1];

function integer frames_of(input integer len);
  frames_of = (len + 21) / 22;
endfunction

// ---------------------------------------------------------------- bus
task bus_read(input [23:0] a, output [7:0] v);
  begin
    @(posedge clk) addr <= a;
    repeat (3) @(posedge clk);
    rd_start <= 1; @(posedge clk) rd_start <= 0;
    @(posedge clk);
    if (dl_armed && a[15:0] == 16'h218c) v = ring[dl_daddr];
    else if (dl_armed && a[15:0] == 16'h218b) v = pfx_srv;
    else if (pard_hit) v = pard_data;
    else if (pg_en) v = (pg_out == CHAN) ? page[pg_off] : 8'h00;   // main.v: the page window
    else v = rdata;
    repeat (6) @(posedge clk);
    rd_end <= 1; @(posedge clk) rd_end <= 0;
    repeat (2) @(posedge clk);
  end
endtask

task bus_write(input [23:0] a, input [7:0] d);
  begin
    @(posedge clk) begin addr <= a; wdata <= d; end
    repeat (3) @(posedge clk);
    wr_end <= 1; @(posedge clk) wr_end <= 0;
    repeat (2) @(posedge clk);
  end
endtask

task tune(input [9:0] ch);
  begin
    bus_write(24'h002188, ch[7:0]);
    bus_write(24'h002189, {6'b0, ch[9:8]});
    bus_write(24'h00218b, 8'h01);
    bus_write(24'h00218c, 8'h01);
  end
endtask

// ---------------------------------------------------------------- host model
reg [1:0] h_seq = 0;
reg [7:0] h_loads = 0;
integer   h_started = 0, h_pend = 0, h_pos = 0, h_lag = 0;
integer   h_stages = 0, h_needs = 0;

task write_frag(input integer fr, input integer slot);
  integer n, k, base;
  begin
    base = slot ? 32'h10000 : 0;
    n = frames_of(FLEN);
    for (k = 0; k < n*22; k = k + 1)
      ring[base + k] = (k < FLEN) ? frag_mem[fr*FLEN + k] : 8'h00;
    for (k = 0; k < n; k = k + 1)
      ring[base + 17'h08100 + k] = ((k == 0) ? 8'h10 : 8'h00) | ((k == n-1) ? 8'h80 : 8'h00);
    mcu_dl_set(8'h07, CHAN, base[16:0], n[15:0]);
    h_stages = h_stages + 1;
  end
endtask

task host_turn;
  reg need, pend, slotb;
  reg [7:0] ld;
  begin
    mcu_dl_read;
    pend  = rd_b[4][2];
    slotb = rd_b[4][3];
    ld = rd_b[10];
    need = rd_b[1][1:0] != h_seq;
    if (need) begin
      h_seq = rd_b[1][1:0];
      h_needs = h_needs + 1;
      h_started = 1;
      if (!pend) h_pend = 0;
    end
    if (ld != h_loads) begin h_loads = ld; h_pend = 0; h_started = 1; end
    if (h_started && !pend && !h_pend && h_pos < NFRAG) begin
      if (h_lag > 0) h_lag = h_lag - 1;
      else begin
        write_frag(h_pos, slotb ? 0 : 1);   // never the slot being served
        h_pos = h_pos + 1;
        h_pend = 1;
        h_lag = 2;                          // the next stage a couple of polls after its load
      end
    end
  end
endtask

// ---------------------------------------------------------------- Town model
reg [7:0] v, cnt, st;
reg [7:0] pfx [0:31];
reg [7:0] dg [0:65535];
integer dglen = 0, in_dg = 0, got = 0, orphans = 0, guard, i, j, f;
integer polls = 0, frames_got = 0, empty_polls = 0, short_polls = 0, reads = 0;
integer vb_first = -1, vb_last = 0;
integer hist [0:20];

task check_dg;
  integer k, ok;
  begin
    ok = (got < NFRAG) && (dglen == frames_of(FLEN) * 22);
    for (k = 0; ok && k < FLEN; k = k + 1) if (dg[k] !== frag_mem[got*FLEN + k]) ok = 0;
    if (!ok) begin errors = errors + 1; $display("ERROR: data group %0d corrupt (%0d bytes)", got, dglen); end
    else $display("  data group %0d: %0d bytes, byte-exact, poll %0d", got, dglen, polls);
    got = got + 1;
    vb_last = polls;
  end
endtask

// one VBlank: the BIOS's single batch
task town_frame(input integer count_it);
  begin
    repeat (300) @(posedge clk);
    if (count_it) polls = polls + 1;
    bus_read(24'h00218a, v); reads = reads + 1;
    if (v[7] || v > 8'd20) begin errors = errors + 1; $display("ERROR: $218A = %02x", v); end
    cnt = (v > 20) ? 20 : v;
    if (count_it && got < NFRAG) begin
      hist[cnt] = hist[cnt] + 1;
      if (vb_first < 0 && cnt != 0) vb_first = polls;
      if (vb_first >= 0) begin
        if (cnt == 0) empty_polls = empty_polls + 1;
        else if (cnt != 20) short_polls = short_polls + 1;
      end
    end
    if (cnt != 0) begin
      frames_got = frames_got + cnt;
      for (i = 0; i < cnt; i = i + 1) begin bus_read(24'h00218b, pfx[i]); reads = reads + 1; end
      bus_read(24'h00218d, st); reads = reads + 1;
      for (i = 0; i < cnt; i = i + 1) begin
        if (pfx[i] & 8'h10) begin
          if (in_dg) orphans = orphans + 1;
          in_dg = 1; dglen = 0;
        end
        for (j = 0; j < 22; j = j + 1) begin
          bus_read(24'h00218c, v); reads = reads + 1;
          if (in_dg) begin dg[dglen] = v; dglen = dglen + 1; end
        end
        if (pfx[i] & 8'h80) begin
          if (!(st & 8'h80)) begin errors = errors + 1; $display("ERROR: Packet-End not in $218D (%02x)", st); end
          if (in_dg) check_dg; else orphans = orphans + 1;
          in_dg = 0;
        end
      end
    end
  end
endtask

integer vbs, want_vbs;
real fpv, kbps;
initial begin
  for (i = 0; i < 131072; i = i + 1) ring[i] = 8'h00;
  for (i = 0; i <= 20; i = i + 1) hist[i] = 0;
  for (i = 0; i < 512; i = i + 1) page[i] = 8'h00;
  for (i = 0; i < NFRAG*FLEN; i = i + 1) frag_mem[i] = (i * 13 + (i >> 9) * 57 + (i >> 4)) & 8'hff;
  repeat (10) @(posedge clk);
  mcu_dl_set(8'h01, CHAN, 17'h0, 16'h0);          // arm, nothing staged
  mcu_dl_read; h_seq = rd_b[1][1:0]; h_loads = rd_b[10];
  tune(CHAN);
  guard = 0;
  while (got < NFRAG && guard < 2000) begin
    guard = guard + 1;
    host_turn;
    town_frame(1);
  end
  if (got != NFRAG) begin errors = errors + 1; $display("ERROR: %0d of %0d data groups in %0d polls", got, NFRAG, guard); end
  if (h_needs != 1) begin errors = errors + 1; $display("ERROR: %0d drain notifies (the host fell behind)", h_needs); end
  if (orphans != 0) begin errors = errors + 1; $display("ERROR: %0d orphan frames", orphans); end

  vbs = vb_last - vb_first + 1;
  fpv = (NFRAG * frames_of(FLEN) * 1.0) / vbs;
  kbps = (NFRAG * FLEN * 60.0988) / vbs / 1000.0;
  $display("batches by size:");
  for (i = 0; i <= 20; i = i + 1) if (hist[i] != 0) $display("  %2d frames: %0d polls", i, hist[i]);
  $display("%0d fragments of %0d B in %0d VBlanks: %0.2f frames/VBlank, %0.1f KB/s at 60.0988 Hz (%0.2f s per 32 KB)",
           NFRAG, FLEN, vbs, fpv, kbps, vbs / 60.0988 / NFRAG);
  $display("empty polls %0d, short polls %0d, B-bus reads %0d", empty_polls, short_polls, reads);
`ifdef OLD_RATE
  // the old cap of 8: 188 VBlanks per 32 KB data group
  want_vbs = NFRAG * 188;
  if (vbs < want_vbs - 2 || vbs > want_vbs + 2) begin errors = errors + 1; $display("ERROR: %0d VBlanks, the cap-8 core takes %0d", vbs, want_vbs); end
`else
  // the cap of 20: 75 batches per data group (74 x 20 + 10) and one empty poll that loads the next
  want_vbs = NFRAG * 76;
  if (vbs > want_vbs + 1) begin errors = errors + 1; $display("ERROR: %0d VBlanks for %0d data groups (want <= %0d)", vbs, NFRAG, want_vbs + 1); end
  if (kbps < 25.0) begin errors = errors + 1; $display("ERROR: %0.1f KB/s, under 25", kbps); end
  if (short_polls > NFRAG) begin errors = errors + 1; $display("ERROR: %0d batches under 20 frames (one tail per fragment)", short_polls); end
  if (empty_polls > NFRAG) begin errors = errors + 1; $display("ERROR: %0d empty polls mid-download", empty_polls); end
`endif

  // the Town stops polling for a while (a busy frame) and comes back: the advertise is still
  // the batch, never an overrun.  The poll after the last data group finds the queue drained
  // and nothing staged: the receiver re-serves the last fragment (carousel), and that one waits.
  bus_read(24'h00218a, v);
  repeat (20000) @(posedge clk);
  bus_read(24'h00218a, v);
`ifdef OLD_RATE
  if (v[7] || v != 8'd8) begin errors = errors + 1; $display("ERROR: after an idle stretch $218A = %02x (want 8)", v); end
`else
  if (v[7] || v != 8'd20) begin errors = errors + 1; $display("ERROR: after an idle stretch $218A = %02x (want 20)", v); end
`endif
  else $display("  after an idle stretch: $218A = %0d", v);

  mcu_dl_set(8'h00, 10'h0, 17'h0, 16'h0);
  if (errors == 0) $display("PASS");
  else $display("FAIL (%0d errors)", errors);
  $finish;
end

endmodule
