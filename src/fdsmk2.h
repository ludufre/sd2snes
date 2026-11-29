/* sd2snes - FDS (Famicom Disk System) on the Mk.II (SPDX-License-Identifier: GPL-2.0-only)
   Creditos: base sd2snes (ikari / mrehkopf); base brasileira e firmware sd2snes v1.11.2-br (ludufre); referencia tecnica: NESdev wiki; AndinhoNFS / STorm.
   Projeto: AndinhoNFS - STorm FDS (GPL-2.0-only)

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; version 2 of the License only.

   fdsmk2.h: a .fds, with CONFIG_FDS (the three configs; the name is the Mk.II's, where it came first).  A .fds is TYPE_FDS inside the firmware
   (filetypes.c) and is listed to the menu as TYPE_NES only (browser_file_type), so the menu does not change.  The
   NES code never sees a .fds: nes_id only takes TYPE_NES.

   Almost nothing of the FDS is in the firmware's flash.  Three parts:
     card overlay 7 (fdsmk2.c + fds_disco.c, src/ovl/ovl7.mk; veneers in ovl/stub7.c): what a load runs -- the
       image check, the player swap, the BIOS and the stretched sides into PSRAM, the player block;
     the session module fdsdisk.bin (modules/fdsdisk/, MODULE_ID_FDS): the disk save while the game runs (the
       stamp every FDS_PERIOD_MS, a write once it stayed still FDS_QUIET_MS, and the write on a reset);
     resident (memory.c, snes.c, filetypes.c, nesave.c, ovl/stub7.c): the extension, the calls from load_rom's
       phases, the reset flush and the bounded PSRAM read the module needs (sram_read_to, on nesave.c's bounded
       waits).  The state is the NES of the Mk.II's record, nes_romprops: an armed .fds is mk2_core = FPGA_FDS
       (fds_on), and it rides the .nes paths of load_rom from there (nes_update_romprops, load_setup_masks).
   The menu sees a .fds as a .nes.  Its "delete save" and saves screen work on the save as they are (a .srm);
   cheats are those of the NES of the Mk.II: a list nothing applies (the core has no cheat engine).

   The Mk.III (config-mk3, config-mk3-stm32) runs another core with the same disk: the FDS variant of its NES core,
   fpga_nes_fds.bi3 (verilog/sd2snes_nes_fds: the Mk.II's drive and disk registers inside the NES core, the FDS
   sound channel, the side change on L), under the NES renderer nes_snes.bin.  There an armed .fds is a NES load
   (nes_romprops.has_nes + .fds, CHR-RAM, mapper_flags[9:8] = sides - 1) and rides every .nes path of load_rom
   (nes_update_file swaps in the renderer, nes_update_romprops gives FPGA_NES_FDS, nes_load_prg clears the core's
   regions); card overlay 7 then stages the disk.  The drive sees the PSRAM below at the same physical addresses
   as the Mk.II's (its image starts at the core's own $008000), so this map, the module and the save are the same
   on both boards; the FDS RAM is at $0C6000-$0CDFFF on the Mk.III (the core's 22-bit space, PSRAM itself).

   Files, loose in /sd2snes/ (the core's name is FPGA_FDS on the Mk.II, FPGA_NES_FDS on the Mk.III, fpga.h):
     fpga_fds.bit     the FDS core of the Mk.II (nes_top with the disk drive)
     fdsmk2_snes.bin  the FDS player of the Mk.II (the NES player + the side change on L)
     fpga_nes_fds.bi3 the FDS core of the Mk.III (its player is the NES renderer nes_snes.bin)
     fdsdisk.bin      the disk save (session module)
     disksys.rom      the BIOS, 8,192 bytes, supplied by the user (never shipped)
   Save: /sd2snes/saves/fds/<BB>/<stem>.srm (path_asset), the whole image (16-byte header + every side), written
   as <stem>.tmp and renamed.  The .fds itself is never written.  A <game>.fds.sav of the first beta, next to the
   game, is moved there by the first load.

   PSRAM (offsets from ROM_BASE = $008000, the core's nes_mem ROM_BASE):
     $00000 BIOS | $0FFF0 stamp (lo = sides written, bit n = side n; hi = writes done, mod 256) |
     $10000 + n * $14000 side n stretched (fds_disco.c, 81,920 bytes) | $C6000-$CDFFF FDS RAM (32 KB)
   Player config block at $007F00 ($00:FF00 of the player): 'N','E','S',$A3, register 8 (bit 0 = disk in, bits 2:1 =
   side, bit 3 = write-protect), PRG/16 KB, CHR/8 KB (0), mirroring (2), PAL (0), sides. */

#ifndef FDSMK2_H
#define FDSMK2_H

#include <stdint.h>

#define FDSMK2_PLAYER    "/sd2snes/fdsmk2_snes.bin"
#define FDSMK2_BIOS      "/sd2snes/disksys.rom"
#define FDSMK2_MODULE    "/sd2snes/fdsdisk.bin"
#define FDSMK2_BIOS_SIZE 8192UL

