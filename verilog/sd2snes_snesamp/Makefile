# Mk.III / Pro only: the SNESAMP player needs more than the Mk.II has
CORE = snesamp

VSRC = sd_dma.v psram_ce.v psram_crload.v address.v cheat.v clk_test.v ctx.v dac.v dma.v main.v mcu_cmd.v msu.v pcm_fifo.v resample.v spi.v
VHSRC =

COMMON_IP = snescmd_buf

HEADER = config.vh fir_coef.hex

XIL_IP =
XIL_IPCORE_DIR = ip/mk2

INT_IP = pll

all: mk3

include ../settings.mk
include ../common.mk

fir_coef.hex: mkfir.py
	python3 mkfir.py
