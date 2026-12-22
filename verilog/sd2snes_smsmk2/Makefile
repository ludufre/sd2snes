CORE = smsmk2

# Master System for the Mk.II (XC3S400): the STormSMS core by AndinhoNFS (GPL-2.0-only, see
# NOTICE), as a variant of sd2snes_base.  With SMSMK2 defined (this project's Verilog Macros)
# sd2snes_base/main.v puts sms_top where the FPGA copier was and a26_i2s where the DAC was; the
# modules this mode does not use are the Atari core's port-compatible stubs.
# The SNES side is snes/smsmk2 (cc65), the firmware side src/sms.c.  The Mk.III runs a
# different core, sd2snes_sms.
#
# The firmware of the Mk.II loads FPGA_FILE(sms) = /sd2snes/fpga_sms.bit, so the mk2 target also
# leaves a copy with that name: that is the file the release build ships.
VSRC_DIR = ../sd2snes_base
VSRC = address.v dcm.v main.v mcu_cmd.v sd_dma.v spi.v
VHSRC =

VSRC_LOCAL = clk_test_sms.v sms_top.v sms_mem.v sms_vdp.v sms_psg.v sms_trad.v z80u.v z80u_alu.v z80u_rom.v \
             $(addprefix ../sd2snes_atari/, \
               a26_i2s.v stub_bsx.v stub_cheat.v stub_ctx.v stub_msu.v stub_rtc.v stub_sfxdma.v stub_srtc.v)

COMMON_IP = snescmd_buf

HEADER = ../sd2snes_base/config.vh

XIL_IP =
XIL_IPCORE_DIR = ../sd2snes_base/ip/mk2

INT_IP = pll

include ../settings.mk
include ../common.mk

main.ngc: z80u_nobal.xcf z80u_gerado.vh

mk2: fpga_sms.bit
fpga_sms.bit: fpga_$(CORE).bit
	cp -f $< $@

mk2_clean: mk2_clean_sms
mk2_clean_sms:
	rm -f fpga_sms.bit

.PHONY: mk2_clean_sms
