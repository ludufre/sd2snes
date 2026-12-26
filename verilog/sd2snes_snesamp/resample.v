`timescale 1ns / 1ps
//////////////////////////////////////////////////////////////////////////////////
// Sample rate converter from the FIFO's rate to the DAC's 187.5 kHz (96 MHz / 512).
//
// Each output frame is a 64 tap FIR around its exact position between two input
// frames: pos/187500 of a frame past the middle of the history. The coefficients
// come from a table with 128 points per frame and are interpolated in between. The
// rate is in Hz and exact, whatever the SNES clock; anything up to 65535 works.
//
// When the FIFO is empty the position waits, so the output holds its value and goes
// on from there without a lost frame. The last 32 frames of a stream only come out
// when more frames follow (zeros, or the next track).
//////////////////////////////////////////////////////////////////////////////////
module resample(
  input clk,
  input tick,                 // once per output frame, 512 clocks apart
  input flush,                // forget everything, silence
  input run,
  input [15:0] rate,
  input [31:0] frame,         // {right, left}
  input ready,
  output reg pop,
  output reg signed [21:0] out_l,  // 4 fraction bits, 2 bits of headroom
  output reg signed [21:0] out_r,
  output reg [7:0] underruns, // times the FIFO ran empty, stops at 255
  output reg [31:0] played    // frames taken from the FIFO
);

parameter OUT_RATE = 18'd187500;

initial begin
  pop = 0;
  out_l = 0;
  out_r = 0;
  underruns = 0;
  played = 0;
end

(* ramstyle = "M9K, no_rw_check" *) reg [31:0] hist[0:63];
(* ramstyle = "M9K" *) reg signed [17:0] coef[0:4095];
initial $readmemh("fir_coef.hex", coef);
integer i;
initial for(i = 0; i < 64; i = i + 1) hist[i] = 32'h0;

reg [5:0] newest = 0;
reg [17:0] pos = 0;           // 0 to OUT_RATE-1
reg starved = 0;

// the next position, ready long before the tick
reg [18:0] pos_sum = 0;
reg [17:0] pos_next = 0;      // if the frame doesn't change
reg [18:0] pos_less = 0;      // if it does: OUT_RATE less, negative if it doesn't
wire pos_wrap = ~pos_less[18];
always @(posedge clk) begin
  pos_sum <= pos + rate;
  pos_next <= pos_sum[17:0];
  pos_less <= pos_sum - OUT_RATE;
end

parameter ST_CLEAR = 2'd0;
parameter ST_IDLE  = 2'd1;
parameter ST_DIV   = 2'd2;
parameter ST_MAC   = 2'd3;
reg [1:0] state = ST_CLEAR;
reg [5:0] cnt = 0;

// frac = pos * 65536 / OUT_RATE, a bit per clock
reg [17:0] rem = 0;
reg [15:0] frac = 0;
wire [18:0] rem2 = {rem, 1'b0};
wire rem_ge = (rem2 >= OUT_RATE);

reg hist_we = 0;
reg [5:0] hist_waddr = 0;
reg [31:0] hist_wdata = 0;
always @(posedge clk) if(hist_we) hist[hist_waddr] <= hist_wdata;

always @(posedge clk) begin
  pop <= 1'b0;
  hist_we <= 1'b0;
  case(state)
    ST_CLEAR: begin
      hist_we <= 1'b1;
      hist_waddr <= cnt;
      hist_wdata <= 32'h0;
      cnt <= cnt + 1'b1;
      if(&cnt) state <= ST_IDLE;
    end
    ST_IDLE: begin
      cnt <= 6'd0;
      if(tick & run) begin
        if(~pos_wrap) begin
          pos <= pos_next;
          rem <= pos_next;
          state <= ST_DIV;
        end else if(ready) begin
          pos <= pos_less[17:0];
          rem <= pos_less[17:0];
          state <= ST_DIV;
          pop <= 1'b1;
          hist_we <= 1'b1;
          hist_waddr <= newest + 1'b1;
          hist_wdata <= frame;
          newest <= newest + 1'b1;
          played <= played + 1'b1;
          starved <= 1'b0;
        end else begin
          starved <= 1'b1;
          if(~starved & ~&underruns) underruns <= underruns + 1'b1;
        end
      end
    end
    ST_DIV: begin
      rem <= rem_ge ? rem2 - OUT_RATE : rem2[17:0];
      frac <= {frac[14:0], rem_ge};
      cnt <= cnt + 1'b1;
      if(cnt == 6'd15) begin
        cnt <= 6'd0;
        state <= ST_MAC;
      end
    end
    ST_MAC: begin
      cnt <= cnt + 1'b1;
      if(&cnt) state <= ST_IDLE;
    end
  endcase
  if(flush) begin
    state <= ST_CLEAR;
    cnt <= 6'd0;
    pop <= 1'b0;
    hist_we <= 1'b0;
    pos <= 18'd0;
    starved <= 1'b0;
    underruns <= 8'd0;
    played <= 32'd0;
  end
end

// Tap k (cnt) weighs the frame k before the newest with h(k - 32 + frac). h is
// symmetric, so the table has one half and is read backwards for the first 32 taps.
// The end of the table (h(32)) is 0.
wire [12:0] idx_near = cnt[5] ? {1'b0, cnt[4:0], frac[15:9]}
                              : {6'd32 - cnt, 7'd0} - frac[15:9];
wire [12:0] idx_far = cnt[5] ? idx_near + 1'b1 : idx_near - 1'b1;

reg [11:0] c0_addr = 0, c1_addr = 0;
reg [5:0] x_addr = 0;
reg signed [17:0] c0_q = 0, c1_q = 0;
reg [31:0] x_q = 0;
always @(posedge clk) begin
  c0_addr <= idx_near[11:0];
  c0_q <= coef[c0_addr];
end
always @(posedge clk) begin
  c1_addr <= idx_far[11:0];
  c1_q <= coef[c1_addr];
end
always @(posedge clk) begin
  x_addr <= newest - cnt;
  x_q <= hist[x_addr];
end

// valid and zero flags along with the data of each stage
reg [7:0] v = 0;
reg [1:0] c0_zero = 0, c1_zero = 0;
reg signed [17:0] c0_3 = 0, c0_4 = 0, c0_5 = 0, c_6 = 0;
reg signed [17:0] c1_3 = 0;
reg signed [18:0] diff_4 = 0;
reg signed [28:0] step_5 = 0;
reg [31:0] x_3 = 0, x_4 = 0, x_5 = 0, x_6 = 0;
reg signed [33:0] p_l = 0, p_r = 0;
reg signed [35:0] sum_l = 0, sum_r = 0;

always @(posedge clk) begin
  v <= {v[6:0], (state == ST_MAC)} & {8{~flush}};
  // 1: addresses, 2: table and history
  c0_zero <= {c0_zero[0], idx_near[12]};
  c1_zero <= {c1_zero[0], idx_far[12]};
  // 3
  c0_3 <= c0_zero[1] ? 18'sd0 : c0_q;
  c1_3 <= c1_zero[1] ? 18'sd0 : c1_q;
  x_3 <= x_q;
  // 4
  diff_4 <= c1_3 - c0_3;
  c0_4 <= c0_3;
  x_4 <= x_3;
  // 5
  step_5 <= diff_4 * $signed({1'b0, frac[8:0]});
  c0_5 <= c0_4;
  x_5 <= x_4;
  // 6
  c_6 <= c0_5 + step_5[26:9] + step_5[8]; // rounded
  x_6 <= x_5;
  // 7
  p_l <= c_6 * $signed(x_6[15:0]);
  p_r <= c_6 * $signed(x_6[31:16]);
  // 8: the first product starts a new sum, the last one hands it on
  if(v[6]) begin
    sum_l <= (v[7] ? sum_l : 36'sd4096) + p_l;
    sum_r <= (v[7] ? sum_r : 36'sd4096) + p_r;
  end else if(v[7]) begin
    out_l <= sum_l[34:13];
    out_r <= sum_r[34:13];
  end
  if(flush) begin
    out_l <= 22'sd0;
    out_r <= 22'sd0;
  end
end

endmodule
