# Makefile -- builds gbc_snes.bin, the SNES-side player of the Mk.II Game Boy Color
# core (fpga_gbc.bit, verilog/sd2snes_gbcmk2; AndinhoNFS, GPL-2.0-only).
#
# TOOLCHAIN NOTE: assembled with asar (like snes/gbc, snes/sms, snes/a26, snes/nesmk2),
# not snescom.  The source is the Mk.III player (snes/gbc/gbc_snes.asm) as the author's
# beta shipped it, diagnostics panel and compact mode included -- a different binary
# from the Mk.III's.  Like the cores, a player carries the name of its core with the
# board's extension: gbc_snes.bin here (fpga_gbc.bit), gbc_snes.bi3 on the Mk.III
# (fpga_gbc.bi3), so the two boards never share the file on the card.
#
# Not part of the menu build (snes/Makefile) -- the release build calls this explicitly for the
# Mk.II.  The core and the player ship together: /sd2snes/fpga_gbc.bit without
# /sd2snes/gbc_snes.bin aborts every Game Boy load that routes to the GBC core with
# SUPPLFILE.

ASAR ?= asar
OUT   = ../../misc/gbc_snes.bin
SRC   = gbcmk2_snes.asm

all: $(OUT)

# asar exits non-zero on error, but it also prints errors to stdout while doing so;
# the mkdir keeps a fresh checkout (no misc/) working.
$(OUT): $(SRC)
	@mkdir -p $(@D)
	@rm -f $(OUT)
	$(ASAR) $(SRC) $(OUT)
	@test -s $(OUT) || { echo "*** gbc_snes (mk2) assembly produced no output"; exit 1; }

clean:
	rm -f $(OUT)

.PHONY: all clean
