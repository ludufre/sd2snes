`timescale 1ns / 1ps
// SPDX-License-Identifier: GPL-2.0-only
//////////////////////////////////////////////////////////////////////////////////
// mmu_fds.v -- the Famicom Disk System as the "mapper" of the Mk.III NES core: the
// MultiMapper of the NES_FDS variant (verilog/sd2snes_nes_fds).  nes.v instantiates
// this module in place of the stock one in mmu.v (which is compiled out under
// NES_FDS), with the stock port list plus the appended FDS ports.
//
// What the RAM adapter puts on the cartridge bus:
//   $0000-$1FFF  the console's 2 KB (as every mapper here: PSRAM $380000)
//   $4020-$4026 / $4030-$4033  the disk registers: fds_regs.v (AndinhoNFS, the
//                same file the Mk.II core builds, verilog/sd2snes_fds)
//   $4040-$408A / $4090, $4092  the sound channel: fds_snd.v
//   $6000-$DFFF  32 KB of RAM          -> PSRAM $0C6000-$0CDFFF ($0C0000 + address)
//   $E000-$FFFF  the BIOS (disksys.rom) -> PSRAM $008000-$009FFF
//   PPU $0000-$1FFF 8 KB of CHR-RAM    -> PSRAM $200000 (CHR-RAM: mapper_flags[15])
//   mirroring    $4025 bit 3 (1 = horizontal)
//   IRQ          the timer and the byte transfer (fds_regs)
// The drive (fds_drive.v, AndinhoNFS, the Mk.II's file as well) reads and writes the
// stretched sides at PSRAM $018000 + n * $14000 and keeps its "dirty disk" stamp at
// $017FF0: the very addresses the Mk.II's drive sees (its image starts at PSRAM
// $008000), so the session module fdsdisk.bin and src/fdsmk2.h serve both boards
// with the same constants.  Its memory port goes out of the core to nes_wrap,
// which serves it in the core's idle memory slots.
//
// Register reads are latched on the cycle of the read strobe (cart_ce, two dots
// before the CPU samples the bus): the read side effects of $4030 and $4031 clear
// their flags on that same edge, and the CPU must still see the value from before.
//
// The side change (the Mk.II player's FdsLado, here in the core): L alone -- pressed
// and released with no other button of pad 1 in between -- takes the disk out and
// puts the next side in (after the drive's 1.17 s without a disk; with one side the
// same side goes back in).  L held when the renderer first sends the pad = start
// with no disk; that press does not count and the next L alone puts side A in.
// The pad is NES_CTRL_P1 as the renderer writes it: [7:0] the NES pad (A, B,
// Select, Start, Up, Down, Left, Right), [15:8] = $4218 of the SNES (A, X, L, R; bits
// 3-0 the pad's signature, 0) with Y ORed into bit 6 and bit 0 = 1 ("pad sent"; a
// renderer that does not write the high byte leaves the side change off).  The side
// count is mapper_flags[9:8] + 1.
//
// Every register runs on `ce` (the cart cycle) or `ppu_ce`: the {*|NES:core|*}
// multicycle of main.sdc covers the block, as for the other mappers.
//////////////////////////////////////////////////////////////////////////////////
module MultiMapper(input clk, input ce, input ppu_ce, input reset,
                   input [19:0] ppuflags,
                   input [31:0] flags,
                   input [15:0] prg_ain, output reg [21:0] prg_aout,
                   input prg_read, prg_write,
                   input [7:0] prg_din, output [7:0] prg_dout,
                   input [7:0] prg_from_ram,
                   output reg prg_allow,
                   input chr_read,
                   input [13:0] chr_ain, output [21:0] chr_aout,
                   output [7:0] chr_dout,
                   output has_chr_dout,
                   output chr_allow,
                   output vram_a10,
                   output vram_ce,
                   output irq,
                   output reg        chr_snap_s1_present,
                   output reg [7:0]  chr_snap_s0_bank,
                   output reg [7:0]  chr_snap_s1_bank,
                   output reg [63:0] chr_snap_win,
                   output reg [7:0]  chr_snap_win_flags,
                   output reg        chr_snap_win_en,
                   output reg [1:0]  nt_snap_arr,
                   output reg [3:0]  nt_snap_code,
                   // ---- NES_FDS ports ----
                   input      [15:0] pad,
                   output     [15:0] snd_out,
                   output     [19:0] dk_a,
                   output            dk_en,
                   input      [7:0]  dk_d,
                   input             dk_ok,
                   output            dw_req,
                   output     [19:0] dw_a,
                   output     [15:0] dw_d,
                   output            dw_w,
                   input             dw_busy);

  // ---- CPU address map ----
  wire a_lo   = (prg_ain[15:13] == 3'b000);                    // $0000-$1FFF
  wire a_ram  = (prg_ain >= 16'h6000) && (prg_ain < 16'hE000);  // $6000-$DFFF
  wire a_bios = (prg_ain[15:13] == 3'b111);                    // $E000-$FFFF
  wire a_40xx = (prg_ain[15:8] == 8'h40);
  wire a_snd  = a_40xx && (prg_ain[7:0] >= 8'h40) && (prg_ain[7:0] < 8'hA0);
  always @* begin
    prg_aout  = {6'b001100, prg_ain};                          // the RAM: $0C0000 + address
    prg_allow = 1'b0;
    if (a_lo) begin
      prg_aout  = {11'b11_1000_0000_0, prg_ain[10:0]};
      prg_allow = 1'b1;
    end else if (a_bios) begin
      prg_aout  = {7'd1, 2'b00, prg_ain[12:0]};
      prg_allow = !prg_write;
    end else if (a_ram) begin
      prg_allow = 1'b1;
    end
  end

  // ---- disk registers (fds_regs.v) and drive (fds_drive.v) ----
  wire       fr_sel, fr_irq, mir_h, dio_en, btick, rdy_n, ehead, d_in, d_wp;
  wire [7:0] fr_d, fctl, fwd, bd;
  fds_regs regs(.clk(clk), .rst(reset), .ce(ce), .cpu_ce(prg_read | prg_write),
                .ab(prg_ain), .we(prg_write), .dout(prg_din), .a_eff(prg_ain), .bus_last(8'h40),
                .rd_sel(fr_sel), .rd_d(fr_d), .irq(fr_irq), .mir_h(mir_h),
                .ctl(fctl), .dio_en(dio_en), .wdata(fwd),
                .byte_tick(btick), .byte_d(bd), .disk_in(d_in), .wprot(d_wp),
                .ready_n(rdy_n), .end_head(ehead));
  assign irq = fr_irq;

  // register 8 of the Mk.II core, kept here: bit 0 disk in, bits 2:1 side
  reg        r8_in;
  reg  [1:0] r8_side;
  wire [1:0] estado_w, lado_w;
  wire [16:0] pos_w;
  wire [15:0] atr_w;
  wire [7:0] perd_w, ngrav_w;
  wire [3:0] sujo_w;
  // the time without a disk of a side change: 2^21 CPU cycles (1.17 s, the Mk.II's); a bench may shorten it
`ifndef FDS_T_FORA_LOG
`define FDS_T_FORA_LOG 21
`endif
  fds_drive #(.DISCO_BASE(20'h18000), .CARIMBO_A(20'h17FF0), .T_FORA_LOG(`FDS_T_FORA_LOG)) drive(
                .clk(clk), .rst(reset), .ce(ce),
                .ctl(fctl), .wdata(fwd), .ins_req(r8_in), .lado_req(r8_side), .wprot_in(1'b0),
                .dk_a(dk_a), .dk_en(dk_en), .dk_d(dk_d), .dk_ok(dk_ok),
                .dw_req(dw_req), .dw_a(dw_a), .dw_d(dw_d), .dw_w(dw_w), .dw_busy(dw_busy),
                .byte_tick(btick), .byte_d(bd), .ready_n(rdy_n), .end_head(ehead),
                .disk_in(d_in), .wprot(d_wp),
                .estado(estado_w), .pos(pos_w), .atrasos(atr_w), .perdas(perd_w),
                .lado_at(lado_w), .sujo(sujo_w), .ngrav(ngrav_w));

  // ---- the side change on L ----
  wire [1:0] last_side = flags[9:8];                           // sides - 1
  wire       pad_ok  = pad[8];
  wire       pad_l   = pad[13];
  wire       pad_oth = pad[15] | pad[14] | pad[12] | pad[11] | (|pad[7:0]);
  reg        ini, pend;
  reg  [1:0] lh;                                               // bit 0 L seen, bit 1 spoiled
  wire [1:0] nxt_side = (r8_side == last_side) ? 2'd0 : (r8_side + 2'd1);
  always @(posedge clk) begin
    if (reset) begin
      r8_in <= 1'b1; r8_side <= 2'd0; ini <= 1'b1; pend <= 1'b0; lh <= 2'd0;
    end else if (ce && pad_ok) begin
      if (ini) begin
        ini <= 1'b0;
        if (pad_l) begin r8_in <= 1'b0; r8_side <= last_side; lh <= 2'd3; end
      end else begin
        if (pend) begin pend <= 1'b0; r8_in <= 1'b1; end
        if (pad_l) lh <= lh | {pad_oth, 1'b1};
        else begin
          lh <= 2'd0;
          if (lh == 2'd1) begin r8_in <= 1'b0; r8_side <= nxt_side; pend <= 1'b1; end
        end
      end
    end
  end

  // ---- sound ($4023 bit 1 enables it) ----
  reg        snd_en;
  wire [5:0] wav_q, vgain, mgain;
  wire       snd_wr = prg_write && a_40xx;
  fds_snd snd(.clk(clk), .reset(reset), .ce(ce), .en(snd_en), .wr(snd_wr), .a(prg_ain[7:0]), .d(prg_din),
              .cpu_wa(prg_ain[5:0]), .wav_q(wav_q), .vol_gain_o(vgain), .mod_gain_o(mgain), .out(snd_out));
  always @(posedge clk) begin
    if (reset) snd_en <= 1'b0;
    else if (ce && prg_write && prg_ain == 16'h4023) snd_en <= prg_din[1];
  end

  // ---- reads: latched on the read strobe (see the header) ----
  reg        rd_wav;
  reg  [7:0] rdq;
  always @(posedge clk) begin
    if (reset) begin rd_wav <= 1'b0; rdq <= 8'h40; end
    else if (ce && prg_read) begin
      rd_wav <= a_snd && (prg_ain[7:6] == 2'b01);
      rdq    <= fr_sel                    ? fr_d :
                (prg_ain == 16'h4090)     ? {2'b01, vgain} :
                (prg_ain == 16'h4092)     ? {2'b01, mgain} :
                                            8'h40;            // open bus: the address high byte
    end
  end
  assign prg_dout = rd_wav ? {2'b01, wav_q} : rdq;

  // ---- PPU side: 8 KB of CHR-RAM, the mirroring of $4025 ----
  assign chr_aout     = vram_ce ? {11'b11_0000_0000_0, vram_a10, chr_ain[9:0]}
                                : {9'b10_0000_000, chr_ain[12:0]};
  assign chr_allow    = 1'b1;
  assign vram_ce      = chr_ain[13];
  assign vram_a10     = mir_h ? chr_ain[11] : chr_ain[10];
  assign chr_dout     = 8'h00;
  assign has_chr_dout = 1'b0;

  // ---- video-bridge taps: a single fixed 8 KB CHR-RAM page, the mirroring of $4025 ----
  always @(posedge clk) begin
    if (reset) begin
      nt_snap_arr <= 2'd1; nt_snap_code <= 4'ha;
    end else if (ce) begin
      nt_snap_arr  <= mir_h ? 2'd0 : 2'd1;                     // H / V
      nt_snap_code <= mir_h ? 4'hc : 4'ha;
    end
  end
  always @(posedge clk) if (ce) begin
    chr_snap_s1_present <= 1'b0;
    chr_snap_s0_bank    <= 8'd0;
    chr_snap_s1_bank    <= 8'd0;
    chr_snap_win        <= 64'd0;
    chr_snap_win_flags  <= 8'd0;
    chr_snap_win_en     <= 1'b0;
  end
endmodule
