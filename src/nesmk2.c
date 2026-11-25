/* sd2snes - NES on the Mk.II: header check, player hand-over and PRG/CHR staging (SPDX-License-Identifier: GPL-2.0-only)
   Projeto: AndinhoNFS - STormNes (GPL-2.0-only)

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; version 2 of the License only.

   See nesmk2.h.  nes_id and nes_load_prg are the Mk.III NES hooks (nes.h) for the Mk.II.
   This file is card overlay 3 (ovl/ovl3.mk, Mk.II only): its resident veneers (ovl/stub3.c)
   test the extension first, so only a .nes ever loads it.  Whatever the rest of the load
   reads after the overlay has left the block lives in nes_romprops (resident): the core file
   is one of the firmware's FPGA_NESMK2_* objects, the popup text a buffer of the overlay's
   .bss slice (resident too, ovl/ovlptr.py). */

#include <string.h>

#include "config.h"

#ifdef CONFIG_MK2

#include "cfg.h"
#include "fileops.h"
#include "ff.h"
#include "fpga.h"
#include "memory.h"
#include "nes.h"
#include "nesave.h"
#include "nesmk2.h"
#include "psram_io.h"
#include "smc.h"
#include "snes.h"
#include "util.h"

extern cfg_t CFG;

/* Mapper table: one row per mapper, {mapper, largest PRG in 16 KB banks, largest CHR-ROM in
   8 KB banks (0 = none), family with CHR-RAM (NM_NONE = none), family with CHR-ROM (NM_NONE =
   none)}.  The bank-cache cores (m1k, ck, m3k, k1*) convert the whole CHR-ROM at boot: up to
   256 KB. */
#define NM_NONE 0xFF
static const uint8_t nm_maps[][5] = {
  {0, 2, 1, NESMK2_FAM_D, NESMK2_FAM_D}, {2, 16, 1, NESMK2_FAM_D, NM_NONE}, {7, 16, 1, NESMK2_FAM_D, NM_NONE}, {180, 8, 0, NESMK2_FAM_D, NM_NONE}, {93, 8, 0, NESMK2_FAM_D, NM_NONE},
  {1, 32, 16, NESMK2_FAM_M1, NESMK2_FAM_M1K},
  {34, 8, 0, NESMK2_FAM_C, NM_NONE},
  {3, 2, 32, NM_NONE, NESMK2_FAM_CK}, {66, 8, 32, NM_NONE, NESMK2_FAM_CK}, {11, 8, 32, NM_NONE, NESMK2_FAM_CK}, {70, 8, 32, NM_NONE, NESMK2_FAM_CK},
  {152, 8, 32, NM_NONE, NESMK2_FAM_CK}, {87, 2, 32, NM_NONE, NESMK2_FAM_CK}, {140, 8, 32, NM_NONE, NESMK2_FAM_CK}, {72, 8, 32, NM_NONE, NESMK2_FAM_CK},
  {92, 16, 32, NM_NONE, NESMK2_FAM_CK}, {86, 8, 32, NM_NONE, NESMK2_FAM_CK}, {185, 2, 1, NM_NONE, NESMK2_FAM_CK},
  {4, 32, 32, NESMK2_FAM_M3R, NESMK2_FAM_M3K}, {206, 16, 32, NM_NONE, NESMK2_FAM_M3V}, {88, 16, 32, NM_NONE, NESMK2_FAM_M3V}, {154, 16, 32, NM_NONE, NESMK2_FAM_M3V},
  {95, 16, 32, NM_NONE, NESMK2_FAM_M3V}, {76, 16, 32, NM_NONE, NESMK2_FAM_M3V}, {33, 32, 32, NM_NONE, NESMK2_FAM_M3V}, {48, 32, 32, NM_NONE, NESMK2_FAM_M3V},
  {118, 32, 32, NM_NONE, NESMK2_FAM_M3K},
  {21, 16, 32, NM_NONE, NESMK2_FAM_K1A}, {22, 16, 32, NM_NONE, NESMK2_FAM_K1A}, {23, 16, 32, NM_NONE, NESMK2_FAM_K1A}, {25, 16, 32, NM_NONE, NESMK2_FAM_K1A},
  {75, 8, 16, NM_NONE, NESMK2_FAM_K1A},
  {18, 32, 32, NM_NONE, NESMK2_FAM_K1B}, {69, 32, 32, NM_NONE, NESMK2_FAM_K1B}, {67, 16, 16, NM_NONE, NESMK2_FAM_K1B},
  {210, 32, 32, NM_NONE, NESMK2_FAM_K1C}, {80, 16, 32, NM_NONE, NESMK2_FAM_K1C}, {82, 16, 32, NM_NONE, NESMK2_FAM_K1C}, {32, 16, 32, NM_NONE, NESMK2_FAM_K1C},
  {184, 2, 4, NM_NONE, NESMK2_FAM_K1C}, {89, 8, 16, NM_NONE, NESMK2_FAM_K1C},
  {16, 32, 32, NM_NONE, NESMK2_FAM_K1D}, {159, 16, 32, NM_NONE, NESMK2_FAM_K1D}, {65, 16, 32, NM_NONE, NESMK2_FAM_K1D}, {19, 32, 32, NM_NONE, NESMK2_FAM_K1E},
  {24, 16, 32, NM_NONE, NESMK2_FAM_K2A}, {26, 16, 32, NM_NONE, NESMK2_FAM_K2A}, {9, 8, 16, NM_NONE, NESMK2_FAM_K2B}, {10, 16, 16, NM_NONE, NESMK2_FAM_K2B} };
