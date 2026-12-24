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
#include "crc32.h"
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

/* Mapper table (lote 0): one row per mapper (and submapper), {mapper (12 bits, NES 2.0), submapper (NM_ANY = any; an iNES 1.0 header
   has no submapper and only matches NM_ANY rows), mapper number handed to the core (the core's mapper code, 8 bits), largest PRG in
   16 KB banks, largest CHR-ROM in 8 KB banks (0 = none), family with CHR-RAM (NM_NONE = none), family with CHR-ROM (NM_NONE = none)}.
   The bank-cache cores (m1k, ck, m3k, k1*) convert the whole CHR-ROM at boot: up to 256 KB.
   FONTE: https://www.nesdev.org/wiki/NES_2.0 (mapper number bits 11-8 and submapper in byte 8) */
#define NM_NONE 0xFF
#define NM_ANY  0xFF
typedef struct { uint16_t mapper; uint8_t sub, core, prg_max, chr_max, fam_ram, fam_rom; } nm_map_t;
#define NM(m, p, c, fr, fo) { m, NM_ANY, m, p, c, fr, fo }
static const nm_map_t nm_maps[] = {
  NM(0, 2, 1, NESMK2_FAM_D, NESMK2_FAM_D), NM(2, 16, 1, NESMK2_FAM_D, NM_NONE), NM(7, 16, 1, NESMK2_FAM_D, NM_NONE), NM(180, 8, 0, NESMK2_FAM_D, NM_NONE), NM(93, 8, 0, NESMK2_FAM_D, NM_NONE),
  NM(1, 32, 16, NESMK2_FAM_M1, NESMK2_FAM_M1K),
  NM(34, 8, 0, NESMK2_FAM_C, NM_NONE),
  NM(3, 2, 32, NM_NONE, NESMK2_FAM_CK), NM(66, 8, 32, NM_NONE, NESMK2_FAM_CK), NM(11, 8, 32, NM_NONE, NESMK2_FAM_CK), NM(70, 8, 32, NM_NONE, NESMK2_FAM_CK),
  NM(152, 8, 32, NM_NONE, NESMK2_FAM_CK), NM(87, 2, 32, NM_NONE, NESMK2_FAM_CK), NM(140, 8, 32, NM_NONE, NESMK2_FAM_CK), NM(72, 8, 32, NM_NONE, NESMK2_FAM_CK),
  NM(92, 16, 32, NM_NONE, NESMK2_FAM_CK), NM(86, 8, 32, NM_NONE, NESMK2_FAM_CK), NM(185, 2, 1, NM_NONE, NESMK2_FAM_CK),
  NM(4, 32, 32, NESMK2_FAM_M3R, NESMK2_FAM_M3K), NM(206, 16, 32, NM_NONE, NESMK2_FAM_M3V), NM(88, 16, 32, NM_NONE, NESMK2_FAM_M3V), NM(154, 16, 32, NM_NONE, NESMK2_FAM_M3V),
  NM(95, 16, 32, NM_NONE, NESMK2_FAM_M3V), NM(76, 16, 32, NM_NONE, NESMK2_FAM_M3V), NM(33, 32, 32, NM_NONE, NESMK2_FAM_M3V), NM(48, 32, 32, NM_NONE, NESMK2_FAM_M3V),
  NM(118, 32, 32, NM_NONE, NESMK2_FAM_M3K),
  NM(21, 16, 32, NM_NONE, NESMK2_FAM_K1A), NM(22, 16, 32, NM_NONE, NESMK2_FAM_K1A), NM(23, 16, 32, NM_NONE, NESMK2_FAM_K1A), NM(25, 16, 32, NM_NONE, NESMK2_FAM_K1A),
  NM(75, 8, 16, NM_NONE, NESMK2_FAM_K1A),
  NM(18, 32, 32, NM_NONE, NESMK2_FAM_K1B), NM(69, 32, 32, NM_NONE, NESMK2_FAM_K1B), NM(67, 16, 16, NM_NONE, NESMK2_FAM_K1B),
  NM(210, 32, 32, NM_NONE, NESMK2_FAM_K1C), NM(80, 16, 32, NM_NONE, NESMK2_FAM_K1C), NM(82, 16, 32, NM_NONE, NESMK2_FAM_K1C), NM(32, 16, 32, NM_NONE, NESMK2_FAM_K1C),
  NM(184, 2, 4, NM_NONE, NESMK2_FAM_K1C), NM(89, 8, 16, NM_NONE, NESMK2_FAM_K1C),
  /* lote 4: Bandai FCG-1/2 and LZ93D50 (16: submapper 4 = registers at $6000, 5 = at $8000 with a 24C02; the core takes both ranges, which is also what an iNES 1.0
     header needs) and LZ93D50 + X24C01 (159).  Submappers 1-3 of 16 are deprecated (= 159, 157, 153) and not in the collection.
     FONTE: https://www.nesdev.org/wiki/INES_Mapper_016 and https://www.nesdev.org/wiki/INES_Mapper_159.  65 (Irem H3001) left the k1d core: it has its own core since lote P1 (k1f, below). */
  NM(16, 32, 32, NM_NONE, NESMK2_FAM_K1D), NM(159, 16, 32, NM_NONE, NESMK2_FAM_K1D), NM(19, 32, 32, NM_NONE, NESMK2_FAM_K1E),
  NM(24, 16, 32, NM_NONE, NESMK2_FAM_K2A), NM(26, 16, 32, NM_NONE, NESMK2_FAM_K2A), NM(9, 8, 16, NM_NONE, NESMK2_FAM_K2B), NM(10, 16, 16, NM_NONE, NESMK2_FAM_K2B),
  /* MMC5 fase 1 (core m5: PRG/CHR banks, scanline IRQ, nametable map with ExRAM and fill, two CHR sets; no extended attributes, split or sound):
     only the games of nm_m5_ok[] below (fase 1 = Castlevania III), checked by the CRC32 of the PRG.  FONTE: https://www.nesdev.org/wiki/MMC5 */
  NM(5, 32, 32, NM_NONE, NESMK2_FAM_M5),
  /* lote P0: 155 = MMC1A (2ME board), handed to the core as 155: the m1x core keeps the PRG-RAM always enabled and, with bit 4 of $E000 set, lets bit 3 drive
     PRG A17 past the fixed-bank logic.  CHR-ROM only (the m1x is the bank-cache m1k).  FONTE: https://www.nesdev.org/wiki/MMC1 (ASIC Revisions, MMC1A) */
  NM(155, 32, 16, NM_NONE, NESMK2_FAM_M1X),
  /* lote P1: 65 = Irem H3001 in its own core (k1f): 8 KB PRG banks with the $8000/$C000 swap ($9000 bit 7), 1 KB CHR banks, 16-bit IRQ down-counter
     per CPU cycle that stops at 0.  FONTE: https://www.nesdev.org/wiki/INES_Mapper_065 */
  NM(65, 16, 32, NM_NONE, NESMK2_FAM_K1F),
  /* lote P2: 153 = Bandai LZ93D50 with 8 KB of battery WRAM and 8 KB of CHR-RAM (Famicom Jump II), core k1g: bit 0 of $8000-$8003 selects the 256 KB outer
     PRG bank, bit 5 of $800D enables the WRAM.  FONTE: https://www.nesdev.org/wiki/INES_Mapper_153 */
  NM(153, 32, 1, NESMK2_FAM_K1G, NM_NONE),
  /* lote P3.  78 (74HC161/32): the mirroring bit means one screen on submapper 1 (Cosmo Carrier) and H/V on submapper 3 (Holy Diver): "The two mirroring
     modes are not compatible", so each submapper has its own code in the ck2 core (178 is the ck2's INTERNAL code for 78/3, not mapper 178); an iNES 1.0
     header (no submapper) still has no core.  FONTE: https://www.nesdev.org/wiki/INES_Mapper_078 */
  { 78, 1, 78, 8, 16, NM_NONE, NESMK2_FAM_CK2 }, { 78, 3, 178, 8, 16, NM_NONE, NESMK2_FAM_CK2 },
  /* 37/47: MMC3 multicarts, outer bank register at $6000-$7FFF (core m3x).  FONTE: https://www.nesdev.org/wiki/INES_Mapper_037, INES_Mapper_047 */
  NM(37, 16, 32, NM_NONE, NESMK2_FAM_M3X), NM(47, 16, 32, NM_NONE, NESMK2_FAM_M3X),
  /* 105: NES-EVENT (Nintendo World Championships 1990), MMC1 + 2 PRG chips + 30-bit counter, tournament DIP setting (core m1w).
     FONTE: https://www.nesdev.org/wiki/NES-EVENT */
  NM(105, 16, 1, NESMK2_FAM_M1W, NM_NONE) };
