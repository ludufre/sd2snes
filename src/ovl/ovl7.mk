# Card overlay 7, /sd2snes/ovl7.<img|im3|stm>: the Famicom Disk System (fdsmk2.h) -- the image check, the
# player swap (Mk.II) or the NES load record (Mk.III), the BIOS and the stretched sides into PSRAM, the player
# block.  The disk save while the game runs is the session module fdsdisk.bin (modules/fdsdisk/), not this file.
# Built with CONFIG_FDS (all three configs).  Its veneers (ovl/stub7.c) test the extension (or fds_on)
# first, so only a .fds reads the file.  The variables: ovl/ovl1.mk.
ifeq ($(CONFIG_FDS),y)
OVL7_SRC = fdsmk2.c fds_disco.c
OVL7_RENAME = fds_id fds_load_prg
# side count, header size, save-or-image and the popup text of a refused image (read by memory.c after the call)
OVL7_BSS = 20
# fds_disco.c calls fdsmk2.c's three I/O functions by name, not through fds_io_t (no indirect call in an overlay)
$(OBJDIR)/ovl7/fds_disco.o: CDEFS += -DFDS_IO_FIXED
endif
