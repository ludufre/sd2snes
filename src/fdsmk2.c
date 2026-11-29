/* sd2snes - FDS (Famicom Disk System): image check, BIOS and sides into PSRAM
   (SPDX-License-Identifier: GPL-2.0-only)
   Creditos: base sd2snes (ikari / mrehkopf); base brasileira e firmware sd2snes v1.11.2-br (ludufre); referencia tecnica: NESdev wiki; AndinhoNFS / STorm.
   Projeto: AndinhoNFS - STorm FDS (GPL-2.0-only)

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; version 2 of the License only.

   Card overlay 7 (src/ovl/ovl7.mk), see fdsmk2.h: only a load runs this.  The disk save while the
   game runs is the session module fdsdisk.bin (modules/fdsdisk/), which reads the side count back from the player
   block this file writes.  The disk image work is fds_disco.c, the same code the host proofs run.
   FONTE: NESdev "FDS file format" (16-byte header "FDS" $1A + side count; sides of 65,500 bytes). */

#include <string.h>

#include "config.h"

#ifdef CONFIG_FDS

#include "uart.h"
#include "ff.h"
#include "fileops.h"
#include "fpga.h"
#include "memory.h"
#include "memmap.h"
#include "psram_io.h"
#include "scratch.h"
#include "smc.h"
#include "snes.h"
#include "util.h"
#include "fds_disco.h"
#include "fdsmk2.h"

/* this overlay's .bss slice (OVL7_BSS): it outlives the loads of overlay 5 between fds_id and fds_load_prg */
static uint8_t fd_sides;            /* 1..4 */
static uint8_t fd_from_sav;         /* the sides come from the save */
static uint8_t fd_hdr;              /* 16 or 0: header in the source file */
static char    fd_msg[17];          /* the popup text (read by load_stage_consoles after the call) */

/* the save's paths in the LEAF scratch (the LPC175x stack is ~4 KB and fds_id runs deep inside load_rom): the
   save in the fork's layout, and the other name of the moment (its .tmp, or the first beta's <game>.fds.sav) */
typedef struct { char sav[256]; char alt[256]; } fd_paths_t;
SCRATCH_FITS(fd_paths_t, SCRATCH_LEAF_BYTES);

static const char *fd_why(const char *s) {
  strlcpy_nul(fd_msg, s, sizeof(fd_msg));
  return fd_msg;
}

/* <stem>.srm into p->sav, and p->alt = the same name with the .tmp extension; 0 = the name does not fit */
static uint8_t fd_names(fd_paths_t *p, const char *game) {
  size_t n;
  if(path_asset(p->sav, sizeof(p->sav), SAVE_BASEDIR, game, FDSMK2_SAVE_EXT) < 0) return 0;
  n = strlen(p->sav);
  memcpy(p->alt, p->sav, n + 1);
  memcpy(p->alt + n - 4, FDSMK2_TMP_EXT, 4);
  return 1;
}

/* the first beta's save, next to the game: <game>.fds.sav */
static uint8_t fd_legacy(char *out, const char *game) {
  size_t n = strlen(game);
  if(n + 5 > 256) return 0;
  memcpy(out, game, n);
  memcpy(out + n, ".sav", 5);
  return 1;
}

static uint8_t fd_exists(const char *path, uint32_t *size) {
  FILINFO fi;
  fi.lfname = 0;
  if(f_stat((const TCHAR*)path, &fi) != FR_OK) return 0;
  if(size) *size = fi.fsize;
  return 1;
}

/* ---- source file (the .fds or the save, open in file_handle) for fds_disco.c, built here with FDS_IO_FIXED: these
   three are called by name (an overlay never calls through a pointer, ovl/ovlreach.py) ---- */

typedef struct { uint32_t base; } fd_src_t;

int fds_io_ler(void *ctx, uint32_t ofs, uint8_t *p, uint32_t n) {
  UINT got;
  uint32_t at = ((fd_src_t*)ctx)->base + ofs;
  if(f_lseek(&file_handle, at) != FR_OK || file_handle.fptr != at) return 1;
  return f_read(&file_handle, p, n, &got) != FR_OK || got != n;
}

/* ---- PSRAM side, while loading (the SNES is held: memory.c's accessors) ---- */

int fds_io_gravar(void *ctx, uint32_t ofs, const uint8_t *p, uint32_t n) {
  sram_writeblock((void*)p, *(uint32_t*)ctx + ofs, (uint16_t)n);
  return 0;
}

