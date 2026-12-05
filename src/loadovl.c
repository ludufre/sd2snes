/* sd2snes - SD card based universal cartridge for the SNES

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; version 2 of the License only.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   loadovl.c: the phases of load_rom (memory.c) that only a game load runs -- the
   prerequisite check, the chip BIOSes and firmware, the BS Memory Pack slot -- a card
   overlay (ovl.h).  load_rom keeps their call sites, in the same order; a menu load never
   calls them, and none of them runs once a session module may hold the block (SPC7110:
   load_setup_masks).
*/

#include "config.h"
#include "uart.h"
#include "fpga.h"
#include "cfg.h"
#include "crc32.h"
#include "ff.h"
#include "fileops.h"
#include "fpga_spi.h"
#include "smc.h"
#include "memory.h"
#include "snes.h"
#include "timer.h"
#include "radio.h"
#include "sufami.h"
#include "rtc.h"
#include "sgb.h"
#include "gbc.h"
#include "nes.h"
#include "sms.h"
#include "atari.h"
#include "patch.h"
#include "xc.h"
#include "savetrack.h"
#include "loadctx.h"
#include "fdsmk2.h"
#include "netblk.h"
#include <string.h>
#include "util.h"

extern cfg_t CFG;
extern snes_status_t STS;
extern sgb_romprops_t sgb_romprops;
extern savetrack_t bs_pack;
extern uint8_t bs_pack_erase_seq;

/* The first entry of a game load into this overlay (load_stage_consoles): 1.  Its veneer
   answers 0 instead, after NACKing the load, when the overlay is missing or refused. */
uint32_t load_game_gate(uint8_t flags) {
  (void)flags;
  return 1;
}

/* Prerequisite check BEFORE the ACK: if a required chip BIOS/firmware file is
   missing (or the chip is unimplemented), NACK the handshake so the menu shows
   the error and stays alive (no reset), instead of booting a broken game. Gated
   on LOADROM_WAIT_SNES (the SNES is parked in game_handshake able to take the
   NACK) or on a USB host's BOOT (LOADROM_WITH_FPGA: refused, the console goes back
   to the menu): a menu load (flags 0) never needs these files, and the IPS/BPS recore
   reload clears WAIT_SNES AFTER the SNES already ACKed/booted, so aborting there
   would only desync MCU and SNES -- let it fall through as before.  That gate
   stays at the call site, where the difference is visible.
   Returns 1 when everything the game needs is on the card, 0 after a NACK. */
/* NES, Master System, Atari 2600 and the Game Boy Color core: experimental, and without
   savestates or the in-game menu.  On the Mk.II a .sms is refused earlier, so there it is true
   for a .a26 (the sd2snes_atari core), a .nes (the sd2snes_nesmk2_* cores) and a Game Boy
   image routed to its GBC core (fpga_gbc.bit). */
static int load_is_experimental(void) {
  return nes_romprops.has_nes || sms_active || a26_romprops.has_a26
      || (sgb_romprops.has_sgb && sgb_romprops.core_is_gbc)
#ifdef CONFIG_FDS
      || fds_on
#endif
      ;
}

