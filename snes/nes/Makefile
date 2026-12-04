# Makefile -- builds nes_snes.bi3 (the real NES->SNES renderer, phase 1b) with
# snescom+sneslink + the LoROM slicer (gen_lorom.py -- see the long note there:
# snescom/sneslink only produce linear 64KB banks, not the 32KB LoROM
# windowing; the slicer cuts $8000-$FFFF out of each 'page' and fixes
# romsize/checksum). NOT part of the menu build (snes/Makefile) --
# it only runs when called explicitly here.
#
# snescom accepts #include/#define directly in the .a65 files (no external
# cpp feeding it -- same remark as the main Makefile of
# snes/, where "cpp ..." only generates dependencies for make, it is never what
# snescom actually reads).
#
# REAL GOTCHA (found empirically, it cost a whole session): when linking
# SEVERAL .o65 into the same page, sneslink does NOT honour the '*=' of each
# individual object -- it packs the segments SEQUENTIALLY (relinks/
# repositions them), ignoring the declared absolute address. Content that
# MUST sit at an EXACT address even when linked together with other objects
# (the LoROM header at $FFB0 and the Direct Page pointer at $0010, used by
# '[nes_parse_ptr],y') has to become an IPS (snescom -I -J, "never relocated"
# -- the same pattern the main Makefile of snes/ already uses for the menu's
# header.ips). sneslink accepts mixing .o65 (relocatable) and .ips (fixed) in the
# same link, resolving cross references between the two normally.

O65 = nes_data.o65 nes_render.o65 nes_boot.o65 nes_transport_device.o65 nes_apu.o65 nes_snes.o65
IPS = nes_data_zp.ips nes_header.ips
RAW = nes_snes_raw.sfc
# The binary carries the name it has on the card: the core's name with the board's extension (.bi3,
# like the fpga_nes*.bi3; the Mk.II player, snes/nesmk2, is nes_snes.bin).
FINAL = ../../misc/nes_snes.bi3

# MEASUREMENT BUILD (performance telemetry, nes_perf.a65).  `make perf` does NOT
# touch the release binary: it copies the tree into perf_build/, turns on the switch
# NES_PERF only in the copy (nes_equates.i65) and builds misc/nes_snes_perf.{bi3,map}.
# The normal `make` (NES_PERF=0) neither compiles nor links any of the telemetry, and
# nes_snes.bi3 comes out byte for byte the same as before it existed.
NES_PERF ?= 0
ifeq ($(NES_PERF),1)
O65 := $(subst nes_snes.o65,nes_perf.o65 nes_snes.o65,$(O65))
IPS += nes_perf_vars.ips
endif
PERF_DIR = perf_build
PERF_SRC = Makefile gen_lorom.py gen_map.py gen_palette.py $(wildcard nes_*.a65 nes_*.i65)
# Symbol map of the final binary (see gen_map.py). It comes out next to the .bi3: the
# host test (not part of this repository) EXECUTES the real bytes in a 65816 interpreter
# and needs the two together. The map stamps the CRC of the .bi3, so a
# desynchronised pair is refused instead of turning into silent garbage.
MAP = $(FINAL:.bi3=.map)

all: $(FINAL) $(MAP)

$(FINAL): $(RAW) gen_lorom.py
	@mkdir -p $(@D)
	python3 gen_lorom.py $(RAW) $(FINAL) --pages 1 --romsize 0x05

# The map comes out AFTER the .bi3: the stamped CRC is the one of the final file, already sliced and
# with the checksum fixed by gen_lorom.py. link.log and the *.o65.log/*.ips.log already
# exist here: $(FINAL) depends on $(RAW), which is what produces them. The ORDER of the
# objects has to be the SAME as sneslink's -- it is what matches each object with its
# 'object_<N>_code' in link.log.
$(MAP): $(FINAL) gen_map.py
	python3 gen_map.py link.log $(FINAL) $@ $(O65) $(IPS)

$(RAW): $(O65) $(IPS)
	sneslink -fsmc -o $@ $(O65) $(IPS) 2>&1 | tee link.log
	@if grep -qE "ERROR:|still undefined|still not defined" link.log; then \
	  echo "*** nes_snes link FAILED (see snes/nes/link.log)"; exit 1; fi