#define NM_ROWS (sizeof(nm_maps) / sizeof(nm_maps[0]))
/* the core file of each family (NULL: no core); the firmware's objects (fpga.h) */
static const uint8_t *const nm_core[NESMK2_NFAM] = {
  FPGA_NESMK2_D, FPGA_NESMK2_M1, FPGA_NESMK2_C, FPGA_NESMK2_M1K, FPGA_NESMK2_CK, FPGA_NESMK2_M3K,
  FPGA_NESMK2_M3R, FPGA_NESMK2_K1A, FPGA_NESMK2_K1B, FPGA_NESMK2_K1C, NULL, FPGA_NESMK2_K1E,
  NULL, FPGA_NESMK2_K2B, FPGA_NESMK2_M3V };

/* the popup text of a refused header (menu: "Chip not supported:" + this); read by
   load_stage_consoles (memory.c) after the call: in this overlay's .bss slice, not its image */
static char nm_msg[20];

/* The header check of nes_id: 0 accepted (props filled in), else the short popup text. */
static const char *nm_check(nes_romprops_t *props, uint32_t filesize) {
  const nes_header_t *h = &props->header;
  uint8_t nes20 = ((h->flags7 & 0x0C) == 0x08), mapper, i, f = NM_NONE;
  char *p = nm_msg;
  if(h->magic[0] != 'N' || h->magic[1] != 'E' || h->magic[2] != 'S' || h->magic[3] != 0x1A) return "iNES header";
  /* NES 2.0 fields that lie about size or mapper range are refused; the submapper is ignored */
  if(nes20 && ((h->flags8 & 0x0F) || h->flags9)) return "NES 2.0";
  /* PAL or Dendy: the core has the NTSC pace only (the player says so) */
  props->region = (nes20 ? ((h->padding[1] & 3) == 1 || (h->padding[1] & 3) == 3) : (h->flags9 & 1))
                  ? NES_REGION_PAL : NES_REGION_NTSC;
  mapper = (h->flags7 & 0xF0) | (h->flags6 >> 4);
  /* old dumps leave junk in bytes 12-15: trust only the low nibble of the mapper then */
  if(!nes20) {   /* only text garbage ("DiskDude!"): >= 3 printable ASCII bytes in 12-15; a lone stray byte (No-Intro dumps with a 1 or '*' in byte 15) keeps the high nibble */
    uint8_t n = 0;
    for(i = 1; i <= 4; i++) if(h->padding[i] >= 0x20 && h->padding[i] < 0x7F) n++;
    if(n >= 3) mapper &= 0x0F;
  }
  for(i = 0; i < NM_ROWS; i++) if(nm_maps[i][0] == mapper) break;
  if(i < NM_ROWS) f = h->chr_8k_banks ? nm_maps[i][4] : nm_maps[i][3];
  strcpy(p, "mapper ");
  p += 7;
  if(mapper >= 100) *p++ = '0' + mapper / 100;
  if(mapper >= 10) *p++ = '0' + (mapper / 10) % 10;
  *p++ = '0' + mapper % 10;
  *p = 0;
  if(i == NM_ROWS) return nm_msg;
  if(f == NM_NONE) return h->chr_8k_banks ? "CHR-ROM" : "CHR-RAM";
  /* a family without a core on this board */
  if(!((NESMK2_FAM_PRESENT >> f) & 1) || !nm_core[f]) { strcpy(p, " no core"); return nm_msg; }
  if(h->flags6 & 8) return "four-screen";
  /* banks are a power of two (the cores mask the bank number) */
  if(h->prg_16k_banks == 0 || h->prg_16k_banks > nm_maps[i][1] || (h->prg_16k_banks & (h->prg_16k_banks - 1))) return "PRG size";
  if(h->chr_8k_banks > nm_maps[i][2] || (h->chr_8k_banks & (h->chr_8k_banks - 1))) return "CHR size";
  if((uint32_t)h->prg_16k_banks * 16384 + (uint32_t)h->chr_8k_banks * 8192 > NESMK2_IMG_MAX) return "ROM size";
  props->mapper_id       = mapper;
  props->mirror_vertical = h->flags6 & 1;
  props->has_trainer     = (h->flags6 >> 2) & 1;
  props->prgsize_bytes   = (uint32_t)h->prg_16k_banks * 16384;
  props->chrsize_bytes   = (uint32_t)h->chr_8k_banks * 8192;
  props->mk2_core        = nm_core[f];
  if(filesize < 16 + (props->has_trainer ? 512 : 0) + props->prgsize_bytes + props->chrsize_bytes) return "file size";
  return 0;
}

