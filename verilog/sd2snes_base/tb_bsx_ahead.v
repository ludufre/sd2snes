`timescale 1ns / 1ps
// Testbench for the BS-X satellite receiver in bsx.v (BSX_RX), driven by the host that keeps
// the NEXT fragment staged (Link 0.13.1+).  tb_bsx_rx.v is the older one-behind host.
//
// The receiver counts every fragment it loads into the serve queue (opcode 0xf8 byte10) and
// reports in the flags byte (byte4) whether a staged fragment still waits (bit2), the ring
// slot of the loaded one (bit3) and that it has the counter (bit7).  The drain notify
// (byte1) keeps its old meaning: drained and nothing staged.
//
// The host model reads all of that by the REAL mcu_cmd.v and:
//   - on a program channel: after the Town's first request, stages the next position of the
//     carousel each time the load counter moves (nothing pending), into the slot that is NOT
//     being served, with that slot's own prefix table (ctl bit2, table at slot + 0x8100);
//     the drain notify alone also stages (the host was late, or a tune dropped the pending one);
//   - on the Directory channel (one data group): stages ONLY on the drain notify, never on a
//     load (re-staging on a load would never stop: each stage loads, each load re-stages).
//
// The program channel's PAGE is modelled too (main.v serves it from the page window while the
// receiver is not armed there): the wrapper of bsx_page_bytes with the head of fragment 0, and
// the queue at 0x32 = PAGEQ.  A Town that tunes before the host arms reads that page; with the
// idle page (queue 0, Link 0.13.3) it must read nothing.  -DPAGEQ=8'h14 is the old page: the
// test must then fail (the Town takes the page for data groups, as the Mk.III showed).
//
// Checks: before the arm, a Town tuned to the program channel gets no frame from its page;
// the program's data groups arrive byte-exact, in carousel order, each exactly once
// per pass and with no re-serve in between (no drain notify after the first request: the
// next one was always staged in time), across fragments of different frame counts (a shared
// prefix table would move the streaming fragment's Packet-End); the load counter matches the
// loads the host saw; the flags follow the pending fragment; a retune drops the pending one
// (flag clears, no load), and the request after it is a drain notify; on the Directory the
// host stages exactly once per drain notify and every notify is answered.
//
// Run (bsx.v FIRST), one per view:
//   iverilog -g2005 -DMK3 -o tb_bsx_ahead bsx.v mcu_cmd.v clk_test.v tb_bsx_ahead.v && vvp tb_bsx_ahead
//   iverilog -g2005 -DMK2 -DBSX_MK2 -o tb_bsx_ahead bsx.v mcu_cmd.v clk_test.v tb_bsx_ahead.v && vvp tb_bsx_ahead
module tb_bsx_ahead;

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
`ifndef HLAG
 `define HLAG 1
`endif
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
localparam NFRAG = 5;
integer frag_len [0:NFRAG-1];
integer frag_off [0:NFRAG-1];
reg [7:0] frag_mem [0:65535];
localparam DIRLEN = 700;
reg [7:0] dir_mem [0:1023];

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
reg [1:0] h_seq = 0;       // last drain notify seen
reg [7:0] h_loads = 0;     // last load count seen
integer   h_started = 0;   // the Town asked since the arm
integer   h_pend = 0;      // the host staged one it has not seen loaded
integer   h_pos = 0;       // next carousel position to stage
integer   h_stages = 0, h_loads_seen = 0, h_needs = 0, h_needs_after = 0;
integer   h_dir = 0;       // 1 = Directory channel (stage only on the drain notify)
integer   h_lag = 0;       // polls to wait before staging (models the USB write)
reg [7:0] h_ctl = 8'h07;   // arm | stage | the slot's own prefix table
integer   staged_frag [0:4095];   // which fragment each stage carried, for the checker
integer   n_staged = 0;

