# Simulation of the audio path and of the whole core. Needs Verilator.
#   make            all checks
#   make sine       frequency response, needs numpy
VERILATOR ?= verilator
PYTHON ?= python3
SEEDS ?= 1 2 3 4 5 6 7 8
FRAMES ?= 150000
VPAR = -O3 -Wno-fatal -Wno-lint --x-initial 0 -DMK3 -I..

DAC_SRC = ../dac.v ../pcm_fifo.v ../resample.v

.PHONY: all dac pcm sine clean
all: dac pcm

obj_dac/Vdac: dac_test.cpp $(DAC_SRC) coef
	$(VERILATOR) --cc --exe --build $(VPAR) -CFLAGS -O2 --Mdir obj_dac --top-module dac $(DAC_SRC) dac_test.cpp > obj_dac.log || (cat obj_dac.log; exit 1)

# the RTL and the test look for the table in the current directory
.PHONY: coef
coef:
	@cmp -s ../fir_coef.hex fir_coef.hex || cp ../fir_coef.hex .

dac: $(SEEDS:%=run_dac_%)
run_dac_%: obj_dac/Vdac
	./obj_dac/Vdac $* $(FRAMES)

COMMON = ../sd_dma.v ../psram_ce.v ../psram_crload.v ip_stub.v
CORE_SRC = $(COMMON) $(addprefix ../, address.v cheat.v clk_test.v ctx.v dac.v dma.v main.v mcu_cmd.v msu.v pcm_fifo.v resample.v spi.v)
CORE_OPT = --pins-inout-enables --top-module main -CFLAGS -O1

obj_pcm/Vsnesamp: core_pcm.cpp bench.h $(CORE_SRC) coef
	$(VERILATOR) --cc --exe --build $(VPAR) $(CORE_OPT) --public-flat-rw --prefix Vsnesamp --Mdir obj_pcm $(CORE_SRC) core_pcm.cpp > obj_pcm.log || (cat obj_pcm.log; exit 1)

pcm: $(SEEDS:%=run_pcm_%)
run_pcm_%: obj_pcm/Vsnesamp
	./obj_pcm/Vsnesamp $*

sine: obj_dac/Vdac
	$(PYTHON) sine.py

clean:
	rm -rf obj_dac obj_dac.log obj_pcm obj_pcm.log fir_coef.hex
