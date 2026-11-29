`timescale 1ns / 1ps
// Testbench for the Link Play window of the gsu core (address.v under LPMAP).
//
// Compares address.v against the address.v of the commit before the map (address_h, made
// by tb_lp_run.sh from git), EXHAUSTIVELY over the 24-bit SNES address space:
//   - map closed (and, without LPMAP, always): every output identical to the old core,
//     with snescmd_unlock 0 and 1;
//   - map open (Ex_rd + Ex_wr): $E0-$EF -> PSRAM $E8-$EF (bit 19 set), IS_PATCH and
//     ROM_HIT/IS_WRITABLE set, IS_SAVERAM clear; every other address identical to the old
//     core; with snescmd_unlock the window still wins in $E0-$EF;
// plus a table of named cases (rd-only, wr-only, $F0-$FF and $60-$7D stay GSU RAM,
// $C0-$DF ROM, the $2C00 twin, $2BB2 vs $2DB2).
//
// Run (tb_lp_run.sh does all of this):
//   iverilog -g2012 -DMK3 [-DLPMAP] -o tb_lp_window address.v $TB_BUILD/address_h.v tb_lp_window.v
module tb_lp_window;

reg  [23:0] a;
reg         romsel_n;
reg         unlock;
reg         ex_rd, ex_wr, cmd_rd, cmd_wr, we_early;
reg  [23:0] SAVERAM_MASK = 24'h00FFFF;
reg  [23:0] ROM_MASK     = 24'h1FFFFF;

wire [23:0] n_rom_addr, h_rom_addr;
wire n_rom_hit, n_is_saveram, n_is_rom, n_is_writable, n_is_patch, n_ss, n_msu, n_213f, n_2100;
wire n_cmd, n_nmicmd, n_rv, n_b1, n_b2, n_b3, n_gsu;
wire h_rom_hit, h_is_saveram, h_is_rom, h_is_writable, h_is_patch, h_ss, h_msu, h_213f, h_2100;
wire h_cmd, h_nmicmd, h_rv, h_b1, h_b2, h_b3, h_gsu;
`ifdef LPMAP
wire n_lpwin, n_map_enable, n_cmd_lo;
`endif

address dut(
  .CLK(1'b0), .featurebits(16'h0018), .MAPPER(3'b000), .SNES_ADDR(a), .SNES_PA(a[7:0]),
  .SNES_ROMSEL(romsel_n), .ROM_ADDR(n_rom_addr), .ROM_HIT(n_rom_hit), .IS_SAVERAM(n_is_saveram),
  .IS_ROM(n_is_rom), .IS_WRITABLE(n_is_writable), .IS_PATCH(n_is_patch), .gsu_ss_enable(n_ss),
  .SAVERAM_MASK(SAVERAM_MASK), .ROM_MASK(ROM_MASK), .msu_enable(n_msu), .r213f_enable(n_213f),
  .r2100_hit(n_2100), .snescmd_enable(n_cmd), .nmicmd_enable(n_nmicmd),
  .return_vector_enable(n_rv), .branch1_enable(n_b1), .branch2_enable(n_b2),
  .branch3_enable(n_b3), .gsu_enable(n_gsu),
`ifdef LPMAP
  .map_Ex_rd(ex_rd), .map_Ex_wr(ex_wr), .map_cmd_any(cmd_rd | cmd_wr),
  .SNES_WRITE_early(we_early), .IS_LPWIN(n_lpwin), .map_enable(n_map_enable),
  .snescmd_enable_lo(n_cmd_lo),
`endif
  .snescmd_unlock(unlock)
);

address_h old(
  .CLK(1'b0), .featurebits(16'h0018), .MAPPER(3'b000), .SNES_ADDR(a), .SNES_PA(a[7:0]),
  .SNES_ROMSEL(romsel_n), .ROM_ADDR(h_rom_addr), .ROM_HIT(h_rom_hit), .IS_SAVERAM(h_is_saveram),
  .IS_ROM(h_is_rom), .IS_WRITABLE(h_is_writable), .IS_PATCH(h_is_patch), .gsu_ss_enable(h_ss),
  .SAVERAM_MASK(SAVERAM_MASK), .ROM_MASK(ROM_MASK), .msu_enable(h_msu), .r213f_enable(h_213f),
  .r2100_hit(h_2100), .snescmd_enable(h_cmd), .nmicmd_enable(h_nmicmd),
  .return_vector_enable(h_rv), .branch1_enable(h_b1), .branch2_enable(h_b2),
  .branch3_enable(h_b3), .gsu_enable(h_gsu),
  .snescmd_unlock(unlock)
);

// the SNES' /ROMSEL: low for $00-$3F/$80-$BF:8000-FFFF and $40-$7D/$C0-$FF:0000-FFFF
function romsel_of(input [23:0] x);
  romsel_of = ~( (x[22] & ~(x[23:17] == 7'b0111111)) | x[15] );
endfunction

wire [13:0] n_flags = {n_rom_hit, n_is_saveram, n_is_rom, n_is_writable, n_is_patch, n_ss, n_msu,
                       n_213f, n_2100, n_nmicmd, n_rv, n_b1, n_b2, n_b3};
`ifdef GSU_LP
// gsulp: no savestate scan window (gsu_ss_enable is 0); the rest as the old core
wire h_ss_eff = 1'b0;
`else
wire h_ss_eff = h_ss;
`endif
wire [13:0] h_flags = {h_rom_hit, h_is_saveram, h_is_rom, h_is_writable, h_is_patch, h_ss_eff, h_msu,
                       h_213f, h_2100, h_nmicmd, h_rv, h_b1, h_b2, h_b3};

