/* sd2snes - NES on the Mk.II: the palette chosen on the console (SPDX-License-Identifier: GPL-2.0-only)
   Projeto: AndinhoNFS - STormNes (GPL-2.0-only)

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; version 2 of the License only.

   nespal.h: what the loader of the NES of the Mk.II (nesmk2.c, card overlay 3) and the session module nespal.bin
   (modules/nespal/nespal.c) share.  No firmware header here: the module includes it too.

   The player switches the palette with L+R+Left+Y (RGB -> computed -> TV); the core converts the colours with it and
   writes it in every frame buffer header it leaves in PSRAM: word 0 = 0x014E, byte 24 = 0xA4 + palette, in the four
   buffers of NESPAL_FB.  The choice lives in NESPAL_FILE, 4 bytes 'N','P','L',palette, for every NES game:
     - the load (nes_load_prg) leaves byte NESPAL_CFG of the player's config block at 0; the module's start() (the
       SNES still held) reads the file, saves the palette the headers of the last session show when it differs (PSRAM
       survives the trip through the menu), and writes 0xC0 + palette there for the player's boot;
     - during the game, idle() reads the headers every NESPAL_PERIOD_MS and writes the file (and NESPAL_CFG, so a
       reset keeps it) only when the palette changed; the same on a reset (MODULE_CTL_HELD).
   Every PSRAM read is bounded (api->sram_read_to): a core that stopped answering turns the module off until the next
   load.  Without nespal.bin the player starts in RGB every time (a value other than 0xC0..0xC2 = RGB). */

#ifndef NESPAL_H
#define NESPAL_H

#define NESPAL_FILE        "/sd2snes/nesmk2.cfg"
#define NESPAL_MAGIC0      'N'
#define NESPAL_MAGIC1      'P'
#define NESPAL_MAGIC2      'L'
#define NESPAL_COUNT       3          /* 0 computed, 1 TV, 2 RGB */
#define NESPAL_DEFAULT     2          /* RGB until a choice is saved */
#define NESPAL_CFG         0x007F09UL /* NESMK2_CFG_ADDR + 9: 0xC0 + palette, read by the player at its boot */
#define NESPAL_CFG_ON      0xC0
#define NESPAL_PERIOD_MS   200
/* the core's frame buffer headers: 0x380000 + n * 0x8000 (n = 0..2) and 0x3A0000 */
#define NESPAL_FB0         0x380000UL
#define NESPAL_FB_STEP     0x008000UL
#define NESPAL_FB3         0x3A0000UL
#define NESPAL_HDR_LEN     25
#define NESPAL_HDR_TAG     0xA4       /* byte 24 = NESPAL_HDR_TAG + palette */

#endif
