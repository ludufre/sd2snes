# Card overlay 3, /sd2snes/ovl3.img: the NES of the Mk.II -- the iNES header check, the
# mapper -> core table and the PRG/CHR staging of the STormNes cores (nesmk2.c).  Mk.II only:
# on the other boards the group has no sources and is not built (the Mk.III NES is nes.c).
# Its veneers (ovl/stub3.c) test the extension first, so only a .nes load reads the file.
# The variables: ovl/ovl1.mk.
ifeq ($(CONFIG_MK2),y)
OVL3_SRC = nesmk2.c
OVL3_RENAME = nes_id nes_load_prg
# nm_msg, the popup text of a refused header (read by memory.c after the call)
OVL3_BSS = 20
endif
