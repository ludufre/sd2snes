/* sd2snes - SD card based universal cartridge for the SNES
   Copyright (C) 2009-2010 Maximilian Rehkopf <otakon@gmx.net>
   AVR firmware portion

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; version 2 of the License only.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, write to the Free Software
   Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

   sufami.c: Sufami Turbo Slot B minicart -- battery SRAM autosave

   See sufami.h for why this is a separate scan and not part of the SaveRAM one.
*/

#include "config.h"
#include "uart.h"
#include "cfg.h"
#include "crc32.h"
#include "string.h"
#include "ff.h"
#include "fileops.h"
#include "fpga.h"
#include "fpga_spi.h"
#include "led.h"
#include "memory.h"
#include "patch.h"
#include "snes.h"
#include "sufami.h"
#include "netblk.h"
#include "savetrack.h"

extern cfg_t CFG;
extern uint8_t crc_valid;

uint32_t sufami_slotb_ramsize;
uint32_t sufami_rom_mask_b;

/* .ahbram: written once per load, read only after, and every read is gated on
   sufami_slotb_ramsize (plain .bss, zeroed at boot). Keeps 256 B out of the main SRAM. */
char sufami_slotb_path[256] IN_AHBRAM;

/* Chunked CRC over the region, then five stable passes before writing (savetrack.h). */
static savetrack_t slotb;

/* The A+B pair sidecar: /sd2snes/saves/sft/<BB>/<stemA>.stb holds the full SD path of
   the Slot B cart.  Same root and the same one-shot shape as the .slot sidecar that
   carries the battery-SRAM slot selection.  A real Sufami Turbo keeps both carts
   plugged in, so remembering the pair is the behaviour that matches the hardware. */
static int slotb_sidecar_name(char *buf, int buflen, const uint8_t *rom_path) {
  return path_asset(buf, buflen, SAVE_BASEDIR, (const char*)rom_path, ".stb");
}

void slotb_sidecar_load(const uint8_t *rom_path) {
  char sc[256];
  UINT br = 0;
  sufami_slotb_path[0] = 0;
  if(slotb_sidecar_name(sc, sizeof(sc), rom_path) < 0) return;
  file_open((uint8_t*)sc, FA_READ);
  if(!file_res) {
    f_read(&file_handle, sufami_slotb_path, sizeof(sufami_slotb_path) - 1, &br);
    sufami_slotb_path[br] = 0;
    /* written without a terminator by design; also tolerate a hand-edited file */
    while(br && (sufami_slotb_path[br - 1] == '\n' || sufami_slotb_path[br - 1] == '\r'))
      sufami_slotb_path[--br] = 0;
    if(sufami_slotb_path[0] != '/') sufami_slotb_path[0] = 0;   /* only absolute paths are usable */
  }
  file_close();
  file_res = 0;              /* an absent sidecar just means "no Slot B" */
}

static void slotb_sidecar_save(const uint8_t *rom_path) {
  char sc[256];
  UINT bw = 0;
  if(slotb_sidecar_name(sc, sizeof(sc), rom_path) < 0) return;
  if(!sufami_slotb_path[0]) {                      /* explicit "none" -> forget the pair */
    f_unlink(sc);
    file_res = 0;
    return;
  }
  path_asset_mkdir(sc);                     /* write path only, after the name exists */
  file_open((uint8_t*)sc, FA_CREATE_ALWAYS | FA_WRITE);
  if(!file_res) f_write(&file_handle, sufami_slotb_path, strlen(sufami_slotb_path), &bw);
  file_close();
  file_res = 0;
}

void sufami_slotb_empty(void) {
  sufami_rom_mask_b = 0;
  sufami_slotb_ramsize = 0;
  sufami_slotb_path[0] = 0;                 /* stops the autosave dead: nothing to name */
  /* The BIOS probes the slot by looking for the signature at offset 0.  With the
     ROM mask at 0 every Slot B read collapses onto this byte range, so blanking it
     is what makes the slot read as empty rather than as a corrupt cart. */
  sram_memset(SUFAMI_SLOTB_ROM_ADDR, 0x40, 0x00);
}

void sufami_stage_slotb_rom(void) {
  uint8_t  hdr[0x38];
  uint32_t fsize, base, loaded, sz;

  sufami_rom_mask_b = 0;
  sufami_slotb_ramsize = 0;
  if(!sufami_slotb_path[0]) { sufami_slotb_empty(); return; }

  /* Peek at the header before staging: an .st that is not actually a minicart (or
     is the base BIOS) must leave the slot empty rather than be handed to the ST BIOS
     as a cart.  Bare dumps only, same as Slot A -- see smc_id. */
  file_open((uint8_t*)sufami_slotb_path, FA_READ);
  if(file_res) { file_close(); file_res = 0; sufami_slotb_empty(); return; }
  fsize = file_handle.fsize;
  base = ((fsize & 0xffff) == 0x200) ? 0x200 : 0;   /* same test load_sram_offload uses */
  file_readblock(hdr, base, sizeof(hdr));
  file_close();
  file_res = 0;

  if(!smc_is_sufami_minicart(hdr)) {
    DBG_SUFAMI printf("Sufami Slot B: %s is not a minicart, slot left empty\n", sufami_slotb_path);
    sufami_slotb_empty();
    return;
  }

  loaded = load_sram_offload((uint8_t*)sufami_slotb_path, SUFAMI_SLOTB_ROM_ADDR,
                             LOADRAM_AUTOSKIP_HEADER);
  if(file_res || !loaded) {
    DBG_SUFAMI printf("Sufami Slot B: load failed (%d), slot left empty\n", file_res);
    file_res = 0;
    sufami_slotb_empty();
    return;
  }

  sz = 1;
  while(sz < (fsize - base)) sz <<= 1;
  if(sz > SUFAMI_ROM_MASK_MAX + 1) sz = SUFAMI_ROM_MASK_MAX + 1;
  sufami_rom_mask_b = sz - 1;
  /* The Slot B cart's OWN header byte 0x37, read back from the staged image: its save
     size has nothing to do with the Slot A cart's, which is exactly why the FPGA
     carries a second SaveRAM mask. */
  sufami_slotb_ramsize = (uint32_t)sram_readbyte(SUFAMI_SLOTB_ROM_ADDR + 0x37) * 2048;
  DBG_SUFAMI printf("Sufami Slot B: ROM=%ldKB SRAM=%ldKB\n", sz >> 10, sufami_slotb_ramsize >> 10);
}

