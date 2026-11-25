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
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA 02111-1307 USA

memory.c: RAM operations
*/


#include "config.h"
#include "wdiag.h"
#include "uart.h"
#include "fpga.h"
#include "cfg.h"
#include "cic.h"
#include "crc.h"
#include "crc32.h"
#include "netblk.h"
#include "linkplay.h"  /* lp_stageable: the Link Play save staged */
#include "psram_io.h"  /* psram_stream: ... and read, bounded */
#include "bootleg.h"
#include "ff.h"
#include "fileops.h"
#include "spi.h"
#include "fpga_spi.h"
#include "led.h"
#include "smc.h"
#include "memory.h"
#include "zx0.h"
#include "snes.h"
#include "timer.h"
#include "rle.h"
#include "diskio.h"
#include "bootzx0.h"    /* generated: snesboot.h re-packed as ZX0 (Makefile); on the Mk.II
                           only the size and CRC of the card file /sd2snes/bootscr.img */
#include "msu1.h"
#include "radio.h"
#include "sufami.h"
#include "cli.h"
#include "cheat.h"
#include "igmenu.h"
#include "trainer.h"
#include "manual.h"
#include "rtc.h"
#include "savestate.h"
#include "sgb.h"
#include "gbc.h"
#include "fileman.h"
#include "gameopt.h"
#include "module.h"
#include "nes.h"
#include "nesave.h"
#include "sms.h"
#include "atari.h"
#include "patch.h"
#include "patch_copier.h"
#include "xc.h"

#include <string.h>
#include "util.h"
#include "dirindex.h"
#include "ovl.h"
#include "savetrack.h"
char* hex = "0123456789ABCDEF";

uint8_t current_ips_srm_source[256];
/* Flags byte (PATCH_FLAG_*) of the patch current_ips_srm_source names, kept in
   MCU RAM for the same reason as the path: a recore reload wipes SDRAM and both
   have to be re-staged before patch_apply reads them back. */
uint8_t current_ips_flags = 0;

/* CMD_EXPORT_PATCHED_ROM: hold the SNES in reset when load_rom() finishes, and
   the exact (un-rounded) byte length of the patched image to write out. */
uint8_t  rom_export_active = 0;
uint32_t patch_export_size = 0;
/* Did the patch this load requested actually apply?  load_rom deliberately boots on
   anyway (a half-patched image is better than no game), but the export must NOT write
   a file named "<ROM> (<patch>).sfc" that is not, in fact, patched. */
uint8_t  patch_last_ok = 0;


/* State for re-deriving the FPGA core from a PATCHED image.
   When a patch changes the cartridge type, load_rom() recurses once with
   ips_recore_active set and ips_recore_props holding the cartridge fields
   detected from the patched SDRAM image. */
static uint8_t ips_recore_active = 0;
static snes_romprops_t ips_recore_props;

/* Copier-swap recore: PSRAM survives an fpga_pgm reconfig, so a chip-converting BPS is
   patched under the base core (which has the copier) and the surviving image is booted
   after the reconfig -- skipping the pass-2 re-stream/re-patch.  Verified at runtime by
   a fingerprint (falls back to re-stream+re-patch on mismatch).  Set to 0 to revert to
   the old single-pass re-stream path. */
#define RECORE_PSRAM_KEEP 1
static uint8_t  ips_recore_skip_restream = 0;
static uint32_t ips_recore_romsize = 0;      /* patched size, for the pass-2 ROM mask */
static uint32_t ips_recore_fingerprint = 0;  /* pass-1 hash, re-checked in pass 2 */
static uint8_t  ips_recore_saved_idx = 0;    /* patch index, to re-arm on a fallback */

#if RECORE_PSRAM_KEEP
/* Hash a few 256B windows of the patched ROM; a reconfig that does not preserve PSRAM
   changes it.  sram_readblock works with the SNES in reset (calc_sram_crc does not). */
static uint32_t recore_rom_fingerprint(uint32_t rom_base, uint32_t rom_size) {
  uint8_t buf[256];
  uint32_t fp = 0x811c9dc5u ^ rom_size;
  uint32_t spots[3] = { rom_base, rom_base + 0x7FC0,
                        rom_base + (rom_size > 0x200 ? rom_size - 0x200 : 0) };
  for(uint8_t s = 0; s < 3; s++) {
    sram_readblock(buf, spots[s], 256);
    for(uint16_t i = 0; i < 256; i++) fp = (fp * 33u) + buf[i];
  }
  return fp;
}
#endif

extern snes_romprops_t romprops;
extern uint32_t saveram_crc_old, saveram_crc, saveram_offset;
extern savetrack_t bs_pack;
extern uint8_t bs_pack_erase_seq;
static uint8_t rom_scan_bs_vendor(uint32_t size); /* BS slot auto-detect (defined below) */
static uint8_t bs_pack_exists(uint8_t *filename);
extern sgb_romprops_t sgb_romprops;
extern nes_romprops_t nes_romprops;
extern uint32_t saveram_crc_old;
extern uint8_t sram_crc_valid;
extern uint8_t sram_crc_init;
extern uint32_t sram_crc_romsize;
extern cfg_t CFG;
extern snes_status_t STS;

void sram_hexdump(uint32_t addr, uint32_t len) {
  static uint8_t buf[16];
  uint32_t ptr;
  for(ptr=0; ptr < len; ptr += 16) {
    sram_readblock((void*)buf, ptr+addr, 16);
    uart_trace(buf-ptr-addr, ptr+addr, 16);
  }
}

void sram_writebyte(uint8_t val, uint32_t addr) {
  set_mcu_addr(addr);
  FPGA_SELECT();
  FPGA_TX_BYTE(0x98); /* WRITE */
  FPGA_TX_BYTE(val);
  FPGA_WAIT_RDY();
  FPGA_DESELECT();
}

uint8_t sram_readbyte(uint32_t addr) {
  set_mcu_addr(addr);
  FPGA_SELECT();
  FPGA_TX_BYTE(0x88); /* READ */
  FPGA_WAIT_RDY();
  uint8_t val = FPGA_RX_BYTE();
  FPGA_DESELECT();
  return val;
}

void sram_writeshort(uint16_t val, uint32_t addr) {
  set_mcu_addr(addr);
  FPGA_SELECT();
  FPGA_TX_BYTE(0x98); /* WRITE */
  FPGA_TX_BYTE(val&0xff);
  FPGA_WAIT_RDY();
  FPGA_TX_BYTE((val>>8)&0xff);
  FPGA_WAIT_RDY();
  FPGA_DESELECT();
}

void sram_writelong(uint32_t val, uint32_t addr) {
  set_mcu_addr(addr);
  FPGA_SELECT();
  FPGA_TX_BYTE(0x98); /* WRITE */
  FPGA_TX_BYTE(val&0xff);
  FPGA_WAIT_RDY();
  FPGA_TX_BYTE((val>>8)&0xff);
  FPGA_WAIT_RDY();
  FPGA_TX_BYTE((val>>16)&0xff);
  FPGA_WAIT_RDY();
  FPGA_TX_BYTE((val>>24)&0xff);
  FPGA_WAIT_RDY();
  FPGA_DESELECT();
}

uint16_t sram_readshort(uint32_t addr) {
  set_mcu_addr(addr);
  FPGA_SELECT();
  FPGA_TX_BYTE(0x88);
  FPGA_WAIT_RDY();
  uint32_t val = FPGA_RX_BYTE();
  FPGA_WAIT_RDY();
  val |= ((uint32_t)FPGA_RX_BYTE()<<8);
  FPGA_DESELECT();
  return val;
}

uint32_t sram_readlong(uint32_t addr) {
  set_mcu_addr(addr);
  FPGA_SELECT();
  FPGA_TX_BYTE(0x88);
  FPGA_WAIT_RDY();
  uint32_t val = FPGA_RX_BYTE();
  FPGA_WAIT_RDY();
  val |= ((uint32_t)FPGA_RX_BYTE()<<8);
  FPGA_WAIT_RDY();
  val |= ((uint32_t)FPGA_RX_BYTE()<<16);
  FPGA_WAIT_RDY();
  val |= ((uint32_t)FPGA_RX_BYTE()<<24);
  FPGA_DESELECT();
  return val;
}

void sram_readlongblock(uint32_t* buf, uint32_t addr, uint16_t count) {
  set_mcu_addr(addr);
  FPGA_SELECT();
  FPGA_TX_BYTE(0x88);
  uint16_t i=0;
  while(i<count) {
    FPGA_WAIT_RDY_INLINE();
    uint32_t val = (uint32_t)FPGA_RX_BYTE()<<24;
    FPGA_WAIT_RDY_INLINE();
    val |= ((uint32_t)FPGA_RX_BYTE()<<16);
    FPGA_WAIT_RDY_INLINE();
    val |= ((uint32_t)FPGA_RX_BYTE()<<8);
    FPGA_WAIT_RDY_INLINE();
    val |= FPGA_RX_BYTE();
    buf[i++] = val;
  }
  FPGA_DESELECT();
}

uint16_t sram_readblock(void* buf, uint32_t addr, uint16_t size) {
  uint16_t count=size;
  uint8_t* tgt = buf;
  set_mcu_addr(addr);
  FPGA_SELECT();
  FPGA_TX_BYTE(0x88);   /* READ */
  while(count--) {
    FPGA_WAIT_RDY_INLINE();
    *(tgt++) = FPGA_RX_BYTE();
  }
  FPGA_DESELECT();
  return size;
}

uint16_t sram_readstrn(void* buf, uint32_t addr, uint16_t size) {
  uint16_t elemcount = 0;
  uint16_t count = size;
  uint8_t* tgt = buf;
  set_mcu_addr(addr);
  FPGA_SELECT();
  FPGA_TX_BYTE(0x88);   /* READ */
  while(count--) {
    FPGA_WAIT_RDY_INLINE();
    if(!(*(tgt++) = FPGA_RX_BYTE())) break;
    elemcount++;
  }
  tgt--;
  if(*tgt) *tgt = 0;
  FPGA_DESELECT();
  return elemcount;
}

uint16_t sram_writestrn(void* buf, uint32_t addr, uint16_t size) {
  uint16_t elemcount = 0;
  uint16_t count = size;
  uint8_t *src = buf;
  set_mcu_addr(addr);
  FPGA_SELECT();
  FPGA_TX_BYTE(0x98);   /* WRITE */
  if(*src) {
    while(count > 1) {
      FPGA_TX_BYTE(*src++);
      FPGA_WAIT_RDY_INLINE();
      elemcount++;
      count--;
      if(!(*src)) break;
    }
  }
  FPGA_TX_BYTE(0);
  FPGA_WAIT_RDY();
  FPGA_DESELECT();
  return elemcount;
}

uint16_t sram_writeblock(void* buf, uint32_t addr, uint16_t size) {
  uint16_t count = size;
  uint8_t* src = buf;
  set_mcu_addr(addr);
  FPGA_SELECT();
  FPGA_TX_BYTE(0x98);   /* WRITE */
  while(count--) {
    FPGA_TX_BYTE(*src++);
    FPGA_WAIT_RDY_INLINE();
  }
  FPGA_DESELECT();
  return size;
}

char current_filename[258];

/* Does a file exist on the SD card? (lfname=NULL like main.c:stage_patch_from_entry) */
static int file_exists(const char *path) {
  FILINFO fno;
  fno.lfname = NULL;
  return f_stat((TCHAR*)path, &fno) == FR_OK;
}

/* Abort a game load: push the message to the menu's error region ($FF1000 code,
   $FF1001 string) and NACK, so game_handshake_error shows it without a reset.
   A menu load (no LOADROM_WAIT_SNES) only clears the FS error. `name` must be a
   basename -- the popup is two lines. Always returns 0.  Also menucmd_launch_rom's, for a
   list launch refused before load_rom. */
uint32_t load_abort_missing(uint8_t flags, int err, const char *name) {
  printf("load aborted: err=%d missing=%s\n", err, name ? name : "");
  if(flags & LOADROM_WAIT_SNES) {
    snes_menu_errmsg(err, (void*)(name ? name : ""));
    /* BEFORE the 0xaa: that byte is transient (the menu loop re-arms 0x55 right
       after), while this flag persists until the SNES clears it on the next load. */
    sram_writebyte(1, SRAM_LOAD_NACK_ADDR);
    snes_set_snes_cmd(0xaa);
  }
  file_res = FR_OK;
  return 0;
}

/* Per-load state shared by the phases below; a value only one phase touches stays a
   local there.  The three console filenames are NOT interchangeable: sgb/nes/a26 each
   capture the file the USER picked at a different point in the chain, before `filename`
   is reassigned to the SNES-side player -- saves, cheats and assets key off the original.
   Each phase mirrors the context fields it uses into locals and publishes at the end:
   the calls in between are opaque, so reading out of *c reloads after every one. */
typedef struct {
  uint8_t  *filename;       /* file being streamed; becomes the player/BIOS after a swap,
                               and is put back by load_setup_masks */
  uint8_t  *sgb_filename;
  uint8_t  *nes_filename;
  uint8_t  *a26_filename;
  DWORD     filesize;
  DWORD     sgb_filesize;
  uint32_t  file_offset;    /* combo slot for smc_id; cleared after an SMS/A26 swap */
  uint32_t  base_addr;
  uint8_t   flags;
  uint8_t   is_menu;
  uint8_t   is_sfrom;       /* the image is embedded in an SFROM container */
  uint16_t  fpga_features_preload;
  uint32_t  rammask;
} load_ctx_t;

/* Stream the ROM image off the card into PSRAM at base_addr + romprops.load_address
   (sd_offload DMA -- nothing can patch the bytes on the way through).

   ips_recore_skip_restream is the copier-swap recore: RECORE_PSRAM_KEEP leaves the
   ALREADY-PATCHED image in PSRAM across the fpga_pgm, so pass 2 must not overwrite it
   from the file.  The $77 and the set_mcu_addr stay OUTSIDE the skip: the SNES-side
   stub stream and the MCU write pointer are needed on every pass. */
uint8_t load_stream_res;   /* memory.h */

static void load_stream(const load_ctx_t *c) {
  uint8_t  *filename  = c->filename;
  uint32_t  base_addr = c->base_addr;
  uint8_t   flags     = c->flags;
  UINT bytes_read;
  UINT count=0;
  /* nesdbg: entre POST_PGM e PRE_STREAM ha' o $77 + o stream do STUB SNES-side
     pra 0x880000 (caminho comum, esperas de MCU_RDY unbounded) -- este marco
     desambigua um wedge nessa janela de um wedge no nes_load_prg. */
  nes_dbg_log("PRE_STUB");
  if(flags & LOADROM_WAIT_SNES) snes_set_snes_cmd(0x77);
  /* BS-X base-unit: the loaded file IS the BIOS -> stream it straight into the cart-ROM
     window at SRAM_BSX_BIOS_ADDR (where address.v maps $00-$3f/$80-$bf in BS-X mode), not
     the 0x0 ROM-staging area the .bs pack path uses. */
  if(romprops.mapper_id == 3 && romprops.bsx_baseunit) {
    base_addr = SRAM_BSX_BIOS_ADDR;
  }
  set_mcu_addr(base_addr + romprops.load_address);
  load_stream_res = 0;
  /* skip the stream on a survived recore reload (patched ROM is already in PSRAM) */
  if(!(ips_recore_active && ips_recore_skip_restream)) {
    file_open(filename, FA_READ);
    ff_sd_offload=1;
    sd_offload_tgt=0;
    f_lseek(&file_handle, c->file_offset + romprops.offset);
    uint32_t total_bytes_read = 0;
    for(;;) {
      ff_sd_offload=1;
      sd_offload_tgt=0;
      bytes_read = file_read();
      if (file_res || !bytes_read) break;
      if(!(count++ % 512)) {
        uart_putc('.');
      }
      total_bytes_read += bytes_read;
      // FIXME: can we do this in the general (non-combo) case?
      // FIXME: what does the condition below do that doubles romsize_bytes until it hits the file limit?  Do some games
      // misreport size?  Or is this for BSX?
      if((flags & LOADROM_WITH_COMBO) && (total_bytes_read >= romprops.romsize_bytes)) break;
    }
    /* a read error, or (a plain file) an end before the file's own */
    load_stream_res = file_res ? file_res
                    : (!(flags & LOADROM_WITH_COMBO) && f_tell(&file_handle) < f_size(&file_handle)) ? 0xff : 0;
    uart_putc('\n');
    file_close();
  }
}

/* Apply the patch this load requested to the image already staged in PSRAM, with the
   SNES held in reset.  Returns patch_ok: load_rom still boots a failed patch, but the
   export must not write a file claiming to be patched when it is not.

   The two bases below differ on purpose: the patcher writes at SRAM_ROM_ADDR +
   load_address, the recore fingerprint reads base_addr + load_address.  They agree for
   every real load; do not unify them. */