static const char *prereq_snes(const snes_romprops_t *p, uint8_t flags, uint8_t *filename, uint8_t lp, int *err) {
  const uint8_t *f;
  *err = MENU_ERR_SUPPLFILE;
  /* unimplemented chip: smc_id already flagged it */
  if(p->error == MENU_ERR_NOIMPL) {
    *err = MENU_ERR_NOIMPL;
    return (const char*)p->error_param;
  }
  /* FPGA core (.bit) for the enhancement chip: SA-1/GSU/CX4/OBC1/S-DD1/DSP/SGB.
     fpga_conf is NULL for plain LoROM/HiROM (those fall back to fpga_base, not
     gated here); when set it is always a real /sd2snes/fpga_*.bit path. Without
     it, fpga_pgm() fails silently and the game boots with no/wrong core. */
  if(p->fpga_conf && !file_exists((const char*)(f = load_chip_core(p, lp)))) {
    return path_leaf((const char*)f);
  }
  /* Xeno Crisis: the RP2040 flash dump (the user's) and xc_soc.bin (ours), checked for
     size/build too -- a wrong file found after the ACK could only boot a dead game. */
  if(p->has_xc) {
    const char *bad = xc_check_files();
    if(bad) return bad;
  }
#ifdef CONFIG_MK2
  /* the base-core variant with the decoder extensions (see load_base_core) */
  f = load_base_core(p, flags, filename);
  if(f != FPGA_BASE && !file_exists((const char*)f)) {
    return path_leaf((const char*)f);
  }
#else
  (void)flags; (void)filename;
#endif
  /* DSPx / ST0010 firmware. DSP1 may fall back to dsp1b.bin (see load_stage_bios). */
  if(p->has_dspx && p->dsp_fw) {
    if(!file_exists((const char*)p->dsp_fw)
       && !(p->dsp_fw == DSPFW_DSP1 && file_exists((const char*)DSPFW_DSP1B))) {
      return path_leaf((const char*)p->dsp_fw);
    }
  }
  /* ST018 firmware: 160 KB, streamed into the Bus 2 SRAM by load_st018(). */
  if(p->has_st0018 && !file_exists((const char*)DSPFW_ST0018)) {
    return path_leaf((const char*)DSPFW_ST0018);
  }
  /* The .st has no reset vector of its own: the BIOS boots and jumps into the slot. */
  if(p->has_sufami && !file_exists((const char*)STBIOS_FW)) {
    return "stbios.bin";
  }
  /* BS-X BIOS (mapper_id 3 = BS-X Flash cart), loaded by the BS-X path in
     load_stage_bios.  A base unit needs none (the loaded .sfc IS the BIOS), and the data
     page bsxpage.bin is optional: absent, the broadcast page is left for a live feed. */
  if(p->mapper_id == 3 && !p->bsx_baseunit && !file_exists("/sd2snes/bsxbios.bin")) {
    return "bsxbios.bin";
  }
  return NULL;
}

/* The Game Boy side's boot ROM: the SGB's or, on the GBC core, the CGB's.  The CGB boot ROM is
   2304 bytes in every build of it (Nintendo's and SameBoy's): a file of another size is another
   ROM -- the DMG's 256-byte boot ROM under that name, a truncated copy -- and the core ran it into
   a black screen.  Not a CRC: every SameBoy release rebuilds its boot ROM, and all of them boot
   (gbc_bios_state's CRC table is for the System Information, not a gate).  SGBFW as sgb_id /
   gbc_id left it; NULL = there, else its basename and *err. */
static const char *prereq_gb_boot(uint8_t is_gbc, int *err) {
  FILINFO fno;
  fno.lfname = NULL;
  *err = MENU_ERR_SUPPLFILE;
  if(f_stat((TCHAR*)SGBFW, &fno) != FR_OK) return path_leaf(SGBFW);
  if(is_gbc && fno.fsize != GBC_BOOT_SIZE) {
    *err = MENU_ERR_FS;
    return path_leaf(SGBFW);
  }
  return NULL;
}

