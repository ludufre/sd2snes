`timescale 1ns/1ps
// tb_bsx_packwr: the base-unit Memory Pack write path of the BS-X cart (BSX_PACKWR) through the
// REAL main.v, the way the Town saves a dest 2/3 download: MCC $0C (flash write enable) + $0E
// (commit), a block erase ($20 at the command port, $D0 at the block address) polled on the status
// byte until ready, then the program bytes ($10 + byte at the target address) across the banks of
// a 512 KB program ($C4-$CB), with a $FF byte that must keep what the flash held (the AND of a
// real flash) and a chip erase ($A7/$D0) at the end.  The decoupled write lands through the CTX
// engine in the writable pack at 0x400000 + (address & 0xFFFFF); the base unit's PSRAM at
// 0x500000 and every other pack block must stay as they were.
//
// The PSRAM model covers 0x400000-0x5FFFFF and fails on any write outside it.  The DCM and the
// block RAMs are behavioural stubs (tb_stubs below); the rest is the synthesized source.
//
// Run (bsx.v FIRST: it sets the BSX_* macros), one per view:
//   S="bsx.v address.v cheat.v clk_test.v ctx.v dac.v dma.v rtc.v srtc.v main.v mcu_cmd.v msu.v sd_dma.v spi.v sfxdma.v"
//   iverilog -g2005 -DMK2 -DBSX_MK2 -o tb_bsx_packwr $S tb_bsx_packwr.v && vvp -n tb_bsx_packwr
//   iverilog -g2005 -DMK3 ...  (the mk3 base core, same path)
// -DCHIP adds the chip erase (~200 ms of bus time: about an hour of simulation; without it ~6 min).
// Without BSX_PACKWR (the mk2 BS-X core before it) the test must FAIL: only bank $C0 is a flash
// window there and nobody erases the base-unit pack.
module tb_bsx_packwr;

// ---- clocks: CLK2 ~86 MHz (mk2 DCM output; the stub passes CLKIN through), SNES master 21.477 MHz
reg clk = 0;    always #5.82 clk = ~clk;
reg sysclk = 0; always #23.28 sysclk = ~sysclk;

// ---- SNES bus
reg  [23:0] s_addr = 24'h7e0000;
reg         s_rd = 1, s_wr = 1, s_cpuclk = 0;
reg  [7:0]  s_wdata = 8'h00;
reg         s_drive = 0;
wire [7:0]  SNES_DATA;
assign SNES_DATA = s_drive ? s_wdata : 8'bz;
// /ROMSEL: low for $40-$7D, $C0-$FF and $8000-$FFFF elsewhere ($7E/$7F excepted)
wire romsel = ~(((s_addr[22] | s_addr[15]) & (s_addr[23:17] != 7'b0111111)));

// ---- PSRAM (16 bit, word address).  0x400000-0x5FFFFF only.
wire [15:0] ROM_DATA;
`ifdef MK2
wire [22:0] ROM_ADDR;
wire [23:0] rom_byte_addr = {ROM_ADDR, 1'b0};
`else
wire [21:0] ROM_ADDR;
wire ROM_1CE, ROM_2CE, ROM_ZZ;
wire [23:0] rom_byte_addr = {ROM_ADDR, ROM_1CE, 1'b0};    // ROM_1CE = ROM_ADDR22 (main.v)
`endif
wire ROM_OE, ROM_WE, ROM_BHE, ROM_BLE;
reg  [7:0] mem [0:24'h1fffff];
wire in_win = (rom_byte_addr[23:21] == 3'b010);   // 0x400000-0x5FFFFF
wire [20:0] wi = rom_byte_addr[20:0];
// read data with a weak driver: the FPGA's own (strong) drive wins during its writes
assign (weak1, weak0) ROM_DATA = in_win ? {mem[{wi[20:1],1'b0}], mem[{wi[20:1],1'b1}]} : 16'h0000;
integer stray = 0;
always @(negedge clk) if(!ROM_WE) begin
  if(!in_win) begin
    if(stray < 5) $display("FAIL stray PSRAM write at %06X (data %04X BHE %b BLE %b)", rom_byte_addr, ROM_DATA, ROM_BHE, ROM_BLE);
    stray = stray + 1;
  end else begin
    if(!ROM_BHE) mem[{wi[20:1],1'b0}] = ROM_DATA[15:8];
    if(!ROM_BLE) mem[{wi[20:1],1'b1}] = ROM_DATA[7:0];
  end
end

wire SPI_MISO, SD_CMD, SD_CLK;
wire [7:0] RAM_DATA;

main dut(
`ifdef MK2
  .ROM_ADDR(ROM_ADDR), .ROM_CE(), .MCU_OVR(1'b1), .p113_out(),
`endif
`ifdef MK3
  .SNES_CIC_CLK(1'b0), .ROM_ADDR(ROM_ADDR), .ROM_1CE(ROM_1CE), .ROM_2CE(ROM_2CE), .ROM_ZZ(ROM_ZZ),
  .PM6_out(), .PN6_out(), .PT5_in(1'b0),
`endif
  .CLKIN(clk),
  .SNES_ADDR_IN(s_addr), .SNES_READ_IN(s_rd), .SNES_WRITE_IN(s_wr), .SNES_ROMSEL_IN(romsel),
  .SNES_DATA(SNES_DATA), .SNES_CPU_CLK_IN(s_cpuclk), .SNES_REFRESH(1'b0), .SNES_IRQ(),
  .SNES_DATABUS_OE(), .SNES_DATABUS_DIR(), .SNES_SYSCLK(sysclk),
  .SNES_PA_IN(8'hff), .SNES_PARD_IN(1'b1), .SNES_PAWR_IN(1'b1),
  .ROM_DATA(ROM_DATA), .ROM_OE(ROM_OE), .ROM_WE(ROM_WE), .ROM_BHE(ROM_BHE), .ROM_BLE(ROM_BLE),
  .RAM_DATA(RAM_DATA), .RAM_ADDR(), .RAM_OE(), .RAM_WE(),
  .SPI_MOSI(1'b0), .SPI_MISO(SPI_MISO), .SPI_SS(1'b1), .SPI_SCK(1'b0),
  .MCU_RDY(), .DAC_MCLK(), .DAC_LRCK(), .DAC_SDOUT(),
  .SD_DAT(4'hf), .SD_CMD(SD_CMD), .SD_CLK(SD_CLK)
);

// ---- one S-CPU cycle of 8 master clocks (~372 ns): address phase with PHI2 low, data phase high
// The data bus keeps the last written byte until something else drives it (nobody drives the
// cart bus after a write; main.v samples the live pins at SNES_WR_end, ~6 CLK2 after /WR rises),
// so a write's byte is held through the following idle cycles and dropped by the next read.
task cyc(input [23:0] a, input w, input r, input [7:0] d); begin
  s_addr = a; s_cpuclk = 0; if(r) s_drive = 0;
  #186; s_cpuclk = 1;
  if(w) begin s_wdata = d; s_drive = 1; end
  #14;  if(w) s_wr = 0; if(r) s_rd = 0;
  #150; s_wr = 1; s_rd = 1;
  #22;  // data hold past /WR
end endtask
task idle(input integer n); integer i; begin for(i=0;i<n;i=i+1) cyc(24'h7e0000, 0, 0, 8'h00); end endtask
task wr(input [23:0] a, input [7:0] d); begin cyc(a, 1, 0, d); idle(2); end endtask
reg [7:0] rdv;
task rd(input [23:0] a); begin
  s_addr = a; s_cpuclk = 0; s_drive = 0; #186; s_cpuclk = 1; #14; s_rd = 0; #140; rdv = SNES_DATA; #10; s_rd = 1; #22; idle(2);
end endtask
// wait for the flash status ready ($80) after an erase, like the BIOS: poll the block address
integer polls;
task wait_ready(input [23:0] a, input integer maxpolls); begin
  polls = 0; rd(a);
  while(rdv !== 8'h80 && polls < maxpolls) begin rd(a); polls = polls + 1; end
  if(rdv !== 8'h80) begin $display("FAIL status never ready at %06X (%02X)", a, rdv); errors = errors + 1; end
end endtask
task program(input [23:0] a, input [7:0] d); begin wr(a, 8'h10); wr(a, d); end endtask

integer errors = 0, i, k;
function [23:0] pk(input [23:0] snes); pk = {4'h4, snes[19:0]}; endfunction
function [7:0] pat(input [23:0] a); pat = a[7:0] ^ a[15:8] ^ a[19:16] ^ 8'h5a; endfunction
task expect(input [23:0] pa, input [7:0] v, input [8*24-1:0] what); begin
  if(mem[pa - 24'h400000] !== v) begin
    if(errors < 20) $display("FAIL %0s: [%06X] = %02X, want %02X", what, pa, mem[pa - 24'h400000], v);
    errors = errors + 1;
  end
end endtask

// The FPGA powers its flip-flops up at 0; iverilog starts a reg without an initial value at X.
// Deposit 0 (force, then release: the reg keeps it until its next assignment) where an X would
// block the memory arbiter (SD_DMA_STATUS feeds free_slot).
initial begin
  force dut.snes_sd_dma.SD_DMA_STATUSr = 1'b0;
  #1 release dut.snes_sd_dma.SD_DMA_STATUSr;
end

initial begin
  // pack = a known pattern (a used Memory Pack), base-unit PSRAM = its own pattern
  for(i = 0; i < 24'h200000; i = i + 1) mem[i] = pat(i[23:0]) ^ (i[20] ? 8'ha5 : 8'h00);
  // the cart as the firmware loads a BS-X base unit: mapper 3, Satellaview base emulation
  force dut.snes_mcu_cmd.MAPPER_BUF = 3'b011;
  force dut.snes_mcu_cmd.featurebits_out = 16'h1000;   // bit 12 FEAT_SATELLABASE
  idle(200);
  // MCC: $0C = flash write enable, $0E = commit (the BIOS does this before it writes the pack)
  wr(24'h0c5000, 8'h80);
  wr(24'h0e5000, 8'h00);

  // 1) block erase of block 4 ($C4:0000), as the Town's free-space write does
  wr(24'hc00000, 8'h20); wr(24'hc40000, 8'hd0);
  wait_ready(24'hc40000, 30000);   // 32 K words, one per S-CPU cycle: ~11 K polls
  $display("erase block 4: ready after %0d polls", polls);
  for(i = 0; i < 24'h10000; i = i + 1) expect(24'h440000 + i, 8'hff, "erase block 4");
  for(i = 0; i < 24'h10000; i = i + 97) begin
    expect(24'h430000 + i, pat(24'h030000 + i), "block 3 kept");
    expect(24'h450000 + i, pat(24'h050000 + i), "block 5 kept");
    expect(24'h540000 + i, pat(24'h140000 + i) ^ 8'ha5, "base PSRAM kept");
  end

  // 2) program bytes across the banks of a program ($C4..$CB), a header-like run at $C4:7FB0
  for(k = 0; k < 8; k = k + 1) begin
    program({8'hc4 + k[7:0], 16'h1234}, 8'h11 + k[7:0]);
    program({8'hc4 + k[7:0], 16'hfffe}, 8'h80 | k[7:0]);
  end
  for(i = 0; i < 48; i = i + 1) program(24'hc47fb0 + i, 8'h30 + i[7:0]);
  // $FF over a written byte keeps it (flash AND), $FF over erased stays $FF
  program(24'hc47fb5, 8'hff);
  program(24'hc40100, 8'hff);
  idle(20);
  for(k = 0; k < 8; k = k + 1) begin
    expect(pk({8'hc4 + k[7:0], 16'h1234}), 8'h11 + k[7:0], "program $C4+k:1234");
    expect(pk({8'hc4 + k[7:0], 16'hfffe}), 8'h80 | k[7:0], "program $C4+k:FFFE");
    // the neighbour of each written byte is untouched (byte write, not word)
    if(k == 0) expect(24'h441235, 8'hff, "neighbour (erased)");
    else       expect(pk({8'hc4 + k[7:0], 16'h1235}), pat({4'h0, k[3:0] + 4'h4, 16'h1235}), "neighbour kept");
  end
  for(i = 0; i < 48; i = i + 1) expect(24'h447fb0 + i, 8'h30 + i[7:0], "header run");
  expect(24'h440100, 8'hff, "$FF over erased");
  expect(24'h540000 + 24'h1234, pat(24'h141234) ^ 8'ha5, "base PSRAM kept (after program)");

`ifdef CHIP
  // 3) chip erase ($A7 at the command port, $D0): the whole 1 MB pack, nothing past it.
  //    ~200 ms of bus time (an hour of simulation): only with -DCHIP.
  wr(24'hc00000, 8'ha7); wr(24'hc00000, 8'hd0);
  wait_ready(24'hc00000, 400000);
  $display("chip erase: ready after %0d polls", polls);
  for(i = 0; i < 24'h100000; i = i + 1) expect(24'h400000 + i, 8'hff, "chip erase");
  for(i = 0; i < 24'h100000; i = i + 4099) expect(24'h500000 + i, pat(24'h100000 + i) ^ 8'ha5, "base PSRAM kept (chip)");
`endif

  if(stray) begin $display("FAIL %0d stray PSRAM writes", stray); errors = errors + 1; end
  if(errors) $display("RESULT: %0d FAIL", errors); else $display("RESULT: PASS");
  $finish;
end
initial begin #600_000_000; $display("RESULT: FAIL (timeout)"); $finish; end
endmodule

// ---- behavioural stubs for the vendor primitives / generated cores
`ifdef MK2
module my_dcm(input CLKIN, output CLKFX, output LOCKED, input RST, output [7:0] STATUS);
  assign CLKFX = CLKIN; assign LOCKED = 1'b1; assign STATUS = 8'h00;
endmodule
module snescmd_buf(input clka, input [0:0] wea, input [9:0] addra, input [7:0] dina, output reg [7:0] douta,
                   input clkb, input [0:0] web, input [9:0] addrb, input [7:0] dinb, output reg [7:0] doutb);
  reg [7:0] m [0:1023];
  always @(posedge clka) begin if(wea) m[addra] <= dina; douta <= m[addra]; end
  always @(posedge clkb) begin if(web) m[addrb] <= dinb; doutb <= m[addrb]; end
endmodule
module dac_buf(input clka, input [0:0] wea, input [10:0] addra, input [7:0] dina,
               input clkb, input [8:0] addrb, output reg [31:0] doutb);
  always @(posedge clkb) doutb <= 32'h0;
endmodule
module msu_databuf(input clka, input [0:0] wea, input [13:0] addra, input [7:0] dina,
                   input clkb, input [13:0] addrb, output reg [7:0] doutb);
  always @(posedge clkb) doutb <= 8'h0;
endmodule
`else
module pll(input inclk0, output c0, output locked, input areset);
  assign c0 = inclk0; assign locked = 1'b1;
endmodule
module snescmd_buf(input clock, input wren_a, input [9:0] address_a, input [7:0] data_a, output reg [7:0] q_a,
                   input wren_b, input [9:0] address_b, input [7:0] data_b, output reg [7:0] q_b);
  reg [7:0] m [0:1023];
  always @(posedge clock) begin if(wren_a) m[address_a] <= data_a; q_a <= m[address_a];
                                if(wren_b) m[address_b] <= data_b; q_b <= m[address_b]; end
endmodule
module dac_buf(input clock, input wren, input [10:0] wraddress, input [7:0] data, input [8:0] rdaddress, output reg [31:0] q);
  always @(posedge clock) q <= 32'h0;
endmodule
module msu_databuf(input clock, input wren, input [13:0] wraddress, input [7:0] data, input [13:0] rdaddress, output reg [7:0] q);
  always @(posedge clock) q <= 8'h0;
endmodule
`endif
