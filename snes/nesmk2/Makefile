# Makefile -- builds nesmk2_snes.bin, the SNES-side player of the Mk.II NES cores
# (verilog/sd2snes_nesmk2_*, the STormNes core by AndinhoNFS, GPL-2.0-only).  One player
# serves all 13 cores: each frame buffer's header says what the core put there.
#
# TOOLCHAIN NOTE: assembled with asar (like snes/sms, snes/a26, snes/gbc), not snescom.
# The release build leaves the diagnostics out (DIAGRIT=0, the player's default): no counters
# screen (L+R+Start+Up) and no L+R / L+R+Select service combos.  `make DIAGRIT=1` builds the
# diagnostic player the author's beta shipped (2e4cf544).  font.inc (gen_font.py) and
# pal_emph.inc (mk_pal_emph.py over verilog/sd2snes_nesmk2/nes_pal.hex) are generated and
# committed; fix_snes_checksum.py is for images assembled another way (asar writes the
# checksum itself).
#
# Not part of the menu build -- build.sh calls this explicitly for the Mk.II.
# The cores and the player ship together: a /sd2snes/fpga_nesmk2_*.bit without
# /sd2snes/nesmk2_snes.bin aborts every .nes load on the Mk.II with SUPPLFILE.

ASAR ?= asar
DIAGRIT ?= 0
OUT   = ../../misc/nesmk2_snes.bin
SRC   = nes_player_r6.asm

all: $(OUT)

$(OUT): $(SRC) cache.asm font.inc pal_emph.inc
	@mkdir -p $(@D)
	@rm -f $(OUT)
	$(ASAR) -DDIAGRIT=$(DIAGRIT) $(SRC) $(OUT)
	@test -s $(OUT) || { echo "*** nesmk2_snes assembly produced no output"; exit 1; }

# the generated tables (committed): regenerate after a palette or font change
tables:
	python3 gen_font.py
	python3 mk_pal_emph.py ../../verilog/sd2snes_nesmk2/nes_pal.hex pal_emph.inc

clean:
	rm -f $(OUT)

.PHONY: all clean tables