uint32_t load_check_prereqs(load_ctx_t *c) {
  uint8_t  *filename = c->filename;
  DWORD     filesize = c->filesize;
  uint8_t   flags    = c->flags;
  int err;
  const char *miss = prereq_snes(&romprops, flags, filename, linkplay_on, &err);
  if(miss) return load_abort_missing(flags, err, miss);
  /* SGB boot ROM (sgbN_boot.bin, or the CGB's on the GBC core); the SNES BIOS
     sgbN_snes.bin was already checked by sgb_update_file above. */
  if(sgb_romprops.has_sgb && (miss = prereq_gb_boot(sgb_romprops.core_is_gbc, &err))) {
    return load_abort_missing(flags, err, miss);
  }
  /* A non-combo file too small to be a real ROM would still ACK the SNES out of
     game_handshake and then stream nothing, desyncing the handshake. Abort here
     (clean NACK while the SNES is still parked) instead of half-booting. */
  if(!(flags & LOADROM_WITH_COMBO) && filesize < 1024) {
    return load_abort_missing(flags, MENU_ERR_FS, path_leaf((const char*)filename));
  }
  /* Experimental console cores, asked LAST: everything the load needs is known to be on
     the card, so the warning is never followed by a missing-file popup.  Only a menu that
     advertises MENU_CAP_FEAT_EXPWARN is asked (an older one would never answer).  The
     question itself is load_rom's (load_confirm_experimental, memory.c): its wait serves the
     USB host's memory commands, and nothing an overlay calls may reach the USB server
     (ovlreach.py).  2 = everything is there, ask first. */
  if(load_is_experimental() && CFG.warn_experimental && (menu_cap_feat() & MENU_CAP_FEAT_EXPWARN)) {
    return 2;
  }
  /* Prerequisites OK -> committed to the load.  The menu SFX teardown itself is
     deferred further, to just before the FPGA reconfig below -- see there. */
  return 1;
}

uint8_t link_game_check(uint8_t *path, const snes_romprops_t *p, uint8_t cls) {
  int err = MENU_ERR_SUPPLFILE;
  const char *miss = NULL;
  if(cls == LR_CLASS_SNES) {
    if(p) miss = prereq_snes(p, LOADROM_WITH_SRAM, path, 1, &err);
  } else if(cls == LR_CLASS_GB) {
    sgb_romprops_t g;
    file_open(path, FA_READ);
    if(file_res) {
      file_res = FR_OK;
      return 0;
    }
    sgb_id(&g, path);
    gbc_id(&g, path);
    file_close();
    file_res = FR_OK;
    if(!g.has_sgb) return 0;
    if(!file_exists(SGBSR)) miss = path_leaf(SGBSR);
    else if(!file_exists((const char*)(g.core_is_gbc ? FPGA_GBC : FPGA_SGB)))
      miss = path_leaf((const char*)(g.core_is_gbc ? FPGA_GBC : FPGA_SGB));
    else miss = prereq_gb_boot(g.core_is_gbc, &err);
  }
  if(!miss) return 0;
  printf("room: the game needs %s\n", miss);
  snes_menu_errmsg(err, (void*)miss);
  return 1;
}


/* Chip BIOSes and firmware blobs the staged ROM needs: BS-X, Sufami Turbo, DSPx, ST018 and
   the Xeno Crisis image.  load_rom calls it only when one of them is wanted (LOAD_NEEDS_BIOS). */
static uint8_t load_st018(const uint8_t *filename);

/* The BS-X BIOS in the menu's language (CFG.bsx_auto_translate): the card's
   /sd2snes/bsx/<code>.bps over the BIOS that was just staged at SRAM_BSX_BIOS_ADDR from
   `bios`.  The language patches are made from the Japanese BIOS; another version of it
   (English, Anti-DRM) is first taken back to that one by /sd2snes/bsx/conv/<CRC-32>.bps,
   named after the version's CRC-32, whose BPS metadata is the version's language: a BIOS
   in the menu's language already is not converted.  bps_apply_staged (patch.c) only
   applies whole patches to the image they were made from, so a card without the files, a
   BIOS that is another dump or was translated already and a damaged patch all leave the
   BIOS as the card has it, without a word to the user.  Japanese is the BIOS's own
   language and has no file.  Called before anything is put in the broadcast megabyte and
   before the host is told of the load; the second copy of the BIOS goes where the Town's
   radio will have its ring. */
