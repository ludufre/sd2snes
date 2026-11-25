/* Super Game Boy BIOS check, the System Information screen's only (card overlay code, see
   ovl.h): out of sgb.c so that it goes to the card with the screen. */
#include <string.h>
#include "config.h"
#include "uart.h"
#include "ff.h"
#include "fileops.h"
#include "cfg.h"
#include "smc.h"
#include "sgb.h"

extern cfg_t CFG;

/* The dumps the screen calls "ok": CRC-32 of the whole file.  SameBoy's boot ROMs are built
   from its source and change with its releases, so each build that changed them is a line. */
static const uint32_t sgb_boot_crc[] = {
  0x53d0dd63,   /* sgb2_boot.bin */
  0xec8a83b9,   /* sgb1_boot.bin */
  0x73bd96dc,   /* sgb2_boot.bin (SameBoy, 2021) */
  0xedac680e,   /* sgb1_boot.bin (SameBoy, 2021) */
  0x3ad83b6e,   /* sgb2_boot.bin (SameBoy 1.0) */
  0x4c866029,   /* sgb1_boot.bin (SameBoy 1.0) */
};
static const uint32_t sgb_snes_crc[] = {
  0xcb176e45,   /* sgb2 bios (JP) */
  0x2e35edbb,   /* sgb bios v1.0 (JU) */
  0x27a03c98,   /* sgb bios v1.1 (JU) */
  0x8a4a174f,   /* sgb bios v1.2 (UE) */
};

/* Reads of one file before a CRC that is not in the table counts as the file's own */
#define SGB_BIOS_READS 3
/* sgb_file_state: a verdict no read confirmed (reads that failed, or never agreed) */
#define SGB_BIOS_UNSURE 0x80

/* The last confirmed verdict and what it was taken of: the low 2 bits are the SGB_BIOS_* state
   (OK or MISMATCH), the rest a mix of the two files' identity (size, FAT date and time, first
   cluster), of the BIOS version and of the volume's mount (sgb_file_id).  0 = none.  The screen asks at every
   opening, and the 512 KB are read again only when one of those changed: a file put on the card
   over USB, a card swapped, SGB1/SGB2 picked in the settings.  The screen's loop does not serve
   the USB while a pass runs, and inside the overlay there is no point where it could (a USB boot
   may load a session module over the overlay), so the cost has to be once per file. */
static uint32_t sgb_bios_seen;

/* One file: SGB_BIOS_OK when a read of it gives a CRC of the table, SGB_BIOS_MISSING when it
   does not open, SGB_BIOS_MISMATCH for a CRC outside the table that two whole reads agree on.
   A read that stops part way, or one that the next does not repeat, says nothing about the
   file -- the card misread it -- and the file is read again: taken as the verdict, one bad read
   showed a good BIOS as "mismatch".  Out of reads with no agreement: MISMATCH | SGB_BIOS_UNSURE,
   shown but not kept. */
static uint8_t sgb_file_state(const char *path, const uint32_t *tbl, uint8_t n) {
  uint32_t crc = 0, prev = 0;
  uint8_t got, have = 0;
  for(uint8_t r = 0; r < SGB_BIOS_READS; r++) {
    got = file_crc32((const uint8_t *)path, &crc);
    if(!got) return SGB_BIOS_MISSING | (r ? SGB_BIOS_UNSURE : 0);
    if(got == 1) {
      for(uint8_t i = 0; i < n; i++) {
        if(crc == tbl[i]) return SGB_BIOS_OK;
      }
    }
    /* one line per read that is not a known dump: 1 = whole, 2 = the read failed part way */
    printf("SGB %s: CRC %08lx, read %u\n", path, (unsigned long)crc, got);
    if(got == 1) {
      if(have && crc == prev) return SGB_BIOS_MISMATCH;   /* the same CRC twice: the file's own */
      have = 1;
      prev = crc;
    }
  }
  return SGB_BIOS_MISMATCH | SGB_BIOS_UNSURE;
}

/* A file's identity mixed into *key, a multiply by an odd constant after each field: the order
   counts (boot ROM, then BIOS) and a change in any bit of any field moves the high bits too --
   the low 2 bits of the key make room for the verdict (sgb_bios_seen), and a rotate and XOR
   lost a change that stayed in those bits (a first cluster two clusters on).  0 = no file. */
static uint8_t sgb_file_id(const char *path, uint32_t *key) {
  FILINFO fno;
  fno.lfname = NULL;                     /* _USE_LFN: f_stat writes the long name through it */
  fno.lfsize = 0;
  if(f_stat((const TCHAR *)path, &fno) != FR_OK) return 0;
  const uint32_t f[3] = { fno.fsize, (uint32_t)fno.fdate << 16 | fno.ftime, fno.fclust };
  for(uint8_t i = 0; i < 3; i++) *key = (*key + f[i]) * 0x9e3779b1u;
  return 1;
}

uint8_t sgb_bios_state(void) {
  uint8_t boot, snes, state;
  uint32_t key = (uint32_t)ff_vol_id() << 8 | CFG.sgb_bios_version;

  /* the two names share "/sd2snes/sgbN_" (the first '_' of the path) */
  snprintf(SGBFW, sizeof(SGBFW), "/sd2snes/sgb%d_boot.bin", CFG.sgb_bios_version);
  size_t at = strchr(SGBFW, '_') + 1 - SGBFW;
  memcpy(SGBSR, SGBFW, at);
  memcpy(SGBSR + at, "snes.bin", 9);

  /* a file not there is told by the look alone, and nothing is kept for it */
  if(!sgb_file_id(SGBFW, &key) || !sgb_file_id(SGBSR, &key)) return SGB_BIOS_MISSING;
  key &= ~3u;
  if(!key) key = 4;
  if(sgb_bios_seen && (sgb_bios_seen & ~3u) == key) return sgb_bios_seen & 3;

  boot = sgb_file_state(SGBFW, sgb_boot_crc, sizeof(sgb_boot_crc) / sizeof(sgb_boot_crc[0]));
  snes = (boot & 3) == SGB_BIOS_MISSING ? boot
       : sgb_file_state(SGBSR, sgb_snes_crc, sizeof(sgb_snes_crc) / sizeof(sgb_snes_crc[0]));
  /* the worse of the two (SGB_BIOS_OK < SGB_BIOS_MISMATCH < SGB_BIOS_MISSING) */
  state = (snes & 3) > (boot & 3) ? (snes & 3) : (boot & 3);
  /* kept: OK, or a MISMATCH two reads confirmed -- never one from reads that failed */
  if(state != SGB_BIOS_MISSING && !((boot | snes) & SGB_BIOS_UNSURE)) sgb_bios_seen = key | state;
  return state;
}
