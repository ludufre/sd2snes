CORE = gsulp

# Mk.II-only variant of the gsu core for the Link Play mode: the sd2snes_gsu source with
# LPMAP (the Link Play map: $2BB2, the $E0-$EF window, the BRAM twin, the write gate) and
# GSU_LP (no register shadow, no NMI/IRQ hook detection, no savestate window, no overlay
# pause) defined in this project's Verilog Macros.  The plain fpga_gsu.bit of the Mk.II does
# not fit the map (Spartan-3 at 99%); the firmware loads fpga_gsulp.bit instead of fpga_gsu.bit
# only while the Link Play mode is on, where the hook, the overlay and the savestate are off.
# The Mk.III has the map in fpga_gsu.bi3 itself (sd2snes_gsu/main.qsf).
VSRC_DIR = ../sd2snes_gsu

VSRC = address.v cheat.v dac.v dcm.v gsu.v main.v mcu_cmd.v msu.v sd_dma.v spi.v
VHSRC =

HEADER = config.vh

COMMON_IP = dac_buf gsu_cache gsu_fmult gsu_mult gsu_umult msu_databuf snescmd_buf

XIL_IP =
XIL_IPCORE_DIR = ../sd2snes_gsu/ip/mk2

INT_IP = pll
INT_IP_DIR = ../sd2snes_gsu/ip/mk3

include ../settings.mk
include ../common.mk