static void load_bsx_translate(uint8_t *bios) {
  static const char codes[] = "enptesdefritrunl\0\0zh";   /* cfg_t.language order */
  char path[] = "/sd2snes/bsx/xx.bps";
  char conv[] = "/sd2snes/bsx/conv/XXXXXXXX.bps";
  uint8_t lang = CFG.language;
  if(!CFG.bsx_auto_translate || lang >= (sizeof(codes) - 1) / 2 || !codes[lang * 2]) return;
  path[13] = codes[lang * 2];
  path[14] = codes[lang * 2 + 1];
  bps_apply_staged((uint8_t*)path, bios, SRAM_BSX_BIOS_ADDR, SRAM_BSX_XLATE_ADDR, SRAM_BSX_BIOS_SIZE,
                   (uint8_t*)conv, (const uint8_t*)path + 13);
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

void load_stage_bios(uint8_t *filename) {
  if(romprops.mapper_id==3) {
    printf("BSX Flash cart image\n");
    if(romprops.bsx_baseunit) {
      /* the loaded .sfc IS the BS-X BIOS, already streamed to SRAM_BSX_BIOS_ADDR by
         load_stream.  The Memory Pack is a SEPARATE, PERSISTENT <sfc>.mpk at the writable
         SRAM_BSX_BASE_PACK_ADDR; absent -> a blank pack the city formats and saves its
         over-the-air downloads into.  Seed the autosave baseline so prepare_reset only
         writes the .mpk back when the city actually changed the pack. */
      /* a patch the user picked for this very file is the user's choice of BIOS */
      if(!ips_pending_index) load_bsx_translate(filename);
      load_bs_baseunit_pack(filename);
      savetrack_seed(&bs_pack, calc_sram_crc_raw(SRAM_BSX_BASE_PACK_ADDR, SRAM_BSX_BASE_PACK_SIZE, 0));
    } else {
      /* .bs pack game: the BIOS comes from the SD; the loaded .bs is the pack.  The .bs at
         0x000000 (ROM staging) is READ-ONLY, so the SNES can't save there -- copy it to the
         WRITABLE pack too (address.v serves every mapper-3 pack view from there).
         load_sram_offload = sd_offload DMA, no MCU buffer. */
      printf("attempting to load BSX BIOS /sd2snes/bsxbios.bin...\n");
      load_sram_offload((uint8_t*)"/sd2snes/bsxbios.bin", SRAM_BSX_BIOS_ADDR, LOADRAM_AUTOSKIP_HEADER);
      load_bsx_translate((uint8_t*)"/sd2snes/bsxbios.bin");
      load_sram_offload(filename, SRAM_BSX_BASE_PACK_ADDR, LOADRAM_AUTOSKIP_HEADER);
    }
    /* bsxpage.bin is optional: absent -> the broadcast page is left for a live satellite
       feed (the host writes it before boot; the Town reads the Channel Map once at boot) */
    if(file_exists("/sd2snes/bsxpage.bin")) {
      printf("attempting to load BS data file /sd2snes/bsxpage.bin...\n");
      load_sram_offload((uint8_t*)"/sd2snes/bsxpage.bin", SRAM_BSX_PAGE_ADDR, 0);
    } else {
      printf("no bsxpage.bin: broadcast page left for a live feed\n");
    }
    /* the base unit's PSRAM is volatile and apart from the pack (memmap.h): it starts empty, so
       nothing a previous session left there (the Town's cache, a dest-1 program) is seen as a file */
    sram_memset(SRAM_BSX_PSRAM_ADDR, SRAM_BSX_PSRAM_SIZE, 0x00);
    /* over-the-air download: a descriptor left in PSRAM by an earlier session must not
       arm the receiver of this one (bsx_dl.c) -- wipe the mailbox magic */
    sram_memset(SRAM_BSX_DL_MBOX_ADDR, 4, 0x00);
    sram_memset(SRAM_BSX_DL_STATUS_ADDR, BSX_DL_STATUS_BYTES, 0x00);
    /* the radio's block: a Town request (RH_REQ) left from an earlier Town must not open a session in
       this one before its host asks (radio.h, THE TOWN) */
    sram_memset(SRAM_RADIO_ADDR, RADIO_BLK_SIZE, 0x00);
    /* sync the pack erase seq to the FPGA's current value so a stale seq doesn't trigger a
       spurious erase of the freshly-loaded pack on the first in-game poll. */
    bs_pack_erase_seq = (fpga_status() >> 11) & 0x3;
    printf("Type: %02x\n", romprops.header.destcode);
    set_bsx_regs(BSX_MMC_BOOT_SET, BSX_MMC_BOOT_RESET);
    if(!romprops.bsx_baseunit) {
      /* .bs game header sanitize (limited-play / date-gate): the BIOS re-walks the block
         header on boot.  Written to BOTH the 0x0 ROM staging AND the writable pack copy,
         since every pack view is served from the latter.  NOT done for a base unit: there
         the pack holds a real Memory Pack directory, not a game header. */
      uint16_t rombase;
      if(romprops.header.ramsize & 1) {
        rombase = romprops.load_address + 0xff00;
// set_bsx_regs(0x36, 0xc9);
      } else {
        rombase = romprops.load_address + 0x7f00;
// set_bsx_regs(0x34, 0xcb);
      }
      sram_writebyte(0x33, rombase+0xda);
      sram_writebyte(0x00, rombase+0xd4);
      sram_writebyte(0x00, rombase+0xd5);
      uint32_t packfix = SRAM_BSX_BASE_PACK_ADDR + (uint32_t)(rombase - romprops.load_address);
      sram_writebyte(0x33, packfix+0xda);
      sram_writebyte(0x00, packfix+0xd4);
      sram_writebyte(0x00, packfix+0xd5);
    }
    if(CFG.bsx_use_usertime) {
      set_fpga_time(srtctime2bcdtime(CFG.bsx_time));
    } else {
      set_fpga_time(get_bcdtime());
    }
  }
  if(romprops.has_sufami) {

    DBG_SUFAMI printf("Sufami Turbo. Loading BIOS %s...\n", STBIOS_FW);
    load_sram_offload((uint8_t*)STBIOS_FW, SUFAMI_SLOTA_BIOS_ADDR, LOADRAM_AUTOSKIP_HEADER);
    if(file_res) snes_menu_errmsg(MENU_ERR_SUPPLFILE, (void*)STBIOS_FW);
    sufami_stage_slotb_rom();
  }
  if(romprops.has_dspx) {
    printf("DSPx game. Loading firmware image %s...\n", romprops.dsp_fw);
    load_dspx(romprops.dsp_fw, romprops.fpga_features);
    /* fallback to DSP1B firmware if DSP1.bin is not present */
    if(file_res && romprops.dsp_fw == DSPFW_DSP1) {
      load_dspx(DSPFW_DSP1B, romprops.fpga_features);
    }
    if(file_res) {
      snes_menu_errmsg(MENU_ERR_SUPPLFILE, (void*)romprops.dsp_fw);
    }
  }
  if(romprops.has_st0018) {
    printf("ST018 game. Loading firmware image %s...\n", romprops.dsp_fw);
    if(!load_st018(romprops.dsp_fw)) {
      snes_menu_errmsg(MENU_ERR_SUPPLFILE, (void*)romprops.dsp_fw);
    }
  }
  /* Xeno Crisis: the soft CPU's image around the kernel ROM (xc.c) */
  if(romprops.has_xc && !xc_load_image()) {
    snes_menu_errmsg(MENU_ERR_SUPPLFILE, (void*)"xenocrisis_rp2040.bin");
  }
}


/* BS slot auto-detect: scan the staged ROM for the pack-probe vendor read
   (LDA $bb:FF00 then LDA $bb:FF02 within 24 bytes, bb>=$C0).  Returns the vendor bank
   ($C0/$C1 LoROM, $E0 HiROM) or 0.  SA-1 / normal carts have no such pattern.  SNES is
   in reset during load, so the raw PSRAM read is stable. */
static uint8_t rom_scan_bs_vendor(uint32_t size) {
  uint8_t w0=0, w1=0, w2=0, w3=0; /* sliding 4-byte window, w3 = newest */
  uint8_t pend=0; uint16_t cd=0;  /* pending AF 00 FF bb + countdown to its $FF02 */
  uint8_t found=0;
  set_mcu_addr(0);
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_READMEM | FPGA_MEM_AUTOINC);
  for(uint32_t i=0; i<size; i++) {
    FPGA_WAIT_RDY_INLINE();
    w0=w1; w1=w2; w2=w3; w3=FPGA_RX_BYTE();
    if(w0==0xAF && w2==0xFF && w3>=0xC0) {
      if(w1==0x00) { pend=w3; cd=24; }
      else if(w1==0x02 && cd && w3==pend) { found=w3; break; }
    }
    if(cd) cd--;
  }
  FPGA_DESELECT();
  return found;
}

