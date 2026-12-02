/* sd2snes - SD card based universal cartridge for the SNES
   Copyright (C) 2009-2010 Maximilian Rehkopf <otakon@gmx.net>
   AVR firmware portion

   Inspired by and based on code from sd2iec, written by Ingo Korb et al.
   See sdcard.c|h, config.h.

   FAT file system access based on code by ChaN, Jim Brain, Ingo Korb,
   see ff.c|h.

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

   smc.c: SMC file related operations
*/

#include <ctype.h>

#include "fileops.h"
#include "config.h"
#include "uart.h"
#include "smc.h"
#include "sgb.h"
#include "string.h"
#include "fpga_spi.h"
#include "snes.h"
#include "fpga.h"
#include "cfg.h"
#include "memory.h"
#include "crc32.h"
#include "rtc.h"
#include "cheat.h"
#include "msu1.h"
#include "led.h"

extern cfg_t CFG;
sgb_romprops_t sgb_romprops;
char SGBFW[30];
char SGBSR[30];

void sgb_id(sgb_romprops_t* props, uint8_t *filename) {
  sgb_header_t* header = &(props->header);

  props->mapper_id = 0;
  props->ramsize_bytes = 0;
  props->romsize_bytes = 0;
  props->sgb_boot = NULL;
  props->fpga_conf = NULL;
  props->has_sgb = 0;
  props->has_rtc = 0;
  props->core_is_gbc = 0;
  props->srambase = 0;
  props->sramsize_bytes = 0;
  props->error = 0;
  props->error_param = NULL;

  /* check for GB ROM.  match case-insensitive <name>.gb*
     path_is_gb() (fileops.c) is THE definition, shared with path_asset() so that the core a game
     boots on and the directory its save lands in can never disagree. */
  if(!path_is_gb((const char*)filename)) return;

  printf("Loading SGB\n");
  props->has_sgb = 1;

  snprintf(SGBFW, sizeof(SGBFW), "/sd2snes/sgb%d_boot.bin", CFG.sgb_bios_version);
  snprintf(SGBSR, sizeof(SGBSR), "/sd2snes/sgb%d_snes.bin", CFG.sgb_bios_version);
  
  file_readblock(header, 0x100, sizeof(sgb_header_t));

  /* FPGA mapper
      0 = MBC0
      1 = MBC1      mapper_id[3] = MBC1M/Multicart
      2 = MBC2
      3 = MBC3      mapper_id[3] = RTC
      4 = HUC1      mapper_id[3] = HUC3
      5 = MBC5      mapper_id[3] = CAM
      6 = Unmapped
      7 = Unmapped      
  */
  switch (header->carttype) {
    // MBC0
    case 0x00: // case 0xFD:
      props->mapper_id |= 0x00;
      break;

    // MBC1
    case 0x01: case 0x02: case 0x03:
      props->mapper_id |= 0x01;
      break;

    // MBC2
    case 0x05: case 0x06:
      props->mapper_id |= 0x02;
      break;

    // MBC3
    case 0x0F: case 0x10:
      // RTC
      props->has_rtc = 1;
      props->mapper_id |= 0x08;
    case 0x11: case 0x12: case 0x13:
      props->mapper_id |= 0x03;
      break;

    // HUC
    case 0xFE:
      // HUC3
      props->mapper_id |= 0x08;
    case 0xFF:
      // HUC1
      props->mapper_id |= 0x04;
      break;

    // MBC5
    case 0xFC:
      // CAM
      props->mapper_id |= 0x08;
    case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E:
      props->mapper_id |= 0x05;
      break;

    default:
      // unsupported mapper.  default to MBC1 which is most widely used
      props->mapper_id |= 0x01;
      break;
  }
  
  /* CartRAM size in bytes */
  switch (header->ramsize) {
    case 0x00: props->ramsize_bytes = 0;        break;
    case 0x01: props->ramsize_bytes = 2*1024;   break;
    case 0x02: props->ramsize_bytes = 8*1024;   break;
    case 0x03: props->ramsize_bytes = 32*1024;  break;
    case 0x04: props->ramsize_bytes = 128*1024; break;
    /* MBC30 (Pokemon Crystal): 64 KB of cart RAM.  The FPGA mapper already banks
       it (verilog/sd2snes_sgb/sgb.v); without this case the header read 0 and the
       game lost every save past bank 3. */
    case 0x05: props->ramsize_bytes = 64*1024;  break;
    default:   props->ramsize_bytes = 0;        break;
  }
  if (props->mapper_id == 2) props->ramsize_bytes = 512;
  
  /* ROM size in bytes */
  switch (header->romsize) {
    case 0x52: case 0x53: case 0x54:
      props->romsize_bytes += (uint32_t)(32 * 1024) << ((header->romsize >> 4) & 0x0F);
      //break;
    case 0x00: case 0x01: case 0x02: case 0x03:
    case 0x04: case 0x05: case 0x06: case 0x07:
      props->romsize_bytes += (uint32_t)(32 * 1024) << ((header->romsize >> 0) & 0x0F);
      break;
    default:   props->romsize_bytes = 0; break;
  }
  
  /* Handle MBC1M. */
  if (props->mapper_id == 0x01) {
    uint32_t header_pos[] = {0x40100 /*, 0x80100*/};

    for (unsigned h = 0; h < sizeof(header_pos)/sizeof(uint32_t); h++) {
      if (props->romsize_bytes >= header_pos[h] + sizeof(sgb_header_t)) {
        sgb_header_t multi_header;
        uint32_t crc = 0;
      
        file_readblock(&multi_header, header_pos[h], sizeof(sgb_header_t));
        for (UINT i = 0; i < sizeof(multi_header.logo); i++) crc = crc32_update(crc, multi_header.logo[i]);

        if (  crc == 0xb491e782
           && (  multi_header.carttype == 0x01
              || multi_header.carttype == 0x02
              || multi_header.carttype == 0x03
              )
           ) {
          props->mapper_id |= 0x08;
          break;
        }        
      }
    }
  }
  
  /* SGB BOOT ROM filename */
  props->sgb_boot = (uint8_t *)SGBFW;
  
  /* saveram base address */
  props->srambase = 0;

  /* saveram size in bytes */
  props->sramsize_bytes = props->ramsize_bytes;

  /* features */
  props->fpga_sgbfeat = (
    (((uint16_t)CFG.sgb_volume_boost & 0x7) <<  0)
    | (((uint16_t)CFG.sgb_enh_override & 0x1) <<  8)
    | (((uint16_t)CFG.sgb_spr_increase & 0x1) <<  9)
    | (((!(uint16_t)CFG.sgb_clock_fix) & 0x1) << 10)
  );

  /* SGB debug print */
  if (props->has_sgb) {
    printf("SGB:  has_sgb=%1d  mapper=0x%02x  ramsize_bytes=%ld  romsize_bytes=%ld  srambase=0x%06lx  sramsize_bytes=%ld\n", props->has_sgb,
      props->mapper_id,
      props->ramsize_bytes,
      props->romsize_bytes,
      props->srambase,
      props->sramsize_bytes);
    printf("SGB:  carttype=0x%02x  romsize=0x%02x  ramsize=0x%02x\n", props->header.carttype,
      props->header.romsize,
      props->header.ramsize);
  }

}

