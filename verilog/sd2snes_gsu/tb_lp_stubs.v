`timescale 1ns / 1ps
`ifndef TB
 `define TB tb_lp_main
`endif
// Simulation stubs for tb_lp_main.v: the vendor IPs of the gsu core (clock, BRAMs) and a
// request generator in place of the GSU itself.  Not for synthesis.
//
// - my_dcm (Mk.II) / pll (Mk.III): CLK2 is the testbench clock (CLKIN passes through).
// - snescmd_buf: the 512 B dual-port BRAM, synchronous read, write-first (the CoreGen
//   and altsyncram settings in ip/mk2/snescmd_buf.xco, ip/mk3/snescmd_buf.v).
// - dac_buf, msu_databuf: never read by the tests; plain synchronous RAMs.
// - gsu: issues PSRAM reads (ROM_BUS_RRQ) back to back while the testbench enables it,
//   checks every word it gets back against the testbench's memory image, and drives
//   RON/GO from the testbench.  The address/word sequence depends only on its own seed,
//   so two instances (equivalence run) issue the same requests when the arbiters agree.

module my_dcm (
  input CLKIN,
  output CLKFX,
  output LOCKED,
  input RST,
  output [7:0] STATUS
);
assign CLKFX = CLKIN;
assign LOCKED = 1'b1;
assign STATUS = 8'h00;
endmodule

module pll (
  input areset,
  input inclk0,
  output c0,
  output locked
);
assign c0 = inclk0;
assign locked = 1'b1;
endmodule

`ifdef MK2
module snescmd_buf (
  input clka, input [0:0] wea, input [8:0] addra, input [7:0] dina, output reg [7:0] douta,
  input clkb, input [0:0] web, input [8:0] addrb, input [7:0] dinb, output reg [7:0] doutb
);
reg [7:0] mem [0:511];
integer i; initial for (i = 0; i < 512; i = i + 1) mem[i] = 8'h00;
always @(posedge clka) begin
  if (wea) begin mem[addra] <= dina; douta <= dina; end else douta <= mem[addra];
end
always @(posedge clkb) begin
  if (web) begin mem[addrb] <= dinb; doutb <= dinb; end else doutb <= mem[addrb];
end
endmodule

module dac_buf (
  input clka, input [0:0] wea, input [10:0] addra, input [7:0] dina,
  input clkb, input [8:0] addrb, output reg [31:0] doutb
);
always @(posedge clkb) doutb <= 32'h0;
endmodule

module msu_databuf (
  input clka, input [0:0] wea, input [13:0] addra, input [7:0] dina,
  input clkb, input [13:0] addrb, output reg [7:0] doutb
);
always @(posedge clkb) doutb <= 8'h0;
endmodule
`endif

`ifdef MK3
module snescmd_buf (
  input clock,
  input wren_a, input [8:0] address_a, input [7:0] data_a, output reg [7:0] q_a,
  input wren_b, input [8:0] address_b, input [7:0] data_b, output reg [7:0] q_b
);
reg [7:0] mem [0:511];
integer i; initial for (i = 0; i < 512; i = i + 1) mem[i] = 8'h00;
always @(posedge clock) begin
  if (wren_a) begin mem[address_a] <= data_a; q_a <= data_a; end else q_a <= mem[address_a];
  if (wren_b) begin mem[address_b] <= data_b; q_b <= data_b; end else q_b <= mem[address_b];
end
endmodule

module dac_buf (
  input clock, input wren, input [10:0] wraddress, input [7:0] data,
  input [8:0] rdaddress, output reg [31:0] q
);
always @(posedge clock) q <= 32'h0;
endmodule

module msu_databuf (
  input clock, input wren, input [13:0] wraddress, input [7:0] data,
  input [13:0] rdaddress, output reg [7:0] q
);
always @(posedge clock) q <= 8'h0;
endmodule
`endif

