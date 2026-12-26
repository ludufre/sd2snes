# Tests on the PC, with memory checks. libmad's code relies on wrapping
# signed arithmetic for damaged files, so that isn't checked.
#
# mp3dec    decodes a file: mp3dec file.mp3 out.pcm
# player    runs ../../snesamp.c against a model of the cartridge:
#           player folder [seed [requests]]; mkfiles.py makes a folder for it.
#           listtest.py checks the list it makes for the menu
CC = gcc
CFLAGS = -O2 -g -Wall -I.. -fsanitize=address,undefined \
         -fno-sanitize=shift,signed-integer-overflow -Wno-stringop-truncation
MAD = ../mp3.c ../layer3.c ../synth.c ../bit.c ../huffman.c

# snesamp.c gets stub.h for each of the firmware's headers
STUBS = config uart ff fileops filetypes fpga fpga_spi hwinfo led memory \
        menucmd ovl scratch smc snes sort timer usb usbhw

all: mp3dec player

mp3dec: mp3dec.c $(MAD) $(wildcard ../*.h ../*.dat)
	$(CC) $(CFLAGS) mp3dec.c $(MAD) -lm -o $@

player: player.c stub.h ../../sort.c ../../snesamp.c ../../snesamp.h ../../snesamp_tag.c ../../snesamp_tag.h ../../snesamp_bars.c ../../snesamp_bars.h ../../msu1.h $(MAD) $(wildcard ../*.h ../*.dat)
	rm -rf stubs && mkdir stubs
	for h in $(STUBS); do echo '#include "../stub.h"' > stubs/$$h.h; done
	sed 's/\bDIR \(\*\?dir\)/DIR_ \1/; s/0xE000EDFC/fake_regs/; s/0xE0001000/(fake_regs + 1)/; s/0xE0001004/(fake_regs + 2)/' \
	  ../../snesamp.c > stubs/snesamp.c
	cp ../../snesamp.h ../../snesamp_tag.h ../../snesamp_bars.h ../../msu1.h stubs/
	cp ../../sort.c stubs/
	$(CC) $(CFLAGS) -Istubs -I. -I../.. player.c stubs/sort.c stubs/snesamp.c ../../snesamp_tag.c ../../snesamp_bars.c $(MAD) -lm -o $@

clean:
	rm -rf mp3dec player stubs

.PHONY: all clean
