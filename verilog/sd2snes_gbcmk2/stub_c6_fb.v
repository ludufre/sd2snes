// GERADO a partir de verilog/sd2snes_gbc/c6_fb.v (modulo c6_fb). Nao editar.
module c6_fb(
  input           CLK,
  input           RST,
  input           PX_VALID,
  input  [7:0]    PX_X,
  input  [7:0]    PX_Y,
  input  [14:0]   PX_BGR,
  input           TAP_LY0,
  input           TAP_VBLANK,
  input           CTL_WR,
  input           ROWDONE_WR,
  input  [7:0]    WR_DATA,
  input           SEL,
  input  [15:0]   VADDR,
  output [7:0]    VIEW_BYTE,
  input  [7:0]    STAT_OFF,
  output [7:0]    STAT_BYTE,
  output          STAT_HIT,
  input  [15:0]   COLW_N,
  output [7:0]    FLAGS,
  output [7:0]    CL_BYTE,
  output [15:0]   ROWS_DROPPED,
  output [15:0]   ROWDONE_BAD,
  output [15:0]   CL_SWITCHES,
  output [15:0]   FRAMES
);
  reg [7:0]    VIEW_BYTE_r = 0; assign VIEW_BYTE = VIEW_BYTE_r;
  reg [7:0]    STAT_BYTE_r = 0; assign STAT_BYTE = STAT_BYTE_r;
  reg          STAT_HIT_r = 0; assign STAT_HIT = STAT_HIT_r;
  reg [7:0]    FLAGS_r = 0; assign FLAGS = FLAGS_r;
  reg [7:0]    CL_BYTE_r = 0; assign CL_BYTE = CL_BYTE_r;
  reg [15:0]   ROWS_DROPPED_r = 0; assign ROWS_DROPPED = ROWS_DROPPED_r;
  reg [15:0]   ROWDONE_BAD_r = 0; assign ROWDONE_BAD = ROWDONE_BAD_r;
  reg [15:0]   CL_SWITCHES_r = 0; assign CL_SWITCHES = CL_SWITCHES_r;
  reg [15:0]   FRAMES_r = 0; assign FRAMES = FRAMES_r;
endmodule
