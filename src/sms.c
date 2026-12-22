/* sd2snes - Sega Master System experimental core launch (M7.4b)

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; version 2 of the License only.

   sms.c: .sms launch via the FPGA_SMS core. See sms.h for the model.

   The Mk.II boots another core and player (STormSMS, sms.h) through the same launch, plus the
   8-byte block its player reads the ROM size from.
*/

#include <string.h>
#include "config.h"
#include "ff.h"
#include "memory.h"
#include "fpga.h"
#include "sms.h"
#include "uart.h"
#include "util.h"
#include "scratch.h"

uint8_t sms_active = 0;

/* The .sms path, from sms_id to sms_load_rom within one load_rom: part of the game
   load's FRAME scratch (scratch.h), the same bytes atari.c uses for a .a26. */
typedef struct { char rompath[256]; } sms_frame_t;
SCRATCH_FITS(sms_frame_t, SCRATCH_FRAME_BYTES);
#define sms_rompath (SCRATCH_FRAME(sms_frame_t)->rompath)

/* case-insensitive ".sms" extension check */
void sms_id(uint8_t *filename) {
  sms_active = 0;
  if (!filename) return;
  char *dot = strrchr((char*)filename, '.');
  if (dot && !strcasecmp(dot + 1, "sms")) {
    sms_active = 1;
    strlcpy_nul(sms_rompath, (char*)filename, sizeof(sms_rompath));
  }
}

/* boot the SNES-side player instead of the .sms; the .sms is staged separately */
uint8_t sms_update_file(uint8_t **filename_ref) {
  if (!sms_active) return 1;
  FILINFO fno;
  fno.lfname = NULL;            /* _USE_LFN=1: f_stat writes the long name through
                                   fno.lfname; NULL it or it writes through stack garbage
                                   (wild pointer) on every load. Same guard as file_exists(). */
  if (f_stat((const TCHAR*)SMS_PLAYER_FILE, &fno) != FR_OK) {
    printf("SMS: player %s missing\n", (char*)SMS_PLAYER_FILE);
    return 0;
  }
  *filename_ref = (uint8_t*)SMS_PLAYER_FILE;
  return 1;
}

/* stage the .sms ROM where the FPGA Z80 fetches it (PSRAM 0x300000) */
void sms_load_rom(void) {
  if (!sms_active) return;
  printf("SMS: staging %s -> PSRAM %06x\n", sms_rompath, SMS_ROM_PSRAM);
#ifdef CONFIG_MK2
  uint32_t b[2] = { SMS_CFG_MAGIC, load_sram_offload((uint8_t*)sms_rompath, SMS_ROM_PSRAM, 0) };
  sram_writeblock(b, SMS_CFG_ADDR, sizeof(b));
#else
  load_sram_offload((uint8_t*)sms_rompath, SMS_ROM_PSRAM, 0);
#endif
}
