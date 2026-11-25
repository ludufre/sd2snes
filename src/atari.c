/* sd2snes - Atari 2600 experimental core launch

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; version 2 of the License only.

   atari.c: .a26 launch via the FPGA_A26 core. See atari.h for the model.

   Flow (identical to the SMS/SGB launches in memory.c/load_rom):
     1. a26_id()          -- detect the .a26 extension, scan the image and derive
                             the bankswitch scheme + Superchip flag; an image the
                             v0 core cannot map => error = MENU_ERR_NOIMPL (clean
                             popup in the menu, no reset, never a hang).
     2. a26_update_file() -- swap the booted filename for the SNES-side player
                             (/sd2snes/a26_snes.bin), which is what load_rom then
                             streams as the LoROM image.
     3. a26_load_rom()    -- stage the cartridge image at PSRAM A26_ROM_PSRAM.

   The detector (ATARI-BANKSWITCH.md at the workspace root) is data of our own:
   hotspot ADDRESSES are facts of the cartridge hardware, and the byte patterns
   that reference them are generated here from the 6502 opcode tables below.

   mk2: the same detect/swap/stage code serves the sd2snes_atari core (FPGA_ATARI);
   only the hand-over of the scheme differs (memory.c: a byte in the player image,
   not CHIPFEAT).
*/

#include <string.h>

#include "cfg.h"
#include "config.h"
#include "fileops.h"
#include "ff.h"
#include "memory.h"
#include "snes.h"
#include "atari.h"
#include "uart.h"
#include "scratch.h"

a26_romprops_t a26_romprops;

extern cfg_t CFG;   /* a26_video_width -> feat16[5] (picture width) in a26_id */

/* Both buffers live in the shared scratch (scratch.h, AHB SRAM) -- NOT plain .bss
   on the main SRAM, whose stack/heap headroom is tight. Both are written before
   they are ever read (the path via strncpy on detection, the scan block via
   f_read before parsing).
   The path is part of the game load's FRAME: a26_id writes it and a26_load_rom
   reads it back later in the same load_rom (sms.c keeps its path in the same
   bytes; a file is never both a .sms and a .a26). */
typedef struct { char rompath[256]; } a26_frame_t;
SCRATCH_FITS(a26_frame_t, SCRATCH_FRAME_BYTES);
#define a26_rompath (SCRATCH_FRAME(a26_frame_t)->rompath)

/* case-insensitive ".a26" extension check, then one streaming pass over the image
   (a26_id_scan, a26id.c: the menu load and every other file stop at the extension) */
void a26_id(a26_romprops_t *props, uint8_t *filename) {
  char *ext;

  memset(props, 0, sizeof(a26_romprops_t));
  props->error = MENU_ERR_OK;

  if(!filename) return;
  ext = strrchr((char*)filename, '.');
  if(!ext || strcasecmp(ext + 1, "a26")) return;

  props->has_a26 = 1;
  strncpy(a26_rompath, (char*)filename, sizeof(a26_rompath) - 1);
  a26_rompath[sizeof(a26_rompath) - 1] = 0;

  a26_id_scan(props);
}

/* boot the SNES-side player instead of the .a26; the .a26 is staged separately */
uint8_t a26_update_file(uint8_t **filename_ref) {
  if(!a26_romprops.has_a26) return 1;
  FILINFO fno;
  fno.lfname = NULL;            /* _USE_LFN=1: f_stat writes the long name through
                                   fno.lfname; NULL it or it writes through stack garbage
                                   (wild pointer) on every load. Same guard as file_exists(). */
  if(f_stat((const TCHAR*)A26_PLAYER_FILE, &fno) != FR_OK) {
    printf("A26: player %s missing\n", (char*)A26_PLAYER_FILE);
    return 0;
  }
  *filename_ref = (uint8_t*)A26_PLAYER_FILE;
  return 1;
}

/* stage the cartridge image where the core copies it into BRAM at reset */
void a26_load_rom(void) {
  if(!a26_romprops.has_a26) return;
  printf("A26: staging %s -> PSRAM %06lx\n", a26_rompath, (long)A26_ROM_PSRAM);
  load_sram_offload((uint8_t*)a26_rompath, A26_ROM_PSRAM, 0);
}