/* The veneer (ovl/stub3.c) has cleared the record and seen the .nes extension; the file is
   open (load_rom, same contract as sgb_id). */
void nes_id(nes_romprops_t *props, uint8_t *filename) {
  const char *why;
  nes_header_t *h = &props->header;
  (void)filename;
  props->has_nes = 1;
  if(file_readblock(h, 0, sizeof(nes_header_t)) < sizeof(nes_header_t) || file_res) why = "iNES header";
  else why = nm_check(props, file_handle.fsize);
  props->has_battery = (h->flags6 >> 1) & 1;       /* the PRG-RAM battery: nesave.c, <stem>.srm */
  props->is_nes20 = ((h->flags7 & 0x0C) == 0x08);
  if(why) {
    if(why != nm_msg) strlcpy_nul(nm_msg, why, sizeof(nm_msg));
    props->error = MENU_ERR_NOIMPL;
    props->error_param = (const uint8_t*)nm_msg;
  }
}

/* The PAL notice (<= 31 ASCII characters; the player's font) by CFG.language; Russian,
   Japanese and Chinese fall back to English. */
static const char nm_pal_text[8][32] = {
  "PAL game: runs at 60 Hz speed", "Jogo PAL: roda a 60 Hz", "Juego PAL: va a 60 Hz",
  "PAL-Spiel: laeuft mit 60 Hz", "Jeu PAL: tourne a 60 Hz", "Gioco PAL: gira a 60 Hz",
  "PAL game: runs at 60 Hz speed", "PAL-spel: draait op 60 Hz"
};

/* After the player was streamed to PSRAM 0 (load_stream): PRG then CHR at NESMK2_ROM_BASE,
   the PRG-RAM window cleared, the config block (and the PAL notice) into the player image.
   The PRG/CHR bytes staged, 0 when nothing could be. */
uint32_t nes_load_prg(uint8_t *nes_filename) {
  uint8_t cfg[9], msg[NESMK2_MSG_LEN];
  uint32_t body = 16 + (nes_romprops.has_trainer ? 512 : 0);
  uint32_t n = nes_romprops.prgsize_bytes + nes_romprops.chrsize_bytes;
  if(!nes_romprops.has_nes) return 0;
  file_open(nes_filename, FA_READ);
  if(file_res) return 0;
  if(f_lseek(&file_handle, body) != FR_OK || file_handle.fptr != body
     || !psram_stream(&file_handle, NESMK2_ROM_BASE, n, 0)) { file_close(); return 0; }
  file_close();
  sram_memset(NESAVE_WINDOW_ADDR, NESAVE_WINDOW_SIZE, 0);       /* PRG-RAM window: zeroed before nesave_attach loads the .srm */
  cfg[0] = 'N'; cfg[1] = 'E'; cfg[2] = 'S'; cfg[3] = NESMK2_CFG_MAGIC;
  cfg[4] = nes_romprops.mapper_id;
  cfg[5] = nes_romprops.header.prg_16k_banks;
  cfg[6] = nes_romprops.header.chr_8k_banks;
  cfg[7] = nes_romprops.mirror_vertical ? 2 : 3;
  cfg[8] = nes_romprops.region != NES_REGION_NTSC;
  if(cfg[8]) {
    const char *t = nm_pal_text[CFG.language < 8 ? CFG.language : 0];
    uint8_t i = 0;
    while(i < NESMK2_MSG_LEN - 1 && t[i]) { msg[i] = (uint8_t)t[i]; i++; }
    while(i < NESMK2_MSG_LEN) msg[i++] = 0;
    sram_writeblock(msg, NESMK2_MSG_ADDR, NESMK2_MSG_LEN);
  }
  sram_writeblock(cfg, NESMK2_CFG_ADDR, sizeof(cfg));
  return n;
}

#endif /* CONFIG_MK2 */
