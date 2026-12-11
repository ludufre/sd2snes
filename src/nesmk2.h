/* sd2snes - NES on the Mk.II: launch via the FPGA_NESMK2 core (SPDX-License-Identifier: GPL-2.0-only)
   Projeto: AndinhoNFS - STormNes (GPL-2.0-only)

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; version 2 of the License only.

   nesmk2.h: .nes launch on the Mk.II (CONFIG_MK2 only), through the nes_id / nes_load_prg /
   nes_update_file / nes_update_romprops hooks the Mk.III NES path already has (nes.h).
   A .nes boots the SNES-side player (/sd2snes/nes_snes.bin, snes/nesmk2), which shows
   the frame the core packs into PSRAM; PRG and CHR are staged at NESMK2_ROM_BASE and the
   header facts go to the player in a 10-byte block at NESMK2_CFG_ADDR.  Same shape as the
   Atari core of this board: the core and the player ship together.

   One core per family of mappers (verilog/sd2snes_nesmk2_<family>, the family is the FAM
   parameter of nes_top.v): the XC3S400 does not hold them all at once.  The mapper table is
   nm_maps[] in nesmk2.c; a new family is a new row there, a new core and its FPGA_NESMK2_*
   file name (fpga.h).  The header parse and the staging (nesmk2.c) are card overlay 3, a
   Mk.II-only overlay (ovl/ovl3.mk); what the game loop and the other load phases call stays
   resident (nes.c). */

#ifndef NESMK2_H
#define NESMK2_H

#include <stdint.h>

#include "config.h"

#ifdef CONFIG_MK2
/* family = core file = the FAM parameter of nes_top.v */
#define NESMK2_FAM_D    0      /* NROM, UxROM, AxROM, 180, 93 (CHR-RAM or 8 KB CHR-ROM) */
#define NESMK2_FAM_M1   1      /* MMC1 with CHR-RAM (and SUROM 512 KB) */
#define NESMK2_FAM_C    2      /* BNROM (34) with CHR-RAM */
#define NESMK2_FAM_M1K  3      /* MMC1 with CHR-ROM (bank cache) */
#define NESMK2_FAM_CK   4      /* discrete CHR-ROM bank mappers through the bank cache */
#define NESMK2_FAM_M3K  5      /* MMC3 and relatives with CHR-ROM */
#define NESMK2_FAM_M3R  6      /* MMC3 with CHR-RAM */
#define NESMK2_FAM_K1A  7      /* Konami VRC2/VRC4, VRC1 */
#define NESMK2_FAM_K1B  8      /* Jaleco SS88006, Sunsoft FME-7, Sunsoft-3 */
#define NESMK2_FAM_K1C  9      /* Namco 175/340, Taito X1-005/X1-017, Irem G-101, Sunsoft-1/2 */
#define NESMK2_FAM_K1D  10     /* Bandai FCG/LZ93D50 (+EEPROM) -- lote 4 */
#define NESMK2_FAM_K1E  11     /* Namco 163 */
#define NESMK2_FAM_K2A  12     /* Konami VRC6 (24/26) with its sound: no core yet */
#define NESMK2_FAM_K2B  13     /* MMC2 (9) / MMC4 (10) */
#define NESMK2_FAM_M3V  14     /* MMC3 relatives: Namco 108 (206/88/154/95/76), Taito TC0190/TC0690 (33/48) */
#define NESMK2_FAM_M5   15     /* MMC5 (5), fase 1: only Castlevania III (USA) and its same-PRG hacks (nm_m5_ok[], nesmk2.c) */
#define NESMK2_FAM_M1X  16     /* lote P0: MMC1 with CHR-ROM (bank cache) + MMC1A (155, PRG-RAM always enabled) */
#define NESMK2_FAM_K1F  17     /* lote P1: Irem H3001 (65), CHR-ROM by the bank cache */
#define NESMK2_FAM_K1G  18     /* lote P2: Bandai LZ93D50 + WRAM (153), CHR-RAM (no bank cache) */
#define NESMK2_FAM_CK2  19     /* lote P3: the ck + 78 (submapper 1 as 78, submapper 3 as 178) */
#define NESMK2_FAM_M3X  20     /* lote P3: MMC3 + outer bank register (37, 47), CHR-ROM by the bank cache */
#define NESMK2_FAM_M1W  21     /* lote P3: MMC1 + NES-EVENT counter (105), CHR-RAM */
#define NESMK2_NFAM     22     /* room for families up to 31 (NESMK2_FAM_PRESENT is 32 bits) */
/* the families that have a core (bit = family); a mapper of another family is refused with a
   message ("mapper N no core").  k2a does not meet timing or area on the XC3S400. */
#ifndef NESMK2_FAM_PRESENT
#define NESMK2_FAM_PRESENT 0x003FEFFFUL
#endif

/* PSRAM layout the core expects (nes_mem.v ROM_BASE): the player (32 KB LoROM) is at 0, PRG
   then CHR (no iNES header, no trainer) right after it; the config block is the last 256 bytes
   of the player's first bank: 'N','E','S',0xA3, mapper, PRG/16 KB, CHR/8 KB, mirroring
   (2 vertical, 3 horizontal), PAL flag, palette (0 here; the session module
   nespal.bin writes it, nespal.h). */
#define NESMK2_ROM_BASE    0x008000L
#define NESMK2_CFG_ADDR    0x007F00L
#define NESMK2_CFG_MAGIC   0xA3
#define NESMK2_CFG_LEN     10
/* when the PAL flag is set the player shows the 32-byte ASCII text at NESMK2_MSG_ADDR */
#define NESMK2_MSG_ADDR    0x007E80L
#define NESMK2_MSG_LEN     32
#define NESMK2_PALNAMES_ADDR 0x007EA0L
#define NESMK2_PALNAME_LEN   28
#define NESMK2_PALNAMES_LEN  (4 + 3 * NESMK2_PALNAME_LEN)
/* PRG + CHR must end below the PRG-RAM window in PSRAM (nesave.h: ROM_BASE + $C2000) */
#define NESMK2_IMG_MAX     0xC2000UL
#endif

#endif
