# Card overlay 1, /sd2snes/ovl1.<img|im3|stm> (see ovl.h and the overlay rules at the end of
# src/Makefile): the browser and the info screen.  Veneers: ovl/stub1.c.
#   OVL1_SRC     the files compiled into the overlay instead of the firmware
#   OVL1_RENAME  its entry points, in the order of their index (the veneers' E(i))
#   OVL1_BSS     its .bss slice inside the resident ovl_bss, in bytes (a multiple of 4)
#   A global that resident code uses is defined in resident code and only declared here:
#   the overlay links against the firmware's symbols, and a definition of its own would be
#   a second variable (the ovl target of src/Makefile fails such a build).
#   OVL1_PTR_OK  objects of the overlay whose address it may leave in memory that outlives
#                it, because only the overlay itself reads them back (ovl/ovlptr.py)
OVL1_SRC = theme.c sysinfo.c cover.c
# helpers only the System Information screen uses: under LTO they lived inlined in it, and
# left resident they would stay as out-of-line copies (~0.6 KB on the mk2)
OVL1_SRC += sgbbios.c $(CONFIG_ARCH)/sdtacc.c
# the SPC player's load and the random menu-music draw (menu only)
OVL1_SRC += spcload.c
# the info screen's loader and full description (the clip pump and the CRC job stay)
OVL1_SRC += giload.c
OVL1_RENAME = theme_apply theme_font_edges_stale theme_font_edges theme_font_file font_select \
              theme_clear theme_pick theme_select sysinfo_open load_cover load_cover_path \
              sysinfo_pass load_spc menu_spc_pick_random gameinfo_load gameinfo_desc_full \
              theme_music_load theme_info
OVL1_BSS = 48
# spcload.c streams 64 KB to the FPGA a byte at a time: the plain -Os code memory.c had
$(OBJDIR)/ovl1/spcload.o: SIZE_CFLAGS :=
