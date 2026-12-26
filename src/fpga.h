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

   fpga.h: FPGA (re)configuration
*/

#ifndef FPGA_H
#define FPGA_H

#include "bits.h"
#include "config.h"

void fpga_set_prog_b(uint8_t val);
void fpga_set_cclk(uint8_t val);
int fpga_get_initb(void);
/* DONE pin: 1 = a valid bitstream is loaded.  Was fpga.c-internal; exported
   for the NES-load wedge diagnostics (nes_dbg_post_pgm detects fpga_pgm's
   silent open-failure by DONE + fpga_config not being updated). */
int fpga_get_done(void);

void fpga_init(void);
void fpga_postinit(void);
void fpga_pgm(uint8_t* filename);
void fpga_rompgm(void);

extern uint8_t SPI_OFFLOAD;

extern const uint8_t *fpga_config;
extern uint8_t fpga_boot_led;

/* The core files.  Each is ONE object of the firmware (memory.c), not a string literal:
   romprops.fpga_conf and fpga_config are compared by address (== FPGA_DSP, savestate.c,
   cheat.c, netblk.c...), and a card overlay (ovl.h) is linked apart from the firmware -- a
   literal there would be the overlay's own copy, which no such test matches, in a block the
   next overlay overwrites.  Through these names the overlay gets the firmware's objects
   (ovl/ovlptr.py fails the build on an overlay that stores an address of its own). */
#define FPGA_FILE(n) ((const uint8_t*)fpga_file_##n)
extern const uint8_t fpga_file_cx4[], fpga_file_obc1[], fpga_file_col20[], fpga_file_gsu[],
                     fpga_file_gsu3[], fpga_file_gsulp[], fpga_file_sa1[], fpga_file_sdd1[], fpga_file_sgb[],
                     fpga_file_nes[], fpga_file_nes_mmc3[], fpga_file_nes_k[],
                     fpga_file_nes_mmc5[], fpga_file_spc7110[], fpga_file_sms[], fpga_file_a26[],
                     fpga_file_atari[], fpga_file_gbc[], fpga_file_base[], fpga_file_basex[],
                     fpga_file_bsx[], fpga_file_dsp[], fpga_file_dspx[], fpga_file_st0011[],
                     fpga_file_st0018[], fpga_file_xc[], fpga_file_bootleg[], fpga_file_mini[],
                     fpga_file_test[], fpga_file_nesmk2_d[], fpga_file_nesmk2_m1[],
                     fpga_file_nesmk2_c6[], fpga_file_nesmk2_m1k[], fpga_file_nesmk2_ck[],
                     fpga_file_nesmk2_m3k[], fpga_file_nesmk2_m3r[], fpga_file_nesmk2_k1a[],
                     fpga_file_nesmk2_k1b[], fpga_file_nesmk2_k1c[], fpga_file_nesmk2_k1e[],
                     fpga_file_nesmk2_k2b[], fpga_file_nesmk2_m3v[], fpga_file_nesmk2_k1d[],
                     fpga_file_nesmk2_m5[], fpga_file_nesmk2_m1x[], fpga_file_nesmk2_k1f[],
                     fpga_file_nesmk2_k1g[], fpga_file_nesmk2_ck2[], fpga_file_nesmk2_m3x[],
                     fpga_file_nesmk2_m1w[], fpga_file_fds[], fpga_file_nes_fds[], fpga_file_snesamp[];
#define FPGA_CX4 FPGA_FILE(cx4)
#define FPGA_OBC1 FPGA_FILE(obc1)
#define FPGA_COL20 FPGA_FILE(col20)
#define FPGA_GSU FPGA_FILE(gsu)
/* FX3-only GSU variant (pipelined FX3 CPU), both boards; on the Mk.II it also
   drops the MSU-1 audio DAC.  Selected by smc.c for every Super FX 3 cart. */
#define FPGA_GSU3 FPGA_FILE(gsu3)
/* mk2-only variant of the GSU core (verilog/sd2snes_gsulp: the same source with LPMAP and GSU_LP):
   the Link Play map (netblk.h, "Link Play", THE MAP) without the in-game hook, for a Spartan-3 whose
   fpga_gsu.bit has no room for the map.  Chosen by load_chip_core() for a game in the Link Play mode
   when the file is on the card -- romprops.fpga_conf stays FPGA_GSU, so every "is this the GSU core"
   test still sees the GSU core.  A missing file is safe (fpga_gsu.bit loads, its probe answers 0 and
   the host refuses with WQ_RM_R_CARTFW); a file that is there but does not configure the FPGA (cut
   short, corrupt) is not: fpga_pgm retries and ends in led_panic(LED_PANIC_FPGA_NOCONF), as with any
   other core file.  NB_CAP2_LPGSU on the Mk.II says the file is on the card (netblk.c nb_caps). */