/* BS Memory Pack slot: decide whether this game gets one, then load it and seed the
   pack autosave state.  Runs on every load so a pack from the previous game cannot
   stay mapped. */
void load_bs_pack_slot(const load_ctx_t *c) {
  uint8_t *filename = c->filename;
  uint8_t  flags    = c->flags;
  /* BS Memory Pack slot, auto-detected (no title list): needs a <rom>.mpk present.
     Two families:
       - base mapper (LoROM, or HiROM <=2MB; above that its own ROM reaches $E0+, where
         the HiROM pack maps): confirm with the pack-probe ROM scan (LDA $bb:FF00/$bb:FF02).
         The window follows the mapper (LoROM $C0-$DF / HiROM $E0-$EF).  FEAT_BSLOROM here
         for a >2MB LoROM cart with a pack; standalone (no pack) boot of Derby/SN is in smc.c.
       - SA-1 slotted (e.g. SD Gundam G Next): the game validates the pack on the S-CPU and
         reads it through SuperMMC block 4 (the SA-1 core redirects MMC block>=4 to the pack
         at PSRAM 0x900000).  It writes no flash registers, so there is no pack-probe
         signature to scan -- gate on has_sa1 + a present .mpk (an explicit user action). */
  uint8_t bs_slot = 0;
  if((flags & LOADROM_WITH_SRAM) && bs_pack_exists(filename)) {
    if(!romprops.fpga_conf
       && (romprops.mapper_id == 1
           || (romprops.mapper_id == 0 && romprops.romsize_bytes <= 0x200000))
       && rom_scan_bs_vendor(romprops.romsize_bytes)) {
      if(romprops.mapper_id == 1 && romprops.romsize_bytes > 0x200000) {
        romprops.fpga_features |= FEAT_BSLOROM;
      }
      bs_slot = 1;
    } else if(romprops.has_sa1) {
      bs_slot = 1;
    }
  }
  if(bs_slot && load_bs_pack(filename)) {
    printf("BS Memory Pack present\n");
    romprops.fpga_features |= FEAT_BSSLOT;
    /* seed the autosave baseline + reset scan state per game (globals, like
       saveram_offset) so an unchanged pack is not re-written */
    savetrack_seed(&bs_pack, calc_sram_crc_raw(BS_PACK_ADDR, BS_PACK_SIZE, 0));
    /* sync the erase seq to the FPGA's current value so a stale seq from a previous
       game doesn't trigger a spurious erase on the first poll */
    bs_pack_erase_seq = (fpga_status() >> 11) & 0x3;
    /* RTC is the Satellaview base-unit clock (base core only); the SA-1 core has no
       BS-X base regs, so don't poke the FPGA time there. */
    if(!romprops.has_sa1) {
      if(CFG.bsx_use_usertime) {
        set_fpga_time(srtctime2bcdtime(CFG.bsx_time));
      } else {
        set_fpga_time(get_bcdtime());
      }
    }
  }
}



