// GERADO a partir de verilog/sd2snes_sgb/cheat.v (modulo cheat). Nao editar.
module cheat(
  input           clk,
  input  [7:0]    SNES_PA,
  input  [23:0]   SNES_ADDR,
  input  [7:0]    SNES_DATA,
  input           SNES_wr_strobe,
  input           SNES_rd_strobe,
  input           SNES_reset_strobe,
  input           snescmd_enable,
  input           nmicmd_enable,
  input           return_vector_enable,
  input           reset_vector_enable,
  input           branch1_enable,
  input           branch2_enable,
  input           button_enable,
  input           button_addr,
  input           snescmd_rdy,
  output          snescmd_we_cheat,
  output [8:0]    snescmd_addr_cheat,
  output [7:0]    snescmd_data_cheat,
  output          button_ctx_valid,
  output          button_ctx_mode,
  input  [11:0]   DBG_ADDR,
  output [7:0]    DBG_DATA_OUT,
  input           pad_latch,
  input           snes_ajr,
  input           SNES_cycle_start,
  input  [2:0]    pgm_idx,
  input           pgm_we,
  input  [31:0]   pgm_in,
  output [7:0]    data_out,
  output          cheat_hit,
  output          snescmd_unlock
);
  reg          snescmd_we_cheat_r = 0; assign snescmd_we_cheat = snescmd_we_cheat_r;
  reg [8:0]    snescmd_addr_cheat_r = 0; assign snescmd_addr_cheat = snescmd_addr_cheat_r;
  reg [7:0]    snescmd_data_cheat_r = 0; assign snescmd_data_cheat = snescmd_data_cheat_r;
  reg          button_ctx_valid_r = 0; assign button_ctx_valid = button_ctx_valid_r;
  reg          button_ctx_mode_r = 0; assign button_ctx_mode = button_ctx_mode_r;
  reg [7:0]    DBG_DATA_OUT_r = 0; assign DBG_DATA_OUT = DBG_DATA_OUT_r;
  reg [7:0]    data_out_r = 0; assign data_out = data_out_r;
  reg          cheat_hit_r = 0; assign cheat_hit = cheat_hit_r;
  reg          snescmd_unlock_r = 0; assign snescmd_unlock = snescmd_unlock_r;
endmodule