#define FDSMK2_ROM_BASE  0x008000UL
#define FDSMK2_STAMP     (FDSMK2_ROM_BASE + 0x0FFF0UL)
#define FDSMK2_SIDE0     (FDSMK2_ROM_BASE + 0x10000UL)
#define FDSMK2_SIDE_STEP 0x14000UL
#ifdef CONFIG_MK2
#define FDSMK2_RAM       (FDSMK2_ROM_BASE + 0xC6000UL)
#else
#define FDSMK2_RAM       0x0C6000UL  /* the Mk.III core maps CPU $6000-$DFFF to PSRAM $0C0000 + address (mmu_fds.v) */
#endif
#define FDSMK2_RAM_SIZE  0x8000UL
#define FDSMK2_MAX_SIDES 4
/* the LoROM map of the player shows the core's buffers (PSRAM $380000) at $70:8000: rom mask of 4 MB, as the NES player */
#define FDSMK2_ROMMASK   (0x400000UL - 1)

#define FDSMK2_CFG_ADDR  0x007F00UL
#define FDSMK2_CFG_MAGIC 0xA3
#define FDSMK2_CFG_LEN   10
#define FDSMK2_CFG_SIDES 9          /* the side count, read back by the module */
/* Mk.III: the mapper field of a .fds's mapper_flags (nes_romprops.mapper_flags16 [7:0]); the FDS core does not read
   it, it only names the load in the NESL breadcrumb and nesdbg.log */
#define FDSMK3_MAPPER    0xFD

/* the save: <stem>.srm and <stem>.tmp in the fds/ namespace of SAVE_BASEDIR (same length: one buffer, the
   extension swapped).  .srm, the battery save's name, so the menu's "delete save" and saves screen (slot 0)
   take it as they are, with no code of the FDS's own; its content is the whole disk image, not an SRAM. */
#define FDSMK2_SAVE_EXT  ".srm"
#define FDSMK2_TMP_EXT   ".tmp"

/* save pacing: the stamp is read every FDSMK2_PERIOD_MS; a new value is saved once it stayed the same for
   FDSMK2_QUIET_MS (a BIOS write is 3-4 bursts: block 2, header and data, block 2 again) */
#define FDSMK2_PERIOD_MS 500
#define FDSMK2_QUIET_MS  1000
#define FDSMK2_TRIES     3

/* The disk save's status, for a USB host (the Mk.II has no serial console): FDSMK2_DBG_LEN bytes of PSRAM no part of
   the FDS uses (past the RAM, far below the core's frame buffers at $380000).  Zeroed by the load (card overlay 7)
   before the module opens; written by the module when it starts and at its reset flush (the SNES held), and on every
   stamp read that answered (every FDSMK2_PERIOD_MS: the core answered a moment before, so the write does not wait on
   a dead one).  No magic = the module never started for this game; a pass count that stopped = the module stopped.
     +0 "FDSM" | +4 version 1 | +5 sides (0 = no save for this game) | +6 flags: bit 0 started, bit 1 dead (the core
     stopped answering), bit 2 the last PSRAM read failed | +7 tries of the current stamp | +8 u16 stamp read |
     +10 u16 stamp written | +12 u16 stamp reads | +14 saves written | +15 saves failed | +16 the last save: 0 none,
     1 written, 2 PSRAM probe failed, 3 folder or .tmp not made, 4 a side or the card write failed, 5 rename failed |
     +17 what ran it: 1 the game loop, 2 the reset flush | +18 reset flushes | +19 0 | +20 the save's path, 64 bytes
     (NUL-padded, cut at 63)
   The core's own count of disk writes is the stamp itself, FDSMK2_STAMP (2 bytes): 0 = the game never wrote. */
#define FDSMK2_DBG       0x0F0000UL
#define FDSMK2_DBG_LEN   84


#ifdef CONFIG_FDS

#include "filetypes.h"
#include "fpga.h"
#include "nes.h"

/* resident (memory.c) */
/* an armed .fds: the load's record of the NES says so (nes_id clears it on every load, card overlay 7 sets it for a
   .fds it accepts), from the load to the next load.  Mk.II: mk2_core = FPGA_FDS; Mk.III: the record's fds flag. */
#ifdef CONFIG_MK2
#define fds_on (nes_romprops.mk2_core == FPGA_FDS)
extern const char fds_player[];     /* FDSMK2_PLAYER, kept in load_rom's filename: one resident object */
#else
#define fds_on (nes_romprops.fds)
#endif
#define fds_is(name) (filetype_by_ext((const char *)(name)) == TYPE_FDS)

/* card overlay 7 (fdsmk2.c); the resident veneers of the same names are ovl/stub7.c */
/* load_stage_consoles, every load, after nes_id, on the picked file (open in file_handle): the file to boot.  A
   .fds the load can go on with -> Mk.II: fds_player (open in file_handle), mk2_core = FPGA_FDS; Mk.III: the name,
   the record filled as a NES load (nes_update_file swaps in the renderer next); a refused one -> the name, with
   nes_romprops' has_nes + error + error_param set like a refused .nes; anything else -> the name. */
uint8_t *fds_id(uint8_t *filename);
/* load_setup_masks, every load (a no-op without fds_on): BIOS, sides and the player block into PSRAM, then the
   session module fdsdisk.bin.  1 = staged. */
uint8_t fds_load_prg(uint8_t *filename);

#endif

#endif