int fds_io_zerar(void *ctx, uint32_t ofs, uint32_t n) {
  sram_memset(*(uint32_t*)ctx + ofs, n, 0);
  return 0;
}

/* Every side of the image open in file_handle, stretched once (fds_disco.c's pass 1, nothing written) or for good
   into PSRAM (dst != 0).  0 = ok, else the reason. */
static const char *fd_sides_pass(uint32_t *dst) {
  fds_io_t io;
  fd_src_t src;
  uint8_t k;
  io.ler = fds_io_ler; io.ctx_ler = &src;
  io.gravar = dst ? fds_io_gravar : 0; io.zerar = dst ? fds_io_zerar : 0; io.ctx_gravar = dst;
  io.buf = file_buf; io.tam = sizeof(file_buf);
  for(k = 0; k < fd_sides; k++) {
    src.base = fd_hdr + (uint32_t)k * FDS_LADO;
    if(dst) *dst = FDSMK2_SIDE0 + (uint32_t)k * FDSMK2_SIDE_STEP;
    if(fds_esticar_lado(&io, 0) < 0) {
      fd_why("FDS side ?");
      fd_msg[9] = (char)('A' + k);
      return fd_msg;
    }
  }
  return 0;
}

/* the image open in file_handle: header, size, every side stretchable */
static const char *fd_check(void) {
  uint8_t h[16];
  uint32_t size = file_handle.fsize, body;
  if(file_readblock(h, 0, 16) < 16 || file_res) return "FDS image";
  fd_hdr = (h[0] == 'F' && h[1] == 'D' && h[2] == 'S' && h[3] == 0x1A) ? FDS_CAB : 0;
  body = size - fd_hdr;
  if(size < fd_hdr || body % FDS_LADO || body == 0) return "FDS size";
  if(body / FDS_LADO > FDSMK2_MAX_SIDES) return "FDS > 4 sides";
  fd_sides = (uint8_t)(body / FDS_LADO);
  return fd_sides_pass(0);
}

/* The veneer (ovl/stub7.c) has seen the .fds extension, nes_id has cleared nes_romprops.  The file is open
   (load_rom's contract, as nes_id).  A refusal: has_nes + error + error_param, as nes_id's (load_stage_consoles
   NACKs it).  Accepted: mk2_core = FPGA_FDS and the player open, its name returned. */
static uint8_t *fd_refuse(uint8_t err, const char *why, uint8_t *filename) {
  nes_romprops.has_nes = 1;
  nes_romprops.error = err;
  nes_romprops.error_param = (const uint8_t*)fd_why(why);
  return filename;
}

uint8_t *fds_id(uint8_t *filename) {
  fd_paths_t *pa;
  const char *why = 0;
  uint32_t n;
  fd_from_sav = 0;
  /* the files of the FDS, before anything is staged (the core is load_check_prereqs', the player is opened last):
     a missing one is "Required file not found: <name>" and the menu stays */
  if(!fd_exists(FDSMK2_BIOS, &n) || n != FDSMK2_BIOS_SIZE) why = "disksys.rom";
  else if(!fd_exists(FDSMK2_MODULE, 0)) why = "fdsdisk.bin";
  if(why) return fd_refuse(MENU_ERR_SUPPLFILE, why, filename);
  why = fd_check();
  if(!why && !scratch_leaf_take(SCR_FDS)) why = "FDS busy";
  else if(!why) {
    pa = SCRATCH_LEAF(fd_paths_t);
    if(fd_names(pa, (const char*)filename)) {
      uint32_t got;
      if(!fd_exists(pa->sav, 0)) {
        /* a .tmp of the full size is a save whose rename did not happen (power cut between unlink and rename):
           the size is only set on the card by f_close, after the last byte */
        if(fd_exists(pa->alt, &got) && got == FDS_CAB + (uint32_t)fd_sides * FDS_LADO)
          f_rename((TCHAR*)pa->alt, (TCHAR*)pa->sav);
        /* the first beta kept the save next to the game: moved into the fork's layout once */
        else if(fd_legacy(pa->alt, (const char*)filename) && fd_exists(pa->alt, 0)
                && path_asset_mkdir(pa->sav) == FR_OK)
          f_rename((TCHAR*)pa->alt, (TCHAR*)pa->sav);
      }
      if(fd_exists(pa->sav, &got)) {
        uint8_t sides = fd_sides;
        file_close();
        file_open((uint8_t*)pa->sav, FA_READ);
        /* a save that does not read back (wrong size, other side count, a side that does not stretch) stops the
           load: loading the .fds instead would let the next save overwrite it (deleting the save starts over) */
        if(file_res || fd_check() || fd_sides != sides) why = "bad FDS save";
        if(why) file_res = FR_OK;
        else fd_from_sav = 1;
      }
    }
    scratch_leaf_drop();
  }
  if(why) return fd_refuse(MENU_ERR_NOIMPL, why, filename);
#ifdef CONFIG_MK2
  /* the player swap (load_reopen_player's work): the image is staged by fds_load_prg, after the stream */
  file_close();
  file_open((uint8_t*)fds_player, FA_READ);
  if(file_res) return fd_refuse(MENU_ERR_SUPPLFILE, path_leaf(fds_player), filename);
  nes_romprops.mk2_core = FPGA_FDS;
  return (uint8_t*)fds_player;
#else
  /* Mk.III: a NES load from here on (the .fds stays open; nes_update_file swaps in the renderer, nes_update_romprops
     picks FPGA_NES_FDS, nes_load_prg streams no PRG/CHR and clears the core's regions and the CHR-RAM).  The
     mapper_flags word the core reads: CHR-RAM, the side count - 1 in [9:8] (mmu_fds.v, the side change on L);
     the mapper field is not read by the FDS core. */
  file_res = FR_OK;
  nes_romprops.has_nes = 1;
  nes_romprops.fds = 1;
  nes_romprops.has_chr_ram = 1;
  nes_romprops.supported = 1;
  nes_romprops.mapper_flags16 = 0x8000u | ((uint16_t)(fd_sides - 1) << 8) | FDSMK3_MAPPER;
  return filename;
#endif
}

