# NES on the Mk.II (XC3S400): the STormNes core by AndinhoNFS (GPL-2.0-only, see NOTICE),
# the part the 21 variants verilog/sd2snes_nesmk2_<core> share.  Each variant is
# sd2snes_base with the NESMK2 macro: sd2snes_base/main.v puts nes_top (this directory)
# where the FPGA copier was and a26_i2s where the DAC was; the modules the NES does not use
# are the Atari core's port-compatible stubs, and the clk_test of the base is a stub here.
# BOOTLEG (also in the variants' Verilog Macros) gives address.v its LoROM-only decoder:
# the SNES side is one LoROM player, snes/nesmk2.  The family (mappers) of a variant is
# NESMK2_FAM in its .xise, its placer cost table there too, its timing groups in its
# ucf.extra.  The firmware side is src/nesmk2.c (CONFIG_MK2).  The Mk.III runs another
# core, sd2snes_nes.
NESMK2_DIR = ../sd2snes_nesmk2

VSRC_DIR = ../sd2snes_base
VSRC = address.v dcm.v main.v mcu_cmd.v sd_dma.v spi.v
VHSRC =

NESMK2_V = c6502.v clk_test_nes.v m6502n.v nes_apu.v nes_apu_mux.v nes_ce.v nes_eep.v \
           nes_mem.v nes_mmc3.v nes_phase.v nes_ppu_mirror.v nes_rbk.v nes_sys.v nes_top.v \
           nes_vrc6snd.v nes_xl_chr.v nes_xl_frame.v nes_xl_jrn.v nes_xl_tmap.v nes_xlat.v \
           $(NESMK2_EXTRA)
nesmk2_src = $(firstword $(wildcard $(1)) \
                         $(foreach o,$(NESMK2_OVL),$(wildcard $(NESMK2_DIR)/$(o)/$(1))) \
                         $(NESMK2_DIR)/$(1))

VSRC_LOCAL = $(foreach f,$(NESMK2_V),$(call nesmk2_src,$(f))) \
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
# so each variant gets a copy (gitignored) of the ones in $(NESMK2_DIR).
NESMK2_HEX = c6502_dec.hex apu_pulse.hex apu_tnd.hex nes_pal.hex nes_aux.hex
main.ngc: $(NESMK2_HEX)
$(NESMK2_HEX): %.hex: $(NESMK2_DIR)/%.hex
	cp -f $< $@

nesmk2-sources:
	@for f in $(VSRC_LOCAL); do echo $$f; done
.PHONY: nesmk2-sources