static uint8_t load_apply_patch(const load_ctx_t *c) {
  DWORD filesize = c->filesize;
  uint8_t patch_ok;
  /* On a recore reload, fpga_pgm() (load_reconfigure_fpga) wiped all of SDRAM, including the
     patch list that ips_find_patches() staged once before LOADROM.  The
     patch's full path survives in MCU RAM as current_ips_srm_source, so
     re-stage it into SDRAM at the same slot patch_apply() reads, otherwise
     the re-patch would open an empty path and silently leave the ROM
     unpatched.  The scan scratch behind patch_basename_at() is gone for good
     though, so drop the scan: a CMD_PATCH_META_SAVE arriving afterwards must
     not pair this ROM's flags with another ROM's basenames. */
  if(ips_recore_active && current_ips_srm_source[0]) {
    ips_scan_count = 0;
    sram_writeblock(current_ips_srm_source,
                    SRAM_IPS_TEXT_ADDR + IPS_PATH_BASE
                      + (uint32_t)(ips_pending_index - 1) * IPS_PATH_LEN,
                    (uint16_t)(strlen((char*)current_ips_srm_source) + 1));
    /* The header-mode override sits in the same wiped region; restage it too
       or the re-patch silently falls back to auto-detect. */
    sram_writebyte(current_ips_flags,
                   SRAM_IPS_LIST_ADDR + IPS_FLAGS_BASE
                     + (uint32_t)(ips_pending_index - 1));
  }

  /* The chip-converting-BPS recore decision is taken right after the stream (see the
     single-pass recore block in load_rom); the post-patch smc re-detect below is the
     safety net for a probe miss. */

  /* Dispatch to ips_apply or bps_apply based on the patch file extension.
     For IPS: pass the copier-header size so offset correction works when
     the IPS was authored for a headered ROM.  For combo ROMs
     romprops.offset carries a slot shift in the upper bits; mask those
     off to get just the header size (0 or 0x200).
     BPS encodes exact sizes so no header correction is needed there. */
  uint32_t ips_header_size = romprops.offset & 0xFFFFF;
  /* IPS-only auto-detection (folded into ips_apply's pass-1, so the IPS is
     scanned only once): an IPS authored for a headered ROM but applied to a
     headerless base (offset 0) lands 512 bytes too high.  ips_apply validates
     the SNES internal header of each hypothesis and shifts by 512 only when
     the headered image coheres and the literal one does not (conservative).
     romprops.header_address (0x7FB0 LoROM / 0xFFB0 HiROM) locates the header;
     BPS ignores it.  The user can pin the convention per patch on the patch
     screen; that override is staged in the patch's flags byte and read by
     ips_apply itself.  ips_header_adj_used reports which rule won ->
     breadcrumb $FF072E below (D0 literal / D1 auto / D2 forced headered /
     D3 forced headerless). */
  ips_header_adj_used = 0;
  /* Approach B: drive the FPGA copier from the MCU (the SNES is held in reset
     here) for a BPS when the currently-loaded core carries the copier (probe).
     IPS or a core without the copier fall through to the byte-by-byte apply.  A copier op failure returns 0 and is
     treated as a patch error (the probe makes a runtime failure unlikely). */
  uint32_t ips_end;
  uint8_t  copier_avail = patch_copier_available();
  if(copier_avail) {
    extern uint32_t patch_targetread_bytes;
    printf("BPS copier path (MCU-driven, SNES in reset)\n");
    tick_t t_copier = getticks();
    ips_end = patch_apply_copier(SRAM_IPS_LIST_ADDR, ips_pending_index,
                                 SRAM_ROM_ADDR + romprops.load_address,
                                 romprops.romsize_bytes, ips_header_size,
                                 romprops.header_address);
    uint32_t patch_ms = (uint32_t)(getticks() - t_copier) * 10u; /* 1 tick = 10ms */
    /* DEBUG ($FF0724 marker, $FF0721 op count): B1 = copier applied OK,
       B2 = copier failed mid-apply (timeout). */
    sram_writebyte(ips_end ? 0xB1 : 0xB2, 0xFF0724L);
    uint32_t n = patch_copier_count();
    sram_writebyte((uint8_t)(n),       0xFF0721L);
    sram_writebyte((uint8_t)(n >> 8),  0xFF0722L);
    sram_writebyte((uint8_t)(n >> 16), 0xFF0723L);
    /* DEBUG breakdown: $FF0728 = patch time ms (16b), $FF072A = TargetRead
       byte-by-byte volume (24b) -> copier-op overhead vs literal volume. */
    sram_writebyte((uint8_t)(patch_ms),       0xFF0728L);
    sram_writebyte((uint8_t)(patch_ms >> 8),  0xFF0729L);
    sram_writebyte((uint8_t)(patch_targetread_bytes),       0xFF072AL);
    sram_writebyte((uint8_t)(patch_targetread_bytes >> 8),  0xFF072BL);
    sram_writebyte((uint8_t)(patch_targetread_bytes >> 16), 0xFF072CL);
  } else {
    ips_end = patch_apply(SRAM_IPS_LIST_ADDR, ips_pending_index,
                          SRAM_ROM_ADDR + romprops.load_address,
                          romprops.romsize_bytes, ips_header_size,
                          romprops.header_address);
    /* B3 = copier not in this core (probe failed) or an IPS. */
    sram_writebyte(0xB3, 0xFF0724L);
  }
  ips_pending_index = 0;
  /* IPS header-convention breadcrumb (set by ips_apply; D0 for BPS):
     D0 literal, D1 auto-detected +512, D2 user forced headered,
     D3 user forced headerless. */
  sram_writebyte(0xD0 + ips_header_adj_used, 0xFF072EL);
  patch_ok = (ips_end > 0); /* 0 => patch error / FPGA stall */
  patch_last_ok = patch_ok;
  /* Exact byte length of the patched image, for CMD_EXPORT_PATCHED_ROM.
     Deliberately NOT romprops.romsize_bytes: the doubling loop in load_setup_masks ("while
     filesize > romsize_bytes + offset") has already rounded that UP to a
     power of two, because it drives the FPGA ROM mask.  A 3 MB ROM therefore
     reports 4 MB, and exporting that would append a megabyte of zero padding
     -- producing a file whose CRC matches nothing Floating IPS or
     RomPatcher.js generates, which is the whole point of the export.
     The true headerless payload is filesize minus the copier header, the same
     expression sram_crc_romsize uses below.  A BPS states its target size
     outright; an IPS only reports the highest offset it wrote, which for a
     small hack is far short of the ROM, so there the original length is the
     floor.  Combo ROMs keep the old value: their offset carries a slot shift
     and filesize spans every slot, so the subtraction would not mean this.
     DEPENDS ON THE EXPORT REFUSING .gb: the SGB path reassigns filesize to the
     size of the .gb while romprops still describes the SGB BIOS, so the
     subtraction would not mean this there.  patch_export_command gates on
     path_is_gb(), the same predicate that gates sgb_id() -- keep them together. */
  uint32_t rom_bytes = romprops.romsize_bytes;
  if(!romprops.has_combo && filesize > ips_header_size)
    rom_bytes = filesize - ips_header_size;
  if((current_ips_flags & PATCH_FLAG_TYPE_MASK) == PATCH_TYPE_BPS)
    patch_export_size = ips_end;
  else
    patch_export_size = (ips_end > rom_bytes) ? ips_end : rom_bytes;
  /* If the IPS patch wrote past the original ROM boundary (ROM expansion
     hack), expand the FPGA ROM mask so those new banks are accessible.
     romprops.romsize_bytes is always a power of 2, so a simple left-
     shift loop finds the next fitting power of 2. */
  if(ips_end > romprops.romsize_bytes) {
    /* IPS/BPS patches authored for a headered (512-byte copier prefix)
       ROM image sometimes have max_end that overshoots a clean power-of-2
       ROM boundary by exactly 512 bytes.  Those extra bytes are the
       copier header padding — not real ROM data — so they must not cause
       the mask to double.  Snap ips_end back to the clean boundary when
       the overshoot is ≤ 512 bytes. */
    if (ips_end > 512) {
      /* Largest power-of-2 that is ≤ ips_end */
      uint32_t p2 = ips_end;
      p2 |= p2 >> 1; p2 |= p2 >> 2; p2 |= p2 >> 4;
      p2 |= p2 >> 8; p2 |= p2 >> 16;
      p2 = (p2 + 1) >> 1;
      if (p2 < ips_end && ips_end - p2 <= 512) {
        printf("IPS/BPS: header padding trimmed 0x%lx -> 0x%lx\n",
               (unsigned long)ips_end, (unsigned long)p2);
        ips_end = p2;
      }
    }
    uint32_t new_size = romprops.romsize_bytes;
    while(new_size < ips_end) new_size <<= 1;
    /* For LoROM (mapper_id 1) the FPGA address formula uses ~A23 to
       overlay the two SNES bank halves onto the same SRAM window.
       This only works correctly when the ROM mask has bit 22 clear
       (i.e. mask <= 0x3FFFFF, ROM <= 4 MB).  LoROM's addressing limit
       is 4 MB regardless of IPS expansion, so if the loop doubled past
       4 MB (typically due to a single stray IPS byte sitting just past
       the 4 MB boundary), cap new_size back to 4 MB. */
    if(romprops.mapper_id == 1 && new_size > 0x400000)
      new_size = 0x400000;
    printf("IPS ROM expansion: %lx -> %lx (mask %lx)\n",
           romprops.romsize_bytes, new_size, new_size - 1);
    romprops.romsize_bytes = new_size;
    set_rom_mask(new_size - 1);
  }
  return patch_ok;
}

/* The FPGA core, chip mode, mapper and masks were all selected from the PRE-patch
   header (smc_id ran on the unpatched file before fpga_pgm).  If the patch
   changed the cartridge type (e.g. an SA-1 / Super FX conversion hack), the
   game would boot broken.
   Re-derive the cartridge from the now-patched image; if it needs a different
   core, or a different chip mode on the same core, load_rom reloads once with
   the patched cartridge.  With RECORE_PSRAM_KEEP the patched image survives the
   fpga_pgm and the reload only re-checks it (recore_rom_fingerprint); without
   it, or when that check fails, the reload re-streams and re-patches.  A patch
   that keeps both the core and the chip mode never reloads.

   Returns 1 when the caller must reload (the recore state is armed on the way
   out); 0 when the core stands. */
static uint8_t load_patch_needs_recore(const load_ctx_t *c, uint8_t saved_ips_idx) {
  smc_id_sdram(&ips_recore_props, SRAM_ROM_ADDR + romprops.load_address,
               romprops.romsize_bytes);
  const uint8_t* core_now = romprops.fpga_conf ? romprops.fpga_conf : FPGA_BASE;
  const uint8_t* core_new = ips_recore_props.fpga_conf ? ips_recore_props.fpga_conf
                                                       : FPGA_BASE;
  /* A Super FX 3 cart runs on fpga_gsu3, so the core comparison already catches a
     patch that turns a cart into (or out of) an FX3; the has_fx3 term stays because
     has_fx3 also keeps the in-game hooks off (cheat.c). */
  if(core_new != core_now || ips_recore_props.has_fx3 != romprops.has_fx3) {
    printf("IPS: patch changed cartridge type -> reloading\n");
    ips_recore_active = 1;
#if RECORE_PSRAM_KEEP
    /* copier-swap: patch already applied under base -> pass 2 skips stream+patch
       (leave ips_pending_index at 0); capture size/fingerprint for the reload. */
    ips_recore_skip_restream = 1;
    ips_recore_romsize = romprops.romsize_bytes;
    ips_recore_saved_idx = saved_ips_idx;
    ips_recore_fingerprint = recore_rom_fingerprint(c->base_addr + romprops.load_address,
                                                    romprops.romsize_bytes);
#else
    ips_pending_index = saved_ips_idx; /* re-apply the same patch on reload */
#endif
    return 1;
  }
  /* The patch may change only the MAPPER without changing the FPGA core —
     most commonly a HiROM -> ExHiROM promotion when an expansion grows the
     ROM past 4 MB (e.g. Bahamut Lagoon English: 3 MB HiROM -> 8 MB ExHiROM,
     Tales of Phantasia-style).  set_mapper() ran before the patch with the
     PRE-patch mapper, and the reload condition of load_patch_needs_recore
     only looks at the core and the chip mode, so a same-core mapper change
     would otherwise leave an 8 MB ExHiROM image addressed as 4 MB HiROM ->
     the SNES reads garbage and black-screens.  The core is already correct
     and load_apply_patch expanded the ROM mask, so just re-program the FPGA
     mapper register here (no reload). */
  if(ips_recore_props.mapper_id != romprops.mapper_id) {
    printf("IPS: patch changed mapper %d -> %d (same core) -> reprogramming FPGA mapper\n",
           romprops.mapper_id, ips_recore_props.mapper_id);
    romprops.mapper_id = ips_recore_props.mapper_id;
    set_mapper(romprops.mapper_id);
  }
  return 0;
}
/* Battery SaveRAM for this load: clear the mapped window, pull the .srm back in and
   seed the autosave CRC baseline.  Split by cartridge family: Sufami Turbo has TWO
   independent battery chips, one per minicart slot, each with its own file.  rammask
   sizes the MAPPED window, wider than the SAVEABLE size for a .st -- see
   SUFAMI_SLOTA_SCRATCH_SIZE in memmap.h. */
/* Whether the SPC7110 core in use carries the virtual battery and the card module
   that keeps it (rtc7110.bin) is there: set by load_setup_masks, read by load_saveram. */
static uint8_t spc7110_rtc_have_core;

static void load_saveram(const load_ctx_t *c) {
  uint8_t  *filename = c->filename;
  uint32_t  rammask  = c->rammask;
#ifndef CONFIG_MK2                  /* no NES core on the Mk.II: that build stays byte-identical */
  if(nes_romprops.has_nes) {
    /* the PRG-RAM battery lives in the core's own PSRAM window, not in SRAM_SAVE_ADDR
       (romprops.sramsize_bytes is 0 for a .nes); nes_load_prg already cleared it */
    nesave_attach(filename, nes_romprops.has_battery, nes_romprops.is_nes20,
                  nes_romprops.header.flags10);
    return;
  }
#endif
  if(romprops.has_sufami) {
    /* Slot A is cleared over the WHOLE mapped window, scratch included, or the ST
       BIOS inherits the previous game's leftovers and hangs. */
    sram_memset(SRAM_SAVE_ADDR, rammask + 1, 0xFF);
    if(romprops.sramsize_bytes) {
      migrate_and_load_srm(filename, SRAM_SAVE_ADDR);
      if(file_res == FR_NO_FILE) file_res = 0;
    }
    if(sufami_slotb_ramsize) {
      /* Costs load_rom no extra frame: load_saveram and recore_rom_fingerprint are
         both inlined into it and their buffers have disjoint lifetimes, so they share
         a slot.  Hoisting this into a noinline helper grows the frame instead. */
      char slotb_srm[256];
      sram_memset(SUFAMI_SLOTB_SAVE_ADDR, sufami_slotb_ramsize, 0xFF);
      /* Named from the Slot B CART, not the loaded game: not migrate_and_load_srm,
         whose derivation is tied to Slot A (patch source + battery-slot). */
      if(path_asset(slotb_srm, sizeof(slotb_srm), SAVE_BASEDIR,
                    sufami_slotb_path, ".srm") >= 0) {
        load_sram((uint8_t*)slotb_srm, SUFAMI_SLOTB_SAVE_ADDR);
        if(file_res == FR_NO_FILE) file_res = 0;
      }
    }
    sufami_slotb_crc_seed();
    /* Seed the Slot A scan too: snes.c skips it entirely when sramsize_bytes is 0. */
    saveram_crc_old = calc_sram_crc(SRAM_SAVE_ADDR + romprops.srambase,
                                    romprops.sramsize_bytes, 0);
    saveram_crc = 0;
    saveram_offset = 0;
  } else if(romprops.ramsize_bytes) {
    // powerslide relies on the init value to be 00.
    sram_memset(SRAM_SAVE_ADDR, romprops.ramsize_bytes, romprops.has_gsu ? 0x00 : 0xFF);
    if (romprops.sramsize_bytes && !migrate_and_load_srm(filename, SRAM_SAVE_ADDR)
        && romprops.has_xc) {
      xc_load_dump_save();   /* no .srm yet: the saves made on the cartridge */
    }
    /* file not found error is ok (SRM file might not exist yet) */
    if(file_res == FR_NO_FILE) file_res = 0;
    /* A core without the virtual battery cannot pass the factory check program's
       RTC BACKUP test -- that test IS the battery -- and the cart then loops the
       factory ritual instead of booting retail.  Plant the signature the check
       program writes on success ("SPC7110 CHECK OK", last 16 bytes of SRAM) when it
       is absent.  ONLY the RTC cart (carttype 0xf9) carries the check program; on the
       plain SPC7110 carts those 16 bytes are ordinary save data.  The seed lands in
       the initial CRC, so it reaches the card only with a real save.  load_setup_masks
       probes the core and runs before this. */
    if(romprops.has_spc7110_rtc && romprops.sramsize_bytes >= 16
       && !spc7110_rtc_have_core) {
      static const uint8_t spc7110_sig[16] = { 'S','P','C','7','1','1','0',' ',
                                               'C','H','E','C','K',' ','O','K' };
      uint8_t sigcur[16];
      uint32_t sigaddr = SRAM_SAVE_ADDR + romprops.sramsize_bytes - 16;
      sram_readblock(sigcur, sigaddr, 16);
      if(memcmp(sigcur, spc7110_sig, 16)) {
        sram_writeblock((void*)spc7110_sig, sigaddr, 16);
      }
    }
    saveram_crc_old = calc_sram_crc(SRAM_SAVE_ADDR + romprops.srambase, romprops.sramsize_bytes, 0);
    saveram_crc = 0;
    saveram_offset = 0;
  } else {
    printf("No SRAM\n");
  }
}