uint8_t sgb_update_file(uint8_t **filename_ref) {
  if (sgb_romprops.has_sgb) {
    file_close();

    *filename_ref = (uint8_t *)SGBSR;
    uint8_t *filename = *filename_ref;
    file_open(filename, FA_READ);
    if(file_res) {
      uart_putc('?');
      uart_putc(0x30+file_res);
      sgb_romprops.has_sgb = 0;
      return 0;
    }
  }
  
  return 1;
}

uint8_t sgb_update_romprops(snes_romprops_t *romprops, uint8_t *filename) {
  if (sgb_romprops.has_sgb) {
    /* confirm properties of the SNES image */
    if (  !(romprops->mapper_id == 1)                                      // LOROM
       || !(0 < romprops->header.romsize && romprops->header.romsize < 10) // 512KB
       || !(file_handle.fsize <= (512 * 1024))
       || !(romprops->sramsize_bytes == 0)                                 // no SaveRAM
       ) {
      sgb_romprops.has_sgb = 0;
      printf("SGB SNES image does meet requirements: mapper=0x%02x, romsize=0x%02x, filesize=%ld, sramsize_bytes=%ld.\n", romprops->mapper_id,
        romprops->header.romsize,
        file_handle.fsize,
        romprops->sramsize_bytes);
      return 0;
    }
    
    /* Same LoROM slot for both cores; only which bitstream boots it differs.
       core_is_gbc is set by gbc_id(). */
    romprops->fpga_conf = sgb_romprops.core_is_gbc ? FPGA_GBC : FPGA_SGB;
    romprops->load_address = 0x880000;

#ifdef CONFIG_MK2
    // FIXME: temporary workaround for MSU
    // (the GBC core has no MSU-1: it keeps its own bitstream)
    if (!sgb_romprops.core_is_gbc && msu1_check(filename)) {
      // msu1_check has several side effects.  assume they can be safely ignored for this workaround
      extern FIL msudata;      
      f_close(&msudata);
      romprops->fpga_conf = ((const uint8_t*)"/sd2snes/fpga_sgb_msu." FPGA_CONF_EXT);
    }
#endif
  }
  
  return 1;
}