// GSU request generator.  Ports as instantiated by main.v (classic gsu, not GSU3).
module gsu (
  input         RST,
  input         CLK,
  input         pause,
  input         SS_EN,
  input  [23:0] SAVERAM_MASK,
  input  [23:0] ROM_MASK,
  input         ENABLE,
  input         SNES_RD_start,
  input         SNES_WR_start,
  input         SNES_WR_end,
  output reg    ROM_BUS_RRQ,
  output        RAM_BUS_RRQ,
  output        RAM_BUS_WRQ,
  input  [9:0]  SNES_ADDR,
  input  [7:0]  DATA_IN,
  output        DATA_ENABLE,
  output [7:0]  DATA_OUT,
  input         ROM_BUS_RDY,
  output reg    ROM_BUS_WORD,
  output reg [23:0] ROM_BUS_ADDR,
  input  [15:0] ROM_BUS_RDDATA,
  input         RAM_BUS_RDY,
  output        RAM_BUS_WORD,
  output [18:0] RAM_BUS_ADDR,
  input  [7:0]  RAM_BUS_RDDATA,
  output [7:0]  RAM_BUS_WRDATA,
  output        IRQ,
  output        RON,
  output        RAN,
  output        GO,
  input         SPEED,
  input  [9:0]  PGM_ADDR,
  output [7:0]  PGM_DATA,
  input  [7:0]  reg_group_in,
  input  [7:0]  reg_index_in,
  input  [7:0]  reg_value_in,
  input  [7:0]  reg_invmask_in,
  input         reg_we_in,
  input  [7:0]  reg_read_in,
  output [7:0]  config_data_out,
  output [15:0] DBG
);
parameter INST = 0;
assign RAM_BUS_RRQ = 1'b0;
assign RAM_BUS_WRQ = 1'b0;
assign DATA_ENABLE = 1'b0;
assign DATA_OUT = 8'h00;
assign RAM_BUS_WORD = 1'b0;
assign RAM_BUS_ADDR = 19'h0;
assign RAM_BUS_WRDATA = 8'h0;
assign IRQ = 1'b0;
assign RON = `TB.gsu_ron;
assign RAN = 1'b0;
assign GO  = `TB.gsu_go;
assign PGM_DATA = 8'h0;
assign config_data_out = 8'h0;
assign DBG = 16'h0;

integer seed;
initial seed = `TB.gsu_seed;
reg pend; initial pend = 0;
reg [1:0] gap; initial gap = 0;
reg rdy_d; initial rdy_d = 1;
integer nreq = 0, nbad = 0;
reg [15:0] exp;
initial begin ROM_BUS_RRQ = 0; ROM_BUS_WORD = 0; ROM_BUS_ADDR = 0; end
always @(posedge CLK) begin
  ROM_BUS_RRQ <= 1'b0;
  rdy_d <= ROM_BUS_RDY;
  if (pend & ROM_BUS_RDY & ~rdy_d) begin
    // the word is in ROM_BUS_RDDATA now (main.v: RDY rises with ST_GSU_ROM_RD_END)
    pend <= 1'b0;
    exp = `TB.gsu_expect(ROM_BUS_ADDR, ROM_BUS_WORD);
    if (ROM_BUS_WORD ? (ROM_BUS_RDDATA !== exp) : (ROM_BUS_RDDATA[7:0] !== exp[7:0])) begin
      nbad = nbad + 1;
      `TB.fail_gsu(INST, ROM_BUS_ADDR, ROM_BUS_WORD, ROM_BUS_RDDATA, exp);
    end
  end else if (~pend & ROM_BUS_RDY & `TB.gsu_req_en & ~RST) begin
    if (gap != 0) gap <= gap - 1'b1;
    else begin
      ROM_BUS_RRQ  <= 1'b1;
      ROM_BUS_ADDR <= {3'b000, $random(seed)} & 24'h1FFFFF;   // the 2 MB of the Doom ROM
      ROM_BUS_WORD <= $random(seed);
      gap <= `TB.gsu_gap_rand ? ($random(seed) & 2'b11) : 2'b00;
      pend <= 1'b1;
      nreq = nreq + 1;
    end
  end
end
endmodule
