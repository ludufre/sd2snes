`timescale 1ns / 1ps
//////////////////////////////////////////////////////////////////////////////////
// Audio FIFO: 4096 stereo frames (16 KB). Bytes go in as they are in a file (left
// low, left high, right low, right high) from the MCU or from an SD DMA. A frame is
// stored once its 4th byte is in, so a full FIFO drops whole frames and the channels
// can't swap. The byte position within a frame survives the end of an SPI message
// and of an SD DMA; only flush resets it.
//////////////////////////////////////////////////////////////////////////////////
module pcm_fifo(
  input clk,
  input flush,
  input wr,
  input [7:0] wr_data,
  input pop,                 // at most once every 4 clocks
  output reg [31:0] q,       // {right, left}, the oldest frame while ready
  output ready,
  output reg [12:0] level,   // frames, 0-4096
  output reg [7:0] dropped   // frames lost to a full FIFO, stops at 255
);

(* ramstyle = "M9K, no_rw_check" *) reg [31:0] mem[0:4095];

reg [11:0] wr_ptr = 0;
reg [11:0] rd_ptr = 0;
reg [1:0] phase = 0;
reg [23:0] bytes = 0;

reg fr_wr = 0;
reg [31:0] fr_data = 0;

initial begin
  level = 0;
  dropped = 0;
  q = 0;
end

// q follows rd_ptr and a write two clocks later
reg [2:0] some_r = 0;
assign ready = &some_r & (level != 0);

wire full = level[12];
wire store = fr_wr & ~full;
wire take = pop & (level != 0);

always @(posedge clk) begin
  fr_wr <= wr & (phase == 2'd3);
  if(wr) begin
    phase <= phase + 1'b1;
    bytes <= {wr_data, bytes[23:8]};
    fr_data <= {wr_data, bytes};
  end
  if(store) wr_ptr <= wr_ptr + 1'b1;
  if(fr_wr & full & ~&dropped) dropped <= dropped + 1'b1;
  if(take) rd_ptr <= rd_ptr + 1'b1;
  level <= level + store - take;
  some_r <= {some_r[1:0], (level != 0)} & {3{~take}};
  if(flush) begin
    fr_wr <= 1'b0;
    phase <= 2'd0;
    wr_ptr <= 12'd0;
    rd_ptr <= 12'd0;
    level <= 13'd0;
    dropped <= 8'd0;
    some_r <= 3'd0;
  end
end

reg [11:0] rd_ptr_r = 0;
always @(posedge clk) begin
  if(store) mem[wr_ptr] <= fr_data;
  rd_ptr_r <= rd_ptr;
  q <= mem[rd_ptr_r];
end

endmodule
