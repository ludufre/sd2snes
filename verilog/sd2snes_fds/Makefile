CORE = fds

# Famicom Disk System on the Mk.II (XC3S400): the STorm FDS core by AndinhoNFS (GPL-2.0-only,
# see NOTICE).  It is the NES of the Mk.II (verilog/sd2snes_nesmk2) with the mappers and the
# CHR-ROM taken out and the disk drive put in: sd2snes_base with the NESMK2 and BOOTLEG macros
# and mapper family 0, like sd2snes_nesmk2_d, but with the five NES files the FDS changes
# (nes_mem, nes_sys, nes_top, nes_xl_chr, nes_xlat) and the drive (fds_drive, fds_regs) from
# this directory.  The other NES files are the shared ones of sd2snes_nesmk2, the stubs those
# of sd2snes_atari.  The firmware side is src/fdsmk2.c (CONFIG_FDS, Mk.II only), the SNES side
# the FDS build of the Mk.II NES player (make -C snes/nesmk2 fds -> misc/fdsmk2_snes.bin).
NESMK2_DIR = ../sd2snes_nesmk2

VSRC_DIR = ../sd2snes_base
VSRC = address.v dcm.v main.v mcu_cmd.v sd_dma.v spi.v
VHSRC =

VSRC_LOCAL = fds_drive.v fds_regs.v nes_mem.v nes_sys.v nes_top.v nes_xl_chr.v nes_xlat.v \
             $(addprefix $(NESMK2_DIR)/, \
               c6502.v clk_test_nes.v m6502n.v nes_apu.v nes_apu_mux.v nes_ce.v nes_eep.v \
               nes_mmc3.v nes_phase.v nes_ppu_mirror.v nes_rbk.v nes_vrc6snd.v fds/nes_xl_frame.v \
               nes_xl_jrn.v nes_xl_tmap.v) \
             $(addprefix ../sd2snes_atari/, \
               a26_i2s.v stub_bsx.v stub_cheat.v stub_ctx.v stub_msu.v stub_rtc.v stub_sfxdma.v \
               stub_srtc.v)

COMMON_IP = snescmd_buf

HEADER = ../sd2snes_base/config.vh

XIL_IP =
XIL_IPCORE_DIR = ../sd2snes_base/ip/mk2

INT_IP = pll

include ../settings.mk
include ../common.mk

# The tables the RTL reads with $readmemh: XST looks them up in the directory it runs in,
# so the core gets a copy (gitignored) of the ones in $(NESMK2_DIR).  The frame translator
# and its aux table are the NES's of before the palette moved into the NES cores
# ($(NESMK2_DIR)/fds/): the FDS core and its player still use the one palette.
NESMK2_HEX = c6502_dec.hex apu_pulse.hex apu_tnd.hex nes_pal.hex
main.ngc: $(NESMK2_HEX) nes_aux.hex
$(NESMK2_HEX): %.hex: $(NESMK2_DIR)/%.hex
	cp -f $< $@
nes_aux.hex: $(NESMK2_DIR)/fds/nes_aux.hex
	cp -f $< $@