#define FPGA_GSULP FPGA_FILE(gsulp)
#define FPGA_SA1 FPGA_FILE(sa1)
#define FPGA_SDD1 FPGA_FILE(sdd1)
#define FPGA_SGB FPGA_FILE(sgb)
/* NES core (adapted fpganes, verilog/sd2snes_nes) -- mk3-only: only
   fpga_nes.bi3 exists.  The mk2 runs another core, FPGA_NESMK2_* below (see nesmk2.h). */
#define FPGA_NES FPGA_FILE(nes)
/* The other two NES cores: same sources and renderer, each with the mapper families of
   the others compiled out (verilog/sd2snes_nes_mmc3, sd2snes_nes_k).  nes_core_for()
   (nes.c) maps the mapper number to one of the three. */
#define FPGA_NES_MMC3 FPGA_FILE(nes_mmc3)
#define FPGA_NES_K FPGA_FILE(nes_k)
/* NES core variant for MMC5 (mapper 5) cartridges (verilog/sd2snes_nes_mmc5): the NES core
   with the MMC5 as its only mapper and the MMC5 video-bridge commands.  mk3-only like the
   NES core; selected by nes_update_romprops() for mapper 5. */
#define FPGA_NES_MMC5 FPGA_FILE(nes_mmc5)
/* Famicom Disk System on the mk3 (verilog/sd2snes_nes_fds): the NES core with the RAM adapter of
   the Disk System for its mapper (NES_FDS) and the NES renderer; selected for an armed .fds
   (card overlay 7, fdsmk2.h).  The mk2's FDS is another core, FPGA_FDS below. */
#define FPGA_NES_FDS FPGA_FILE(nes_fds)
#define FPGA_SPC7110 FPGA_FILE(spc7110)
/* The music player (verilog/sd2snes_snesamp): plays the samples the MCU sends -- mk3-only:
   only fpga_snesamp.bi3 exists.  See snesamp.h. */
#define FPGA_SNESAMP FPGA_FILE(snesamp)
#define FPGA_SMS FPGA_FILE(sms)
/* Atari 2600 core of the mk3 (verilog/sd2snes_a26): only fpga_a26.bi3 exists.  The mk2
   runs a different core, FPGA_ATARI below. */
#define FPGA_A26 FPGA_FILE(a26)
/* Atari 2600 on the mk2 (verilog/sd2snes_atari, the STorm2600 core by AndinhoNFS): a
   different core with its own contract -- ROM read from PSRAM, mapper/run in register 3
   of the $2020-$202F window (a26_regs.v), written by the player.  See atari.h. */
#define FPGA_ATARI FPGA_FILE(atari)
/* NES on the mk2 (verilog/sd2snes_nesmk2_<family>, the STormNes core by AndinhoNFS): one
   core per family of mappers, picked by nes_id (nesmk2.c) from the iNES header.  Another
   contract than the mk3 NES cores above: PRG/CHR in PSRAM at NESMK2_ROM_BASE, copied by the
   core into its own SRAM; the player (snes/nesmk2) drives the $2020-$202F window.  The
   bitstream of the BNROM family keeps the name of its first release (c6). */
#define FPGA_NESMK2_D   FPGA_FILE(nesmk2_d)
#define FPGA_NESMK2_M1  FPGA_FILE(nesmk2_m1)
#define FPGA_NESMK2_C   FPGA_FILE(nesmk2_c6)
#define FPGA_NESMK2_M1K FPGA_FILE(nesmk2_m1k)
#define FPGA_NESMK2_CK  FPGA_FILE(nesmk2_ck)
#define FPGA_NESMK2_M3K FPGA_FILE(nesmk2_m3k)
#define FPGA_NESMK2_M3R FPGA_FILE(nesmk2_m3r)
#define FPGA_NESMK2_K1A FPGA_FILE(nesmk2_k1a)
#define FPGA_NESMK2_K1B FPGA_FILE(nesmk2_k1b)
#define FPGA_NESMK2_K1C FPGA_FILE(nesmk2_k1c)
#define FPGA_NESMK2_K1E FPGA_FILE(nesmk2_k1e)
#define FPGA_NESMK2_K2B FPGA_FILE(nesmk2_k2b)
#define FPGA_NESMK2_M3V FPGA_FILE(nesmk2_m3v)
#define FPGA_NESMK2_K1D FPGA_FILE(nesmk2_k1d)
#define FPGA_NESMK2_M5  FPGA_FILE(nesmk2_m5)
#define FPGA_NESMK2_M1X FPGA_FILE(nesmk2_m1x)
#define FPGA_NESMK2_K1F FPGA_FILE(nesmk2_k1f)
#define FPGA_NESMK2_K1G FPGA_FILE(nesmk2_k1g)
#define FPGA_NESMK2_CK2 FPGA_FILE(nesmk2_ck2)
#define FPGA_NESMK2_M3X FPGA_FILE(nesmk2_m3x)
#define FPGA_NESMK2_M1W FPGA_FILE(nesmk2_m1w)
/* Famicom Disk System on the mk2 (the STormNes NES core with the Disk System for mappers, fdsmk2.h) */
#define FPGA_FDS        FPGA_FILE(fds)
/* Game Boy Color core (verilog/sd2snes_gbc, the SGB core promoted to CGB) -- mk3-only:
   only fpga_gbc.bi3 exists, no mk2 .bit is planned (see gbc.c; on the mk2 a .gb/.gbc
   keeps booting the SGB core).  Selected by gbc_id() through sgb_update_romprops. */