# TRAVA DE BUILD (v2.7, sprites 8x16) -- nes_data.o65 tem regra PROPRIA (a
# explicita vence a pattern) so' por causa dela. O nes_apply_vblank deriva a
# fonte da pagina alta da OAM (slots 64-127) somando $0600 ao PROPRIO
# nes_av_fbo (fb_oam0 $7F4000 -> fb_oam0b $7F4600; fb_oam1 $7F4100 ->
# fb_oam1b $7F4700). Se qualquer um dos quatro blocos mudar de endereco em
# nes_data.a65, a NMI passa a DMAr 256B de WRAM ERRADA direto pros slots
# 64-127 da OAM -- em silencio, e nenhum gate garante pegar. A regra le os
# enderecos REAIS no log de simbolos do snescom e ABORTA o build.
# Fica na compilacao (nao no link) de proposito: assim vale tambem para o
# build do HARNESS, que pede estes .o65 por 'make -C' e nunca linka o
# nes_snes_raw.sfc.
nes_data.o65: nes_data.a65
	snescom -J -Wall -o $@ $< 2>&1 | tee $@.log
	@if grep -q "Error:" $@.log; then \
	  echo "*** snescom FAILED on $< (see $@.log)"; rm -f $@; exit 1; fi
	@a=`sed -n 's/^ *\([0-9A-Fa-f]*\) nes_fb_oam0$$/\1/p' $@.log`; \
	 b=`sed -n 's/^ *\([0-9A-Fa-f]*\) nes_fb_oam0b$$/\1/p' $@.log`; \
	 c=`sed -n 's/^ *\([0-9A-Fa-f]*\) nes_fb_oam1$$/\1/p' $@.log`; \
	 d=`sed -n 's/^ *\([0-9A-Fa-f]*\) nes_fb_oam1b$$/\1/p' $@.log`; \
	 if [ -z "$$a" ] || [ -z "$$b" ] || [ -z "$$c" ] || [ -z "$$d" ]; then \
	   echo "*** trava OAM 8x16: simbolo fb_oam? ausente em $@.log"; rm -f $@; exit 1; fi; \
	 if [ $$((0x$$b - 0x$$a)) -ne $$((0x0600)) ] || [ $$((0x$$d - 0x$$c)) -ne $$((0x0600)) ]; then \
	   echo "*** trava OAM 8x16: fb_oam?b tem de ficar em fb_oam?+\$$0600"; \
	   echo "    fb_oam0=\$$$$a fb_oam0b=\$$$$b  fb_oam1=\$$$$c fb_oam1b=\$$$$d"; \
	   echo "    (ver o 'adc #\$$0600' em nes_apply_vblank e o mapa em nes_data.a65)"; \
	   rm -f $@; exit 1; fi

# Regra generica .a65 -> .o65 (mesmo padrao/guard de snes/Makefile: o
# "| tee" mascara o exit code do snescom, entao grepa o log e falha alto).
%.o65 %.o65.log: %.a65
	snescom -J -Wall -o $(@:.log=) $< 2>&1 | tee $(@:.log=).log
	@if grep -q "Error:" $(@:.log=).log; then \
	  echo "*** snescom FAILED on $< (see $(@:.log=).log)"; rm -f $(@:.log=); exit 1; fi

# .a65 -> .ips (conteudo de endereco FIXO, nunca relocado -- ver nota acima).
%.ips %.ips.log: %.a65
	snescom -I -J -Wall -o $(@:.log=) $< 2>&1 | tee $(@:.log=).log
	@if grep -q "Error:" $(@:.log=).log; then \
	  echo "*** snescom FAILED on $< (see $(@:.log=).log)"; rm -f $(@:.log=); exit 1; fi

# `make perf`: see the MEASUREMENT BUILD block at the top.
perf:
	rm -rf $(PERF_DIR) && mkdir $(PERF_DIR)
	cp $(PERF_SRC) $(PERF_DIR)/
	sed 's|^/\* NES_PERF_SWITCH \*/|\#define NES_PERF|' nes_equates.i65 > $(PERF_DIR)/nes_equates.i65
	@grep -q '^#define NES_PERF$$' $(PERF_DIR)/nes_equates.i65 || { echo "*** NES_PERF_SWITCH ausente em nes_equates.i65"; exit 1; }
	$(MAKE) -C $(PERF_DIR) NES_PERF=1 FINAL=../../../misc/nes_snes_perf.bi3

# The .bi3 ships TOGETHER with the .map: without the map the host gate skips the renderer block
# and stays green without having executed anything.
clean:
	rm -rf $(PERF_DIR)
	rm -f *.o65 *.o65.log *.ips *.ips.log $(RAW) link.log $(FINAL) $(MAP)

.PHONY: all clean perf