#define NM_ROWS (sizeof(nm_maps) / sizeof(nm_maps[0]))
/* MMC5 fase 1: CRC32 of the PRG (no header, no trainer) of the games tested on the bench with the m5 core;
   any other mapper 5 file is refused ("mapper 5 game"): the other MMC5 games need what the fase 1 core lacks. */
static const uint32_t nm_m5_ok[] = { 0x95CA9EC7UL /* Castlevania III - Dracula's Curse (USA) and its hacks with the same PRG */ };
/* Laser Invasion (USA) (51D2112F) is out: it shows ExRAM/fill quadrants next to CIRAM and 8x16 sprites with set A != B, which the fase 1 core cannot draw. */
/* 155 (MMC1A) was refused until lote P0: on the m1k (MMC1B) The Money Game wrote $6000-$7FFF 653937 times with the RAM disabled and Rahmen Man lost 4 writes
   (bench, 19/11/2026).  Now it has the m1x core (row above). */
/* the core file of each family (NULL: no core); the firmware's objects (fpga.h) */
static const uint8_t *const nm_core[NESMK2_NFAM] = {
  FPGA_NESMK2_D, FPGA_NESMK2_M1, FPGA_NESMK2_C, FPGA_NESMK2_M1K, FPGA_NESMK2_CK, FPGA_NESMK2_M3K,
  FPGA_NESMK2_M3R, FPGA_NESMK2_K1A, FPGA_NESMK2_K1B, FPGA_NESMK2_K1C, FPGA_NESMK2_K1D, FPGA_NESMK2_K1E,
  NULL, FPGA_NESMK2_K2B, FPGA_NESMK2_M3V, FPGA_NESMK2_M5,
  FPGA_NESMK2_M1X, FPGA_NESMK2_K1F, FPGA_NESMK2_K1G,
  FPGA_NESMK2_CK2, FPGA_NESMK2_M3X, FPGA_NESMK2_M1W };

