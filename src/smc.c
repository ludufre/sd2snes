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

#include "fileops.h"
#include "config.h"
#include "uart.h"
#include "smc.h"
#include "string.h"
#include "fpga_spi.h"
#include "snes.h"
#include "fpga.h"
#include "cfg.h"
#include "memory.h"
#include "sufami.h"
#include "bootleg.h"

extern cfg_t CFG;
snes_romprops_t romprops;

/* fpga_dsp chip-feature word (CMD 0xEF): [3:0] uPD77C25 wait states, [12:8] CC'92
   round timer minutes, [14:13],[7:4] where its seconds counter starts (smcid.c
   cc_dspfeat), [15] DSP-1 also decoded at bank $4F (Hind Strike board). */
#define DSPFEAT_BANK4F (1 << 15)

const uint32_t hdr_addr[6] = {0xffb0, 0x101b0, 0x7fb0, 0x81b0, 0x40ffb0, 0x4101b0};

/* When smc_src_active is set, smc_id()/smc_headerscore() read the ROM header
   from SDRAM at smc_src_base (with smc_src_size standing in for the file size)
   instead of the open file, so the cartridge type can be re-derived from a PATCHED
   image.  In the default file mode (smc_src_active == 0) every access is
   byte-identical to the original code path.
   NOTE: a separate active flag is required because the SDRAM base is
   SRAM_ROM_ADDR == 0x000000, so `smc_src_base != 0` would wrongly fall back to
   file mode. */
uint8_t  smc_src_active = 0;
uint32_t smc_src_base = 0;
uint32_t smc_src_size = 0;
/* smc_src_valid: how many bytes from smc_src_base are actually materialized and
   safe to read for header scoring.  Equals smc_src_size for a full image, but is
   SMALLER for the BPS header probe (only the first ~64 KB are materialized while
   smc_src_size still carries the full logical target size for the fsize-based
   branches).  Header slots that do not fit within smc_src_valid are rejected. */
uint32_t smc_src_valid = 0;

/* Logical size of the currently opened ROM image.
   Normally this equals file_handle.fsize.
   SFROM overrides it with the embedded SNES ROM size. */
uint32_t smc_file_span = 0;

void smc_set_file_span(uint32_t rom_size) {
  smc_file_span = rom_size;
}

/* The part of the identification every caller shares, and the menu's own (smc_id itself
   is a card overlay, smcid.c): the menu load cannot depend on a file it is the one to
   report missing. */

/* What every identification starts from: romprops is a persistent global, so nothing of
   the previous image may survive (the prerequisite check reads romprops.error -- a stale
   MENU_ERR_NOIMPL would reject the next valid game). */
void smc_id_clear(snes_romprops_t* props) {
  props->load_address = 0;
  props->has_dspx = 0;
  props->has_st0010 = 0;
  props->has_st0011 = 0;
  props->has_st0018 = 0;
  props->has_msu1 = 0;
  props->has_spc7110 = 0;
  props->has_spc7110_rtc = 0;
  props->has_cx4 = 0;
  props->has_obc1 = 0;
  props->has_col20 = 0;
  props->has_gsu = 0;
  props->has_fx3 = 0;
  props->has_sa1 = 0;
  props->has_sdd1 = 0;
  props->has_combo = 0;
  props->has_sufami = 0;
  props->has_xc = 0;
  props->has_snesamp = 0;
  props->bsx_baseunit = 0;
  props->srambase = 0;
  props->sramsize_bytes = 0;
  props->fpga_features = 0;
  props->fpga_dspfeat = 0;
  props->fpga_conf = NULL;
  /* romprops is a persistent global: clear the error latch each id so a stale
     MENU_ERR_NOIMPL from a previous unsupported-chip ROM can't reject the next
     valid game (the prereq check in load_rom reads romprops.error). */
  props->error = MENU_ERR_OK;
  props->error_param = NULL;
}

/* What every identification ends with, once the header at hdr_addr[score_idx] is chosen
   and the cartridge type decided: the sizes, the region, the SaveRAM and the chip waits. */