/* BS Memory Pack slot: decide whether this game gets one, then load it and seed the
   pack autosave state.  Runs on every load so a pack from the previous game cannot
   stay mapped. */
static void load_bs_pack_slot(const load_ctx_t *c) {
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

/* Everything the FPGA has to know before the SNES comes out of reset: the $213F
   override, the per-core chipfeat word, the DAC, CIC pair mode and the feature bits.
   Ordering matters -- see the NES/Atari invariant below. */
static void load_set_features(const load_ctx_t *c) {
  uint8_t *filename = c->filename;
  uint8_t  is_menu  = c->is_menu;
  printf("r213fen=%d is_u16=%d filename=%s\n", cfg_is_r213f_override_enabled(), STS.is_u16, filename);
  /* Not on a Game Boy: the SGB BIOS reads $213F only to reset the latch, and the GBC
     player reads bit 4 to tell a PAL console apart -- forcing it there would arm its
     NTSC line IRQ on a PAL console. */
  if(cfg_is_r213f_override_enabled() && !is_menu && !STS.is_u16 && !sgb_romprops.has_sgb) {
    romprops.fpga_features |= FEAT_213F; /* e.g. for general consoles */
  }
  fpga_set_213f(romprops.region);
//  fpga_set_features(romprops.fpga_features);
  /* NES: o chipfeat (0xef) E' o mapper_flags[15:0] do core (nes_feat_out em
     mcu_cmd.v -> mapper_flags_in do nes_wrap).  INVARIANTE (false-path no
     main.sdc do sd2snes_nes): esta escrita acontece ANTES do assert_reset/
     deassert_reset abaixo -- o core NES so' sai do reset (SNES_reset_strobe no
     retorno do clock do SNES) com os flags ja' estaveis, e o firmware NUNCA os
     reprograma com o core rodando. */
  /* Atari: the chipfeat (0xef) carries scheme/superchip/size_class/video width
     (a26_feat_out; ATARI-CORE-CONTRACT sec. 7).  Same invariant as the NES above --
     written BEFORE the reset below, never with the core already running. */
  /* mk2 (sd2snes_atari): no CHIPFEAT -- the scheme travels in the player image
     (load_setup_masks) and the player writes it to register 3 of the core. */
  fpga_set_chipfeat(
#ifndef CONFIG_MK2
                    a26_romprops.has_a26 ? a26_romprops.feat16 :
#endif
                      nes_romprops.has_nes ? nes_romprops.mapper_flags16
                    : sgb_romprops.has_sgb ? sgb_romprops.fpga_sgbfeat
                                           : romprops.fpga_dspfeat);
  nes_dbg_log("POST_CHIPFEAT");        /* nesdbg: no-op fora de um load .nes */
  fpga_set_dac_boost(CFG.msu_volume_boost);
  dac_pause();
  dac_reset(0);
/* fully enable pair mode again instead of just setting the video/d4 mode
   in case previous pair mode entry was skipped / pair mode undetected so far */
  if(get_cic_state() == CIC_PAIR) {
    if(!is_menu) {
      if(CFG.vidmode_game == VIDMODE_AUTO) {
        cic_pair(romprops.region, romprops.region);
      } else {
        cic_pair(CFG.vidmode_game, romprops.region);
      }
    }
  }

  /* 1CHIP transient fixes (CFG carries the game's own choice, gameopt_apply) */
  if(!is_menu && CFG.onechip_transient_fixes) romprops.fpga_features |= FEAT_2100;
  romprops.fpga_features |= FEAT_2100_LIMIT(cfg_get_brightness_limit());

  /* enable Satellaview Base emulation only if no physical Satellaview Base unit is present */
  if(!STS.has_satellaview) {
    romprops.fpga_features |= FEAT_SATELLABASE;
  }

#ifndef CONFIG_MK2
  /* GBC core: the in-game button gestures (reset the game / back to the menu) are
     matched by the player itself, which then writes the command to MCU_CMD ($2A00).
     No NMI hook runs under the player, so nothing raises snescmd_unlock, and in
     main.v the data-bus buffer for the snescmd window only opens on
     snescmd_unlock | FEAT_CMD_UNLOCK: without this bit the write strobes the buffer
     with the bus undriven, $2A00 never changes and the gesture blanks the screen
     and goes nowhere.  (The menu gets the bit from fpga_features_preload; a game
     load used to drop it here.) */
  if(sgb_romprops.has_sgb && sgb_romprops.core_is_gbc) {
    romprops.fpga_features |= FEAT_CMD_UNLOCK;
  }
#endif
}
/* Chip BIOSes and firmware blobs the staged ROM needs: BS-X, Sufami Turbo, DSPx.
   Takes ticksstart only to close out the load timer printed here. */
static uint8_t load_st018(const uint8_t *filename);

/* The BS-X BIOS in the menu's language (CFG.bsx_auto_translate): the card's
   /sd2snes/bsx/<code>.bps over the BIOS that was just staged at SRAM_BSX_BIOS_ADDR from
   `bios`.  bps_apply_staged (patch.c) only applies a whole patch to the image it was made
   from, so a card without the file, a BIOS that is another dump or was translated already
   and a damaged patch all leave the BIOS as the card has it, without a word to the user.
   Japanese is the BIOS's own language and has no file.  Called before anything is put in
   the broadcast megabyte and before the host is told of the load; the second copy of the
   BIOS goes where the Town's radio will have its ring. */
static void load_bsx_translate(uint8_t *bios) {
  static const char codes[] = "enptesdefritrunl\0\0zh";   /* cfg_t.language order */
  char path[] = "/sd2snes/bsx/xx.bps";
  uint8_t lang = CFG.language;
  if(!CFG.bsx_auto_translate || lang >= (sizeof(codes) - 1) / 2 || !codes[lang * 2]) return;
  path[13] = codes[lang * 2];
  path[14] = codes[lang * 2 + 1];
  bps_apply_staged((uint8_t*)path, bios, SRAM_BSX_BIOS_ADDR, SRAM_BSX_XLATE_ADDR, SRAM_BSX_BIOS_SIZE);
}

static void load_stage_bios(uint8_t *filename, tick_t ticksstart) {
  tick_t ticks_total=0;
  printf("rom header map: %02x; mapper id: %d\n", romprops.header.map, romprops.mapper_id);
  ticks_total=getticks()-ticksstart;
  printf("%u ticks total\n", ticks_total);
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

/* Size the ROM/SaveRAM windows for the FPGA and hand every console-specific stager
   its image.  Also puts c->filename BACK to the file the user picked (the SGB/NES/A26
   blocks swapped it for the SNES-side player), so saves, cheats and assets key off the
   game and not the player binary. */
static void load_setup_masks(load_ctx_t *c) {
  uint32_t rammask;
  uint32_t rommask;
  uint8_t  ramslot = 0;
  while(!romprops.has_combo && romprops.romsize_bytes && c->filesize > (romprops.romsize_bytes + romprops.offset)) {
    romprops.romsize_bytes <<= 1;
  }
  /* ...and the other direction: the header's ROM size byte is only a claim, and a
     cart's real chips decide the mapping.  A mask wider than the file points the
     SNES at PSRAM nothing was loaded into, and in LoROM a mask over 4 MB also moves
     banks $00-$7F to the upper half (address.v), so a 3 MB game whose header says
     8 MB boots into empty memory.  Shrink to the smallest power of two that holds
     the file.  Base-core mappers only: chip carts and special maps size themselves. */
  if(!romprops.has_combo && !romprops.fpga_conf && romprops.mapper_id <= 2) {
    while(romprops.romsize_bytes > 0x8000
          && c->filesize - romprops.offset <= (romprops.romsize_bytes >> 1)) {
      romprops.romsize_bytes >>= 1;
    }
  }

  if (romprops.has_sa1 && romprops.header.carttype == 0x36 && romprops.header.ramsize) {
    // move iram into saveram for special carts with no bwram
    romprops.header.ramsize = 1;
    romprops.ramsize_bytes = 0x800;
    // override any changes to this so we capture full sram
    romprops.srambase       = 0;
    romprops.sramsize_bytes = romprops.ramsize_bytes;
    rammask = 1;
  } else if(romprops.has_sufami) {
    /* MAPPED size, deliberately NOT the saveable size: the ST BIOS uses Slot A SaveRAM
       as scratch and dispatches into it (below $8000), so the window must exist even
       for a cart with no battery. sramsize_bytes stays 0 there, and that is the field
       the autosave and the .srm writer key off. */
    rammask = (romprops.ramsize_bytes > SUFAMI_SLOTA_SCRATCH_SIZE
               ? romprops.ramsize_bytes : SUFAMI_SLOTA_SCRATCH_SIZE) - 1;
  } else if(romprops.mapper_id == 4 && !romprops.fpga_conf) {
    /* Gamars Puzzle. Its header SRAM size is deliberately non-standard ($20), so
       header.ramsize cannot decide whether a RAM window exists; smc_id() forces
       ramsize_bytes to $200 for this ROM. */
    rammask = romprops.ramsize_bytes - 1;
  } else if(romprops.header.ramsize == 0) {
    rammask = 0;
  } else {
    rammask = romprops.ramsize_bytes - 1;
  }
  rommask = romprops.romsize_bytes - 1;
  
  if (romprops.has_combo) {
    ramslot = sram_readbyte((romprops.mapper_id == 0 || romprops.mapper_id == 2) ? 0xFFDA : 0x7FDA);
  }
  
  printf("ramsize=%x ramslot=%hx rammask=%lx\nromsize=%x rommask=%lx\n", romprops.header.ramsize, ramslot, rammask, romprops.header.romsize, rommask);

  /* SGB setup romprops and load SRAM */
  sgb_load_sram(c->sgb_filename);

  /* GBC: the player image load_stream just staged carries a config block; fill
     in the user's options before the SNES leaves reset.  No-op unless this load
     boots the GBC core (and on the mk2, where gbc.c is stubs). */
  gbc_stage_config(c->base_addr + romprops.load_address);
  /* SGB: the same staged image is the SNES BIOS there; GbRotateButtons patches it.
     No-op on the GBC core and with the option off. */
  sgb_stage_config(c->base_addr + romprops.load_address);

  /* SMS: stage the .sms ROM into PSRAM (FPGA Z80 fetches it) before the SNES boots */
  sms_load_rom();

  /* Atari 2600: stage the .a26 image into PSRAM before the SNES boots (the core copies
     it into BRAM at reset and never reads PSRAM again).  No-op without a .a26. */
  a26_load_rom();
#ifdef CONFIG_MK2
  /* sd2snes_atari: hand the mapper to the player, in the copy of it that load_stream
     just put in PSRAM (see A26_PLAYER_MAPPER_OFS in atari.h) */
  if (a26_romprops.has_a26) {
    uint32_t player = c->base_addr + romprops.load_address;
    /* bit 4 = Superchip RAM (the player shifts it to bit 5 of core register 3); only F8 and F6:
       the core ROM is 16 KB, so an F4SC stays a plain F4 */
    uint8_t scheme = a26_romprops.scheme;
    if(a26_romprops.superchip && (scheme == A26_BS_F8 || scheme == A26_BS_F6)) scheme |= 0x10;
    sram_writebyte(scheme, player + A26_PLAYER_MAPPER_OFS);
    sram_writebyte(A26_PLAYER_MAGIC,    player + A26_PLAYER_MAGIC_OFS);
  }
#endif

  /* SGB update local file properties */
  if (sgb_romprops.has_sgb) {
    /* reset the filename to match the GB file */
    c->filename = c->sgb_filename;
    c->filesize = c->sgb_filesize;

    /* update SaveRAM properties.  The 128 KB expansion is the SGB SAVESTATE area
       (the state is parked above the cart RAM); the GBC core has no savestates in
       v0 and its cart RAM window is exactly ramsize_bytes, so claiming 128 KB there
       would only mask the real SaveRAM mask off. */
    uint8_t sgb_state_area = !sgb_romprops.core_is_gbc
                             && CFG.sgb_enable_state
                             && sgb_romprops.ramsize_bytes <= 64 * 1024;
    romprops.ramsize_bytes = sgb_state_area ? (128 * 1024) : sgb_romprops.ramsize_bytes;
    romprops.srambase = sgb_romprops.srambase;
    romprops.sramsize_bytes = sgb_state_area ? (128 * 1024) : sgb_romprops.sramsize_bytes;

    rammask = sgb_romprops.ramsize_bytes ? (sgb_romprops.ramsize_bytes - 1) : 0;
    rommask = sgb_romprops.romsize_bytes ? (sgb_romprops.romsize_bytes - 1) : 0;
  }

  /* NES: stream do PRG (0x000000) + CHR (0x200000) em formato NES nativo,
     zera CIRAM/WRAM/CART-RAM e grava o breadcrumb "NESL" em 0x400000
     (gate da Fase 0; ver nes.c).  No-op sem .nes. */
  nes_load_prg(c->nes_filename);

  /* NES update local file properties (espelha o bloco SGB acima) */
  if (nes_romprops.has_nes) {
    /* reset the filename to match the NES file (recentes/saves usam o .nes) */
    c->filename = c->nes_filename;

    /* sem SaveRAM do SNES: a PRG-RAM com bateria mora na janela do proprio core
       (load_saveram -> nesave_attach); ROM_MASK nao e' consumido pelo nes_wrap (o mapper_flags carrega as
       classes de tamanho), setado por higiene pro tamanho do PRG. */
    romprops.ramsize_bytes  = 0;
    romprops.srambase       = 0;
    romprops.sramsize_bytes = 0;
    rammask = 0;
    rommask = nes_romprops.prgsize_bytes ? (nes_romprops.prgsize_bytes - 1) : 0;
  }

  /* Atari 2600 update local file properties (mirrors the NES block above) */
  if (a26_romprops.has_a26) {
    /* point saves/cheats/game-info assets back at the .a26 instead of the player */
    c->filename = c->a26_filename;

    /* no SaveRAM: no scheme in the v0 set is battery backed (the Superchip RAM lives
       in the core).  rommask is never masked down to the size of the .a26: unlike the
       NES stub (which is relocated to the 512KB RAM), the player IS the booted LoROM
       image in PSRAM. */
    romprops.ramsize_bytes  = 0;
    romprops.srambase       = 0;
    romprops.sramsize_bytes = 0;
    rammask = 0;
#ifdef CONFIG_MK2
    /* sd2snes_atari: 4 MB mask, so the LoROM map shows the core's frame buffers
       (PSRAM $380000) at $70:8000-$FFFF.  The player stays at $00:8000; banks
       $01-$3F stop mirroring it. */
    rommask = 0x3FFFFFL;
#endif
  }

  /* SGB load GB RTC */
  sgb_gtc_load(c->sgb_filename);

  printf("ramsize=%x rammask=%lx\nromsize=%x rommask=%lx\n", romprops.header.ramsize, rammask, romprops.header.romsize, rommask);
  set_saveram_mask(rammask);
  // don't set these for special chips as it may break from not supporting the feature
  if (  !romprops.fpga_conf
      || romprops.fpga_conf == FPGA_BASE
      || romprops.fpga_conf == FPGA_DSP) {
      set_saveram_base(ramslot);
  }
  set_rom_mask(rommask);
  /* Sent on every load (0/0 when not a .st) so a previous minicart cannot leave a live
     Slot B window behind; other cores drop the bytes. */
  set_rom_mask_b(romprops.has_sufami ? sufami_rom_mask_b : 0);
  set_saveram_mask_b((romprops.has_sufami && sufami_slotb_ramsize)
                     ? (sufami_slotb_ramsize - 1) : 0);
  if(romprops.has_spc7110) {
    /* SPC7110: the ROM image is the program ROM followed by the data ROM.
       Hand the core the DROM window over PSRAM as base + power-of-two mask
       (the core masks the linear offset first, then adds the base).  The
       power-up defaults are neutral, so this MUST run before the SNES is
       released.
       Image-shape premise, deliberate: a headerless .sfc does not carry the
       PROM size (emulators take it from an external manifest), so the PROM is
       assumed 1 MB and the DROM a power of two -- true for every released
       SPC7110 cart (Tengai Makyou Zero 1+4 MB, Momotarou Dentetsu Happy
       1+2 MB, Super Power League 4 1+1 MB).  A hypothetical 2 MB-PROM cart
       (the r4834 bit2 mode) or a non-power-of-two data ROM is out of scope
       and would map incorrectly. */
    uint32_t drombase = 0x100000;
    uint32_t dromspan = (romprops.romsize_bytes > drombase)
                      ? (romprops.romsize_bytes - drombase) : drombase;
    uint32_t dromsize = 1;
    while(dromsize < dromspan) dromsize <<= 1;
    set_drom_base(drombase);
    set_drom_mask(dromsize - 1);
    /* Expansion ROM for SPC7110 translations.
       7 MB ROMs use the extra 1 MB at PSRAM 0x600000.
       Set its base when present, or 0 otherwise. */
    set_exp_base(romprops.romsize_bytes > 0x600000 ? 0x600000 : 0);
    /* The RTC-4513 powers up with an invalid BCD calendar (month/day 00) and
       games retry forever on it, so the clock is always programmed before boot.
       With a .rtc sidecar next to the save this restores what the cartridge
       battery would have kept - including a clock the game stopped - and
       without one it falls back to the console's own time, exactly as before. */
    /* Every config, Mk.II included: the Spartan-3 SPC7110 core carries the virtual
       battery too.  An older core answers $e6 out of a stale latch, so the handover is
       probed for its marker first and falls back to the console clock when it is
       missing -- core and firmware still have to come from the same release. */
    {
      int r = module_session(MODULE_ID_RTC7110, (const char *)c->filename);
      /* no rtc7110.bin on the card: the console's clock, as with a core from before
         the battery (the module does the same itself when the core lacks it) */
      if(r == MODULE_MISSING) set_fpga_time(get_bcdtime());
      spc7110_rtc_have_core = (r == 1);
      printf("SPC7110 RTC: %s\n", r == MODULE_MISSING ? "no rtc7110.bin, console clock"
                                 : r ? "battery restored"
                                     : "core without the battery, console clock");
    }
  }
  c->rammask  = rammask;
}
/* Re-open the file after a console block swapped `filename` for its SNES-side player:
   smc_id has to see the player, not the cartridge image.  The caller then clears the
   combo slot offset (it described the cartridge).  Returns 0 (already NACKed) when the
   player will not open. */
static uint32_t load_reopen_player(uint8_t *filename, uint8_t flags, const char *player) {
  file_close();
  file_open(filename, FA_READ);
  if (file_res) {
    return load_abort_missing(flags, MENU_ERR_FS, path_leaf(player));
  }
  return 1;
}

/* SFROM logical ROM extractor: the open file fp is an SFROM container -> 1 and its image's
   offset/size. 0 = not a valid SFROM. Also the info screen's CRC32 (gameinfo.c), which has to
   hash exactly the bytes a load would stage. */

static uint32_t rd32le(const uint8_t *p) {
  return (uint32_t)p[0]
       | ((uint32_t)p[1] << 8)
       | ((uint32_t)p[2] << 16)
       | ((uint32_t)p[3] << 24);
}

uint8_t sfrom_span(FIL *fp, uint32_t *rom_offset, uint32_t *rom_size) {
  uint8_t hdr[0x50];
  UINT br;
  uint32_t physical_size = fp->fsize;

  if(f_lseek(fp, 0) != FR_OK)
    return 0;

  if(f_read(fp, hdr, sizeof(hdr), &br) != FR_OK || br < 0x30)
    return 0;

  /* SFROM magic */
  if(rd32le(hdr + 0x00) != 0x00000100)
    return 0;

  uint32_t declared_size = rd32le(hdr + 0x04);
  uint32_t offset        = rd32le(hdr + 0x08);
  uint32_t footer        = rd32le(hdr + 0x14);

  if(offset >= physical_size)
    return 0;

  if(declared_size && declared_size > physical_size)
    return 0;

  uint32_t size = 0;

  /* Standard Nintendo 0x30-header layout:
     ROM size lives in the footer at footer+1. */
  if(footer && footer < physical_size && footer + 5 <= physical_size) {
    uint8_t foot[5];

    if(f_lseek(fp, footer) != FR_OK)
      return 0;

    if(f_read(fp, foot, sizeof(foot), &br) != FR_OK || br != sizeof(foot))
      return 0;

    size = rd32le(foot + 1);
  }

  /* Common 0x50 conversion layout:
     ROM size stored inline at 0x31. */
  if(!size && br >= 0x35)
    size = rd32le(hdr + 0x31);

  if(!size)
    return 0;

  if(offset + size > physical_size)
    return 0;

  *rom_offset = offset;
  *rom_size   = size;
  return 1;
}

/* Open the picked file and take its size + combo slot.  0 = aborted (NACKed). */
static uint32_t load_open(load_ctx_t *c) {
  uint8_t *filename = c->filename;
  uint8_t  flags    = c->flags;
  // copy the full name and path
  strlcpy_nul(current_filename, (char *)filename, sizeof(current_filename));

  printf("%s\n", filename);
  file_open(filename, FA_READ);
  if(file_res) {
    uart_putc('?');
    uart_putc(0x30+file_res);
    /* ROM vanished/SD glitch between selection and load: populate the error
       region so the menu's popup names this file instead of showing stale bytes
       from a previous abort (the main.c epilogue NACKs on a 0 return either way). */
    return load_abort_missing(flags, MENU_ERR_FS, path_leaf((const char*)filename));
  }
  c->filesize = file_handle.fsize; // won't be correct for combo roms

  /* SFROM container: the SNES image sits inside the file, at an offset and with a
     size of its own */
  const char *dot = strrchr((const char*)filename, '.');
  if(dot && !strcasecmp(dot + 1, "sfrom")) {
    uint32_t rom_off, rom_size;
    if(!sfrom_span(&file_handle, &rom_off, &rom_size)) {
      file_close();
      return load_abort_missing(flags, MENU_ERR_FS, path_leaf((const char*)filename));
    }
    c->file_offset = rom_off;
    c->filesize    = rom_size;
    c->is_sfrom    = 1;
    printf("SFROM: rom offset=%lx size=%lx\n", rom_off, rom_size);
  }

  if(flags & LOADROM_WITH_COMBO) {
    printf("Combo Header Check...");
    // seek to the proper slot.  slots are naturally aligned on 1MB boundaries.
    c->file_offset = 0x100000 * snescmd_readbyte(SNESCMD_MCU_CMD + 1);
    printf(" file_offset=0x%lx", c->file_offset);
    printf(" OK.\n");
  }
  return 1;
}

/* Non-SNES consoles: detect the image and swap c->filename for the SNES-side player
   or BIOS each one boots through.  The four differ in almost every step -- when the
   original name is captured, whether a NOIMPL popup is possible, whether the swap
   needs a reopen -- so they are written out rather than tabulated.
   0 = aborted (NACKed). */
static uint32_t load_stage_consoles(load_ctx_t *c) {
  /* On an abort the context is left untouched: load_rom returns straight away. */
  uint8_t  *filename    = c->filename;
  uint8_t   flags       = c->flags;
  uint32_t  file_offset = c->file_offset;
#ifdef CONFIG_MK2
  /* NES/SMS cores are mk3-only (no Spartan-3 build; a .a26 has its own mk2 core,
     sd2snes_atari, and goes through). The files ARE listed in
     the browser on mk2 so the user gets a clear "needs mk3" popup here instead
     of .nes silently missing from the listing, or a .sms dying later with a
     misleading missing-file popup for fpga_sms.bit / booting the header as a
     SNES ROM. Abort before any detect/stage work touches state. */
  {
    char *mk2_ext = strrchr((char*)filename, '.');
    if (mk2_ext && (!strcasecmp(mk2_ext + 1, "nes")
                 || !strcasecmp(mk2_ext + 1, "sms"))) {
      file_close();
      sms_active = 0;  /* returning before sms_id() would leave a stale flag */
      a26_romprops.has_a26 = 0;   /* same: returning before a26_id() leaves it stale */
      return load_abort_missing(flags, MENU_ERR_NOHW,
                                path_leaf((const char*)filename));
    }
  }
#endif

  /* Atari 2600: capture the booted name at the TOP of the chain. a26_id() runs after
     the SGB/NES/SMS blocks below, and each of those may already have swapped
     `filename` for its own SNES-side player -- the detect must see the file the user
     actually picked. */
  uint8_t *a26_filename = filename;

  /* SGB detect and file management */
  uint8_t *sgb_filename = filename;
  DWORD    sgb_filesize = file_handle.fsize;
  sgb_id(&sgb_romprops, sgb_filename);
  /* GBC routing: a POLICY pass over what sgb_id() just parsed (gbc.h).  It runs
     BEFORE sgb_update_file because it may swap SGBFW/SGBSR for the GBC boot ROM and
     player -- the file that gets opened below, and the ones the pre-checks in
     load_check_prereqs then f_stat.  No-op on the mk2 (stub) and for a plain DMG
     image, which keeps booting the SGB. */
  gbc_id(&sgb_romprops, sgb_filename);
  /* SGB SNES BIOS (sgbN_snes.bin, or gbc_snes.bin on the GBC core) missing ->
     message + NACK (else the menu would hang in game_handshake waiting for an
     ACK/NACK that never came). */
  if (!sgb_update_file(&filename)) {
    return load_abort_missing(flags, MENU_ERR_SUPPLFILE, path_leaf(SGBSR));
  }

  /* NES detect and file management (espelha o fluxo SGB acima; nes_id e' stub
     no-op no mk2 -> has_nes fica 0 e nada disto dispara).  Mapper fora do
     conjunto v0 / header iNES invalido -> popup NOIMPL + NACK ANTES do ACK
     (mesma regra do pre-check: o menu fica vivo, sem reset). */
  uint8_t *nes_filename = filename;
  nes_id(&nes_romprops, nes_filename);
  if (nes_romprops.has_nes && nes_romprops.error == MENU_ERR_NOIMPL) {
    file_close();
    return load_abort_missing(flags, MENU_ERR_NOIMPL,
                              (const char*)nes_romprops.error_param);
  }
  /* stub SNES-side (nes_snes.bin) ausente -> message + NACK */
  if (!nes_update_file(&filename)) {
    return load_abort_missing(flags, MENU_ERR_SUPPLFILE,
                              path_leaf((const char*)NES_SNES_STUB));
  }
  /* SMS (experimental): a .sms boots the SNES-side player; the .sms ROM is staged
     separately into PSRAM (sms_load_rom, in load_setup_masks). Mirrors the SGB file swap. */
  sms_id(filename);
  if (!sms_update_file(&filename)) {
    return load_abort_missing(flags, MENU_ERR_SUPPLFILE, path_leaf((const char*)SMS_PLAYER_FILE));
  }
  /* the swap changed the open file (player); refresh smc_id's view of it */
  if (sms_active) {
    if (!load_reopen_player(filename, flags, (const char*)SMS_PLAYER_FILE)) return 0;
    file_offset = 0;
  }

  /* Atari 2600 (experimental): a .a26 boots the SNES-side player; the cartridge image
     is staged separately into PSRAM (a26_load_rom, in load_setup_masks). Mirrors the SMS file swap.
     A bankswitch scheme outside the v0 set (or a size we cannot map) -> NOIMPL popup
     + NACK BEFORE the ACK, same rule as the prerequisite check: the menu stays alive,
     no reset. */
  a26_id(&a26_romprops, a26_filename);
  if (a26_romprops.has_a26 && a26_romprops.error == MENU_ERR_NOIMPL) {
    file_close();
    return load_abort_missing(flags, MENU_ERR_NOIMPL,
                              (const char*)a26_romprops.error_param);
  }
  /* SNES-side player (a26_snes.bin) missing -> message + NACK */
  if (!a26_update_file(&filename)) {
    return load_abort_missing(flags, MENU_ERR_SUPPLFILE,
                              path_leaf((const char*)A26_PLAYER_FILE));
  }
  /* the swap changed the open file (player); refresh smc_id's view of it */
  if (a26_romprops.has_a26) {
    if (!load_reopen_player(filename, flags, (const char*)A26_PLAYER_FILE)) return 0;
    file_offset = 0;
  }
  c->filename     = filename;
  c->file_offset  = file_offset;
  c->a26_filename = a26_filename;
  c->sgb_filename = sgb_filename;
  c->sgb_filesize = sgb_filesize;
  c->nes_filename = nes_filename;
  return 1;
}

/* Identify the cartridge from the (possibly swapped) open file and let each console
   correct what the header of its player faked.  0 = aborted (NACKed). */
static uint32_t load_identify(load_ctx_t *c) {
  uint8_t flags = c->flags;
  /* a console block may have swapped the open file for its player; an SFROM keeps
     the span load_open took from the container */
  if(!c->is_sfrom) c->filesize = file_handle.fsize;
  smc_set_file_span(c->filesize);
  /* game loads only: CRC-scan 1/2/3 MB images for protected bootlegs (bootleg.c) */
  bootleg_scan = !c->is_menu && !(flags & LOADROM_WITH_COMBO)
                 && !sms_active && !a26_romprops.has_a26
                 && !sgb_romprops.has_sgb && !nes_romprops.has_nes;
  smc_id(&romprops, c->file_offset);
  bootleg_scan = 0;
  /* the player is a plain LoROM; force the SMS core + drop any chip the header faked */
  if (sms_active) {
    romprops.fpga_conf = FPGA_SMS;
    romprops.has_dspx = 0; romprops.has_gsu = 0; romprops.has_sa1 = 0;
    romprops.error = MENU_ERR_OK;
  }
  /* same for the Atari player. The list is CLOSED (see ATARI-CORE-CONTRACT sec. 7):
     anything the LoROM header of the player could fake has to be dropped here, or the
     prerequisite check below would demand a chip BIOS for a cartridge that has none. */
  if (a26_romprops.has_a26) {
#ifdef CONFIG_MK2
    romprops.fpga_conf = FPGA_ATARI;
    /* the cheat module is a stub in this core (no map/snescmd unlock): FEAT_DMA1 is
       what opens the $2020-$202F register window to the player, and FEAT_CMD_UNLOCK
       the snescmd window, so the player can write its own reset commands to MCU_CMD
       ($2A00) -- there is no NMI hook under it (same reason as the GBC core in
       load_set_features) */
    romprops.fpga_features |= FEAT_DMA1 | FEAT_CMD_UNLOCK;
#else
    romprops.fpga_conf = FPGA_A26;
#endif
    romprops.has_dspx = 0; romprops.has_gsu = 0; romprops.has_sa1 = 0;
    romprops.fpga_dspfeat = 0;
    romprops.error = MENU_ERR_OK;
  }
  /* On a recore reload, the file still holds the UNPATCHED header, so smc_id()
     picked the old core again.  Force the cartridge type detected from the
     patched image (ips_recore_props), but keep the file's own copier offset /
     load address / size. Those describe how to stream the file, not the
     patched cartridge type. */
  if(ips_recore_active) {
    uint32_t f_offset  = romprops.offset;
    uint32_t f_load    = romprops.load_address;
    uint32_t f_romsize = romprops.romsize_bytes;
    romprops = ips_recore_props;
    romprops.offset        = f_offset;
    romprops.load_address  = f_load;
    romprops.romsize_bytes = f_romsize;
#if RECORE_PSRAM_KEEP
    /* skip-restream: use the patched romsize so the ROM mask covers the expanded image */
    if(ips_recore_skip_restream) romprops.romsize_bytes = ips_recore_romsize;
#endif
  }
  file_close();

  if(flags & LOADROM_WITH_COMBO) {
    printf("Combo Transition...");
    uint32_t romslot = snescmd_readbyte(SNESCMD_MCU_CMD + 1);
    romprops.offset += romslot << 20;
    printf(" romslot=0x%lx", romslot);
    printf(" offset=0x%lx", romprops.offset);
    
    // force has_combo since only slot 00 has the matching carttype
    romprops.has_combo = 1;
    printf(" OK.\n");
  }

  /* SGB assign the SGB FPGA file and relocate the snes image to the 512KB RAM.
     A 0 here means the SGB SNES BIOS is PRESENT but fails the mapper/size/sram
     requirements (sgb_update_file already verified existence), so report a generic
     load error, not "file not found". */
  if (!sgb_update_romprops(&romprops, c->sgb_filename)) {
    return load_abort_missing(flags, MENU_ERR_FS, path_leaf(SGBSR));
  }

  /* NES: aponta fpga_conf = fpga_nes + reloca o stub SNES-side pra RAM de
     512KB (0x880000), igual ao SGB.  0 = stub presente mas fora dos requisitos
     (LoROM <=512KB sem SaveRAM) -> erro generico de load. */
  if (!nes_update_romprops(&romprops, c->nes_filename)) {
    return load_abort_missing(flags, MENU_ERR_FS,
                              path_leaf((const char*)NES_SNES_STUB));
  }
  return 1;
}

/* Prerequisite check BEFORE the ACK: if a required chip BIOS/firmware file is
   missing (or the chip is unimplemented), NACK the handshake so the menu shows
   the error and stays alive (no reset), instead of booting a broken game. Gated
   on LOADROM_WAIT_SNES (the SNES is parked in game_handshake able to take the
   NACK): a menu load (flags 0) never needs these files, and the IPS/BPS recore
   reload clears WAIT_SNES AFTER the SNES already ACKed/booted, so aborting there
   would only desync MCU and SNES -- let it fall through as before.  That gate
   stays at the call site, where the difference is visible.
   Returns 1 when everything the game needs is on the card, 0 after a NACK. */
/* The base core file this cartridge runs on.  On the mk2 the plain base core has no
   Sufami Turbo map, no Gamars window and no BS Memory Pack slot / BS-LoROM remap (they
   keep the Spartan-3 fit from meeting timing, see sd2snes_base/address.v); a cart that
   needs one of them gets fpga_basex, the same core with all of them in.  The pack slot
   is only confirmed after the ROM is staged (load_bs_pack_slot), i.e. after the FPGA is
   configured, so a base-mapper cart with a .mpk next to it takes the variant up front:
   it is a superset of the base core.  A BS-X cart (mapper 3) gets fpga_bsx: the base core
   with the satellite receiver for the over-the-air download (bsx.v, BSX_MK2), which fits
   neither of the other two; it is built on the lean one, since mapper 3 needs none of the
   basex extensions (the pack slot is never armed for it).  Everywhere else there is one
   base core. */
static const uint8_t *load_base_core(const load_ctx_t *c) {
#ifdef CONFIG_MK2
  if(!romprops.fpga_conf) {
    if(romprops.mapper_id == 3) return FPGA_BSX;
    if(romprops.has_sufami || romprops.mapper_id == 4
       || (romprops.fpga_features & FEAT_BSLOROM)) return FPGA_BASEX;
    if((c->flags & LOADROM_WITH_SRAM)
       && (romprops.mapper_id == 1
           || (romprops.mapper_id == 0 && romprops.romsize_bytes <= 0x200000))
       && bs_pack_exists(c->filename)) return FPGA_BASEX;
  }
#else
  (void)c;
#endif
  return FPGA_BASE;
}

/* The chip core file this cartridge runs on: romprops.fpga_conf, except on the mk2 for
   the event carts (Campus Challenge '92 / PowerFest '94), whose map, select latch and
   round timer live in fpga_dspx so that the plain dsp core meets timing (see
   sd2snes_dsp/address.v). */
static const uint8_t *load_chip_core(void) {
#ifdef CONFIG_MK2
  if(romprops.fpga_conf == FPGA_DSP
     && (romprops.fpga_features & (FEAT_CC92 | FEAT_PF94))) return FPGA_DSPX;
#endif
  return romprops.fpga_conf;
}

/* NES, Master System, Atari 2600 and the Game Boy Color core: experimental, and without
   savestates or the in-game menu.  On the Mk.II a .nes / .sms is refused earlier and a .gbc
   runs on the Super Game Boy, so there it is true for a .a26 only (the sd2snes_atari core). */
static int load_is_experimental(void) {
  return nes_romprops.has_nes || sms_active || a26_romprops.has_a26
      || (sgb_romprops.has_sgb && sgb_romprops.core_is_gbc);
}

/* Ask the menu, which is parked in game_handshake's wait, to show the warning, and wait
   for the answer.  Only a menu that advertises MENU_CAP_FEAT_EXPWARN is asked (an older
   one would never answer).  The wait is bounded: no answer in 10 minutes counts as "back
   to the menu", so the firmware can never sit here forever.  1 = start the game. */
/* Set when the user answered "don't warn again": CFG.warn_experimental is already 0 and
   menucmd_launch_rom saves the config once the load returns.  Not here: cfg_save writes
   through file_handle, which still holds the ROM. */
uint8_t exp_warn_dismissed;

/* The feature bits of the menu image in PSRAM (MENU_CAP_FEAT_*, the marker's 4th byte), 0
   for a menu without the marker. */
uint8_t menu_cap_feat(void) {
  uint8_t caps[4];
  sram_readblock(caps, SRAM_MENU_ADDR + MENU_ADDR_SYSINFO_CAPS, sizeof(caps));
  return caps[0] == MENU_CAP_MAGIC0 && caps[1] == MENU_CAP_MAGIC1 ? caps[3] : 0;
}

static int load_confirm_experimental(void) {
  uint8_t answer = 0;
  tick_t start;
  if(!CFG.warn_experimental) return 1;
  if(!(menu_cap_feat() & MENU_CAP_FEAT_EXPWARN)) return 1;
  sram_writebyte(0, SRAM_EXP_ANSWER_ADDR);
  sram_writebyte(EXP_ASK_MAGIC, SRAM_EXP_ASK_ADDR);
  printf("experimental core: asking the menu\n");
  start = getticks();
  while(!(answer = sram_readbyte(SRAM_EXP_ANSWER_ADDR))) {
    if(getticks() - start > 600 * HZ) break;
    delay_ms(10);
  }
  sram_writebyte(0, SRAM_EXP_ASK_ADDR);
  printf("experimental core: answer %u\n", answer);
  if(answer == EXP_ANSWER_START_NOWARN) {
    CFG.warn_experimental = 0;
    exp_warn_dismissed = 1;
    return 1;
  }
  return answer == EXP_ANSWER_START;
}

static uint32_t load_check_prereqs(load_ctx_t *c) {
  uint8_t  *filename = c->filename;
  DWORD     filesize = c->filesize;
  uint8_t   flags    = c->flags;
  /* unimplemented chip: smc_id already flagged it */
  if(romprops.error == MENU_ERR_NOIMPL) {
    return load_abort_missing(flags, MENU_ERR_NOIMPL, (char*)romprops.error_param);
  }
  /* FPGA core (.bit) for the enhancement chip: SA-1/GSU/CX4/OBC1/S-DD1/DSP/SGB.
     fpga_conf is NULL for plain LoROM/HiROM (those fall back to fpga_base, not
     gated here); when set it is always a real /sd2snes/fpga_*.bit path. Without
     it, fpga_pgm() fails silently and the game boots with no/wrong core. */
  if(romprops.fpga_conf && !file_exists((const char*)load_chip_core())) {
    return load_abort_missing(flags, MENU_ERR_SUPPLFILE,
                              path_leaf((const char*)load_chip_core()));
  }
  /* Xeno Crisis: the RP2040 flash dump (the user's) and xc_soc.bin (ours), checked for
     size/build too -- a wrong file found after the ACK could only boot a dead game. */
  if(romprops.has_xc) {
    const char *bad = xc_check_files();
    if(bad) return load_abort_missing(flags, MENU_ERR_SUPPLFILE, bad);
  }
#ifdef CONFIG_MK2
  /* the base-core variant with the decoder extensions (see load_base_core) */
  {
    const uint8_t *base_core = load_base_core(c);
    if(base_core != FPGA_BASE && !file_exists((const char*)base_core)) {
      return load_abort_missing(flags, MENU_ERR_SUPPLFILE, path_leaf((const char*)base_core));
    }
  }
#endif
  /* DSPx / ST0010 firmware. DSP1 may fall back to dsp1b.bin (see load_stage_bios). */
  if(romprops.has_dspx && romprops.dsp_fw) {
    if(!file_exists((const char*)romprops.dsp_fw)
       && !(romprops.dsp_fw == DSPFW_DSP1 && file_exists((const char*)DSPFW_DSP1B))) {
      return load_abort_missing(flags, MENU_ERR_SUPPLFILE,
                                path_leaf((const char*)romprops.dsp_fw));
    }
  }
  /* ST018 firmware: 160 KB, streamed into the Bus 2 SRAM by load_st018(). */
  if(romprops.has_st0018 && !file_exists((const char*)DSPFW_ST0018)) {
    return load_abort_missing(flags, MENU_ERR_SUPPLFILE, path_leaf((const char*)DSPFW_ST0018));
  }
  /* The .st has no reset vector of its own: the BIOS boots and jumps into the slot. */
  if(romprops.has_sufami && !file_exists((const char*)STBIOS_FW)) {
    return load_abort_missing(flags, MENU_ERR_SUPPLFILE, "stbios.bin");
  }
  /* BS-X BIOS (mapper_id 3 = BS-X Flash cart), loaded by the BS-X path in
     load_stage_bios.  A base unit needs none (the loaded .sfc IS the BIOS), and the data
     page bsxpage.bin is optional: absent, the broadcast page is left for a live feed. */
  if(romprops.mapper_id == 3 && !romprops.bsx_baseunit) {
    if(!file_exists("/sd2snes/bsxbios.bin")) {
      return load_abort_missing(flags, MENU_ERR_SUPPLFILE, "bsxbios.bin");
    }
  }
  /* SGB boot ROM (sgbN_boot.bin); the SNES BIOS sgbN_snes.bin was already
     checked by sgb_update_file above. */
  if(sgb_romprops.has_sgb && !file_exists(SGBFW)) {
    return load_abort_missing(flags, MENU_ERR_SUPPLFILE, path_leaf(SGBFW));
  }
  /* A non-combo file too small to be a real ROM would still ACK the SNES out of
     game_handshake and then stream nothing, desyncing the handshake. Abort here
     (clean NACK while the SNES is still parked) instead of half-booting. */
  if(!(flags & LOADROM_WITH_COMBO) && filesize < 1024) {
    return load_abort_missing(flags, MENU_ERR_FS, path_leaf((const char*)filename));
  }
  /* Experimental console cores, asked LAST: everything the load needs is known to be on
     the card, so the warning is never followed by a missing-file popup. */
  if(load_is_experimental() && !load_confirm_experimental()) {
    return load_abort_missing(flags, MENU_ERR_EXPCANCEL, "");
  }
  /* Prerequisites OK -> committed to the load.  The menu SFX teardown itself is
     deferred further, to just before the FPGA reconfig below -- see there. */
  return 1;
}

/* Swap the FPGA core in for this game.  The SNES is parked in game_handshake and
   the menu SFX teardown is deliberately deferred to here -- see inside. */
static void load_reconfigure_fpga(const load_ctx_t *c) {
#if RECORE_PSRAM_KEEP
  uint32_t base_addr = c->base_addr;   /* only the fingerprint check below reads it */
#endif
  uint8_t  flags     = c->flags;
  /* reconfigure FPGA if necessary */
  if(flags & LOADROM_WAIT_SNES) {
    printf("Checking if ok to reconfigure...");
    while(snes_get_mcu_cmd() != SNES_CMD_FPGA_RECONF);
    printf("OK.\n");
    /* Tear down the menu SFX HERE, not back at the commit point.  The wait above
       IS the iris animation running on the SNES (~0.6 s), so letting the DAC keep
       streaming across it gives the confirm blip its full length for free.  Killing
       it at the commit point instead used to be masked by the Recents SD write
       sitting on the critical path; with that moved off, the sound got chopped.
       This is the LATEST safe point: fpga_pgm() below reconfigures the FPGA out
       from under the sfxdma engine, which would leave the DAC stuck.
       LOADROM_WAIT_SNES implies a game load (a menu load never sets it), so the
       menu's own reload does not come through here. */
    menu_sfx_shutdown();
  }
  const uint8_t *base_core = load_base_core(c);
#ifdef CONFIG_MK2
  /* the FPGA holds the other flavour of the base core: it has to be swapped */
  uint8_t base_swap = fpga_config != base_core
                      && (fpga_config == FPGA_BASE || fpga_config == FPGA_BASEX
                          || fpga_config == FPGA_BSX);
#else
  const uint8_t base_swap = 0;
#endif
  if(romprops.fpga_conf || (flags & LOADROM_WITH_FPGA) || base_swap) {
    const uint8_t *fpga_conf = romprops.fpga_conf ? load_chip_core() : base_core;
    printf("reconfigure FPGA with %s...\n", fpga_conf);
    nes_dbg_log("PRE_PGM");            /* nesdbg: no-op fora de um load .nes */
    fpga_pgm((uint8_t*)fpga_conf);
    /* nesdbg: POST_PGM + deteccao da falha SILENCIOSA do fpga_pgm (void; em
       erro de open retorna sem reconfigurar nem atualizar fpga_config) ->
       latcha o skip limpo do load NES em vez de deixar o 1o FPGA_WAIT_RDY
       wedgar a MCU.  Ver nes.c (anti-wedge). */
    nes_dbg_post_pgm(fpga_conf);
    fpga_set_features(c->fpga_features_preload);
  }
#if RECORE_PSRAM_KEEP
  /* verify the patched image survived the reconfig; on mismatch fall back to re-stream+re-patch */
  if(ips_recore_active && ips_recore_skip_restream) {
    if(recore_rom_fingerprint(base_addr + romprops.load_address, ips_recore_romsize)
         != ips_recore_fingerprint) {
      printf("recore: image did not survive -> re-stream + re-patch\n");
      ips_recore_skip_restream = 0;
      ips_pending_index = ips_recore_saved_idx;
      sram_writebyte(0x52, 0xFF072DL);            /* breadcrumb: fallback */
    } else {
      printf("recore: image survived -> boot in place\n");
      sram_writebyte(0x51, 0xFF072DL);            /* breadcrumb: skip */
    }
  }
#endif
}
uint32_t load_rom(uint8_t* filename, uint32_t base_addr, uint8_t flags) {
  /* Zero-initialised: a field no phase writes on this path (file_offset outside a
     combo load) has to read back as 0. */
  load_ctx_t c = { .filename  = filename,
                   .base_addr = base_addr,
                   .flags     = flags,
                   .is_menu   = (filename == (uint8_t*)MENU_FILENAME
                                 || filename == (uint8_t*)ONBOARDING_FILENAME) };
  tick_t ticksstart = getticks();

  dirindex_drop();                    /* the ROM area holds the directory index in menu mode */
  /* A card module still open belongs to what ran before this load: a session module (the
     SPC7110 RTC) must stop before the core changes under it, and a menu module's screen
     is gone. */
  module_drop();
  /* An internet radio session also belongs to what ran before: a load that is not the menu's own
     (a BOOT or a MENU_RESET by USB) must not leave the host writing PCM into the ROM area. */
  if(radio_active()) { menu_sfx_stop(); radio_shutdown(); }
#ifndef CONFIG_MK2
  nesave_detach();                    /* the previous game's battery must not follow this load */
#endif

  /* NB: menu SFX teardown (menu_sfx_shutdown) is deferred all the way down to just
     before the FPGA reconfig, past the prerequisite check AND past the 0x55 that
     releases the SNES.  Two reasons: an aborted game load (missing chip BIOS ->
     NACK -> back to menu) must leave the menu sound intact, and the confirm blip
     gets to play across the SNES-side iris animation instead of being cut off. */

  /* Per-game settings (gameopt.h): from here to the next load CFG holds the game's values
     over the globals -- identification (smc_id, gbc_id...), the cores' feature bits, the
     hooks, the savestates and the console players all read CFG after this point.  BEFORE
     load_open: reading the file goes through file_handle, which from load_open on holds
     the ROM being streamed.  Keyed off the game as picked (filename here, before a console
     player takes its place) and current_ips_srm_source (its patch), like its saves.  Not on
     the recore reload: the same game, and CFG already holds its values. */
  if(!ips_recore_active) {
    gameopt_restore();
    if(!c.is_menu) gameopt_apply(game_sidecar_src(filename));
    /* Link Play (netblk.h, LPARM): a host armed the mode for this load; over the game's values */
    linkplay_load(c.is_menu);
  }

  if(!load_open(&c)) return 0;

  if(!load_stage_consoles(&c)) return 0;

  if(!load_identify(&c)) return 0;

  c.fpga_features_preload = romprops.fpga_features | FEAT_CMD_UNLOCK | FEAT_2100_LIMIT_NONE;
  if(c.is_menu) {
    printf("Setting menu features...");
    fpga_set_features(c.fpga_features_preload);
    printf("OK.\n");
  }
  /* Gated at the call site: this is the difference between a menu load and a game
     load, and between pass 1 and the recore reload. */
  if(!c.is_menu && (flags & LOADROM_WAIT_SNES) && !load_check_prereqs(&c)) return 0;
  /* the game is going to run: the clipboard's names in $E1.. are about to be its save RAM */
  if(!c.is_menu) {
    fileman_forget();
    sram_writelong(0, SRAM_CLOUDIDX_ADDR);   /* the host's CLOUDIDX (netblk.h) is save RAM from here */
    sram_writeshort(0, SRAM_RALOOK_ADDR);    /* ... and so is the list it looked up for the game info screen */
    /* ... and the line it answered that screen with (WIFI_OP_RA_GAME) is of before this game: the
       queue's block outlives the game, and the menu would show the old count over a list that is gone */
    sram_writebyte(0, SRAM_WIFI_ADDR + WQ_ANS + WQ_A_RG_MAGIC);
  }
  if(flags & LOADROM_WAIT_SNES) {
    printf("Setting cmd=0x55...");
    snes_set_snes_cmd(0x55);
    printf("OK.\n");
  }
  load_reconfigure_fpga(&c);
  load_stream(&c);

  /* Single-pass recore (optimization): decide a cartridge-type change RIGHT AFTER
     the stream, BEFORE the expensive tail (BSX/features/SaveRAM CRC/init 196KB
     memset).  A chip-converting BPS (e.g. SMW->SA-1) does fpga_pgm under the new
     core, which WIPES the PSRAM -> all that tail work is thrown away and redone in
     pass 2.  Probing the patched header here lets us recore + apply the patch ONCE,
     skipping the whole wasted pass-1 tail.  The post-patch smc re-detect (further
     down) stays as the safety net, so a probe miss only costs time, never
     correctness. */
  /* RECORE_PSRAM_KEEP disables this shortcut so pass 1 patches under the base core
     (the post-patch trigger then does the copier-swap reload). */
#if !RECORE_PSRAM_KEEP
  if(ips_pending_index > 0 && !ips_recore_active) {
    uint32_t probe_scratch = 0;
    uint32_t probe_tgt = bps_probe_header(SRAM_IPS_LIST_ADDR, ips_pending_index,
                                          SRAM_ROM_ADDR + romprops.load_address,
                                          romprops.romsize_bytes,
                                          PATCH_PROBE_HEADER_LIMIT, &probe_scratch);
    if(probe_tgt) {
      smc_id_sdram_window(&ips_recore_props, probe_scratch, probe_tgt,
                          PATCH_PROBE_HEADER_LIMIT);
      const uint8_t* core_now = romprops.fpga_conf ? romprops.fpga_conf : FPGA_BASE;
      const uint8_t* core_new = ips_recore_props.fpga_conf ? ips_recore_props.fpga_conf
                                                           : FPGA_BASE;
      if(core_new != core_now) {
        printf("IPS: single-pass recore -> reload under correct core (skip wasted tail)\n");
        ips_recore_active = 1;
        uint32_t r = load_rom(c.filename, base_addr,
                              (flags & ~LOADROM_WAIT_SNES) | LOADROM_WITH_RESET);
        ips_recore_active = 0;
        /* ...unless this is an export, which owns the reset itself (see the
           rom_export_active gate at the tail of load_rom): releasing the SNES
           there would boot whatever half-staged image is in PSRAM. */
        if(!r && !rom_export_active) deassert_reset();
        return r;
      }
    }
  }
#endif

  load_stage_bios(c.filename, ticksstart);
  /* BS-X: a host on the USB port that plays the broadcast writes the page window now, before
     the Town boots and reads its Channel Map (netblk.h, "BS-X"); bounded */
  if(romprops.mapper_id == 3 && (flags & LOADROM_WAIT_SNES) && !ips_recore_active) netblk_bsx_wait();
  load_setup_masks(&c);
  readled(0);

  printf("gsu=%x sa1=%x srambase=%lx sramsize=%lx\n", romprops.has_gsu, romprops.has_sa1, romprops.srambase, romprops.sramsize_bytes);
  if(flags & LOADROM_WITH_SRAM) load_saveram(&c);

  load_bs_pack_slot(&c);

  printf("check MSU...");
  romprops.has_msu1 = 0;
#ifdef CONFIG_MK2
  /* The Spartan-3 SPC7110 core has no audio DAC, so MSU-1 is not offered for that
     chip on the Mk.II.  The check must be SKIPPED, not undone afterwards: msu1_check()
     raises FEAT_MSU1 itself and leaves the .msu open with a link map.
     The FX3 variant of the GSU core (fpga_gsu3.bit) trades the DAC for the FX3
     logic, so FX3 carts get the same treatment; classic GSU keeps MSU-1. */
  if(!romprops.has_spc7110 && !romprops.has_fx3)
#endif
  /* The NES core has no MSU-1 data buffer (MSU_DATA is off in sd2snes_nes/config.vh):
     a .msu next to a .nes must not send the game to msu1_loop with a dead MSU-1. */
  if(!nes_romprops.has_nes && msu1_check(c.filename)) {
    romprops.fpga_features |= FEAT_MSU1;
    romprops.has_msu1 = 1;
  }
  /* Xeno Crisis: the soft CPU drives the MSU-1 (the SNES never sees it), so only the
     MCU's side of it is kept -- has_msu1 still sends the game to msu1_loop */
  if(romprops.has_xc) romprops.fpga_features &= ~FEAT_MSU1;
  printf("done\n");

  load_set_features(&c);

  if(flags & LOADROM_WAIT_SNES) {
    while(snes_get_mcu_cmd() != SNES_CMD_RESET) cli_entrycheck();
  }

  set_mapper(sgb_romprops.has_sgb ? sgb_romprops.mapper_id : romprops.mapper_id);

  if (romprops.has_combo) {
    static uint32_t combo_srambase = 0;
    static uint32_t combo_sramsize_bytes = 0;
  
    // set version number
    snescmd_writebyte(COMBO_VERSION, SNESCMD_COMBO_VERSION);
  
    if (flags & LOADROM_WITH_COMBO) {
      // restore proper bounds
      romprops.srambase = combo_srambase;
      romprops.sramsize_bytes = combo_sramsize_bytes;
    } else {
      // base ROM.
      // set base unlock features.
      snescmd_writebyte(0x1, SNESCMD_MAP);
      // record the saveram properties
      combo_srambase = romprops.srambase;
      combo_sramsize_bytes = romprops.sramsize_bytes;
    }

    // enable use of the DMA unit
    romprops.fpga_features |= FEAT_DMA1;
  }

//printf("%04lx\n", romprops.header_address + ((void*)&romprops.header.vect_irq16 - (void*)&romprops.header));
  if(flags & (LOADROM_WITH_RESET|LOADROM_WAIT_SNES)) {
    assert_reset();
    init(c.filename);
    /* Apply IPS patch to the ROM in SRAM while the SNES is in hardware reset.
       ips_pending_index is set by the CMD_LOADROM handler in main.c before
       calling load_rom().  We consume+clear it here. */
    uint8_t saved_ips_idx = ips_pending_index; /* for recore reload */
    uint8_t patch_ok = 0;                      /* patch_apply succeeded */
    if(ips_pending_index > 0) patch_ok = load_apply_patch(&c);

    /* Did the patch change the cartridge type?  See load_patch_needs_recore. */
    if(saved_ips_idx && patch_ok && !ips_recore_active
       && load_patch_needs_recore(&c, saved_ips_idx)) {
      /* Keep the SNES held in hardware reset across the reload (do NOT
         deassert here): the SNES handshake already completed on this pass, so
         we drop LOADROM_WAIT_SNES and let fpga_pgm reconfigure the FPGA while
         the SNES is safely in reset.  The recursive call ends with its own
         deassert_reset(), releasing the SNES into the correctly-cored game.
         NOTE: on the recursive pass the global (un-timeout'd) sram_* writes to
         SaveRAM/BWRAM (0xE00000) run under the chip core; they complete only
         because a fresh fpga_pgm powers up SNES_DEADr=1 and the SNES stays in
         reset the whole time, so the chip-core RAM arbiter grants the MCU
         every cycle.  Do not deassert before the reload or those would hang. */
      uint32_t r = load_rom(c.filename, base_addr,
                            (flags & ~LOADROM_WAIT_SNES) | LOADROM_WITH_RESET);
      ips_recore_active = 0;
#if RECORE_PSRAM_KEEP
      ips_recore_skip_restream = 0;
#endif
      /* If the reload aborted early (before its own deassert_reset), the SNES
         is still held in reset from this pass — release it so the console is
         never left frozen with the MCU alive.  EXCEPT during an export: there
         the caller keeps the SNES in reset on purpose and cold-boots the menu
         right after, so releasing it would run the half-staged PSRAM image over
         the teardown (see rom_export_active at the tail of load_rom). */
      if(!r && !rom_export_active) deassert_reset();
      return r;
    }
    /* CMD_EXPORT_PATCHED_ROM wants the patched image sitting still in PSRAM so it
       can be streamed to the card; letting the SNES run would have it executing a
       ROM that is about to be replaced by the menu reload anyway. */
    if(!rom_export_active) deassert_reset();
  }
  // loading a new rom implies the previous crc is no longer valid
  sram_crc_valid = romprops.has_combo ? 1 : 0;
  sram_crc_init = 1;
  sram_crc_romsize = c.filesize - romprops.offset;

  nes_dbg_log("DONE");                 /* nesdbg: no-op fora de um load .nes */
  return (uint32_t)c.filesize;
}

void assert_reset() {
  printf("resetting SNES\n");
  fpga_dspx_reset(1);
  snes_reset(1);
  if(STS.is_u16 && (STS.u16_cfg & 0x01)) {
    delay_ms(60*SNES_RESET_PULSELEN_MS);
  } else {
    delay_ms(SNES_RESET_PULSELEN_MS);
  }
}

void init(uint8_t *filename) {
  snescmd_prepare_nmihook();
  /* ResetPatch coexists with in-game savestates: the "resume lands on the
     title" bug once blamed on the live reset-hook body was really a STALE
     CS_STATE ($FE100C, PSRAM survives resets/power-cycles) making the resume
     wait fall through early -- fixed by zeroing it on every game load in
     savestate_program().  Probed on hardware: with the body live, 5/5 clean
     resumes and the reset-loop path never fires during a resume. */
  if (CFG.reset_patch) snescmd_writebyte(0, SNESCMD_RESET_HOOK+1);
  /* Xeno Crisis: the soft CPU's image covers the PSRAM where the cheat records, the in-game
     menu and its staging live (xc.c), and the xc cores have no hooks, cheat engine or
     savestates.  Staging any of them would overwrite the game. */
  uint8_t staged = !romprops.has_xc;
  if(staged) cheat_yaml_load(filename);
// XXX    cheat_yaml_save(filename);
  /* Stage the in-game TAB menu bin (igmenu.bin) into PSRAM $C2 for real game loads
     only (not a menu reload -- the $C2 dir buffer is the menu's own scratch there).
     Bounded + fail-safe: a missing/bad bin just leaves IGMENU_GATE 0 (single-tab). */
  /* Drop any RAM-trainer session and its pins on EVERY load, the menu included: the
     cheat_program() below emits frozen pins into the NMI hook, and a stale one from the
     previous game must never reach the menu or the next ROM. */
  trainer_stage();
  if (staged && filename != (uint8_t *)MENU_FILENAME) {
    igmenu_stage();
    /* Stage the SAVES-tab status block for the in-game menu (game load only). */
    saveinfo_stage(filename);
    /* and the game options screen's (Y at the tab bar); the in-game readers of the CFG
       block (the HELP screen's combos, the STATES tab) see the game's values */
    gameopt_stage(GAMEOPT_RES_OK);
    cfg_load_to_menu();
    /* Stage the in-game MANUAL-tab meta (<rom>.man header/index -> MANUAL_META $FF0760).
       Bounded + fail-safe: absent/bad/CFG-off just leaves the tab "not found".
       INVARIANT -- the game load MUST keep calling the NON-cached manual_stage_meta():
       it is the one that zeroes IGMENU_PERSIST_MAGIC_ADDR ($F4819E). The menu-side viewer
       (snes/manhost.a65, X on the game-info screen) WRITES that magic when it closes, so
       switching this call to manual_stage_meta_cached() would let a reading position picked
       in the MENU leak into the in-game GUIDES tab of whatever game boots next. */
    manual_stage_meta(filename);
  }
  if(staged) {
#ifdef CONFIG_RA_SNAP
    ra_snap_reset();   /* hardcore is decided here, before the two below arm anything */
#endif
    cheat_program();
    savestate_program();
  }
#ifdef CONFIG_RA_SNAP
  else ra_hardcore = ra_off = ra_hook_forced = 0;   /* no hooks to lock down, and no capture either */
#endif
  fpga_set_features(romprops.fpga_features);
  fpga_reset_srtc_state();
  snes_set_mcu_cmd(0);
  // init save state region - VRAM, APURAM, CGRAM, OAM only
  sram_memset(0xF70000, 0x30000, 0);
  /* image and save are in place: the soft CPU starts with the SNES */
  if(romprops.has_xc) xc_run(romprops.has_msu1);
}

void deassert_reset() {
  /* PSRAM-patched ROM cheats are applied HERE, the single choke point after
     every image mutation (stream, IPS/BPS patch, recore) and before the SNES
     runs -- applying earlier (init) would be overwritten by a pending patch.
     No-op unless the PSRAM-patch cheat mode is active (mk2 SA-1). */
  cheat_rom_psram_apply();
  snes_reset(0);
  fpga_dspx_reset(0);
  // handle reset loop from hook
  snes_reset_loop();
}

uint32_t load_sram_offload(uint8_t* filename, uint32_t base_addr, uint8_t flags) {
  set_mcu_addr(base_addr);
  UINT bytes_read;
  DWORD filesize;
  file_open(filename, FA_READ);
  filesize = file_handle.fsize;
  if(file_res) return 0;
  if(flags & LOADRAM_AUTOSKIP_HEADER) {
    if((filesize & 0xffff) == 0x200) {
      ff_sd_offload=1;
      f_lseek(&file_handle, 0x200L);
      printf("load_sram_offload: skipping 512b header\n");
    }
  }
  if(file_res) return 0;
  for(;;) {
    ff_sd_offload=1;
    sd_offload_tgt=0;
    bytes_read = file_read();
    if (file_res || !bytes_read) break;
  }
  file_close();
  return (uint32_t)filesize;
}

/* forward decl: the slot-aware .srm namer is defined below (near append_save_basename),
   but migrate_and_load_srm (here) is the first user. */
static int  append_srm_name(char *buf, size_t buflen, uint8_t *filename, uint8_t slot);

/* One file into the Link Play window (linkplay_stage): LP_SV_STAGED, LP_SV_NOFILE (it is not
   there), LP_SV_ERROR (the card failed, the file was short). */
static uint8_t lp_stage_file(const char *name, uint32_t n) {
  uint8_t res = LP_SV_ERROR;
  file_open((uint8_t*)name, FA_READ);
  if(!file_res) {
    uint32_t k = f_size(&file_handle);
    if(psram_stream(&file_handle, SRAM_LP_SAVE_ADDR, k < n ? k : n, NULL)) res = LP_SV_STAGED;
    file_close();
  } else if(file_res == FR_NO_FILE || file_res == FR_NO_PATH) {
    res = LP_SV_NOFILE;
  }
  return res;
}

/* Link Play (netblk.h, LPARM): the session's RAM is the host's fill, never the user's save, and
   with LP_F_SAVE the game's Link Play save (<stem>.lp.srm, SRM_SLOT_LP) goes to the window the
   hosts share the session's save from (SRAM_LP_SAVE_ADDR) -- or, while the game has none yet,
   the save of its active slot, as a load out of the mode would read it: the Link Play save
   starts from the player's own.  The card is only read: no old-place migration, and every way the
   read can go wrong but the files' absence is an error, never "no save" (a session that starts
   from a blank RAM writes it over the Link Play save at its end).  The live slot of the load is
   then the Link Play save's, whatever the host does: the four slots never see the session.  Here,
   where every battery load passes. */
static __attribute__((noinline)) void linkplay_stage(uint8_t* filename, char *name) {
  uint8_t res = LP_SV_NONE;
  uint32_t n = romprops.ramsize_bytes, crc = 0;
  linkplay_fill();
  if(linkplay_stage_wanted()) {
    res = LP_SV_NOSAVE;
    if(lp_stageable(romprops.sramsize_bytes, n, romprops.has_sufami)) {
      menu_sfx_stop();                        /* the window is the menu's effects' (memmap.h) */
      menu_sfx_forget();
      sram_memset(SRAM_LP_SAVE_ADDR, n, romprops.has_gsu ? 0x00 : 0xFF);   /* a fresh RAM, as load_saveram's */
      res = LP_SV_ERROR;
      if(append_srm_name(name, 256, filename, SRM_SLOT_LP) >= 0
         && (res = lp_stage_file(name, n)) == LP_SV_NOFILE
         && append_srm_name(name, 256, filename, srm_slot) >= 0) {
        res = lp_stage_file(name, n);
        if(res == LP_SV_NOFILE) {
          /* none where saves are kept; one still at its old place next to the ROM (slot 0 only ever
             moves) is a save all the same: not moved here, and not taken for "no save" either */
          char *dot;
          strlcpy_nul(name, (const char*)filename, 256);
          dot = strrchr(name, '.');
          if(!srm_slot && dot && dot - name < 256 - 5) {
            strcpy(dot, ".srm");
            if(file_exists(name)) res = LP_SV_ERROR;
          }
        }
      }
      file_res = FR_OK;                       /* a save the mode does not load is no error of the load */
      crc = crc32_finalize(calc_sram_crc_raw(SRAM_LP_SAVE_ADDR, n, crc32_init()));
    }
  }
  linkplay_staged(res, n, crc);
}

uint32_t migrate_and_load_srm(uint8_t* filename, uint32_t base_addr) {
  /* Resolve the active slot from the sidecar ONCE per game load; this sets the
     immutable session slot (srm_slot) that every save path below routes through
     (a Link Play session's end too: linkplay_keep_due). */
  uint8_t srmfile[256];
  srm_slot_load(filename);
  if(linkplay_on) {
    linkplay_stage(filename, (char*)srmfile);
    srm_slot = SRM_SLOT_LP;                 /* after the stage: its seed is the active slot */
    return 1;
  }
  /* When a patched load is active, derive the .srm name from the IPS file
     path instead of the ROM filename so each patch gets its own save.  The
     slot suffix (".srm" / ".0N.srm") is applied on top by append_srm_name. */
  append_srm_name((char*)srmfile, sizeof(srmfile), filename, srm_slot);
  printf("SRM file: %s\n", srmfile);

  uint32_t filesize;
  /* check for SRM file in new centralized sram folder */
  filesize = load_sram(srmfile, base_addr);
  if(file_res) {
    if(current_ips_srm_source[0]) {
      /* No old-style migration for patched ROMs; a missing save is fine. */
      return 0;
    }
    /* Old-style migration (move <rom>.srm from the ROM folder) only applies to the
       legacy slot 0 name -- slots 2-4 never existed in the old layout. */
    if(srm_slot != 0) return 0;
    /* try to move SRM file from old place to new one and to load again */
    char *dot = strrchr((char*)filename, (int)'.');
    if(!dot) return 0;   /* ROM name has no extension: nothing to migrate (a missing save is fine) */
    strcpy(dot, ".srm");
    printf("%s not found, trying to load and migrate %s...\n", srmfile, filename);
    /* the bucket must exist before the rename target can be created */
    path_asset_mkdir((char*)srmfile);
    f_rename((TCHAR*)filename, (TCHAR*)srmfile);
    filesize = load_sram(srmfile, base_addr);
    if(file_res) {
      print_fresult(file_res, "migrate_and_load_sram: could not open %s\n", srmfile);
      return 0;
    }
  }
  return (uint32_t)filesize;
}

uint32_t load_sram(uint8_t* filename, uint32_t base_addr) {
  UINT bytes_read;
  DWORD filesize;

  set_mcu_addr(base_addr);
  file_open((uint8_t*)filename, FA_READ);
  filesize = file_handle.fsize;
  if(file_res) {
    printf("load_sram: could not open %s, res=%d\n", filename, file_res);
    return 0;
  }
  for(;;) {
    bytes_read = file_read();
    if (file_res || !bytes_read) break;
    FPGA_SELECT();
    FPGA_TX_BYTE(0x98);
    for(int j=0; j<bytes_read; j++) {
      FPGA_TX_BYTE(file_buf[j]);
      FPGA_WAIT_RDY_INLINE();
    }
    FPGA_DESELECT();
  }
  file_close();
  return (uint32_t)filesize;
}

uint32_t load_sram_rle(uint8_t* filename, uint32_t base_addr) {
  uint8_t data;
  set_mcu_addr(base_addr);
  DWORD filesize;
  file_open(filename, FA_READ);
  filesize = file_handle.fsize;
  if(file_res) return 0;
  FPGA_SELECT();
  FPGA_TX_BYTE(0x98);
  for(;;) {
    data = rle_file_getc();
    if (file_res || file_status) break;
    FPGA_TX_BYTE(data);
    FPGA_WAIT_RDY_INLINE();
  }
  FPGA_DESELECT();
  file_close();
  return (uint32_t)filesize;
}

static uint32_t bootrle_n;
static void bootrle_out(uint8_t data) {
  FPGA_TX_BYTE(data);
  FPGA_WAIT_RDY_INLINE();
  bootrle_n++;
}
uint32_t load_bootrle(uint32_t base_addr) {
  extern uint32_t ptrcache[];
#ifdef CONFIG_MK2
  /* Mk.II: the program is a card file next to fpga_mini.bit, which this screen already
     needs (no card = no boot display on this board anyway).  It is read whole into the
     module block right after the 8 KB ZX0 window and must be the exact file this build
     made (size + CRC): missing, short or stale returns 0, and the caller keeps the SNES
     in reset and signals it on the LED. */
  uint8_t *src = (uint8_t *)ptrcache + 8192;
  uint32_t crc = crc32_init(), i;
  UINT br = 0;
  module_gate(0);                   /* ptrcache is the ZX0 window (8 KB, see fpga_rompgm) */
  ovl_forget();
  file_open((const uint8_t *)"/sd2snes/bootscr.img", FA_READ);
  if(file_res) return 0;
  if(file_handle.fsize != BOOTSCR_SIZE || BOOTSCR_SIZE > 0x20080000UL - (uint32_t)src
     || f_read(&file_handle, src, BOOTSCR_SIZE, &br) != FR_OK || br != BOOTSCR_SIZE) {
    file_close();
    return 0;
  }
  file_close();
  for(i = 0; i < BOOTSCR_SIZE; i++) crc = crc32_update(crc, src[i]);
  if(crc32_finalize(crc) != BOOTSCR_CRC) return 0;
  set_mcu_addr(base_addr);
  bootrle_n = 0;
#else
  const uint8_t *src = bootzx0;
  set_mcu_addr(base_addr);
  bootrle_n = 0;
  module_gate(0);                   /* ptrcache is the ZX0 window (8 KB, see fpga_rompgm) */
  ovl_forget();
#endif
  FPGA_SELECT();
  FPGA_TX_BYTE(0x98);
  zx0_stream(src, (uint8_t *)ptrcache, 8191, bootrle_out);
  FPGA_DESELECT();
  return bootrle_n;
}

/* Build the bucketed SD save path "/sd2snes/saves/[<ns>/]<BB>/<stem><ext>" into buf, honoring an active
   IPS/BPS patch source -- shared by the .srm/.slot/.mpk paths so they can't drift.
   The bucket AND the stem come from the same `src`, so a patched game's saves and savestates
   always land in the same bucket (path_asset enforces this by taking one string).
   NOTE the patch pick is only valid DURING A LOAD: current_ips_srm_source survives into the menu
   loop, so main.c's delete-SRM must NOT come through here (it resolves its own source). */
static int append_save_basename(char *buf, size_t buflen, uint8_t *filename, const char *ext) {
  const uint8_t *src = current_ips_srm_source[0] ? current_ips_srm_source : filename;
  return path_asset(buf, (int)buflen, SAVE_BASEDIR, (const char*)src, ext);
}

/* ---- Multi-slot battery SRAM (CICLO 2) ---------------------------------------
   The LIVE session slot (srm_slot) is set once at game load (srm_slot_load, called
   from migrate_and_load_srm) and is IMMUTABLE for the session, so all five save
   paths route through save_srm -> append_srm_name(srm_slot) with a slot that can
   never change mid-session -> an in-game slot switch (which only rewrites the
   sidecar, consumed on the NEXT load) can never misroute an autosave.  With
   CFG.enable_sram_slots OFF everything collapses to the legacy <stem>.srm.        */
uint8_t srm_slot = 0;      /* live session slot (naming); IMMUTABLE until next game load */
uint8_t srm_slot_sel = 0;  /* selected/next slot (== sidecar); == srm_slot at load, updated by SET */

/* Slot extension: slot 0 -> ".srm" (legacy, byte-identical); slot 1..3 -> ".0N.srm"
   (N = slot+1, the UI number 2..4).  Zero-padded to unify with the .man naming.
   Built by hand (not snprintf) to keep the tiny fixed field clear of the
   -Wformat-truncation heuristic; valid while SRM_SLOT_COUNT stays single-digit. */
_Static_assert(SRM_SLOT_COUNT <= 9, "srm_slot_ext ('.0N.srm') assumes a single-digit slot number");
void srm_slot_ext(char *ext, size_t extlen, uint8_t slot) {
  if(slot == 0 || extlen < 8) {
    strncpy(ext, ".srm", extlen);
  } else if(slot == SRM_SLOT_LP) {
    strcpy(ext, ".lp.srm");
  } else {
    ext[0] = '.'; ext[1] = '0'; ext[2] = (char)('0' + slot + 1);
    ext[3] = '.'; ext[4] = 's'; ext[5] = 'r'; ext[6] = 'm'; ext[7] = 0;
  }
  ext[extlen - 1] = 0;
}

/* patch-aware (append_save_basename) SD path for a given slot, into buf (>= 256) */
static int append_srm_name(char *buf, size_t buflen, uint8_t *filename, uint8_t slot) {
  char ext[8];
  srm_slot_ext(ext, sizeof(ext), slot);
  return append_save_basename(buf, buflen, filename, ext);
}

/* The saves of a game are keyed off its PATCH when a patched load is active (see
   append_save_basename). */
static const char *save_src(uint8_t *filename) {
  return current_ips_srm_source[0] ? (const char *)current_ips_srm_source : (const char *)filename;
}

const char *game_sidecar_src(uint8_t *filename) {
  return save_src(filename);
}

/* The slots a game starts with (the battery save's and the savestate's, 0..3; 0xff = none):
   SaveGameSlot / SaveStateSlot of the game's per-game file, keyed like the .srm
   (gameopt.h, which also reads the .slot sidecar of before). */
#define slot_sidecar_read  gameopt_slots
#define slot_sidecar_write gameopt_slots_set

/* Slot-aware .srm path for the load that is starting.  Unlike migrate_and_load_srm this
   never renames a <rom>.srm out of the ROM's folder (that path rewrites `filename` in
   place, which would drop the nes/ namespace from every later save). */
int srm_path_for_load(char *buf, size_t buflen, uint8_t *filename) {
  srm_slot_load(filename);
  return append_srm_name(buf, buflen, filename, srm_slot);
}

/* Same name for the write side (the live slot, as save_srm uses it), with the folder created.
   Lets a caller write the file with its own bounded FPGA reads instead of save_sram's. */
int srm_path_for_save(char *buf, size_t buflen, uint8_t *filename) {
  if(append_srm_name(buf, buflen, filename, srm_slot) < 0) return -1;
  path_asset_mkdir(buf);                    /* create only AFTER the name exists */
  return 0;
}

void srm_slot_load(uint8_t *filename) {
  uint8_t srm, ss;
  srm_slot = 0;
  srm_slot_sel = 0;
  if(!CFG.enable_sram_slots) return;   /* OFF -> forced slot 0, no I/O */
  slot_sidecar_read(save_src(filename), &srm, &ss);
  if(srm != 0xff) srm_slot = srm_slot_sel = srm;
}

void srm_slot_save(uint8_t *filename, uint8_t slot) {
  uint8_t srm, ss;
  if(slot >= SRM_SLOT_COUNT) slot = 0;
  slot_sidecar_read(save_src(filename), &srm, &ss);   /* keep the savestate slot */
  slot_sidecar_write(save_src(filename), slot, ss);
  srm_slot_sel = slot;   /* NEVER touch the live srm_slot -- applies on the next load */
}

/* The savestate slot a game starts with (0..3), from its per-game file; src = the
   savestates' key (ss_base in savestate.c). */
uint8_t slot_sidecar_state(const char *src) {
  uint8_t srm, ss;
  slot_sidecar_read(src, &srm, &ss);
  return ss == 0xff ? 0 : ss;
}

/* ...and set it (0..3), keeping the battery-save byte. */
void slot_sidecar_state_set(const char *src, uint8_t ss) {
  uint8_t srm, old;
  slot_sidecar_read(src, &srm, &old);
  slot_sidecar_write(src, srm, ss);
}

/* ---- The saves screen (SAVES_BLK, src/memmap.h) -------------------------------------
   One block for the menu's saves screen and the in-game SAVES tab: per slot, whether the
   file exists, its date and its size, as text the menu prints as is.  The date follows
   the menu language like the clock does (snes/time.a65 time_date_sep, lockstep below). */
_Static_assert(SAVES_BLK_SIZE == 296, "SAVES_BLK: memmap.h reserves 296 B");
_Static_assert(SAVES_E_SIZE + SAVES_SIZE_LEN <= SAVES_E_CLOUD && SAVES_E_DATE + SAVES_DATE_LEN <= SAVES_E_SIZE
               && SAVES_E_CLOUD < SAVES_E_FDATE && SAVES_E_FTIME + 2 <= SAVES_ENTRY_SIZE,
               "SAVES_BLK entry fields overlap");
static const uint8_t saves_date_fmt[] = {   /* bit 7 = day first, bit 6 = year first; low 6 bits = separator */
  0x2f, 0xaf, 0xaf, 0xae, 0xaf, 0xaf, 0xae, 0xad, 0x6f, 0x2f
};

/* The file of slot `slot` (0..3, SAVES_SLOT_LP) of `kind` for the saves keyed off src; -1 = no name. */
int saves_path(char *p, int n, const char *src, uint8_t kind, uint8_t slot) {
  char ext[10];
  if(kind == SAVES_KIND_SRM) {
    srm_slot_ext(ext, sizeof(ext), slot);
    return path_asset(p, n, SAVE_BASEDIR, src, ext);
  }
  ext[0] = '0'; ext[1] = '1' + slot;          /* "<stem>0N.state", as savestate.c names it */
  memcpy(ext + 2, ".state", 7);
  return path_asset(p, n, SS_BASEDIR, src, ext);
}

/* Slot `slot` of `kind` into its SAVES_BLK entry (all zero when the file is absent, or
   when `on` is 0: a slot the options turn off).  The Link Play save's is the last entry. */
void saves_entry(const char *src, uint8_t kind, uint8_t slot, uint8_t on) {
  uint8_t e[SAVES_ENTRY_SIZE];
  char path[256];
  FILINFO fno;
  uint32_t sz = 0;
  uint8_t i = slot == SAVES_SLOT_LP ? SAVES_LP_INDEX : kind * SAVES_SLOTS + slot;
  memset(e, 0, sizeof(e));
  fno.lfname = NULL;
  if(on && saves_path(path, sizeof(path), src, kind, slot) >= 0
     && f_stat((TCHAR *)path, &fno) == FR_OK) {
    uint8_t f = saves_date_fmt[CFG.language < sizeof(saves_date_fmt) ? CFG.language : 0];
    unsigned d = fno.fdate & 0x1f, m = (fno.fdate >> 5) & 0x0f;
    sz = fno.fsize;
    e[SAVES_E_FLAGS] = SAVES_EF_EXISTS;
    memcpy(e + SAVES_E_FDATE, &fno.fdate, 2);   /* the raw FAT stamp, for the cloud column */
    memcpy(e + SAVES_E_FTIME, &fno.ftime, 2);
    /* FAT fdate [15:9] year-1980, [8:5] month, [4:0] day; ftime [15:11] hour, [10:5] min */
    unsigned y = 1980 + (fno.fdate >> 9);
    snprintf((char *)e + SAVES_E_DATE, SAVES_DATE_LEN,
             (f & 0x40) ? "%04u%c%02u%c%02u %02u:%02u" : "%02u%c%02u%c%04u %02u:%02u",
             (f & 0x40) ? y : (f & 0x80) ? d : m, f & 0x3f, (f & 0xc0) ? m : d, f & 0x3f,
             (f & 0x40) ? d : y, fno.ftime >> 11, (fno.ftime >> 5) & 0x3f);
    if(sz >= 1024) snprintf((char *)e + SAVES_E_SIZE, SAVES_SIZE_LEN, "%lu KB",
                            (unsigned long)((sz >> 10) > 9999 ? 9999 : (sz >> 10)));
    else snprintf((char *)e + SAVES_E_SIZE, SAVES_SIZE_LEN, "%lu B", (unsigned long)sz);
  }
  file_res = FR_OK;
  sram_writeblock(e, SRAM_SAVES_ADDR + SAVES_HDR_SIZE + i * SAVES_ENTRY_SIZE, sizeof(e));
  sram_writelong(sz, SRAM_SAVES_FSIZE_ADDR + i * 4);   /* the exact size, for the cloud column */
}

/* Publish SAVES_BLK for the saves keyed off src: the battery saves always, the savestates
   with `states` (the menu; in a game the block feeds the SAVES tab only, and the autosave
   that restages it should not pay for four more lookups).  A slot the options turn off
   stays empty.  The header goes last: the menu zeroes the magic before asking.  Returns
   the battery-save occupancy mask (bit i = slot i). */
uint8_t saves_stage(const char *src, uint8_t states, uint8_t result) {
  uint8_t h[SAVES_HDR_SIZE], mask = 0, srm, ss;
  memset(h, 0, sizeof(h));
  for(uint8_t s = 0; s < SAVES_SLOTS; s++) {
    saves_entry(src, SAVES_KIND_SRM, s, !s || CFG.enable_sram_slots);
    if(sram_readbyte(SRAM_SAVES_ADDR + SAVES_HDR_SIZE + s * SAVES_ENTRY_SIZE) & SAVES_EF_EXISTS)
      mask |= 1 << s;
    if(states) saves_entry(src, SAVES_KIND_STATE, s, !s || CFG.enable_savestate_slots);
  }
  slot_sidecar_read(src, &srm, &ss);
  h[SAVES_H_MAGIC] = 'S';
  h[SAVES_H_MAGIC + 1] = 'V';
  h[SAVES_H_VERSION] = SAVES_VERSION;
  h[SAVES_H_RESULT] = result;
  h[SAVES_H_SRM_SEL] = srm == 0xff ? 0 : srm;
  h[SAVES_H_SS_SEL] = ss == 0xff ? 0 : ss;
  h[SAVES_H_FLAGS] = (CFG.enable_sram_slots ? SAVES_HF_SRM_SLOTS : 0)
                   | (CFG.enable_savestate_slots ? SAVES_HF_SS_SLOTS : 0)
                   | (states ? SAVES_HF_STATES : 0);
  sram_writeblock(h, SRAM_SAVES_ADDR, sizeof(h));
  return mask;
}

/* is there a <rom>.mpk?  cheap f_stat that gates the ROM scan below */
static uint8_t bs_pack_exists(uint8_t *filename) {
  uint8_t bsfile[256];
  append_save_basename((char*)bsfile, sizeof(bsfile), filename, ".mpk");
  return file_exists((const char*)bsfile);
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

void save_srm(uint8_t* filename, uint32_t sram_size, uint32_t base_addr) {
    char srmfile[256];
    /* Link Play (netblk.h): the RAM is the session's, the file is the user's.  Here and not at
       the callers, so that no save site can miss it. */
    if(linkplay_on) return;
    /* Route through the immutable live session slot -- all five save sites
       (prepare_reset, in-game autosave x2, MSU autosave x2) inherit it for free
       and can never diverge. */
    if(append_srm_name(srmfile, sizeof(srmfile), filename, srm_slot) < 0) return;
    path_asset_mkdir(srmfile);                /* create only AFTER the name exists */
    if(save_battery((uint8_t*)srmfile, sram_size, base_addr))   /* in place: never a 0-byte .srm */
      netblk_saved(NB_SAVE_SRM, srm_slot + 1, srmfile);
}

/* Stage the in-game SAVES-tab status block ($FF0730, 48B, SRAM_SAVEINFO_ADDR) that the
   igmenu overlay reads.  Lives here (not igmenu.c) to reuse the private, patch-aware
   .srm path derivation (append_save_basename) + romprops, keeping the .srm name in
   lockstep with save_srm/migrate_and_load_srm.  Layout (memory.h): +0 flags
   (bit0 game-has-SRAM, bit1 .srm-on-card, bit2 autosave-on), +1 size str (16B ASCII
   NUL), +17 datetime str (24B ASCII NUL "YYYY-MM-DD HH:MM"), +41..47 reserved.
   ALWAYS writes the whole 48B block (never leave a previous game's info stale).
   Bounded + fail-safe: no SRAM -> empty block; any f_stat miss -> bit1=0, empty date. */
void saveinfo_stage(uint8_t *filename) {
  uint8_t blk[48];
  uint8_t flags = 0;
  uint8_t slotmask = 0;
  char *sizestr = (char *)&blk[1];    /* 16B field */
  char *datestr = (char *)&blk[17];   /* 24B field */

  memset(blk, 0, sizeof(blk));
  if(CFG.enable_autosave) flags |= 0x04;

  /* No battery SRAM -> game has no save; leave strings empty and stop (no f_stat). */
  if(romprops.sramsize_bytes) {
    uint32_t ssize = romprops.sramsize_bytes;
    flags |= 0x01;

    if(ssize >= 1024 && (ssize & 1023) == 0)
      snprintf(sizestr, 16, "%lu KB", (unsigned long)(ssize >> 10));
    else
      snprintf(sizestr, 16, "%lu B", (unsigned long)ssize);

    /* Derive the .srm path EXACTLY like save_srm (patch-aware) for the LIVE slot,
       then f_stat it -- the size/date shown is the slot the session boots/saves. */
    char srmfile[256];
    FILINFO fno;
    append_srm_name(srmfile, sizeof(srmfile), filename, srm_slot);
    fno.lfname = NULL;
    if(f_stat((TCHAR *)srmfile, &fno) == FR_OK) {
      flags |= 0x02;
      /* FAT fdate/ftime: fdate bits[15:9]=year-1980 [8:5]=mon(1..12) [4:0]=day;
         ftime bits[15:11]=hour [10:5]=min [4:0]=sec/2 (seconds not shown). */
      snprintf(datestr, 24, "%04u-%02u-%02u %02u:%02u",
               (unsigned)(1980 + (fno.fdate >> 9)),
               (unsigned)((fno.fdate >> 5) & 0x0F),
               (unsigned)(fno.fdate & 0x1F),
               (unsigned)(fno.ftime >> 11),
               (unsigned)((fno.ftime >> 5) & 0x3F));
    }

    /* Slot occupancy bitmask -> SRM_SLOT_STATUS $FF0717 (read by the SAVES tab), and
       each slot's date and size -> SAVES_BLK (the tab shows them).  Slots ON: bit i =
       slot i present.  Slots OFF: bit0 mirrors the legacy <stem>.srm existence
       (byte-identical status view); saves_stage leaves slots 1..3 empty then. */
    slotmask = saves_stage(save_src(filename), 0, SAVES_RES_OK);
  }

  blk[0] = flags;
  /* +42 = selected/next slot (sidecar value); 0 when slots are OFF so the OFF
     status view stays byte-identical to the legacy single-save block. */
  blk[42] = CFG.enable_sram_slots ? srm_slot_sel : 0;
  sram_writeblock(blk, SRAM_SAVEINFO_ADDR, sizeof(blk));
  sram_writebyte(slotmask, SRAM_SRM_SLOT_STATUS_ADDR);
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

/* An auto-increment PSRAM read for the per-byte loops that only look at the bytes (the CRCs
   of the autosave and of the reset flush, the .mpk compare).  FPGA_RX_BYTE() waits for the
   SSP and empties its RX FIFO before clocking every byte; here the FIFO is emptied once, after
   the command byte, and each byte is clocked and taken straight from the data register, which
   keeps the FIFO balanced.  With the CRC update inlined, 256 KB of the BS-X Town's pack (SNES
   held in reset, Mk.III) went from 514 to 376 ms: what is left is the FPGA's PSRAM access. */
static __attribute__((noinline)) void psram_rd_open(uint32_t addr) {
  set_mcu_addr(addr);
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_READMEM | FPGA_MEM_AUTOINC);
#ifdef SPI_STREAM_RX
  while(BITBAND(SPI_REGS->SPI_SR, SPI_BSY));
  while(BITBAND(SPI_REGS->SPI_SR, SPI_RNE)) (void)SPI_REGS->DR;
#endif
}

static inline __attribute__((always_inline)) uint8_t psram_rd_byte(void) {
  FPGA_WAIT_RDY_INLINE();
#ifdef SPI_STREAM_RX
  SPI_REGS->DR = 0xff;
  while(!BITBAND(SPI_REGS->SPI_SR, SPI_RNE));
  return SPI_REGS->DR;
#else
  return FPGA_RX_BYTE();
#endif
}

/* Which 64 KB flash blocks of the pack at `addr` differ from the open <rom>.mpk: a bit per
   block, all of them when the file is not exactly a pack (absent, short) or does not read.
   Sector by sector against the card itself, so nothing has to remember what was written; the
   radio's pump runs between two sectors (a 1 MB compare outlasts its ring's seam pad). */
#define MPK_BLOCK 0x10000UL
#define MPK_ALL   ((uint16_t)((1UL << (BS_PACK_SIZE / MPK_BLOCK)) - 1))
_Static_assert(BS_PACK_SIZE / MPK_BLOCK == 16, "a pack is 16 flash blocks");
static int sram_to_file(uint32_t base_addr, uint32_t sram_size);
static uint16_t mpk_dirty(uint32_t addr) {
  uint16_t dirty = 0;
  UINT br;
  if(f_size(&file_handle) != BS_PACK_SIZE) return MPK_ALL;
  for(uint32_t off = 0; off < BS_PACK_SIZE; off += sizeof(file_buf)) {
    uint16_t bit = 1 << (off / MPK_BLOCK), j;
    if(dirty & bit) continue;
    ff_sd_offload = 0; sd_offload = 0;      /* a plain read into file_buf, never the FPGA SD DMA */
    if((file_handle.fptr != off && f_lseek(&file_handle, off) != FR_OK)
       || f_read(&file_handle, file_buf, sizeof(file_buf), &br) != FR_OK || br != sizeof(file_buf))
      return MPK_ALL;
    psram_rd_open(addr + off);
    for(j = 0; j < sizeof(file_buf); j++) {
      if(psram_rd_byte() != file_buf[j]) break;
    }
    FPGA_DESELECT();
    if(j < sizeof(file_buf)) dirty |= bit;
    radio_game_service();
  }
  return dirty;
}

/* persist a Memory Pack to <rom>.mpk: the slotted one (BS_PACK_ADDR), or the BS-X base
   unit's writable pack (SRAM_BSX_BASE_PACK_ADDR, <sfc>.mpk).  1 = the card holds the pack
   (written, or already the same), 0 = not.
   IN PLACE, never truncated: the autosave writes while the user may switch the console off,
   and FA_CREATE_ALWAYS cut the file to nothing before the 1 MB went back in -- a power cut in
   those seconds lost the whole pack, where without the autosave the old file stayed.  An
   existing pack-sized file is opened as it is and only the 64 KB blocks that differ are
   written over it: the size and the cluster chain do not change (no FAT write, the directory
   entry only gets its time at the close), so a cut leaves at most old and new sectors side by
   side.  A missing or short file is written whole from offset 0 (a short one keeps its old
   bytes until each is overwritten); a longer one is cut to the pack after the write.  The DAC
   (the SoundLink in the Town) is held only around the writes. */
_Static_assert(SRAM_BSX_BASE_PACK_SIZE == BS_PACK_SIZE, "both Memory Packs are written whole as BS_PACK_SIZE");
__attribute__((noinline)) int save_mpk(uint8_t* filename, uint32_t addr) {
  char bsfile[256];
  uint16_t dirty;
  uint8_t ok = 1;
  if(append_save_basename(bsfile, sizeof(bsfile), filename, ".mpk") < 0) return 0;
  path_asset_mkdir(bsfile);                   /* create only AFTER the name exists */
  FPGA_DESELECT();
  file_open((uint8_t*)bsfile, FA_OPEN_ALWAYS | FA_READ | FA_WRITE);
  if(file_res) return 0;
  dirty = mpk_dirty(addr);
  if(dirty) {
    msu_dac_hold();
    for(uint8_t b = 0; ok && b < BS_PACK_SIZE / MPK_BLOCK; b++) {
      if(!(dirty & (1 << b))) continue;
      file_seek(b * MPK_BLOCK);
      ok = !file_res && sram_to_file(addr + b * MPK_BLOCK, MPK_BLOCK);
    }
    if(ok && f_size(&file_handle) > BS_PACK_SIZE) {
      file_seek(BS_PACK_SIZE);
      ok = !file_res && f_truncate(&file_handle) == FR_OK;
    }
    msu_dac_release();
  }
  file_close();
  if(!ok || file_res) return 0;
  if(dirty) netblk_saved(NB_SAVE_MPK, 0, bsfile);
  return 1;
}

/* Returns 1 on success, 0 on any failure (file_res then holds the first error).  The .srm
   and .state callers ignore the result; the Slot B autosave needs it (a failed write keeps
   the save dirty, savetrack.h), and so does the patched-ROM export, because there a
   half-written multi-megabyte file must not be presented to the user as a finished ROM.
   mode SAVE_NEW (save_sram) opens with FA_CREATE_ALWAYS, for states and exports.
   mode SAVE_INPLACE (save_battery), for the battery saves: FA_CREATE_ALWAYS sets the entry
   to 0 bytes and frees the old cluster chain within the first millisecond of the save, so
   a power cut before the close left a 0-byte .srm.  Opened as it is, a file of the SRAM's
   size is overwritten in its own clusters (no FAT write; the entry only gets its time at
   the close) and a cut leaves old and new sectors side by side; a missing or shorter file
   grows from offset 0, a longer one is cut to the SRAM after the write (file_close_size). */
_Static_assert(SAVE_NEW == FA_CREATE_ALWAYS && SAVE_INPLACE == FA_OPEN_ALWAYS, "memory.h save modes");
int save_sram_mode(uint8_t* filename, uint32_t sram_size, uint32_t base_addr, uint8_t mode) {
  int ok;
  FPGA_DESELECT();
  file_open(filename, mode | FA_WRITE);
  if(file_res) {
    uart_putc(0x30+file_res);
    return 0;
  }
  ok = sram_to_file(base_addr, sram_size);
  file_close_size(sram_size);
  return ok && file_res == FR_OK;
}

/* PSRAM -> the open file at its position, 512 B at a time.  1 = all written. */
static int sram_to_file(uint32_t base_addr, uint32_t sram_size) {
  uint32_t remain = sram_size;
  size_t copy;
  set_mcu_addr(base_addr);
  FPGA_SELECT();
  FPGA_TX_BYTE(0x88); /* read */
  while(remain) {
    copy = (remain > 512) ? 512 : remain;
    for(int j=0; j < copy; j++) {
      FPGA_WAIT_RDY_INLINE();
      file_buf[j] = FPGA_RX_BYTE();
    }
    file_write(copy);
    if(file_res) {
      /* This used to return outright, leaving the FPGA chip-select ASSERTED and
         the file handle open: the stuck CS then corrupts the next SD SPI
         transaction (the very thing every FPGA_DESELECT() before a FatFs call
         guards against), and the leaked handle blocks the single global FIL. */
      uart_putc(0x30+file_res);
      FPGA_DESELECT();
      return 0;
    }
    remain -= copy;
    /* Xeno Crisis: a 32 KB save outlasts the MSU-1 DAC buffer; serve it every sector */
    if(romprops.has_xc && remain) {
      FPGA_DESELECT();
      xc_service();
      set_mcu_addr(base_addr + sram_size - remain);
      FPGA_SELECT();
      FPGA_TX_BYTE(0x88); /* read */
    }
  }
  FPGA_DESELECT();
  return 1;
}

uint32_t calc_sram_crc(uint32_t base_addr, uint32_t size, uint32_t crc) {
  uint8_t data;
  uint32_t count;
  crc_valid=1;
  psram_rd_open(base_addr);
  for(count=0; count<size; count++) {
    /* Xeno Crisis: the 32 KB CRC takes ~20 ms, longer than the MSU-1 DAC buffer */
    if(romprops.has_xc && count && !(count & 511)) {
      FPGA_DESELECT();
      xc_service();
      psram_rd_open(base_addr + count);
    }
    data = psram_rd_byte();
    if(get_snes_reset()) {
      crc_valid = 0;
      sram_crc_valid = romprops.has_combo ? 1 : 0;
      sram_crc_init = 1;
      break;
    }
    crc = crc32_update_inline(crc, data);
  }
  FPGA_DESELECT();
  return crc;
}

/* CRC a PSRAM range, from the running value crc (0 for a sum of its own).  Like
   calc_sram_crc but with no get_snes_reset bail, for callers that already hold the SNES in
   reset, or that sum what a reset does not change (the ROM image, linkplay_poll): the read
   is stable and bailing out half way could only produce a bogus checksum. */
uint32_t calc_sram_crc_raw(uint32_t addr, uint32_t size, uint32_t crc) {
  psram_rd_open(addr);
  for(uint32_t i = 0; i < size; i++) crc = crc32_update_inline(crc, psram_rd_byte());
  FPGA_DESELECT();
  return crc;
}

uint8_t sram_reliable() {
  uint16_t score=0;
  uint32_t val;
  uint8_t result = 0;
  /* Xeno Crisis: the soft CPU has priority on the PSRAM, so 256 reads take ~12 ms here and
     steal slots from its code fetches every main-loop pass.  Menu audio (an effect, the info
     screen's clip, the PCM / NSF player): 256 reads are ~3 ms of every 20 ms menu-loop pass in
     which nothing feeds the DAC, 16% of the MCU, and an NSF that needs most of the MCU stalls.
     A few still catch a dead PSRAM. */
  uint16_t n = (romprops.has_xc || menu_sfx_active()) ? 4 : SRAM_RELIABILITY_SCORE;
  for(uint16_t i = 0; i < n; i++) {
    val=sram_readlong(SRAM_SCRATCHPAD);
    if(val==0x12345678) {
      score++;
    } else {
#ifdef GBC_WEDGE_DIAG
      wd_sentinel_bad(val);
#endif
      printf("i=%d val=%08lX\n", i, val);
    }
  }
  if(score<n) {
    result = 0;
/* dprintf("score=%d\n", score); */
  } else {
    result = 1;
  }
  rdyled(result);
  return result;
}

void sram_memset(uint32_t base_addr, uint32_t len, uint8_t val) {
  set_mcu_addr(base_addr);
  FPGA_SELECT();
  FPGA_TX_BYTE(0x98);
  for(uint32_t i=0; i<len; i++) {
    FPGA_TX_BYTE(val);
    FPGA_WAIT_RDY_INLINE();
  }
  FPGA_DESELECT();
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