/* the popup text of a refused header (menu: "Chip not supported:" + this); read by
   load_stage_consoles (memory.c) after the call: in this overlay's .bss slice, not its image */
static char nm_msg[20];

/* NES 2.0 ROM size: an MSB nibble of $F selects the exponent-multiplier notation, size = 2^E * (MM*2 + 1) with LSB = EEEEEEMM;
   otherwise size = (MSB << 8 | LSB) * unit.  FONTE: https://www.nesdev.org/wiki/NES_2.0 (PRG-ROM Area / CHR-ROM Area) */
static uint32_t nm_size(uint8_t lsb, uint8_t msb, uint32_t unit) {
  if(msb == 0x0F) {
    uint8_t e = lsb >> 2;
    if(e > 23) return 0xFFFFFFFFUL;              /* > 8 MB: rejected by the size checks */
    return (1UL << e) * (uint32_t)((lsb & 3) * 2 + 1);
  }
  return (((uint32_t)msb << 8) | lsb) * unit;
}

static uint8_t nm_pow2(uint32_t x) { return x && !(x & (x - 1)); }

/* CRC32 of `len` file bytes from `ofs` (the open file; 0 on a read error), for the MMC5 list */
static uint32_t nm_crc_prg(uint32_t ofs, uint32_t len) {
  uint8_t buf[256];
  uint32_t crc = crc32_init(), n;
  uint16_t k;
  while(len) {
    n = len > sizeof(buf) ? sizeof(buf) : len;
    if(file_readblock(buf, ofs, n) < n || file_res) return 0;
    for(k = 0; k < n; k++) crc = crc32_update(crc, buf[k]);
    ofs += n; len -= n;
  }
  return crc32_finalize(crc);
}