void smc_id_tail(snes_romprops_t* props, uint8_t score_idx) {
  snes_header_t* header = &(props->header);
  if(header->romsize == 0 || header->romsize > 13) {
    props->romsize_bytes = 1024;
    header->romsize = 0;
    if(SMC_FSIZE() >= 1024) {
      while(props->romsize_bytes < SMC_FSIZE()-1) {
        header->romsize++;
        props->romsize_bytes <<= 1;
      }
    }
  }
  /* clamp shift counts from the (possibly corrupt) header: a raw byte >= 32
     would be undefined behavior and could yield a bogus ramsize/sram_memset len */
  if(header->ramsize > 13) header->ramsize = 0;
  if(header->expramsize > 13) header->expramsize = 0;
  props->ramsize_bytes = (uint32_t)1024 << header->ramsize;
  props->romsize_bytes = (uint32_t)1024 << header->romsize;
  props->expramsize_bytes = (uint32_t)1024 << header->expramsize;
/*dprintf("ramsize_bytes: %ld\n", props->ramsize_bytes); */
  if(props->ramsize_bytes < 2048) {
    props->ramsize_bytes = 0;
  }

  /*
   * Gamars Puzzle's header SRAM byte ($20) is not a Nintendo SRAM-size
   * value.  The executable code demonstrably requires at least $200
   * bytes at its special $31/$41:$6000 window.
   */
  if(props->mapper_id == 4 && !props->fpga_conf) {
    props->ramsize_bytes = 0x200;
  }

  props->region = (header->destcode <= 1 || header->destcode >= 13) ? 0 : 1;

  // adjust sram size for special cart types
  if (  (props->has_gsu && (header->carttype != 0x15 && header->carttype != 0x1a
                            && header->carttype != 0x18))
     || (props->has_sa1 && (header->carttype == 0x34)                            )
     ) {
    // no sram in ram
    props->sramsize_bytes = 0;
  }
  else {
    props->sramsize_bytes = props->ramsize_bytes;
  }

  if(header->carttype == 0x55) {
    props->fpga_features |= FEAT_SRTC;
  }

  /* ~12.5MHz for ST0010, 8MHz for DSPx */
  if(props->has_dspx) {
    if(props->has_st0010 || props->has_st0011) {
      /* uPD96050 family. Both want zero extra waitstates -- ST011's host
         protocol is DMA-paced with no handshake and the core is already
         slower than the real chip, so throttling it only loses bytes. */
      props->fpga_dspfeat = 0;
    } else {
      props->fpga_dspfeat = 4; /* 4 extra waitstates */
	   /* Hind Strike: its board wires the DSP-1 at bank $4F (DR $4F:8000-$BFFF,
         SR $4F:C000-$FFFF) instead of $30-$3F.  dsp_feat[15] makes fpga_dsp
         decode that window too (address.v).  Matched on the full 21-byte title
         plus map/type, which every known dump shares; the cracks (map $20,
         type $03, accesses moved to $3F) do not match and need no help. */
      if(!memcmp(header->name, "HINDSTRIKE           ", 21)
         && header->map == 0x30 && header->carttype == 0x05) {
        props->fpga_dspfeat |= DSPFEAT_BANK4F;
      }
    }
  }

  props->header_address = hdr_addr[score_idx] - props->offset;
}

/* The menu (and the first-boot tour) is our own HiROM image, header at $FFB0: it always
   identifies as that header -- a menu that identified otherwise could not boot -- so this is
   smc_id's answer for it without the header scoring (smc_id over one of these images takes
   none of its branches: no chip, no combo, no BS-X, no early return).  0 = not one of ours
   (an image of somebody else under the menu's name): the caller asks smc_id. */
int smc_id_menu(snes_romprops_t* props) {
  snes_header_t* header = &(props->header);
  smc_id_clear(props);
  if(file_readblock(header, hdr_addr[0], sizeof(snes_header_t)) < sizeof(snes_header_t)
     || file_res || header->map != 0x31 || memcmp(header->name, "SD2SNES ", 8)) return 0;
  props->offset = 0;
  props->mapper_id = 0;                 /* HiROM */
  smc_id_tail(props, 0);
  return 1;
}

/* Re-identify a (possibly patched) ROM image already streamed into SDRAM at
   sram_base (length rom_size).  Fills *props exactly as smc_id() would for
   that image, reading the header from SDRAM instead of the file. Used to
   detect when a patch changed the cartridge type / required FPGA core. */
void smc_id_sdram(snes_romprops_t* props, uint32_t sram_base, uint32_t rom_size) {
  smc_id_sdram_window(props, sram_base, rom_size, rom_size);
}
