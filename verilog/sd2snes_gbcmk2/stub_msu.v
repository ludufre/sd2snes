// GERADO a partir de verilog/sd2snes_sgb/msu.v (modulo msu). Nao editar.
module msu(
  input           clkin,
  input           enable,
  input  [13:0]   pgm_address,
  input  [7:0]    pgm_data,
  input           pgm_we,
  input  [2:0]    reg_addr,
  input  [7:0]    reg_data_in,
  output [7:0]    reg_data_out,
  input           reg_oe_falling,
  input           reg_oe_rising,
  input           reg_we_rising,
  output [7:0]    status_out,
  output [7:0]    volume_out,
  output          volume_latch_out,
  output [31:0]   addr_out,
  output [15:0]   track_out,
  input  [5:0]    status_reset_bits,
  input  [5:0]    status_set_bits,
  input           status_reset_we,
  input  [13:0]   msu_address_ext,
  input           msu_address_ext_write,
  output          DBG_msu_reg_oe_rising,
  output          DBG_msu_reg_oe_falling,
  output          DBG_msu_reg_we_rising,
  output [13:0]   DBG_msu_address,
  output          DBG_msu_address_ext_write_rising
);
  reg [7:0]    reg_data_out_r = 0; assign reg_data_out = reg_data_out_r;
  reg [7:0]    status_out_r = 0; assign status_out = status_out_r;
  reg [7:0]    volume_out_r = 0; assign volume_out = volume_out_r;
  reg          volume_latch_out_r = 0; assign volume_latch_out = volume_latch_out_r;
  reg [31:0]   addr_out_r = 0; assign addr_out = addr_out_r;
  reg [15:0]   track_out_r = 0; assign track_out = track_out_r;
  reg          DBG_msu_reg_oe_rising_r = 0; assign DBG_msu_reg_oe_rising = DBG_msu_reg_oe_rising_r;
  reg          DBG_msu_reg_oe_falling_r = 0; assign DBG_msu_reg_oe_falling = DBG_msu_reg_oe_falling_r;
  reg          DBG_msu_reg_we_rising_r = 0; assign DBG_msu_reg_we_rising = DBG_msu_reg_we_rising_r;
  reg [13:0]   DBG_msu_address_r = 0; assign DBG_msu_address = DBG_msu_address_r;
  reg          DBG_msu_address_ext_write_rising_r = 0; assign DBG_msu_address_ext_write_rising = DBG_msu_address_ext_write_rising_r;
endmodule