/* BS-X base unit: stage its persistent Memory Pack (<sfc>.mpk) into the WRITABLE pack at
   SRAM_BSX_BASE_PACK_ADDR (address.v serves every mapper-3 pack view from there).  Absent
   -> a blank erased-flash (0xFF) pack the city formats on first use.  Own frame (256 B
   path buffer) to keep load_rom's stack small. */
__attribute__((noinline)) void load_bs_baseunit_pack(uint8_t* filename) {
  char mpk[256];
  if(append_save_basename(mpk, sizeof(mpk), filename, ".mpk") >= 0
     && file_exists((const char*)mpk)) {
    printf("loading Memory Pack %s\n", mpk);
    load_sram_offload((uint8_t*)mpk, SRAM_BSX_BASE_PACK_ADDR, 0);
  } else {
    printf("no Memory Pack: blank (0xFF)\n");
    sram_memset(SRAM_BSX_BASE_PACK_ADDR, SRAM_BSX_BASE_PACK_SIZE, 0xff);
  }
}

/* stage <rom>.mpk into PSRAM at BS_PACK_ADDR.  returns 1 if a pack loaded, 0 = empty
   slot (no file -> nothing mapped, game boots standalone).  .mpk not .bs (.bs is a
   bootable BS-X ROM type in the browser). */