task write_frag(input integer fr, input integer slot);
  integer n, k, base, len;
  begin
    base = slot ? 32'h10000 : 0;
    len = h_dir ? DIRLEN : frag_len[fr];
    n = frames_of(len);
    for (k = 0; k < n*22; k = k + 1)
      ring[base + k] = (k < len) ? (h_dir ? dir_mem[k] : frag_mem[frag_off[fr] + k]) : 8'h00;
    for (k = 0; k < n; k = k + 1)
      ring[base + 17'h08100 + k] = ((k == 0) ? 8'h10 : 8'h00) | ((k == n-1) ? 8'h80 : 8'h00);
    // the rest of the slot's table is left as it was (the host rewrites only `frames` bytes)
    mcu_dl_set(h_ctl, h_dir ? DIRCH : CHAN, base[16:0], n[15:0]);
    staged_frag[n_staged] = h_dir ? -1 : fr;
    n_staged = n_staged + 1;
    h_stages = h_stages + 1;
  end
endtask

task host_turn;
  reg need, pend, slotb, ahead;
  reg [7:0] ld;
  integer slot;
  begin
    mcu_dl_read;
    if (rd_b[10] !== dl_loads) begin errors = errors + 1; $display("ERROR: 0xf8 byte10 %02x, loads %02x", rd_b[10], dl_loads); end
    ahead = rd_b[4][7];
    pend  = rd_b[4][2];
    slotb = rd_b[4][3];
    if (!ahead) begin errors = errors + 1; $display("ERROR: flags %02x without bit7", rd_b[4]); end
    if (pend !== dl_pend) begin errors = errors + 1; $display("ERROR: flags pending %0d, receiver %0d", pend, dl_pend); end
    ld = rd_b[10];
    need = rd_b[1][1:0] != h_seq;
    if (need) begin
      h_seq = rd_b[1][1:0];
      h_needs = h_needs + 1;
      if (h_started && !h_dir) h_needs_after = h_needs_after + 1;
      h_started = 1;
      if (!pend) h_pend = 0;          // what was pending is gone (or there was none)
    end
    if (ld != h_loads) begin
      if (((ld - h_loads) & 8'hff) != 1) begin errors = errors + 1; $display("ERROR: loads jumped %02x -> %02x", h_loads, ld); end
      h_loads_seen = h_loads_seen + ((ld - h_loads) & 8'hff);
      h_loads = ld;
      h_pend = 0;
      h_started = 1;
    end
    slot = slotb ? 0 : 1;             // never the slot being served
    if (h_dir) begin
      if (need) write_frag(0, slot);  // a request, and only a request, re-stages the Directory
    end else if (h_started && !pend && !h_pend) begin
      if (h_lag > 0) h_lag = h_lag - 1;
      else begin
        write_frag(h_pos % NFRAG, slot);
        h_pos = h_pos + 1;
        h_pend = 1;
        // the next stage comes a poll after its load: the 333-byte fragment (16 frames) is
        // served in ONE VBlank at 20 frames per batch, so a host two polls late re-serves it
        // once (a carousel repeat, which tb_bsx_rx.v covers); this bench is the in-time host
        h_lag = `HLAG;
      end
    end
  end
endtask

// ---------------------------------------------------------------- Town model
reg [7:0] v, cnt, st;
reg [7:0] pfx [0:31];
reg [7:0] dg [0:65535];
integer dglen = 0, in_dg = 0, got = 0, dir_got = 0, batches = 0, orphans = 0, guard;
integer expect_frag = 0;
integer i, j;

task check_dg;
  integer k, ok, fr;
  begin
    if (h_dir) begin
      ok = (dglen == frames_of(DIRLEN) * 22);
      for (k = 0; ok && k < DIRLEN; k = k + 1) if (dg[k] !== dir_mem[k]) ok = 0;
      if (!ok) begin errors = errors + 1; $display("ERROR: Directory data group corrupt (%0d bytes)", dglen); end
      else dir_got = dir_got + 1;
    end else begin
      fr = expect_frag % NFRAG;
      ok = (dglen == frames_of(frag_len[fr]) * 22);
      for (k = 0; ok && k < frag_len[fr]; k = k + 1) if (dg[k] !== frag_mem[frag_off[fr] + k]) ok = 0;
      if (!ok) begin
        errors = errors + 1;
        $display("ERROR: data group %0d expected fragment %0d (%0d bytes), got %0d bytes", got, fr, frag_len[fr], dglen);
      end else
        $display("  data group %0d: fragment %0d, %0d bytes, byte-exact (loads %0d)", got, fr, dglen, dl_loads);
      expect_frag = expect_frag + 1;
      got = got + 1;
    end
  end
endtask

// one BIOS poll: a batch of up to 20 frames
task town_frame;
  begin
    repeat (300) @(posedge clk);
    bus_read(24'h00218a, v);
    if (v[7]) begin errors = errors + 1; $display("ERROR: $218A bit 7 set (%02x)", v); end
    cnt = (v > 20) ? 20 : v;
    if (cnt != 0) begin
      batches = batches + 1;
      for (i = 0; i < cnt; i = i + 1) bus_read(24'h00218b, pfx[i]);
      bus_read(24'h00218d, st);
      for (i = 0; i < cnt; i = i + 1) begin
        if (pfx[i] & 8'h10) begin
          if (in_dg) orphans = orphans + 1;
          in_dg = 1; dglen = 0;
        end
        for (j = 0; j < 22; j = j + 1) begin
          bus_read(24'h00218c, v);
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

integer f, k0, loads0;
initial begin
  for (i = 0; i < 131072; i = i + 1) ring[i] = 8'h00;
  // different frame counts (the last one short), so a shared prefix table would break
  frag_len[0] = 4000; frag_len[1] = 4000; frag_len[2] = 1500; frag_len[3] = 4000; frag_len[4] = 333;
  j = 0;
  for (f = 0; f < NFRAG; f = f + 1) begin
    frag_off[f] = j;
    for (i = 0; i < frag_len[f]; i = i + 1) frag_mem[j + i] = (i * 13 + f * 57 + (i >> 4)) & 8'hff;
    j = j + frag_len[f];
  end
  for (i = 0; i < DIRLEN; i = i + 1) dir_mem[i] = (i * 3 + 101) & 8'hff;
  // the program channel's page (bsx_page_bytes): wrapper, queue, prefixes 10 90.., head of fragment 0
  for (i = 0; i < 512; i = i + 1) page[i] = 8'h00;
  page[0] = "B"; page[1] = "S"; page[2] = "X"; page[3] = " ";
  page[9'h32] = `PAGEQ; page[9'h33] = 8'h10;
  for (i = 0; i < 9; i = i + 1) page[9'h34 + i] = 8'h90;
  for (i = 0; i < 440; i = i + 1) page[9'h48 + i] = frag_mem[i];

  repeat (10) @(posedge clk);
  // ---- the race of the Mk.III: the Town tunes the program channel BEFORE the host arms the
  // receiver there (it was still armed on the Directory).  Its page must give it nothing.
  mcu_dl_set(8'h01, DIRCH, 17'h0, 16'h0);         // armed on the Directory
  tune(CHAN);
  if (dl_armed) begin errors = errors + 1; $display("ERROR: armed on the program channel before the arm"); end
  for (guard = 0; guard < 12; guard = guard + 1) town_frame;
  if (batches != 0 || got != 0) begin
    errors = errors + 1;
    $display("ERROR: the page gave the Town %0d batches (%0d data groups) before the arm", batches, got);
  end else
    $display("  tuned before the arm: the page gave nothing (queue %02x)", `PAGEQ);
  in_dg = 0; got = 0; expect_frag = 0;
  // ---- program channel, the host one ahead (the arm comes after the Town's tune)
  mcu_dl_set(8'h01, CHAN, 17'h0, 16'h0);          // arm, nothing staged
  mcu_dl_read; h_seq = rd_b[1][1:0]; h_loads = rd_b[10];   // the host's baseline at the arm
  if (rd_b[4] !== 8'h83) begin errors = errors + 1; $display("ERROR: flags after the arm %02x (want 83)", rd_b[4]); end
  guard = 0;
  while (got < 2 * NFRAG + 2 && guard < 3000) begin
    guard = guard + 1;
    host_turn;
    town_frame;
  end
  if (got < 2 * NFRAG + 2) begin errors = errors + 1; $display("ERROR: only %0d data groups in %0d polls", got, guard); end
  if (h_needs != 1) begin
    errors = errors + 1;
    $display("ERROR: %0d drain notifies (%0d after the first request): the next fragment was not staged in time", h_needs, h_needs_after);
  end
  if (h_loads_seen + (dl_pend ? 1 : 0) != h_stages - (h_pend && !dl_pend ? 1 : 0)) begin
    errors = errors + 1; $display("ERROR: %0d loads seen for %0d stages", h_loads_seen, h_stages);
  end
  $display("program: %0d data groups, %0d stages, %0d loads, %0d drain notifies, %0d batches", got, h_stages, h_loads_seen, h_needs, batches);

  // ---- a retune drops the pending fragment: no load, the flag clears, a request follows
  // (wait for one to be pending first)
  guard = 0;
  while (!dl_pend && guard < 50) begin guard = guard + 1; host_turn; town_frame; end
  if (!dl_pend) begin errors = errors + 1; $display("ERROR: nothing pending before the retune"); end
  loads0 = dl_loads;
  bus_write(24'h002189, 8'h00);                   // tune away
  mcu_dl_read;
  if (rd_b[4][2] || rd_b[10] != loads0) begin
    errors = errors + 1; $display("ERROR: after a retune: flags %02x loads %02x (was %02x)", rd_b[4], rd_b[10], loads0);
  end
  tune(CHAN);
  k0 = h_needs;
  expect_frag = h_pos;                            // what the request will stage (a new position)
  h_pend = 1;                                     // the host still thinks it is pending
  in_dg = 0;
  guard = 0;
  while (h_needs == k0 && guard < 20) begin guard = guard + 1; host_turn; town_frame; end
  if (h_needs == k0) begin errors = errors + 1; $display("ERROR: no request after the retune"); end
  // and the host recovers: the next data group arrives whole
  k0 = got;
  guard = 0;
  while (got == k0 && guard < 200) begin guard = guard + 1; host_turn; town_frame; end
  if (got == k0) begin errors = errors + 1; $display("ERROR: no data group after the retune"); end

  // ---- the Directory: one data group, re-staged only on a request
  h_dir = 1;
  mcu_dl_set(8'h01, DIRCH, 17'h0, 16'h0);
  tune(DIRCH);
  in_dg = 0;
  mcu_dl_read; h_seq = rd_b[1][1:0]; h_loads = rd_b[10];
  k0 = h_stages; f = h_needs;
  for (guard = 0; guard < 400; guard = guard + 1) begin host_turn; town_frame; end
  if (h_stages - k0 != h_needs - f) begin
    errors = errors + 1; $display("ERROR: Directory: %0d stages for %0d requests", h_stages - k0, h_needs - f);
  end
  if (dir_got < 4) begin errors = errors + 1; $display("ERROR: Directory delivered only %0d times", dir_got); end
  $display("Directory: %0d data groups, %0d stages, %0d requests", dir_got, h_stages - k0, h_needs - f);
  // the Town stops reading: nothing more is staged
  k0 = h_stages;
  for (guard = 0; guard < 40; guard = guard + 1) begin host_turn; repeat (300) @(posedge clk); end
  if (h_stages != k0) begin errors = errors + 1; $display("ERROR: Directory re-staged with the Town idle"); end

  mcu_dl_set(8'h00, 10'h0, 17'h0, 16'h0);
  mcu_dl_read;
  if (rd_b[4][1:0] !== 2'b00) begin errors = errors + 1; $display("ERROR: flags after disarm %02x", rd_b[4]); end
  $display("orphans=%0d", orphans);
  if (errors == 0) $display("PASS");
  else $display("FAIL (%0d errors)", errors);
  $finish;
end

endmodule
