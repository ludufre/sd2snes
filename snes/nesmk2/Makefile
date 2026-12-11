# Makefile -- builds nes_snes.bin, the SNES-side player of the Mk.II NES cores
# (verilog/sd2snes_nesmk2_*, the STormNes core by AndinhoNFS, GPL-2.0-only).  One player
# serves all the cores: each frame buffer's header says what the core put there.
# TOOLCHAIN NOTE: assembled with asar (like snes/sms, snes/a26, snes/gbc), not snescom.
# The release build leaves the diagnostics out (DIAGRIT=0, the player's default): no counters
# screen (L+R+Start+Up) and no L+R / L+R+Select service combos.  `make DIAGRIT=1` builds the
# diagnostic player the author's beta shipped (2e4cf544).  font.inc (gen_font.py) and
# pal_emph.inc (mk_pal_emph.py over verilog/sd2snes_nesmk2/nes_pal.hex) are generated and
# committed; fix_snes_checksum.py is for images assembled another way (asar writes the
# checksum itself).
#
# `make fds` builds fds_snes.bin, the player of the Famicom Disk System core (fpga_fds.bit,
# AndinhoNFS - STorm FDS, GPL-2.0-only), from its own copy of the source, fds_player.asm +
# fds_cache.asm (as the author keeps it): the NES player as it was before the palette and per-line
# layout work, plus the disk side change on L (FdsLado) and its own name and config block (-DFDS=1).
# The FDS core has none of the NES core's later registers, so the FDS player does not follow the NES
# one.  `make fds DIAGRIT=1` is the image of the FDS beta 1 (8e4f9e18...).
#
# Not part of the menu build -- the release build calls this explicitly for the Mk.II.
# The cores and the player ship together: a /sd2snes/fpga_nesmk2_*.bit without
# /sd2snes/nes_snes.bin aborts every .nes load on the Mk.II with SUPPLFILE.  Like the cores, a
# player carries the board's extension: these are .bin (the Mk.III's renderer, snes/nes, is nes_snes.bi3).

ASAR ?= asar
DIAGRIT ?= 0
OUT   = ../../misc/nes_snes.bin
FDS_OUT = ../../misc/fds_snes.bin
SRC   = nes_player_r6.asm
FDS_SRC = fds_player.asm

all: $(OUT)

fds: $(FDS_OUT)

$(FDS_OUT): $(FDS_SRC) fds_cache.asm font.inc pal_emph.inc
	@mkdir -p $(@D)
	@rm -f $(FDS_OUT)
	$(ASAR) -DDIAGRIT=$(DIAGRIT) -DFDS=1 $(FDS_SRC) $(FDS_OUT)
	@test -s $(FDS_OUT) || { echo "*** fds_snes (mk2) assembly produced no output"; exit 1; }

$(OUT): $(SRC) cache.asm font.inc pal_emph.inc m5_irq.asm pal_sel.asm pal_osd.inc pal_tabs.inc lpl_irq.asm
	@mkdir -p $(@D)
	@rm -f $(OUT)
	$(ASAR) -DDIAGRIT=$(DIAGRIT) $(SRC) $(OUT)
	@test -s $(OUT) || { echo "*** nes_snes (mk2) assembly produced no output"; exit 1; }

# the generated tables (committed): regenerate after a palette or font change
tables:
	python3 gen_font.py
	python3 mk_pal_emph.py ../../verilog/sd2snes_nesmk2/nes_pal.hex pal_emph.inc
	rm -rf palgen.tmp
	python3 gera_paletas.py palgen.tmp --confere pal_emph.inc
	cp palgen.tmp/pal_tabs.inc pal_tabs.inc
	rm -rf palgen.tmp

clean:
	rm -f $(OUT) $(FDS_OUT)

.PHONY: all fds clean tables