uint8_t load_bs_pack(uint8_t* filename) {
  uint8_t bsfile[256];
  FILINFO fno;
  append_save_basename((char*)bsfile, sizeof(bsfile), filename, ".mpk");
  if(!file_exists((const char*)bsfile)) {
    printf("no pack (%s); empty slot\n", bsfile);
    return 0;
  }
  printf("BS pack file: %s\n", bsfile);
  load_sram(bsfile, BS_PACK_ADDR);
  /* clear only the tail past a short .mpk (a full 1MB one overwrites the window) */
  fno.lfname = NULL;
  if(f_stat((TCHAR*)bsfile, &fno) == FR_OK && fno.fsize < BS_PACK_SIZE) {
    sram_memset(BS_PACK_ADDR + fno.fsize, BS_PACK_SIZE - fno.fsize, 0x00);
  }
  file_res = 0;
  printf("pack loaded\n");
  return 1;
}

/* ST018 (fpga_st0018 core): stream st018.rom -- 128 KB ARM program ROM
   followed by 32 KB data ROM -- into the Bus 2 SRAM while the ARM is held in
   reset, then let the FPGA read the whole image back and compare checksums.
   The image is one byte per $e9 parameter byte; MCU_RDY (FPGA_WAIT_RDY)
   paces the SRAM writes and also covers the cache invalidation that $e8
   starts. One retry on a verify mismatch. Returns 1 when the image in the
   SRAM is verified. The ARM is released later by deassert_reset(). */
static uint8_t load_st018(const uint8_t *filename) {
  for(uint8_t attempt = 0; attempt < 2; attempt++) {
    UINT bytes_read;
    uint32_t total = 0, sum = 0, fsum = 0;
    uint8_t busy = 1;
    uint16_t polls = 0;

    file_open((uint8_t*)filename, FA_READ);
    if(file_res) {
      printf("Could not read %s: error %d\n", filename, file_res);
      return 0;
    }
    if(file_handle.fsize != ST0018_FW_SIZE) {
      printf("%s: %lu bytes, expected %lu -- not an ST018 image\n", filename,
             (unsigned long)file_handle.fsize, (unsigned long)ST0018_FW_SIZE);
      file_close();
      return 0;
    }

    fpga_dspx_reset(1);          /* hold the ARM (loader is gated on it) */
    fpga_reset_dspx_addr();      /* $e8: pointer = 0, invalidate ROM cache */

    FPGA_SELECT();
    FPGA_TX_BYTE(FPGA_CMD_DSPWRITEPGM);
    while((bytes_read = file_read()) != 0) {
      for(UINT i = 0; i < bytes_read; i++) {
        FPGA_TX_BYTE(file_buf[i]);
        FPGA_WAIT_RDY_INLINE();
        sum += file_buf[i];
      }
      total += bytes_read;
      if(total >= ST0018_FW_SIZE) break;
    }
    FPGA_DESELECT();
    file_close();
    if(total != ST0018_FW_SIZE) {
      printf("%s: short read (%lu bytes)\n", filename, (unsigned long)total);
      return 0;
    }

    fpga_st018_vsum_start();
    delay_ms(2);
    while(busy && polls++ < 100) {
      delay_ms(1);
      busy = fpga_st018_vsum_read(&fsum);
    }
    if(!busy && fsum == sum) {
      printf("ST018 firmware loaded and verified (sum %08lx)\n", (unsigned long)sum);
      return 1;
    }
    printf("ST018 firmware verify FAILED (attempt %d): FPGA %08lx, file %08lx%s\n",
           attempt + 1, (unsigned long)fsum, (unsigned long)sum, busy ? ", sweep timed out" : "");
  }
  return 0;
}

