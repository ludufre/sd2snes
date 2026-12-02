// gbc_clk_exato.v -- M5.1: gbc_clk SO no modo Exato (sem o genlock PI do original).
//
// Mesmas portas do sd2snes_gbc/gbc_clk.v (ludufre, GPL-2.0), para trocar o arquivo sem tocar em quem o
// instancia.  O acumulador de fase e o mesmo do original: K2 fixo em K2_EXACT (4,194304 MHz a 84 MHz,
// 24 bits fracionarios), ce2 = cada carry, ce1 = um carry sim, outro nao, bus_edge = ce1 / 4, e 'hold'
// congela tudo (CLK_HOLD do sgb_cpu).  Sem genlock: locked = exact_mode, como o original ("o modo Exato
// reporta LOCKED por construcao"), e sync_err_last = 0 (so alimentava a telemetria GBDG).
// sync_strobe, frame_dot_ctr e lcd_on ficam sem uso.
// Prova de equivalencia com o original em modo Exato: em simulacao (design notes, not part of this repository).
module gbc_clk(
  input         RST,
  input         CLK,
  input         exact_mode,
  input         sync_strobe,
  input  [16:0] frame_dot_ctr,
  input         lcd_on,
  input         hold,
  output        ce1,
  output        ce2,
  output        bus_edge,
  output        locked,
  output [15:0] sync_err_last
);
  localparam [23:0] K2_EXACT = 24'd1675446;

  reg  [23:0] acc_r;
  reg         ce2_r;
  reg         ce1_r;
  reg         ce_phase_r;
  wire [24:0] acc_next = {1'b0, acc_r} + {1'b0, K2_EXACT};
  wire        carry    = acc_next[24];

  always @(posedge CLK) begin
    if (RST) begin
      acc_r      <= 24'd0;
      ce2_r      <= 1'b0;
      ce1_r      <= 1'b0;
      ce_phase_r <= 1'b0;
    end
    else begin
      if (~hold) acc_r <= acc_next[23:0];
      ce2_r <= carry & ~hold;
      ce1_r <= carry & ce_phase_r & ~hold;
      if (carry & ~hold) ce_phase_r <= ~ce_phase_r;
    end
  end
  assign ce1 = ce1_r;
  assign ce2 = ce2_r;

  reg  [1:0] bus_ctr_r;
  always @(posedge CLK) bus_ctr_r <= RST ? 2'b00 : bus_ctr_r + (ce1_r ? 2'd1 : 2'd0);
  assign bus_edge = ce1_r & &bus_ctr_r;

  assign locked        = exact_mode;   // igual ao original: assign locked = exact_mode | locked_r
  assign sync_err_last = 16'd0;
endmodule
