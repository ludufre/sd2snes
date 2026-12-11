# Card overlay 8, /sd2snes/ovl8.img.
ifeq ($(CONFIG_MK2),y)
OVL8_SRC = patch.c patchload.c loadsave.c xcload.c
OVL8_RENAME = load_apply_patch bps_probe_header bps_apply_staged load_saveram xc_load_image
OVL8_BSS = 48
OVL8_SESSION = y
SRC += patchvar.c
$(OBJDIR)/ovl8/patch.o $(OBJDIR)/ovl2/patch.o: CDEFS += -DPATCH_OVL
$(OBJDIR)/xc.o $(OBJDIR)/ovl8/xcload.o: CDEFS += -DXC_SPLIT
OVL2_SRC += patch.c
$(OBJDIR)/ovl8/patch.o: SIZE_CFLAGS :=
endif