void load_dspx(const uint8_t *filename, uint16_t coretype) {
  /* coretype is uint16_t, NOT uint8_t: fpga_features is 16 bits and
     FEAT_ST0011 is bit 14. Narrowing it here silently passed 0 and hit the
     "unknown core" path, loading no firmware at all. FEAT_ST0010 (bit 1)
     and FEAT_DSPX (bit 0) fit in 8 bits, which is why this went unnoticed. */
  UINT bytes_read;
  uint16_t word_cnt;
  uint8_t wordsize_cnt = 0;
  uint16_t sector_remaining = 0;
  uint16_t sector_cnt = 0;
  uint16_t pgmsize = 0;
  uint16_t datsize = 0;
  uint32_t pgmdata = 0;
  uint16_t datdata = 0;

  if(romprops.has_st0011) {
    /* ST011: uPD96050 geometry -- 16384 words of 24-bit program (48KB)
       and 2048 words of 16-bit data ROM (4KB). Keyed on has_st0011
       rather than a featurebit because ST010 and ST011 share
       FEAT_ST0010; they are told apart by core, not by bit. */
    datsize = 2048;
    pgmsize = 16384;
  } else if (coretype & FEAT_ST0010) {
    datsize = 1536;
    pgmsize = 2048;
  } else if (coretype & FEAT_DSPX) {
    datsize = 1024;
    pgmsize = 2048;
  } else {
    printf("load_dspx: unknown core (%02x)!\n", coretype);
  }

  file_open((uint8_t*)filename, FA_READ);
  if(file_res) {
    printf("Could not read %s: error %d\n", filename, file_res);
    return;
  }

  fpga_reset_dspx_addr();

  for(word_cnt = 0; word_cnt < pgmsize;) {
    if(!sector_remaining) {
      bytes_read = file_read();
      if(!bytes_read) break;   /* truncated firmware: stop before sector_remaining underflows to 0xffff */
      sector_remaining = bytes_read;
      sector_cnt = 0;
    }
    pgmdata = (pgmdata << 8) | file_buf[sector_cnt];
    sector_cnt++;
    wordsize_cnt++;
    sector_remaining--;
    if(wordsize_cnt == 3){
      wordsize_cnt = 0;
      word_cnt++;
      fpga_write_dspx_pgm(pgmdata);
    }
  }

  wordsize_cnt = 0;
  if(coretype & FEAT_ST0010) {
    file_seek(0xc000);
    sector_remaining = 0;
  }

  for(word_cnt = 0; word_cnt < datsize;) {
    if(!sector_remaining) {
      bytes_read = file_read();
      if(!bytes_read) break;   /* truncated firmware: stop before sector_remaining underflows to 0xffff */
      sector_remaining = bytes_read;
      sector_cnt = 0;
    }
    datdata = (datdata << 8) | file_buf[sector_cnt];
    sector_cnt++;
    wordsize_cnt++;
    sector_remaining--;
    if(wordsize_cnt == 2){
      wordsize_cnt = 0;
      word_cnt++;
      fpga_write_dspx_dat(datdata);
    }
  }

  fpga_reset_dspx_addr();

  file_close();

}
