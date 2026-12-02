CORE = gbcmk2

# Game Boy Color on the Mk.II (XC3S400): the GBC core by AndinhoNFS (GPL-2.0, see NOTICE).  The
# sd2snes_gbc core of the Mk.III cut down to fit the Spartan-3: the SM83 is a microcoded CPU
# (sm83u_mc.v, microcode in ucode_init.vh / ucode.hex), the clock runs in the Exact mode only
# (gbc_clk_exato.v, no genlock), audio goes out through I2S (gb_i2s.v), and the C6 frame buffer,
# the cheat hook and the MSU-1 are stubs.  A self-contained tree: the shell (address, dcm, main,
# mcu_cmd, sd_dma, spi) is the one of sd2snes_sgb with the Mk.II edits of this core; the IP is the
# one of sd2snes_sgb.  The SNES-side player is snes/gbcmk2.  sgb_cpu_m52f.v is the CPU/PPU/APU
# of the core (the file name is the one of the author's tree).
#
# The firmware of the Mk.II loads FPGA_FILE(gbc) = /sd2snes/fpga_gbc.bit (the Mk.III loads the
# fpga_gbc.bi3 of sd2snes_gbc), so the mk2 target also leaves a copy named fpga_gbc.bit: that is
# the file the release build ships.
VSRC = address.v clk_test.v dcm.v gb_i2s.v gbc_bridge_m51.v gbc_clk_exato.v main.v mcu_cmd.v \
       sd_dma.v sgb.v sgb_cpu_m52f.v sm83u_mc.v spi.v stub_c6_fb.v stub_cheat.v stub_msu.v
VHSRC =

HEADER = config.vh ucode_campos.vh ucode_init.vh

COMMON_IP = vram oam hram snescmd_buf

XIL_IP =
XIL_IPCORE_DIR = ../sd2snes_sgb/ip/mk2

INT_IP = pll

include ../settings.mk
include ../common.mk

mk2: fpga_gbc.bit
fpga_gbc.bit: fpga_$(CORE).bit
	cp -f $< $@

mk2_clean: mk2_clean_gbc
mk2_clean_gbc:
	rm -f fpga_gbc.bit

.PHONY: mk2_clean_gbc
