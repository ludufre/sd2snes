// Stand-ins for the Quartus IP
module pll(input areset, input inclk0, output c0, output locked);
assign c0 = inclk0; // the testbench clocks CLKIN with 96 MHz
assign locked = 1'b1;
endmodule

module snescmd_buf(input clock, input [9:0] address_a, address_b, input [7:0] data_a, data_b,
                   input wren_a, wren_b, output reg [7:0] q_a, q_b);
reg [7:0] mem[0:1023];
reg [9:0] a_r, b_r;
always @(posedge clock) begin
  if(wren_a) mem[address_a] <= data_a;
  if(wren_b) mem[address_b] <= data_b;
  a_r <= address_a;
  b_r <= address_b;
  q_a <= mem[a_r];
  q_b <= mem[b_r];
end
endmodule

`ifdef BASE
module dac_buf(input clock, input [7:0] data, input [8:0] rdaddress, input [10:0] wraddress, input wren, output [31:0] q);
assign q = 32'h0;
endmodule

module msu_databuf(input clock, input [7:0] data, input [13:0] rdaddress, wraddress, input wren, output [7:0] q);
assign q = 8'h00;
endmodule
`endif