integer errors = 0, checked = 0;
task fail(input [8*64:1] what);
  begin
    errors = errors + 1;
    if (errors < 20)
      $display("ERROR %0s: a=%06x unlock=%b map=%b%b%b%b we=%b | rom %06x/%06x flags %b/%b cmd %b/%b gsu %b/%b",
               what, a, unlock, ex_rd, ex_wr, cmd_rd, cmd_wr, we_early,
               n_rom_addr, h_rom_addr, n_flags, h_flags, n_cmd, h_cmd, n_gsu, h_gsu);
  end
endtask

// one address with the map closed: everything as the old core
task same_as_old;
  begin
    if (n_rom_addr !== h_rom_addr || n_flags !== h_flags || n_cmd !== h_cmd || n_gsu !== h_gsu)
      fail("closed!=old");
`ifdef LPMAP
    if (n_lpwin !== 1'b0) fail("lpwin closed");
    if (n_cmd_lo !== h_cmd) fail("cmd_lo");
    if (n_map_enable !== (~a[22] & (a[15:0] == 16'h2BB2))) fail("map_enable");
`endif
    checked = checked + 1;
  end
endtask

`ifdef LPMAP
// one address with Ex open (rd and wr): the window in $E0-$EF, the old core elsewhere
task open_window(input [23:0] x);
  reg in_win;
  begin
    in_win = (x[23:20] == 4'hE);
    if (in_win) begin
      if (n_rom_addr !== {x[23:20], 1'b1, x[18:0]}) fail("win addr");
      if (!(n_lpwin && n_is_patch && n_rom_hit && n_is_writable && !n_is_saveram && n_is_rom)) fail("win flags");
    end else begin
      if (n_rom_addr !== h_rom_addr || n_flags !== h_flags || n_gsu !== h_gsu) fail("open!=old outside");
      if (n_lpwin !== 1'b0) fail("lpwin outside");
    end
    // the BRAM enables do not depend on Ex
    if (n_cmd_lo !== h_cmd) fail("cmd_lo open");
    checked = checked + 1;
  end
endtask
`endif

