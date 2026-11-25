# Card overlay 5, /sd2snes/ovl5.<img|im3|stm>: what only a game load runs -- the cartridge
# identification (smcid.c; the menu's own image is identified by resident code in smc.c,
# so the menu never needs this file) and, inside it, the copy-protected bootleg
# identification; the prerequisite check, the chip BIOSes and the BS Memory Pack slot of
# load_rom (loadovl.c); the bankswitch scan of an Atari 2600 image (a26id.c) -- the
# menu's load stops at its file extension, in resident code.  (The Game Boy header parse,
# sgb_id, 0.5 KB, would not fit the Mk.III's block with the rest: its debug strings make
# loadovl.c 1.2 KB bigger there.)  Veneers: ovl/stub5.c.  The variables: ovl/ovl1.mk.
OVL5_SRC = smcid.c bootleg.c loadovl.c a26id.c
OVL5_RENAME = smc_id smc_id_sdram_window load_game_gate load_check_prereqs load_stage_bios \
              load_bs_pack_slot a26_id_scan
OVL5_BSS = 8
OVL5_KEEP = bootleg_scan
# romprops.dsp_fw (smc.h): the chip firmware a DSP/ST01x cart needs, read only by loadovl.c
# -- the prerequisite check and the BIOS stage of the same load, this overlay in the block
OVL5_PTR_OK = /sd2snes/dsp1.bin /sd2snes/dsp1b.bin /sd2snes/dsp2.bin /sd2snes/dsp3.bin \
              /sd2snes/dsp4.bin /sd2snes/st0010.bin /sd2snes/st011.rom /sd2snes/st018.rom
# loadovl.c moves firmware and ROM bytes to the FPGA one at a time (ST018 160 KB, the pack
# probe scans the whole ROM): the plain -Os code memory.c has
$(OBJDIR)/ovl5/loadovl.o: SIZE_CFLAGS :=
