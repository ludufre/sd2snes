`timescale 1ns / 1ps
// SPDX-License-Identifier: GPL-2.0-only
//////////////////////////////////////////////////////////////////////////////////
// fds_snd.v -- the sound channel of the Famicom Disk System (the 2C33's wavetable
// and its pitch modulator, $4040-$408A write, $4090/$4092 read), for the FDS
// variant of the Mk.III NES core (verilog/sd2snes_nes_fds, mmu_fds.v).
//
// Written from the NESdev wiki page "FDS audio" (public hardware documentation):
//   * wavetable: 64 x 6-bit unsigned, writable only with $4089 bit 7 set, which
//     also holds the output at its last level;
//   * wave unit: every 16 CPU cycles a 20-bit pitch is added to a 24-bit
//     accumulator, whose top six bits are the table position;
//     f = n * p / 16 / 2^12 for the unmodulated pitch p ($4082/$4083);
//   * modulator: a 32-entry ring of 3-bit steps, each applied twice (a "ghost"
//     bit 12 below the 5-bit address); every 16 CPU cycles the 12-bit mod
//     frequency is added to the 12-bit fraction, and a carry out of bit 11 (or
//     $4087 bit 6) applies the entry under the address to the 7-bit signed
//     counter (0, +1, +2, +4, reset, -4, -2, -1, wrapping) and steps;
//     $4087 bit 7 halts it, clears bits 0-12 and opens $4088 to table writes,
//     each of which also steps the address;
//   * modulated pitch, as the wiki's code:
//         temp = counter * gain;
//         if ((temp & 0x0f) && !(temp & 0x800)) temp += 0x20;
//         temp += 0x400;
//         temp = (temp >> 4) & 0xff;
//         wave_pitch = (pitch * temp) & 0xFFFFF;
//     (only bits 11:0 of temp ever matter, so the product is kept to 12 bits);
//   * envelopes ($4080 volume, $4084 mod gain): bit 7 = direct gain, bit 6 =
//     direction (1 = up), 5:0 = speed; one step every 8 * (e + 1) * (m + 1) CPU
//     cycles, m = $408A (0 = off), $4083 bit 6 stops both; a step moves the
//     gain by one toward 32 (up) or 0 (down);
//   * output = wave * min(volume gain, 32) * master volume ($4089 1:0: 1, 2/3,
//     2/4, 2/5); a new volume gain reaches the output only at wave position 0;
//     then a one-pole low-pass of about 2 kHz;
//   * $4023 bit 1 enables the sound; cleared, the wave and the mod counter go
//     to 0 and the output stops;
//   * level: the loudest FDS note is about 2.4 times a full 2A03 square on a
//     Famicom; the output here is scaled to the APU lookup of apu.v (a full
//     square = 9752), 2016 * 12 = 24192 = 2.48 x.
// Our choices where the page leaves it open: $4083 bit 7 halts the wave and
// holds its accumulator at 0 (position 0); the mod gain enters the product as
// its raw 6 bits; the reads of $4091 and $4093-$4097 are not modelled (open bus).
//
// Clocking: every register runs on `ce` (one CPU cycle, the cart_ce of nes.v),
// so the whole block sits under the {*|NES:core|*} multicycle of main.sdc like
// the rest of the mapper.  The wavetable is a 64 x 6 RAM read synchronously on
// `ce` (an M9K or LUTs, as the fitter likes).
//////////////////////////////////////////////////////////////////////////////////
module fds_snd(
  input             clk,
  input             reset,
  input             ce,          // one CPU cycle
  input             en,          // $4023 bit 1
  input             wr,          // a CPU write to $40xx this cycle (with ce)
  input      [7:0]  a,           // its low address byte
  input      [7:0]  d,
  input      [5:0]  cpu_wa,      // the CPU's address in the wavetable ($4040-$407F)
  output     [5:0]  wav_q,       // the wavetable byte read on the last ce (the CPU's while $4089 bit 7, else the wave's)
  output     [5:0]  vol_gain_o,  // $4090
  output     [5:0]  mod_gain_o,  // $4092
  output     [15:0] out          // unsigned, the scale of the APU lookup (apu.v)
);
  // ---- registers ----
  reg [11:0] wfreq;  reg wave_halt, env_halt;
  reg [11:0] mfreq;  reg mod_halt, mod_force;
  reg        wen;    reg [1:0] mvol;  reg [7:0] envspd;
  reg        vol_mode, vol_dir; reg [5:0] vol_spd, vol_gain, vol_cnt;
  reg        mod_mode, mod_dir; reg [5:0] mod_spd, mod_gain, mod_cnt;
  reg [6:0]  mcount;                       // signed mod counter
  reg [17:0] macc;                         // [17:13] table address, [12] ghost, [11:0] fraction
  reg [2:0]  mtab [0:31];
  reg [23:0] wacc;
  reg [3:0]  pre16;
  reg [2:0]  pre8;  reg [7:0] mcnt;
  reg [5:0]  vol_out, wav_cur;
  reg [21:0] lp;                           // low-pass state, value << 7
  reg [5:0]  wtab [0:63];
  reg [5:0]  q;
  assign wav_q = q;
  integer ii;
  initial begin
    for (ii = 0; ii < 64; ii = ii + 1) wtab[ii] = 6'd0;
    for (ii = 0; ii < 32; ii = ii + 1) mtab[ii] = 3'd0;
    q = 6'd0;
  end
  assign vol_gain_o = vol_gain;
  assign mod_gain_o = mod_gain;

  // ---- the modulated pitch (combinational, multicycle) ----
  wire signed [12:0] prod  = $signed(mcount) * $signed({1'b0, mod_gain});
  wire [11:0] t12  = prod[11:0];
  wire [11:0] t12r = ((t12[3:0] != 4'd0) && !t12[11]) ? (t12 + 12'h020) : t12;
  wire [11:0] t12c = t12r + 12'h400;
  wire [7:0]  t8   = t12c[11:4];
  wire [19:0] wpitch = wfreq * t8;

  // ---- the modulator step ----
  wire [2:0]  ment = mtab[macc[17:13]];
  reg  [6:0]  mstep;
  always @* begin
    case (ment)
      3'd0: mstep = mcount;
      3'd1: mstep = mcount + 7'd1;
      3'd2: mstep = mcount + 7'd2;
      3'd3: mstep = mcount + 7'd4;
      3'd4: mstep = 7'd0;
      3'd5: mstep = mcount - 7'd4;
      3'd6: mstep = mcount - 7'd2;
      default: mstep = mcount - 7'd1;
    endcase
  end
  wire [12:0] mfrac = {1'b0, macc[11:0]} + {1'b0, mfreq};

  // ---- output ----
  wire [11:0] wv    = wav_cur * vol_out;                    // <= 63 * 32 = 2016
  reg  [8:0]  mfac;
  always @* begin
    case (mvol)
      2'd0: mfac = 9'd256;
      2'd1: mfac = 9'd171;
      2'd2: mfac = 9'd128;
      default: mfac = 9'd102;
    endcase
  end
  wire [20:0] wvm   = wv * mfac;
  wire [10:0] lvl   = wvm[18:8];                             // <= 2016
  wire [14:0] x     = {lvl, 3'b000} + {1'b0, lvl, 2'b00};    // x 12, <= 24192
  wire [21:0] lp_y  = {7'd0, lp[21:7]};
  assign out = {1'b0, lp[21:7]};

  wire ra_cpu = wen;
  wire [5:0] wra = ra_cpu ? cpu_wa : wacc[23:18];
  wire w_wtab = wr && en && wen && (a[7:6] == 2'b01);

  // the wavetable RAM: one write port, one synchronous read port, both on ce
  always @(posedge clk) if (ce) begin
    if (w_wtab) wtab[a[5:0]] <= d[5:0];
    q <= wtab[wra];
  end

  wire tick16 = (pre16 == 4'd15);
  wire mtick  = (pre8 == 3'd7);
  wire eclk   = mtick && (mcnt == 8'd0);
  wire env_on = !env_halt && (envspd != 8'd0);

  always @(posedge clk) begin
    if (reset) begin
      wfreq <= 12'd0; wave_halt <= 1'b1; env_halt <= 1'b1;
      mfreq <= 12'd0; mod_halt <= 1'b1; mod_force <= 1'b0;
      wen <= 1'b0; mvol <= 2'd0; envspd <= 8'hE8;
      vol_mode <= 1'b1; vol_dir <= 1'b0; vol_spd <= 6'd0; vol_gain <= 6'd0; vol_cnt <= 6'd0;
      mod_mode <= 1'b1; mod_dir <= 1'b0; mod_spd <= 6'd0; mod_gain <= 6'd0; mod_cnt <= 6'd0;
      mcount <= 7'd0; macc <= 18'd0; wacc <= 24'd0;
      pre16 <= 4'd0; pre8 <= 3'd0; mcnt <= 8'd0;
      vol_out <= 6'd0; wav_cur <= 6'd0; lp <= 22'd0;
    end else if (ce) begin
      pre16 <= pre16 + 4'd1;
      pre8  <= pre8 + 3'd1;
      if (mtick) mcnt <= (mcnt == 8'd0) ? envspd : (mcnt - 8'd1);

      // ---- envelopes ----
      if (eclk && env_on) begin
        if (!vol_mode) begin
          if (vol_cnt == 6'd0) begin
            vol_cnt <= vol_spd;
            if (vol_dir) begin if (vol_gain < 6'd32) vol_gain <= vol_gain + 6'd1; end
            else         begin if (vol_gain != 6'd0) vol_gain <= vol_gain - 6'd1; end
          end else vol_cnt <= vol_cnt - 6'd1;
        end
        if (!mod_mode) begin
          if (mod_cnt == 6'd0) begin
            mod_cnt <= mod_spd;
            if (mod_dir) begin if (mod_gain < 6'd32) mod_gain <= mod_gain + 6'd1; end
            else         begin if (mod_gain != 6'd0) mod_gain <= mod_gain - 6'd1; end
          end else mod_cnt <= mod_cnt - 6'd1;
        end
      end

      // ---- wave and modulator, every 16 CPU cycles ----
      if (tick16) begin
        if (wave_halt || !en) wacc <= 24'd0;
        else if (!wen) wacc <= wacc + {4'd0, wpitch};
        if (mod_halt) macc[12:0] <= 13'd0;
        else if (mfreq != 12'd0 || mod_force) begin
          macc[11:0] <= mfrac[11:0];
          if (mfrac[12] || mod_force) begin
            macc[17:12] <= macc[17:12] + 6'd1;
            mcount <= mstep;
          end
        end
      end
      if (!en) mcount <= 7'd0;

      // ---- output: the sample under the head (held while the table is open), the gain at position 0 ----
      if (!wen) wav_cur <= q;
      if (wacc[23:18] == 6'd0) vol_out <= (vol_gain > 6'd32) ? 6'd32 : vol_gain;
      lp <= lp + {7'd0, (en ? x : 15'd0)} - lp_y;

      // ---- writes ($4080-$408A; the wavetable is above) ----
      if (wr && en) begin
        case (a)
          8'h80: begin vol_mode <= d[7]; vol_dir <= d[6]; vol_spd <= d[5:0]; vol_cnt <= d[5:0];
                       if (d[7]) vol_gain <= d[5:0]; end
          8'h82: wfreq[7:0] <= d;
          8'h83: begin wfreq[11:8] <= d[3:0]; env_halt <= d[6]; wave_halt <= d[7]; end
          8'h84: begin mod_mode <= d[7]; mod_dir <= d[6]; mod_spd <= d[5:0]; mod_cnt <= d[5:0];
                       if (d[7]) mod_gain <= d[5:0]; end
          8'h85: mcount <= d[6:0];
          8'h86: mfreq[7:0] <= d;
          8'h87: begin mfreq[11:8] <= d[3:0]; mod_force <= d[6]; mod_halt <= d[7]; end
          8'h88: if (mod_halt) macc[17:13] <= macc[17:13] + 5'd1;
          8'h89: begin wen <= d[7]; mvol <= d[1:0]; end
          8'h8A: envspd <= d;
          default: ;
        endcase
      end
    end
  end

  // the mod table: its own block (one driver per array)
  always @(posedge clk) if (ce && wr && en && a == 8'h88 && mod_halt) mtab[macc[17:13]] <= d[2:0];
endmodule
