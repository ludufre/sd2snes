`timescale 1ns / 1ps
//////////////////////////////////////////////////////////////////////////////////
// SNESAMP audio output: FIFO, sample rate converter, volume and I2S. The I2S timing
// and the volume steps are those of the other cores' dac.v; FIFO and rate converter
// take the place of the 2 KB buffer and its CIC filter, which loses 3 dB at 10 kHz
// and 8 dB at 15 kHz.
//
// Pause ramps the volume down before the FIFO stops, play ramps it up again.
//////////////////////////////////////////////////////////////////////////////////
module dac(
  input clkin,
  input wr,
  input [7:0] wr_data,
  input [15:0] rate,          // Hz
  input [7:0] volume,
  input [2:0] vol_select,
  input play,
  input reset,                // empties the FIFO and clears the counters
  output silent,              // paused and ramped down
  output [12:0] level,
  output [7:0] dropped,
  output [7:0] underruns,
  output [31:0] played,
  output sdout,
  output mclk_out,
  output lrck_out
);

reg [8:0] cnt = 9'h100;
reg [15:0] smpshift = 16'h0;

wire mclk = cnt[2]; // mclk = clk/8
wire lrck = cnt[8]; // lrck = mclk/64
wire sclk = cnt[3]; // sclk = lrck*32

reg [2:0] mclk_sreg = 3'b0;
reg [2:0] lrck_sreg = 3'b0;
reg sclk_sreg = 1'b0;

assign mclk_out = ~mclk_sreg[2];
assign lrck_out = lrck_sreg[2];

wire lrck_rising = ({lrck_sreg[0],lrck} == 2'b01);
wire lrck_falling = ({lrck_sreg[0],lrck} == 2'b10);
wire sclk_falling = ({sclk_sreg,sclk} == 2'b10);

reg sdout_reg = 1'b0;
assign sdout = sdout_reg;

reg play_r = 1'b0;
reg [9:0] vol_reg = 10'h0;
reg [9:0] vol_target_reg = 10'h0;

always @(posedge clkin) begin
  cnt <= cnt + 1'b1;
  mclk_sreg <= {mclk_sreg[1:0], mclk};
  lrck_sreg <= {lrck_sreg[1:0], lrck};
  sclk_sreg <= sclk;
  play_r <= play;
end

wire [9:0] vol_orig = volume + volume[7];
wire [9:0] vol_3db = volume + volume[7:1] + volume[7];
wire [9:0] vol_6db = {1'b0, volume, volume[7]} + volume[7];
wire [9:0] vol_9db = {1'b0, volume, 1'b0} + volume + volume[7:6];
wire [9:0] vol_12db = {volume, volume[7:6]};

reg [9:0] vol_scaled;
always @* begin
  case(vol_select)
    3'b000: vol_scaled = vol_orig;
    3'b001: vol_scaled = vol_3db;
    3'b010: vol_scaled = vol_6db;
    3'b011: vol_scaled = vol_9db;
    3'b100: vol_scaled = vol_12db;
    default: vol_scaled = vol_orig;
  endcase
end

always @(posedge clkin) vol_target_reg <= play_r ? vol_scaled : 10'h0;

// ramp volume only on sample boundaries
always @(posedge clkin) begin
  if (lrck_rising) begin
    if(vol_reg > vol_target_reg)
      vol_reg <= vol_reg - 1'b1;
    else if(vol_reg < vol_target_reg)
      vol_reg <= vol_reg + 1'b1;
  end
end

assign silent = ~play_r & (vol_reg == 10'h0);

wire [31:0] frame;
wire ready, pop;

pcm_fifo snes_pcm_fifo(
  .clk(clkin),
  .flush(reset),
  .wr(wr),
  .wr_data(wr_data),
  .pop(pop),
  .q(frame),
  .ready(ready),
  .level(level),
  .dropped(dropped)
);

// A new pair is made in the first half of the frame, after the right channel of the
// one before has gone to the shift register, and is ready when the left one goes.
wire signed [21:0] smp_l, smp_r;
resample snes_resample(
  .clk(clkin),
  .tick(lrck_rising),
  .flush(reset),
  .run(~silent),
  .rate(rate),
  .frame(frame),
  .ready(ready),
  .pop(pop),
  .out_l(smp_l),
  .out_r(smp_r),
  .underruns(underruns),
  .played(played)
);

// 256 = full volume. Round to 16 bits and clip.
reg signed [21:0] vol_in = 22'sd0;
reg signed [22:0] vol_mul_h = 23'sd0; // in two halves, one multiplier each
reg signed [22:0] vol_mul_l = 23'sd0;
reg signed [32:0] vol_mul = 33'sd0;
reg signed [32:0] vol_sum = 33'sd0;
reg [15:0] vol_sat = 16'h0;
always @(posedge clkin) begin
  vol_in <= lrck ? smp_l : smp_r; // lrck is high in the half before the left load
  vol_mul_h <= $signed(vol_in[21:11]) * $signed({1'b0, vol_reg});
  vol_mul_l <= $signed({1'b0, vol_in[10:0]}) * $signed({1'b0, vol_reg});
  vol_mul <= $signed({vol_mul_h[21:0], 11'd0}) + vol_mul_l;
  vol_sum <= vol_mul + 33'sd2048;
  vol_sat <= (vol_sum[32:27] == {6{vol_sum[32]}}) ? vol_sum[27:12]
           : vol_sum[32] ? 16'h8000
           : 16'h7fff;
end

always @(posedge clkin) begin
  if (sclk_falling) begin
    sdout_reg <= smpshift[15];
    if (lrck_rising | lrck_falling) begin
      smpshift <= vol_sat;
    end else begin
      smpshift <= {smpshift[14:0], 1'b0};
    end
  end
end

endmodule