/* The Game Boy ROM file's bytes, at PSRAM 0 (netblk.c: the CRC32 a host asks for is its). */
uint32_t sgb_gb_filesize;

void sgb_load_sram(uint8_t *sgb_filename) {
  if (sgb_romprops.has_sgb) {
    /* load images */
    printf("attempting to load SGB boot ROM %s...\n", (uint8_t*) SGBFW);
    load_sram_offload((uint8_t*) SGBFW, 0x800000, 0);
    printf("attempting to load GB ROM %s...\n", sgb_filename);
    sgb_gb_filesize = load_sram_offload(sgb_filename, 0x0, 0);
  }
}

/* GbRotateButtons on the SGB core.  The SNES BIOS (sgbN_snes.bin) turns each SNES pad
   into its ICD2 joypad byte in one routine, the same 78 bytes in all four BIOS dumps
   sgb_bios_state() accepts (image offset 0x3cde; 0x3ce1 in v1.0).  That routine already
   knows the rotated layout: the SGB's own controller set-up screen sets a WRAM flag, and
   with it set SNES B is shifted one bit further, onto the GB's A, while Y is the GB's B
   in both layouts.  Rotating is therefore taking that test out -- the 5 bytes of
   "is the flag set?" (load + branch) become NOPs, the shift always runs, and nothing
   else in the BIOS changes.  The routine is identified by CRC32 before the write, so a
   BIOS that is not one of the known dumps is never touched. */
#define SGB_PADXLATE_LEN    0x4e
#define SGB_PADXLATE_CRC    0x9402e61eUL
#define SGB_PADXLATE_TEST   0x11       /* offset of the 5-byte flag test */
#define SGB_PADXLATE_TESTN  5
static const uint16_t sgb_padxlate_off[] = { 0x3cde, 0x3ce1 };

void sgb_stage_config(uint32_t image_addr) {
  if (!sgb_romprops.has_sgb || sgb_romprops.core_is_gbc || !CFG.gb_rotate_buttons) return;

  uint8_t code[SGB_PADXLATE_LEN];
  for (uint8_t i = 0; i < sizeof(sgb_padxlate_off) / sizeof(sgb_padxlate_off[0]); i++) {
    uint32_t addr = image_addr + sgb_padxlate_off[i];
    sram_readblock(code, addr, sizeof(code));
    uint32_t crc = crc32_init();
    for (uint8_t j = 0; j < sizeof(code); j++) crc = crc32_update(crc, code[j]);
    if (crc32_finalize(crc) == SGB_PADXLATE_CRC) {
      sram_memset(addr + SGB_PADXLATE_TEST, SGB_PADXLATE_TESTN, 0xea);  /* nop */
      printf("SGB:  buttons rotated (BIOS +0x%04x)\n", sgb_padxlate_off[i]);
      return;
    }
  }
  printf("SGB:  unknown BIOS pad routine, buttons not rotated\n");
}