/* After the player was streamed (load_stream), fds_on set: BIOS, stamp, sides, RAM and the player block.
   1 = staged (the veneer opens the save module then). */
uint8_t fds_load_prg(uint8_t *filename) {
  uint8_t cfg[FDSMK2_CFG_LEN];
  uint32_t dst;
#ifndef CONFIG_MK2
  /* the Mk.III's NES loads only ever wait on the FPGA with a bound (nes.c): one bounded read first, so a core that
     did not come up fails the staging here (the game boots on an empty drive) instead of wedging below */
  if(sram_read_to(cfg, FDSMK2_CFG_ADDR, 1) != 1) return 0;
#endif
  /* the disk save's status block (fdsmk2.h): empty until the module of THIS load starts */
  sram_memset(FDSMK2_DBG, FDSMK2_DBG_LEN, 0);
  /* BIOS at $00000 */
  file_open((uint8_t*)FDSMK2_BIOS, FA_READ);
  if(file_res || !psram_stream(&file_handle, FDSMK2_ROM_BASE, FDSMK2_BIOS_SIZE, 0)) { file_close(); return 0; }
  file_close();
  /* the stamp starts at zero: the core is its only writer from here on */
  sram_memset(FDSMK2_STAMP, 16, 0);
  /* sides: the save when fds_id chose it, else the .fds */
  if(fd_from_sav) {
    if(!scratch_leaf_take(SCR_FDS)) return 0;
    if(fd_names(SCRATCH_LEAF(fd_paths_t), (const char*)filename)) file_open((uint8_t*)SCRATCH_LEAF(fd_paths_t)->sav, FA_READ);
    else file_res = FR_INVALID_NAME;
    scratch_leaf_drop();                    /* FatFs keeps no pointer to the name after f_open */
  } else file_open(filename, FA_READ);
  if(file_res || fd_sides_pass(&dst)) { file_close(); return 0; }
  file_close();
  sram_memset(FDSMK2_RAM, FDSMK2_RAM_SIZE, 0);
  /* player config: register 8 = disk in, side A, not protected; PRG/16 KB as the bench (image up to the last side) */
  cfg[0] = 'N'; cfg[1] = 'E'; cfg[2] = 'S'; cfg[3] = FDSMK2_CFG_MAGIC;
  cfg[4] = 0x01;
  cfg[5] = (uint8_t)((0x10000UL + (uint32_t)fd_sides * FDSMK2_SIDE_STEP) >> 14);
  cfg[6] = 0; cfg[7] = 2; cfg[8] = 0;
  cfg[FDSMK2_CFG_SIDES] = fd_sides;
  sram_writeblock(cfg, FDSMK2_CFG_ADDR, sizeof(cfg));
  return 1;
}

#endif /* CONFIG_FDS */