void sufami_stage_slotb(const uint8_t *rom_path, uint8_t sel) {
  sufami_clear();
  if(!rom_path || !path_is_st((const char*)rom_path)) return;

  if(sel == SUFAMI_SEL_SIDECAR) {
    /* Recents / Favorites / autoboot: no selector ran, reuse the remembered pair. */
    slotb_sidecar_load(rom_path);
  } else {
    if(sel > 0 && sel <= IPS_MAX_PATCHES) {
      sram_readstrn(sufami_slotb_path, SRAM_IPS_TEXT_ADDR + IPS_PATH_BASE
                                + (uint32_t)(sel - 1) * IPS_PATH_LEN, sizeof(sufami_slotb_path));
      if(sufami_slotb_path[0] != '/') sufami_slotb_path[0] = 0;
    } else {
      sufami_slotb_path[0] = 0;                    /* 0 = the user picked "none" */
    }
    slotb_sidecar_save(rom_path);
  }
  DBG_SUFAMI printf("Sufami Turbo: Slot B = %s\n", sufami_slotb_path[0] ? sufami_slotb_path : "(none)");
}

/* Named from the Slot B CART, never through save_srm(): that helper routes the name
   through current_ips_srm_source (a Slot A patch would rename Slot B's save) and
   through srm_slot (which belongs to the loaded game, not to its companion). */
static int slotb_srm_name(char *buf, int buflen) {
  if(!sufami_slotb_path[0]) { if(buflen > 0) buf[0] = 0; return -1; }
  return path_asset(buf, buflen, SAVE_BASEDIR, sufami_slotb_path, ".srm");
}

/* 1 = written */
static uint8_t slotb_write(void) {
  char srmfile[256];
  if(slotb_srm_name(srmfile, sizeof(srmfile)) < 0) {
    DBG_SUFAMI printf("Sufami Slot B: save path too long, not saving\n");
    return 0;
  }
  path_asset_mkdir(srmfile);          /* write path only, and only after the name */
  if(!save_battery((uint8_t*)srmfile, sufami_slotb_ramsize, SUFAMI_SLOTB_SAVE_ADDR)) return 0;
  netblk_saved(NB_SAVE_SLOTB, 0, srmfile);
  return 1;
}

void sufami_slotb_crc_seed(void) {
  savetrack_seed(&slotb, sufami_slotb_ramsize
                         ? calc_sram_crc_raw(SUFAMI_SLOTB_SAVE_ADDR, sufami_slotb_ramsize, 0) : 0);
}

void sufami_slotb_autosave(void) {
  uint32_t crc_bytes;

  if(!sufami_slotb_ramsize || !CFG.enable_autosave) {
    /* keeps the baseline: the reset flush compares against it, and clearing it
       would force a pointless full rewrite on every return to the menu */
    savetrack_idle(&slotb);
    return;
  }

  crc_bytes = min(sufami_slotb_ramsize - slotb.offset, SRAM_REGION_SIZE);
  slotb.crc = calc_sram_crc(SUFAMI_SLOTB_SAVE_ADDR + slotb.offset, crc_bytes, slotb.crc);
  slotb.offset += crc_bytes;

  if(crc_valid && sram_reliable()) {
    if(slotb.offset >= sufami_slotb_ramsize && savetrack_scan_done(&slotb)) {
      DBG_SUFAMI printf("Sufami Slot B CRC: 0x%04lx; saving\n", slotb.crc_old);
      writeled(1);
      savetrack_written(&slotb, slotb_write());
      writeled(0);
    }
  } else {
    savetrack_restart(&slotb);
  }
}

void sufami_slotb_flush_inreset(void) {
  uint32_t crc;

  if(!sufami_slotb_ramsize) return;
  if(fpga_test() != FPGA_TEST_TOKEN) return;

  /* calc_sram_crc gives up as soon as get_snes_reset() is true, and we are called
     with the SNES already held in reset, so read raw here (as prepare_reset does for
     the BS-X pack). */
  crc = calc_sram_crc_raw(SUFAMI_SLOTB_SAVE_ADDR, sufami_slotb_ramsize, 0);

  if(savetrack_reset_dirty(&slotb, crc)) {
    writeled(1);
    savetrack_reset_written(&slotb, crc, slotb_write());
    writeled(0);
  }
}

void sufami_clear(void) {
  sufami_slotb_ramsize = 0;
  sufami_rom_mask_b = 0;
  sufami_slotb_path[0] = 0;
  savetrack_seed(&slotb, 0);
}