#define FPGA_GBC FPGA_FILE(gbc)
#define FPGA_BASE FPGA_FILE(base)
/* mk2-only variant of the base core (verilog/sd2snes_basex: the same source with BASE_EXT).
   The Spartan-3 base core leaves the cartridge-specific address decoder extensions out so
   that it meets timing; this one keeps them: Sufami Turbo, the Gamars window and the BS
   Memory Pack slot / BS-LoROM remap. Chosen in load_reconfigure_fpga() -- never stored in
   romprops.fpga_conf, so every "is this the base core" test still sees the base core. */
#define FPGA_BASEX FPGA_FILE(basex)
/* mk2-only variant of the base core (verilog/sd2snes_bsx: the same source with BSX_MK2) with
   the BS-X satellite receiver for the over-the-air program download (bsx.v), which does not
   fit next to the rest in fpga_base/fpga_basex on the Spartan-3.  Loaded for every BS-X cart
   (mapper 3), chosen like FPGA_BASEX.  It is built on the lean base core: no Sufami Turbo,
   Gamars, BS Memory Pack slot or BS-LoROM remap (FPGA_BASEX has those).  The mk3 has the
   receiver in fpga_base. */
#define FPGA_BSX FPGA_FILE(bsx)
#define FPGA_DSP FPGA_FILE(dsp)
/* mk2-only variant of the dsp core (verilog/sd2snes_dspx: the same source with DSP_COMP).
   The Spartan-3 dsp core leaves the event cart logic (Campus Challenge '92 / PowerFest '94
   map, select latch and round timer) out so that it meets timing; this one keeps it.
   Chosen by load_chip_core() -- romprops.fpga_conf stays FPGA_DSP, so every "is this the
   dsp core" test still sees the dsp core. */
#define FPGA_DSPX FPGA_FILE(dspx)
/* Dedicated ST011 core (verilog/sd2snes_st0011): the uPD96050's 16384-word
   program is fetched from the Bus 2 SRAM through a block-RAM cache, which has no
   room in fpga_dsp next to the DSP1-4 on-chip program ROM. ST010 stays on
   fpga_dsp. Exists for both mk2 (.bit) and mk3 (.bi3). */
#define FPGA_ST0011 FPGA_FILE(st0011)
#define FPGA_ST0018 FPGA_FILE(st0018)
/* Xeno Crisis: a soft Cortex-M0 runs the cartridge's RP2040 firmware (src/xc.c) */
#define FPGA_XC FPGA_FILE(xc)
/* Copy-protected unlicensed LoROM bootlegs (verilog/sd2snes_bootleg): fpga_base
   plus the protection latch/ALU of the Pokemon/KOF2000/Soul Blade/Tekken 2 carts.
   Picked by ROM CRC32 in bootleg.c; the variant travels in chipfeat[2:0]. */
#define FPGA_BOOTLEG FPGA_FILE(bootleg)
/* mk2: boot-display bootstrap config ("fpga_mini"), loaded from SD instead of
   baked into the firmware to reclaim ~21 KB of the tight 128 KB flash. See
   fpga_rompgm(). mk3/mk3-stm32 keep it embedded (cfgware). */
#define FPGA_MINI FPGA_FILE(mini)
/* RAM wiring test core (verilog/sd2snes_test), used by the menu's "Memory test" entry.
   The only core that wires the MCU to RAM1 (the runtime cores leave RAM_DATA/RAM_ADDR
   undriven), and the same one the official diagnostic firmware uses -- so a result from
   the menu is comparable with one from that image.  Loaded on demand and never left
   configured: main()'s outer loop puts fpga_base back on the next menu boot. */
#define FPGA_MEMTEST FPGA_FILE(test)
#define FPGA_ROM ((const uint8_t*)"rom")

#define FPGA_TEST_TOKEN	(0xa5)

// some macros for bulk transfers (faster)
#define SET_CCLK()          do {SET_BIT(FPGA_CCLKREG, FPGA_CCLKBIT);} while (0)
#define CLR_CCLK()          do {CLEAR_BIT(FPGA_CCLKREG, FPGA_CCLKBIT);} while (0)
#define CCLK()              do {SET_CCLK(); CLR_CCLK();} while (0)

#endif