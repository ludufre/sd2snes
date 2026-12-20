`timescale 1ns / 1ps
// Testbench for the BS-X satellite receiver in bsx.v (BSX_RX).
//
// Drives the REAL bsx.v with the access pattern of the Satellaview Town BIOS, which reads
// the stream in BATCHES, not interleaved: per batch it reads $218A (count, capped to 20;
// bit 7 set aborts), then `count` x $218B (prefixes), then $218D once (status), then
// 22*count x $218C (data).  The "MCU" side stages fragments on demand (only when the
// FPGA bumps bs_dl_seq) into a model of the PSRAM ring, together with the prefix table at
// ring+0x8100 (0x10 on the first frame, 0x80 on the last), as the host tool does.  main.v
// serves armed $218B/$218C from prefetched ring bytes; here that prefetch is ideal (the
// byte at the current pointer, sampled at the read strobe).
//
// This is the host of the single prefix table and the one-behind flow (a Link before 0.13.1):
// it stages only on the drain notify, with ctl bit2 clear.  tb_bsx_ahead.v is the host that
// keeps the next fragment staged (fragment-load counter, one prefix table per ring slot).
//
// Checks: every data group received is byte-exact to a staged fragment, all fragments
// arrive in order (repeats allowed: while the host stages the next fragment the FPGA
// re-serves the current one, as the real broadcast carousel does, and the single ring
// slot means that re-serve can carry the new fragment's bytes; frames outside a group
// and an unfinished group are dropped, as the BIOS does), the first prefix of each group is 0x10 and the last 0x80,
// $218D shows the Packet-End (0x80) in the batch that holds the last frame, $218A never
// has bit 7 set, and stray reads before a fragment is advertised move nothing.
// The MCU side is the REAL mcu_cmd.v: the descriptor goes in by opcode 0xdc, and the
// opcode 0xf8 read must return the channel the Town tuned stream 0 to and the
// "tuned to the armed channel" / "armed" flags, through tunes, retunes and the download.
//
// Run (bsx.v FIRST: it sets the BSX_* macros the port list below follows), one per view:
//   iverilog -g2005 -DMK3 -o tb_bsx_rx bsx.v mcu_cmd.v clk_test.v tb_bsx_rx.v && vvp tb_bsx_rx
//   iverilog -g2005 -DMK2 -DBSX_MK2 -o tb_bsx_rx bsx.v mcu_cmd.v clk_test.v tb_bsx_rx.v && vvp tb_bsx_rx
module tb_bsx_rx;

reg clk = 0;
always #5 clk = ~clk;

reg rd_start = 0, rd_end = 0, wr_end = 0;
reg [23:0] addr = 24'h000000;
reg [7:0]  wdata = 8'h00;
wire [7:0] rdata;

localparam [9:0] CHAN = 10'h125;   // the program channel
wire        dl_arm;                 // the descriptor, as mcu_cmd hands it to bsx
wire [9:0]  dl_chan;
wire        dl_stage;
wire [16:0] dl_base;
wire [15:0] dl_frames;
wire [9:0]  dl_tuned;
wire        ext_off;
reg         ext_want = 1'b0;
wire [1:0] dl_seq;
wire [7:0] dl_loads;
wire       dl_pend, dl_slot, dl_ptab, dl_ptsel;
wire [16:0] dl_daddr;
wire [10:0] dl_pidx;
wire [7:0] pard_data;
wire       pard_hit, dl_armed;

// PSRAM ring model (128KB)
reg [7:0] ring [0:131071];
wire [7:0] pfx_srv = ring[{dl_ptab, 16'h8100} + {6'h0, dl_pidx}];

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
  .bs_slot(1'b0),
  .bs_hirom(1'b0),
  .data_ovr(),
  .flash_writable(),
  .rtc_data_in(60'h0),
  .bs_page_out(),
  .bs_page_enable(),
  .bs_page_offset(),
  .feat_bs_base_enable(1'b1),
  .bs_erase_seq(),
  .bs_dl_armed_out(dl_armed),
  .bs_dl_tuned_out(dl_tuned),
  .bs_ext_off_out(ext_off),
  .bs_dl_pard_data(pard_data),
  .bs_dl_pard_hit(pard_hit),
  .bs_dl_enable(),
  .bs_dl_offset(),
  .bs_dl_daddr(dl_daddr),
  .bs_dl_pidx(dl_pidx),
  .bs_dl_pfx_srv(pfx_srv),
  .bs_dl_reload(),
  .bs_dl_seq(dl_seq),
  .bs_dl_loads(dl_loads),
  .bs_dl_pend(dl_pend),
  .bs_dl_slot(dl_slot),
  .bs_dl_ptab(dl_ptab),
  .bs_dl_arm(dl_arm),
  .bs_dl_chan(dl_chan),
  .bs_dl_stage(dl_stage),
  .bs_dl_base(dl_base),
  .bs_dl_frames(dl_frames),
  .bs_dl_ptsel(dl_ptsel),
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
  .bs_erase_blk()
);

integer f, i, j, errors = 0;

// ---------------------------------------------------------------- MCU side (mcu_cmd.v)
// The SPI front end is modelled at the cmd_ready / param_ready level: as in spi.v, the
// strobe after byte k of a message comes with spi_byte_cnt = k + 1, and the byte the
// MCU clocks in on the next byte is what mcu_cmd left in spi_data_out at that strobe.
reg        cmd_ready = 0, param_ready = 0;
reg [7:0]  cmd_data = 0, param_data = 0;
reg [31:0] spi_byte_cnt = 0;
wire [7:0] spi_out;

mcu_cmd mcu(
  .clk(clk),
  .cmd_ready(cmd_ready),
  .param_ready(param_ready),
  .cmd_data(cmd_data),
  .param_data(param_data),
  .spi_data_out(spi_out),
  .spi_byte_cnt(spi_byte_cnt),
  .spi_bit_cnt(3'b000),
  .mcu_rq_rdy(1'b0),
  .mcu_data_in(8'h00),
  .bs_dl_arm_out(dl_arm),
  .bs_dl_chan_out(dl_chan),
  .bs_dl_base_out(dl_base),
  .bs_dl_frames_out(dl_frames),
  .bs_dl_stage_out(dl_stage),
  .bs_dl_ptsel_out(dl_ptsel),
  .bs_dl_seq_in(dl_seq),
  .bs_dl_armed_in(dl_armed),
  .bs_dl_tuned_in(dl_tuned),
  .bs_ext_off_in(ext_off),
  .bs_dl_loads_in(dl_loads),
  .bs_dl_pend_in(dl_pend),
  .bs_dl_slot_in(dl_slot)
`ifdef BSX_DLDBG
 ,.bs_dl_dbg_q_in(16'h0),
  .bs_dl_dbg_sf_in(16'h0),
  .bs_dl_dbg_fl_in(8'h0)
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

// fpga_bs_dl_set(): opcode 0xdc, ctl, chan lo/hi, base lo/mid/hi, frames lo/hi, 2 strobes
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

// fpga_bs_dl_dbg(): opcode 0xf8, then read seq, tuned lo, tuned hi, flags
reg [7:0] rd_b [1:4];
task mcu_dl_read;
  integer k;
  begin
    spi_strobe(1, 8'hf8, 1);
    rd_b[1] = spi_out;
    for (k = 2; k <= 4; k = k + 1) begin
      spi_strobe(0, 8'h00, k);
      rd_b[k] = spi_out;
    end
    spi_byte_cnt <= 0;
  end
endtask

// the 0xf8 read must report this channel and these flags (bit0 tuned to the armed
// channel, bit1 armed), and the drain seq must match the receiver's
task expect_lci(input [9:0] chan, input [1:0] fl, input [8*24-1:0] what);
  begin
    mcu_dl_read;
    // bit7 = this core reports fragment loads; bits 3-2 (pending, served slot) are tb_bsx_ahead's
    if ({rd_b[3][6:0], rd_b[2]} !== {5'b0, chan} || rd_b[3][7] !== ext_want || {rd_b[4][7:4], rd_b[4][1:0]} !== {4'b1000, fl}
        || rd_b[1] !== {6'b0, dl_seq}) begin
      errors = errors + 1;
      $display("ERROR: 0xf8 %0s: chan %03x flags %02x seq %02x (want %03x / %02x / %02x)",
               what, {rd_b[3], rd_b[2]}, rd_b[4], rd_b[1], chan, fl, dl_seq);
    end else
      $display("  0xf8 %0s: chan %03x flags %02x", what, chan, fl);
  end
endtask

// ---------------------------------------------------------------- fragments
localparam NFRAG = 4;
integer frag_len [0:NFRAG-1];
integer frag_off [0:NFRAG-1];
reg [7:0] frag_mem [0:65535];

function integer frames_of(input integer len);
  frames_of = (len + 21) / 22;
endfunction

// ---------------------------------------------------------------- bus tasks
// one B-bus access: address valid, read strobe, read end strobe (~1.4us apart in HW;
// shortened here, the FSM only cares about the strobe order)
task bus_read(input [23:0] a, output [7:0] v);
  begin
    @(posedge clk) addr <= a;
    repeat (3) @(posedge clk);
    rd_start <= 1; @(posedge clk) rd_start <= 0;
    @(posedge clk);
    // main.v serving: armed $218A/$218D latched (pard), armed $218B/$218C from the ring
    if (dl_armed && a[15:0] == 16'h218c) v = ring[dl_daddr];
    else if (dl_armed && a[15:0] == 16'h218b) v = pfx_srv;
    else if (pard_hit) v = pard_data;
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

// ---------------------------------------------------------------- MCU / host model
reg [1:0] seq_seen = 0;
integer staged = 0;
task stage_next;
  begin
    stage_next_frag(staged);
    staged = staged + 1;
  end
endtask
task stage_next_frag(input integer s);
  integer n, k;
  begin
    n = frames_of(frag_len[s]);
    for (k = 0; k < n*22; k = k + 1)
      ring[k] = (k < frag_len[s]) ? frag_mem[frag_off[s] + k] : 8'h00;
    for (k = 0; k < n; k = k + 1)
      ring[17'h08100 + k] = ((k == 0) ? 8'h10 : 8'h00) | ((k == n-1) ? 8'h80 : 8'h00);
    mcu_dl_set(8'h03, CHAN, 17'h0, n);   // arm + stage, as bsx_dl.c relays it
  end
endtask

// ---------------------------------------------------------------- Town model
reg [7:0] v, cnt, st;
reg [7:0] pfx [0:31];
reg [7:0] dg [0:65535];
integer dglen = 0, in_dg = 0, got = 0, batches = 0, dups = 0, end_seen = 0, orphans = 0;
integer guard;

task check_dg;
  integer k, ok, m, hit;
  begin
    // a completed group must be byte-exact to one of the fragments staged so far; the
    // next expected one advances the count, an earlier/repeated one is a carousel re-serve
    hit = -1;
    for (m = 0; m < staged && hit < 0; m = m + 1) begin
      ok = (dglen == frames_of(frag_len[m]) * 22);
      for (k = 0; ok && k < frag_len[m]; k = k + 1)
        if (dg[k] !== frag_mem[frag_off[m] + k]) ok = 0;
      if (ok) hit = m;
    end
    if (hit < 0) begin
      errors = errors + 1; $display("ERROR: a %0d-byte data group matches no staged fragment", dglen);
    end else if (hit == got) begin
      $display("  data group %0d: %0d bytes, byte-exact", hit, dglen);
      got = got + 1;
    end else begin
      dups = dups + 1; $display("  data group %0d received again (carousel)", hit);
    end
  end
endtask

initial begin
  for (i = 0; i < 131072; i = i + 1) ring[i] = 8'h00;
  frag_len[0] = 1000; frag_len[1] = 110; frag_len[2] = 33; frag_len[3] = 4000;
  j = 0;
  for (f = 0; f < NFRAG; f = f + 1) begin
    frag_off[f] = j;
    for (i = 0; i < frag_len[f]; i = i + 1) frag_mem[j + i] = (i * 7 + f * 31 + (i >> 3)) & 8'hff;
    j = j + frag_len[f];
  end

  repeat (10) @(posedge clk);
  expect_lci(10'h000, 2'b00, "at reset");
  // the Town tunes the Directory channel first: reported, not armed
  bus_write(24'h002188, 8'h24);
  bus_write(24'h002189, 8'h01);
  expect_lci(10'h124, 2'b00, "Directory, idle");
  // the host arms the receiver on the program channel (before the Town tunes)
  mcu_dl_set(8'h01, CHAN, 17'h0, 16'h0);
  expect_lci(10'h124, 2'b10, "Directory, armed");
  // the Town tunes stream 0 to the channel and enables both latches
  bus_write(24'h002188, CHAN[7:0]);
  bus_write(24'h002189, {6'b0, CHAN[9:8]});
  if (!dl_armed) begin errors = errors + 1; $display("ERROR: not armed after tuning"); end
  expect_lci(CHAN, 2'b11, "program channel");
  // a $2188 write alone does not retune (the channel latches on $2189)
  bus_write(24'h002188, 8'h77);
  expect_lci(CHAN, 2'b11, "after a lone $2188");
  bus_write(24'h002188, CHAN[7:0]);
  // stray reads with nothing advertised: must not move the ring pointer or the phase
  bus_read(24'h00218c, v);
  bus_read(24'h00218b, v);
  if (dl_daddr != 0 || dl_pidx != 0) begin errors = errors + 1; $display("ERROR: stray read moved the pointers"); end
  bus_write(24'h00218b, 8'h01);
  bus_write(24'h00218c, 8'h01);

  guard = 0;
  while (got < NFRAG && guard < 400) begin
    guard = guard + 1;
    // the MCU answers a drain notify with the next fragment
    if (dl_seq != seq_seen && staged < NFRAG) begin
      seq_seen = dl_seq;
      stage_next;
    end
    repeat (300) @(posedge clk);       // the BIOS polls once per frame: the pacer fills up
    if (guard == 40) expect_lci(CHAN, 2'b11, "mid-download");   // a read moves nothing
    bus_read(24'h00218a, v);           // queue count
    if (v[7]) begin errors = errors + 1; $display("ERROR: $218A bit 7 set (%02x)", v); end
    cnt = (v > 20) ? 20 : v;
    if (cnt != 0) begin
      batches = batches + 1;
      for (i = 0; i < cnt; i = i + 1) bus_read(24'h00218b, pfx[i]);
      bus_read(24'h00218d, st);         // status: OR of the prefixes read since the last read
      for (i = 0; i < cnt; i = i + 1) begin
        if (pfx[i] & 8'h10) begin
          if (in_dg) orphans = orphans + 1;   // an unfinished group is dropped, as the BIOS does
          in_dg = 1; dglen = 0;
        end
        for (j = 0; j < 22; j = j + 1) begin
          bus_read(24'h00218c, v);
          if (in_dg) begin dg[dglen] = v; dglen = dglen + 1; end
        end
        if (pfx[i] & 8'h80) begin
          if (!(st & 8'h80)) begin errors = errors + 1; $display("ERROR: Packet-End not in $218D (%02x)", st); end
          else end_seen = end_seen + 1;
          if (in_dg) check_dg;
          else orphans = orphans + 1;         // frames outside a group are ignored
          in_dg = 0;
        end
      end
    end
  end

  if (got != NFRAG) begin errors = errors + 1; $display("ERROR: only %0d of %0d fragments received", got, NFRAG); end
  // retune clears a staged fragment and the loaded one: stage one more, tune away and
  // back, and nothing may be advertised
  seq_seen = dl_seq;
  stage_next_frag(0);
  bus_write(24'h002189, 8'h00);
  if (dl_armed) begin errors = errors + 1; $display("ERROR: still armed after retune"); end
  expect_lci({2'b00, CHAN[7:0]}, 2'b10, "retuned away");
  bus_write(24'h002188, CHAN[7:0]);
  bus_write(24'h002189, {6'b0, CHAN[9:8]});
  expect_lci(CHAN, 2'b11, "tuned back");
  bus_write(24'h00218b, 8'h01);
  bus_write(24'h00218c, 8'h01);
  for (i = 0; i < 3; i = i + 1) begin
    repeat (300) @(posedge clk);
    bus_read(24'h00218a, v);
    if (v != 0) begin errors = errors + 1; $display("ERROR: a fragment staged before the retune was served (%0d)", v); end
  end
  // the host disarms: the channel is still reported, the flags drop
  mcu_dl_set(8'h00, 10'h0, 17'h0, 16'h0);
  expect_lci(CHAN, 2'b00, "disarmed");
  bus_write(24'h002197, 8'hff);
  ext_want = 1'b1;
  expect_lci(CHAN, 2'b00, "$2197 bit 7 set");
  bus_write(24'h002197, 8'h7f);
  ext_want = 1'b0;
  expect_lci(CHAN, 2'b00, "$2197 bit 7 clear");
  bus_write(24'h002197, 8'h80);
  ext_want = 1'b1;
  expect_lci(CHAN, 2'b00, "$2197 = $80");
  $display("batches=%0d fragments=%0d repeated=%0d packet-ends=%0d dropped=%0d", batches, got, dups, end_seen, orphans);
  if (errors == 0) $display("PASS");
  else $display("FAIL (%0d errors)", errors);
  $finish;
end

endmodule
