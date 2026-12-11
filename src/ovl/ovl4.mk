# Card overlay 4, /sd2snes/ovl4.img.
ifeq ($(CONFIG_MK2),y)
OVL4_SRC = cheatedit.c manpage.c igmenu.c ssprog.c cheatstart.c trserve.c
OVL4_RENAME = cheat_edit_serve manual_stage_s1page manual_stage_zpage igmenu_stage \
              savestate_program ra_snap_reset trainer_serve_request trainer_save_done \
              cheat_program
$(OBJDIR)/manual.o $(OBJDIR)/ovl4/manpage.o: CDEFS += -DMANUAL_SPLIT
$(OBJDIR)/savestate.o $(OBJDIR)/ovl4/ssprog.o: CDEFS += -DSAVESTATE_SPLIT
$(OBJDIR)/cheat.o $(OBJDIR)/ovl4/cheatstart.o: CDEFS += -DCHEAT_SPLIT
$(OBJDIR)/trainer.o $(OBJDIR)/ovl4/trserve.o: CDEFS += -DTRAINER_SPLIT
OVL4_BSS = 0
OVL4_SESSION = y
endif