void sgb_cheat_program(void) {
  if (sgb_romprops.has_sgb) {
    /* The GBC core has none of this plumbing in v0: no 64 KB CTX (the CGB state does
       not fit it), no $010F11 snoop, no ingame hook.  Arming the hooks there would
       park the SNES on a vector that never comes back, so gate the whole block --
       cheat_wram_present(0) stays, it is the same statement for both cores. */
    uint8_t hooks_ok = !sgb_romprops.core_is_gbc;

    /* update cheats based on SGB file and configuration state */
    if (hooks_ok && CFG.sgb_enable_ingame_hook) cheat_nmi_enable(1);
    if (hooks_ok && CFG.sgb_enable_ingame_hook) cheat_irq_enable(1);
    
    /* save states (repurpose cheats) enabled via config; RetroAchievements hardcore forbids them
       (ra_snap_reset decided it before cheat_program, which got here) */
    uint8_t state_ok = hooks_ok && CFG.sgb_enable_state && sgb_romprops.ramsize_bytes <= 64 * 1024;
#ifdef CONFIG_RA_SNAP
    if (ra_hardcore) state_ok = 0;
#endif
    cheat_enable(state_ok);
    
    /* wram never present */
    cheat_wram_present(0);
  }
}

/* CRC32 of the whole file at `path`.  Returns 0 when the file cannot be OPENED
   (nothing written to *crc_out), 1 when every byte was read, and 2 when a read error
   stopped the walk part way: *crc_out is then the CRC of what came before, which
   gbc_bios_state sees as a mismatch and sgb_bios_state as a read to do again.  The
   file is left closed either way.  Factored out of sgb_bios_state (which ran this
   loop twice) and shared with gbc_bios_state (gbc.c), so three checks cost one copy
   of the loop. */
uint8_t file_crc32(const uint8_t *path, uint32_t *crc_out) {
  uint32_t crc = crc32_init();
  UINT bytes_read = 0;
  uint8_t ret = 1;

  file_open((uint8_t*) path, FA_READ);
  if (file_res) {
    file_close();
    return 0;
  }
  /* the walk ends on a read of 0 bytes: the end of the file, or a failed read (which
     returns 0 bytes too), told apart by file_res before the close overwrites it */
  while ((bytes_read = file_read()) && !file_res) {
    for (UINT i = 0; i < bytes_read; i++) crc = crc32_update(crc, file_buf[i]);
  }
  if (file_res) ret = 2;
  file_close();
  *crc_out = crc32_finalize(crc);
  return ret;
}

