CORE = bsx

# mk2-only variant of the base core with the BS-X satellite receiver (the over-the-air
# program download, sd2snes_base/bsx.v): the same source with BSX_MK2 defined (this
# project's Verilog Macros). The firmware loads fpga_bsx.bit for BS-X carts (mapper 3)
# only, so fpga_base and fpga_basex stay as they were. See the BSX_RX block in bsx.v.
# It is the lean base core plus the receiver and the base-unit pack write (BSX_PACKWR: the
# Town saves a dest 2/3 download into the BS-X cart's own Memory Pack), without BASE_EXT: no
# BS-X cart uses the Sufami Turbo map, the Gamars window, the .mpk slot or the BS-LoROM remap.
VSRC_DIR = ../sd2snes_base

VSRC = address.v cheat.v clk_test.v ctx.v dac.v dcm.v dma.v bsx.v rtc.v srtc.v main.v mcu_cmd.v msu.v sd_dma.v spi.v sfxdma.v
VHSRC =

COMMON_IP = dac_buf msu_databuf snescmd_buf

HEADER = config.vh

XIL_IP =
XIL_IPCORE_DIR = ../sd2snes_base/ip/mk2

INT_IP = pll

include ../settings.mk
include ../common.mk
