`timescale 1ns/1ps
// tb_mcu_bserase: the MCU side of the chip erase flag (mcu_cmd.v, opcode 0xdd), as
// fpga_bs_erase_all() reads it: 0xf0 first (leaves 0xA5 in the buffer), then 0xdd answers
// 0xB5 and {5'b0, all, seq}.  A core without 0xdd must answer the 0xf0 echo twice (A5 A5),
// and 0xf1 must keep its old layout bit for bit:
//   {SD_DMA, DAC, MSU[7], seq, blk[2:0]}, {blk[3], MSU[6:0]}.
//
// Run (mcu_cmd.v FIRST: it sets the BSX_* macros):
//   iverilog -g2005 -DMK3 -o tb_mcu_bserase mcu_cmd.v clk_test.v tb_mcu_bserase.v && vvp tb_mcu_bserase
//   iverilog -g2005 -DMK2 -DBASE_EXT -o tb_mcu_bserase mcu_cmd.v clk_test.v tb_mcu_bserase.v && vvp tb_mcu_bserase
// Any view without BSX_ERASEALL (e.g. -DMK2, or an older mcu_cmd.v) checks the A5 A5 answer.
module tb;
reg clk=0; always #5 clk=~clk;
// SPI front end at the cmd_ready / param_ready level, as in tb_bsx_rx.v: the strobe after
// byte k comes with spi_byte_cnt = k + 1; the byte the MCU clocks in next is spi_data_out.
reg        cmd_ready = 0, param_ready = 0;
reg [7:0]  cmd_data = 0, param_data = 0;
reg [31:0] spi_byte_cnt = 0;
wire [7:0] spi_out;
reg [1:0] seq = 0; reg [3:0] blk = 0; reg all = 0;
reg sd_dma = 0, dac = 0; reg [7:0] msu = 0;

mcu_cmd mcu(
  .clk(clk),
  .cmd_ready(cmd_ready),
  .param_ready(param_ready),
  .cmd_data(cmd_data),
  .param_data(param_data),
  .spi_data_out(spi_out),
  .spi_byte_cnt(spi_byte_cnt),
  .spi_bit_cnt(3'b000),
  .mcu_rq_rdy(1'b0),
  .mcu_data_in(8'h00),
  .SD_DMA_STATUS(sd_dma),
  .DAC_STATUS(dac),
  .MSU_STATUS(msu),
`ifdef BSX_ERASEALL
  .bs_erase_all(all),
`endif
  .bs_erase_seq(seq),
  .bs_erase_blk(blk)
);

task spi_strobe(input is_cmd, input [7:0] d, input [31:0] cnt);
  begin
    @(posedge clk) begin
      spi_byte_cnt <= cnt;
      if (is_cmd) begin cmd_data <= d; cmd_ready <= 1; end
      else begin param_data <= d; param_ready <= 1; end
    end
    @(posedge clk) begin cmd_ready <= 0; param_ready <= 0; end
    repeat (2) @(posedge clk);
  end
endtask

// a read command: opcode, then n bytes clocked in (each with a dummy 0x00 out)
reg [7:0] rd [1:4];
task mcu_read(input [7:0] op, input integer n);
  integer k;
  begin
    spi_strobe(1, op, 1);
    rd[1] = spi_out;
    for (k = 2; k <= n; k = k + 1) begin
      spi_strobe(0, 8'h00, k);
      rd[k] = spi_out;
    end
    spi_byte_cnt <= 0;
    repeat (2) @(posedge clk);
  end
endtask

integer errors = 0, i;
task check(input [7:0] got, input [7:0] want, input [8*28-1:0] what); begin
  if (got !== want) begin $display("FAIL %0s: %02x (want %02x)", what, got, want); errors = errors + 1; end
end endtask

// fpga_bs_erase_all(): 0xf0, then 0xdd with two bytes
task erase_info(input [1:0] s, input a); begin
  mcu_read(8'hf0, 1);
  check(rd[1], 8'hA5, "0xf0 echo");
  mcu_read(8'hdd, 2);
`ifdef BSX_ERASEALL
  check(rd[1], 8'hB5, "0xdd signature");
  check(rd[2], {5'b0, a, s}, "0xdd {all, seq}");
`else
  check(rd[1], 8'hA5, "0xdd on a core without it (1)");
  check(rd[2], 8'hA5, "0xdd on a core without it (2)");
`endif
end endtask

initial begin
`ifdef BSX_ERASEALL
  $display("view with BSX_ERASEALL: 0xdd answers B5, {all, seq}");
`else
  $display("view without BSX_ERASEALL: 0xdd must leave the 0xf0 echo");
`endif
  repeat (4) @(posedge clk);
  for (i = 0; i < 64; i = i + 1) begin
    {all, seq} = i[2:0];
    blk = i[5:2] ^ i[3:0];
    {sd_dma, dac} = i[5:4];
    msu = {i[0], i[6:0] ^ 7'h55};
    repeat (3) @(posedge clk);
    erase_info(seq, all);
    mcu_read(8'hf1, 2);
    check(rd[1], {sd_dma, dac, msu[7], seq, blk[2:0]}, "0xf1 byte 1");
    check(rd[2], {blk[3], msu[6:0]}, "0xf1 byte 2");
  end
  if (errors) $display("RESULT: %0d FAIL", errors); else $display("RESULT: PASS");
  $finish;
end
endmodule