void sgb_gtc_load(uint8_t* filename) {
  if (sgb_romprops.has_sgb && sgb_romprops.has_rtc) {
    struct tm time;
    struct gtm gtime_cur;
    struct gtm gtime_ts;
  
    char gtcfile[256];
    /* .gtc is NOT patch-aware (unlike .srm/.state) -- keep it keyed off the ROM by calling
       path_asset directly rather than memory.c's patch-aware namer. READ path: no create. */
    path_asset(gtcfile, sizeof(gtcfile), SAVE_BASEDIR, (const char*)filename, ".gtc");
    file_open((uint8_t *)gtcfile, FA_READ);
  
    /* get current time in gtime format */
    read_rtc(&time);
    time2gtime(&gtime_cur, &time);

    printf("SGB load curr time: year=%hd, mon=%hhd, days=%hhd, hour=%hhd, min=%hhd, sec=%hhd\n", time.tm_year,
      time.tm_mon,
      time.tm_mday,
      time.tm_hour,
      time.tm_min,
      time.tm_sec);
    printf("SGB load curr gtime RTC: days=%ld, hour=%hhd, min=%hhd, sec=%hhd\n", gtime_cur.gtm_days,
      gtime_cur.gtm_hour,
      gtime_cur.gtm_min,
      gtime_cur.gtm_sec);
  
    if(file_res) {
      /* create GTC file if it doesn't exist.  load the delta of the current time and the contents of the file into the GB RTC */
      file_open((uint8_t *)gtcfile, FA_CREATE_ALWAYS | FA_WRITE);
      if(file_res) {
        uart_putc(0x30+file_res);
        return;
      }
  
      gtime_ts = gtime_cur;
      writeled(1);
      file_writeblock(&gtime_ts, 0, sizeof(gtime_ts));
      writeled(0);
    }
    else {
      file_readblock(&gtime_ts, 0, sizeof(gtime_ts));
    }

    /* if the menu time was rolled back to before the current TS then give up and set them equal.
       The GB RTC can't represent time in the past older than the TS. */
    if (get_deltagtime(&gtime_cur, &gtime_ts)) {
      printf("SGB load GB RTC underflow\n");
      file_writeblock(&gtime_cur, 0, sizeof(gtime_cur));
      memset(&gtime_cur, 0, sizeof(gtime_cur));
    }
    
    uint64_t ftime = 0;
    ftime |= (uint64_t)(gtime_cur.gtm_sec               ) <<  0; // sec
    ftime |= (uint64_t)(gtime_cur.gtm_min               ) <<  8; // min
    ftime |= (uint64_t)(gtime_cur.gtm_hour              ) << 16; // hour
    ftime |= (uint64_t)(gtime_cur.gtm_days % 512        ) << 24; // days
    ftime |= (uint64_t)(gtime_cur.gtm_days / 512 ? 1 : 0) << 39; // overflow
    set_fpga_time(ftime);

    unsigned ftimel = (ftime >>  0) & 0xFFFFFFFF;
    unsigned ftimeh = (ftime >> 32) & 0xFFFFFFFF;
    printf("SGB load GB RTC: days=%ld, hour=%hhd, min=%hhd, sec=%hhd, ftime=0x%08x%08x\n", gtime_cur.gtm_days,
      gtime_cur.gtm_hour,
      gtime_cur.gtm_min,
      gtime_cur.gtm_sec,
      ftimeh, ftimel);

    file_close();
  }
}

void sgb_gtc_save(uint8_t* filename) {
  if (sgb_romprops.has_sgb && sgb_romprops.has_rtc) {
    struct tm time;
    struct gtm gtime_cur;
    struct gtm gtime_ts;
    struct gtm gtime_gtc;

    /* read GTC */
    uint64_t ftime = get_fpga_time();
    
    /* read RTC */
    read_rtc(&time);
    time2gtime(&gtime_cur, &time);
    gtime_gtc.gtm_sec  = (ftime >> 0)  & 0x3F;
    gtime_gtc.gtm_min  = (ftime >> 8)  & 0x3F;
    gtime_gtc.gtm_hour = (ftime >> 16) & 0x1F;
    gtime_gtc.gtm_days = (ftime >> 24) & 0x1FF;
    
    /* if it has been written and is not halted then compute a new delta */
    if (((ftime >> 55) & 0x1) && !((ftime >> 38) & 0x1)) {      
      /* update the timestamp file.  gtime_ts = (gtime_cur - gtime_gtc) */
      char gtcfile[256];
      if(path_asset(gtcfile, sizeof(gtcfile), SAVE_BASEDIR, (const char*)filename, ".gtc") < 0) return;
      path_asset_mkdir(gtcfile);              /* create only AFTER the name exists */
      file_open((uint8_t *)gtcfile, FA_WRITE);
      if (file_res) {
        uart_putc(0x30+file_res);
        return;
      }
      
      if (get_deltagtime(&gtime_cur, &gtime_gtc)) {
        printf("SGB save GB RTC underflow.  This should never happen.\n");
      }
      file_writeblock(&gtime_cur, 0, sizeof(gtime_ts));

      unsigned ftimel = (ftime >>  0) & 0xFFFFFFFF;
      unsigned ftimeh = (ftime >> 32) & 0xFFFFFFFF;
      printf("SGB save GB RTC: days=%ld, hour=%hhd, min=%hhd, sec=%hhd, ftime=0x%08x%08x\n", gtime_cur.gtm_days,
        gtime_cur.gtm_hour,
        gtime_cur.gtm_min,
        gtime_cur.gtm_sec,
        ftimeh, ftimel); 

      file_close();
    }
  }
}