/* The header check of nes_id: 0 accepted (props filled in), else the short popup text. */
static const char *nm_check(nes_romprops_t *props, uint32_t filesize) {
  const nes_header_t *h = &props->header;
  uint8_t nes20 = ((h->flags7 & 0x0C) == 0x08), i, sub = NM_ANY, f = NM_NONE, prg16, chr8;
  uint16_t mapper;
  uint32_t prg_bytes, chr_bytes, body;
  char *p = nm_msg;
  if(h->magic[0] != 'N' || h->magic[1] != 'E' || h->magic[2] != 'S' || h->magic[3] != 0x1A) return "iNES header";
  /* PAL or Dendy: the core has the NTSC pace only (the player says so) */
  props->region = (nes20 ? ((h->padding[1] & 3) == 1 || (h->padding[1] & 3) == 3) : (h->flags9 & 1))
                  ? NES_REGION_PAL : NES_REGION_NTSC;
  mapper = (h->flags7 & 0xF0) | (h->flags6 >> 4);
  if(nes20) {
    /* lote 0: NES 2.0 mapper bits 11-8 and the submapper (byte 8), and sizes with the MSB nibbles of byte 9 (exponent notation
       included).  FONTE: https://www.nesdev.org/wiki/NES_2.0 */
    mapper |= (uint16_t)(h->flags8 & 0x0F) << 8;
    sub = h->flags8 >> 4;
    prg_bytes = nm_size(h->prg_16k_banks, h->flags9 & 0x0F, 16384UL);
    chr_bytes = nm_size(h->chr_8k_banks, h->flags9 >> 4, 8192UL);
  } else {
    /* old dumps leave junk in bytes 12-15: trust only the low nibble of the mapper then */
    /* only text garbage ("DiskDude!"): >= 3 printable ASCII bytes in 12-15; a lone stray byte (No-Intro dumps with a 1 or '*' in byte 15) keeps the high nibble */
    uint8_t n = 0;
    for(i = 1; i <= 4; i++) if(h->padding[i] >= 0x20 && h->padding[i] < 0x7F) n++;
    if(n >= 3) mapper &= 0x0F;
    prg_bytes = (uint32_t)h->prg_16k_banks * 16384UL;
    chr_bytes = (uint32_t)h->chr_8k_banks * 8192UL;
  }
  /* sizes the cores understand: PRG in 16 KB banks, CHR in 8 KB banks, powers of two (the cores mask the bank number).  A smaller
     power-of-two PRG/CHR (NROM with 8 KB PRG, e.g. Galaxian) is repeated to fill one unit, which is what the cartridge decodes:
     the address lines above its size are not connected.  FONTE: https://www.nesdev.org/wiki/NROM */
  prg16 = (prg_bytes >= 16384UL) ? (uint8_t)((prg_bytes >> 14) > 255 ? 0 : prg_bytes >> 14) : (nm_pow2(prg_bytes) && prg_bytes >= 8192UL);
  chr8 = (chr_bytes >= 8192UL) ? (uint8_t)((chr_bytes >> 13) > 255 ? 0 : chr_bytes >> 13) : (chr_bytes ? (nm_pow2(chr_bytes) && chr_bytes >= 1024UL) : 0);
  for(i = 0; i < NM_ROWS; i++)
    if(nm_maps[i].mapper == mapper && (nm_maps[i].sub == NM_ANY || nm_maps[i].sub == sub)) break;
  if(i < NM_ROWS) f = chr_bytes ? nm_maps[i].fam_rom : nm_maps[i].fam_ram;
  strcpy(p, "mapper ");
  p += 7;
  if(mapper >= 1000) *p++ = '0' + mapper / 1000;
  if(mapper >= 100) *p++ = '0' + (mapper / 100) % 10;
  if(mapper >= 10) *p++ = '0' + (mapper / 10) % 10;
  *p++ = '0' + mapper % 10;
  *p = 0;
  if(i == NM_ROWS) return nm_msg;
  if(f == NM_NONE) return chr_bytes ? "CHR-ROM" : "CHR-RAM";
  /* a family without a core on this board */
  if(!((NESMK2_FAM_PRESENT >> f) & 1UL) || !nm_core[f]) { strcpy(p, " no core"); return nm_msg; }
  if(h->flags6 & 8) return "four-screen";
  /* banks are a power of two (the cores mask the bank number) */
  if(!nm_pow2(prg_bytes) || prg16 == 0 || prg16 > nm_maps[i].prg_max) return "PRG size";
  if((chr_bytes && (!nm_pow2(chr_bytes) || chr8 == 0)) || chr8 > nm_maps[i].chr_max) return "CHR size";
  if((uint32_t)prg16 * 16384 + (uint32_t)chr8 * 8192 > NESMK2_IMG_MAX) return "ROM size";
  body = 16 + ((h->flags6 & 4) ? 512 : 0);
  if(filesize < body + prg_bytes + chr_bytes) return "file size";
  if(mapper == 5) {
    /* its own index: i is the row of nm_maps[] the record takes below (the core's mapper code) */
    uint32_t crc = nm_crc_prg(body, prg_bytes);
    uint8_t k;
    for(k = 0; k < sizeof(nm_m5_ok) / sizeof(nm_m5_ok[0]); k++) if(nm_m5_ok[k] == crc) break;
    if(k == sizeof(nm_m5_ok) / sizeof(nm_m5_ok[0])) return "mapper 5 game";
  }
  /* what nes_load_prg needs once overlay 5 has had the block: the record (resident) */
  props->mapper_id       = nm_maps[i].core;
  props->mirror_vertical = h->flags6 & 1;
  props->has_trainer     = (h->flags6 >> 2) & 1;
  props->prgsize_bytes   = prg_bytes;
  props->chrsize_bytes   = chr_bytes;
  props->mk2_core        = nm_core[f];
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
  if(props->mapper_id == 16 || props->mapper_id == 159) props->has_battery = 1;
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

static const char nm_pal_word[8][9] = {
  "PALETTE", "PALETA", "PALETA", "PALETTE", "PALETTE", "PALETTE", "PALETTE", "PALET"
};
static const char nm_pal_std[8][10] = {
  "STANDARD", "PADRAO", "ESTANDAR", "STANDARD", "STANDARD", "STANDARD", "STANDARD", "STANDAARD"
};

static void nm_palnames(void) {
  static const char *const name[3] = { 0, "TV", "RGB" };
  uint8_t b[NESMK2_PALNAMES_LEN], l = CFG.language < 8 ? CFG.language : 0, k;
  uint8_t *d;
  const char *t;
  memset(b, 0, sizeof(b));
  b[0] = 'P'; b[1] = 'N'; b[2] = 'M'; b[3] = '1';
  for(k = 0; k < 3; k++) {
    d = b + 4 + k * NESMK2_PALNAME_LEN;
    for(t = nm_pal_word[l]; *t; ) *d++ = (uint8_t)*t++;
    *d++ = ':'; *d++ = ' ';
    for(t = k ? name[k] : nm_pal_std[l]; *t; ) *d++ = (uint8_t)*t++;
  }
  sram_writeblock(b, NESMK2_PALNAMES_ADDR, sizeof(b));
}

/* Streams `bytes` from the file at `ofs` into PSRAM at `addr`, repeated until `unit` bytes are written (a PRG/CHR smaller than one
   core unit is mirrored, like the cartridge does). */
static uint8_t nm_stream(uint32_t ofs, uint32_t addr, uint32_t bytes, uint32_t unit) {
  uint32_t done = 0;
  do {
    if(f_lseek(&file_handle, ofs) != FR_OK || file_handle.fptr != ofs || !psram_stream(&file_handle, addr + done, bytes, 0)) return 0;
    done += bytes;
  } while(done < unit);
  return 1;
}

/* After the player was streamed to PSRAM 0 (load_stream): PRG then CHR at NESMK2_ROM_BASE,
   the PRG-RAM window cleared, the config block (and the PAL notice) into the player image.
   The PRG/CHR bytes staged, 0 when nothing could be. */
uint32_t nes_load_prg(uint8_t *nes_filename) {
  uint8_t cfg[NESMK2_CFG_LEN], msg[NESMK2_MSG_LEN];
  uint32_t body = 16 + (nes_romprops.has_trainer ? 512 : 0);
  uint32_t prg = nes_romprops.prgsize_bytes, chr = nes_romprops.chrsize_bytes;
  /* the core's units: one 16 KB PRG bank / 8 KB CHR bank at least (nm_check let only a power of two below that through) */
  uint32_t prg_unit = prg < 16384UL ? 16384UL : prg, chr_unit = (chr && chr < 8192UL) ? 8192UL : chr;
  if(!nes_romprops.has_nes || !prg) return 0;
  file_open(nes_filename, FA_READ);
  if(file_res) return 0;
  if(!nm_stream(body, NESMK2_ROM_BASE, prg, prg_unit)
     || (chr && !nm_stream(body + prg, NESMK2_ROM_BASE + prg_unit, chr, chr_unit))) { file_close(); return 0; }
  file_close();
  /* PRG-RAM window: zeroed before nesave_attach loads the .srm.  Mapper 153 starts at $FF instead: "When booting with WRAM filled with zeroes, Famicom
     Jump II will freeze with a black screen" (FONTE: https://www.nesdev.org/wiki/INES_Mapper_153); a .srm still covers the window as before. */
  sram_memset(NESAVE_WINDOW_ADDR, NESAVE_WINDOW_SIZE, (nes_romprops.mapper_id == 153) ? 0xFF : 0);
  cfg[0] = 'N'; cfg[1] = 'E'; cfg[2] = 'S'; cfg[3] = NESMK2_CFG_MAGIC;
  cfg[4] = nes_romprops.mapper_id;
  cfg[5] = (uint8_t)(prg_unit >> 14);
  cfg[6] = (uint8_t)(chr_unit >> 13);
  cfg[7] = nes_romprops.mirror_vertical ? 2 : 3;
  cfg[8] = nes_romprops.region != NES_REGION_NTSC;
  cfg[9] = 0;             /* the palette: the session module nespal.bin puts the saved one here (nespal.h); 0 = RGB */
  if(cfg[8]) {
    const char *t = nm_pal_text[CFG.language < 8 ? CFG.language : 0];
    uint8_t i = 0;
    while(i < NESMK2_MSG_LEN - 1 && t[i]) { msg[i] = (uint8_t)t[i]; i++; }
    while(i < NESMK2_MSG_LEN) msg[i++] = 0;
    sram_writeblock(msg, NESMK2_MSG_ADDR, NESMK2_MSG_LEN);
  }
  nm_palnames();
  sram_writeblock(cfg, NESMK2_CFG_ADDR, sizeof(cfg));
  return prg_unit + chr_unit;
}

#endif /* CONFIG_MK2 */