integer i, xi;
reg [23:0] x;
initial begin
  {ex_rd, ex_wr, cmd_rd, cmd_wr} = 4'b0000; we_early = 1'b1; unlock = 1'b0;

  // ---- exhaustive: map closed, unlock 0 and 1, both /WR phases
  for (i = 0; i < 2; i = i + 1) begin
    unlock = i[0]; we_early = ~i[0];   // we_early has no effect with the map closed
    for (xi = 0; xi < 32'h1000000; xi = xi + 1) begin
      x = xi[23:0]; a = x; romsel_n = romsel_of(x); #1;
      same_as_old;
    end
  end
  $display("closed map: %0d address cases identical to the old core", checked);

`ifdef LPMAP
  // ---- exhaustive: map open (Ex rd+wr, cmd both), unlock 0 and 1, both /WR phases
  {ex_rd, ex_wr, cmd_rd, cmd_wr} = 4'b1111;
  for (i = 0; i < 2; i = i + 1) begin
    unlock = i[0]; we_early = ~i[0];   // rd+wr open: both /WR phases are the window
    for (xi = 0; xi < 32'h1000000; xi = xi + 1) begin
      x = xi[23:0]; a = x; romsel_n = romsel_of(x); #1;
      open_window(x);
    end
  end
  $display("open map: %0d address cases checked", checked);

  // ---- named cases
  {ex_rd, ex_wr, cmd_rd, cmd_wr} = 4'b1100; unlock = 0; we_early = 1;
  a = 24'hE00000; romsel_n = romsel_of(a); #1; if (n_rom_addr !== 24'hE80000) fail("E00000");
  a = 24'hE7FFFF; romsel_n = romsel_of(a); #1; if (n_rom_addr !== 24'hEFFFFF) fail("E7FFFF");
  a = 24'hE81234; romsel_n = romsel_of(a); #1; if (n_rom_addr !== 24'hE81234) fail("E81234");
  a = 24'hEF8000; romsel_n = romsel_of(a); #1; if (n_rom_addr !== 24'hEF8000) fail("EF8000");
  a = 24'hE02103; romsel_n = romsel_of(a); #1; if (n_rom_addr !== 24'hE82103) fail("E02103");
  // $F0-$FF and $60-$7D stay the GSU RAM ($E00000 + offset & mask)
  a = 24'hF01234; romsel_n = romsel_of(a); #1;
  if (!(n_is_saveram && !n_is_patch && n_rom_addr == 24'hE01234)) fail("F0 = GSU RAM");
  a = 24'hFB4567; romsel_n = romsel_of(a); #1;
  if (!(n_is_saveram && !n_is_patch && n_rom_addr == (24'hE00000 + (24'h014567 & SAVERAM_MASK)))) fail("FB = GSU RAM");
  a = 24'h701234; romsel_n = romsel_of(a); #1;
  if (!(n_is_saveram && !n_is_patch && n_rom_addr == 24'hE01234)) fail("70 = GSU RAM");
  a = 24'h7D0010; romsel_n = romsel_of(a); #1; if (!(n_is_saveram && !n_is_patch)) fail("7D = GSU RAM");
  // $C0-$DF: ROM
  a = 24'hC08000; romsel_n = romsel_of(a); #1;
  if (!(n_is_rom && !n_is_patch && !n_is_saveram && n_rom_addr == 24'h008000)) fail("C0 = ROM");
  a = 24'hDFFFFF; romsel_n = romsel_of(a); #1; if (n_rom_addr !== (24'h1FFFFF & ROM_MASK)) fail("DF = ROM");
  // rd-only: a write (we_early = 0) falls on the GSU RAM mirror, a read on the window
  {ex_rd, ex_wr} = 2'b10;
  a = 24'hE01000; romsel_n = romsel_of(a);
  we_early = 1; #1; if (!(n_lpwin && n_rom_addr == 24'hE81000)) fail("rd-only read");
  we_early = 0; #1; if (!(!n_lpwin && n_is_saveram && n_rom_addr == 24'hE01000)) fail("rd-only write");
  // wr-only: the reverse
  {ex_rd, ex_wr} = 2'b01;
  we_early = 0; #1; if (!(n_lpwin && n_rom_addr == 24'hE81000)) fail("wr-only write");
  we_early = 1; #1; if (!(!n_lpwin && n_is_saveram && n_rom_addr == 24'hE01000)) fail("wr-only read");
  // the window wins over the hook's identity map; without the map the identity stays
  {ex_rd, ex_wr} = 2'b11; unlock = 1; we_early = 1;
  a = 24'hE01234; romsel_n = romsel_of(a); #1; if (n_rom_addr !== 24'hE81234) fail("win over hook");
  a = 24'hC01234; romsel_n = romsel_of(a); #1; if (!(n_is_patch && n_rom_addr == 24'hC01234)) fail("hook C0 identity");
  a = 24'hF21234; romsel_n = romsel_of(a); #1; if (!(n_is_patch && n_rom_addr == 24'hF21234)) fail("hook F2 identity");
  {ex_rd, ex_wr} = 2'b00;
  a = 24'hE01234; romsel_n = romsel_of(a); #1; if (!(n_is_patch && n_rom_addr == 24'hE01234)) fail("hook E0 identity");
  unlock = 0;
  // BRAM: the twin only with a cmd bit; cheat.v's enable never sees it
  {ex_rd, ex_wr, cmd_rd, cmd_wr} = 4'b0000;
  a = 24'h002C10; romsel_n = romsel_of(a); #1; if (n_cmd !== 1'b0 || n_cmd_lo !== 1'b0) fail("twin closed");
  a = 24'h002A10; romsel_n = romsel_of(a); #1; if (n_cmd !== 1'b1 || n_cmd_lo !== 1'b1) fail("2A10 closed");
  {cmd_rd, cmd_wr} = 2'b10;
  a = 24'h002C10; romsel_n = romsel_of(a); #1; if (n_cmd !== 1'b1 || n_cmd_lo !== 1'b0) fail("twin cmd_rd");
  {cmd_rd, cmd_wr} = 2'b01;
  a = 24'h802DFF; romsel_n = romsel_of(a); #1; if (n_cmd !== 1'b1 || n_cmd_lo !== 1'b0) fail("twin cmd_wr bank 80");
  a = 24'h402C10; romsel_n = romsel_of(a); #1; if (n_cmd !== 1'b0) fail("twin bank 40");
  a = 24'h002E00; romsel_n = romsel_of(a); #1; if (n_cmd !== 1'b0) fail("2E00");
  a = 24'h0029FF; romsel_n = romsel_of(a); #1; if (n_cmd !== 1'b0) fail("29FF");
  // $2BB2 is the register, $2DB2 never
  a = 24'h002BB2; romsel_n = romsel_of(a); #1; if (n_map_enable !== 1'b1) fail("2BB2");
  a = 24'h802BB2; romsel_n = romsel_of(a); #1; if (n_map_enable !== 1'b1) fail("802BB2");
  a = 24'h002DB2; romsel_n = romsel_of(a); #1; if (n_map_enable !== 1'b0) fail("2DB2");
  a = 24'h402BB2; romsel_n = romsel_of(a); #1; if (n_map_enable !== 1'b0) fail("402BB2");
  $display("named cases done");
`endif

  if (errors == 0) $display("PASS tb_lp_window (%0d checks)", checked);
  else             $display("FAIL tb_lp_window: %0d errors", errors);
  $finish;
end

endmodule
