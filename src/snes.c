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

   snes.c: SNES hardware control and monitoring
*/

#include <string.h>
#include <stdarg.h>
#include <stddef.h>   /* offsetof: the menu's live CFG byte for the SFX gate */
#include "bits.h"
#include "config.h"
#include "uart.h"
#include "snes.h"
#include "memory.h"
#include "fileops.h"
#include "ff.h"
#include "led.h"
#include "smc.h"
#include "timer.h"
#include "cli.h"
#include "fpga.h"
#include "fpga_spi.h"
#include "rtc.h"
#include "cfg.h"
#include "usbinterface.h"
#include "sgb.h"
#include "version.h"
#include "hwinfo.h"
#include "msu1.h"   /* menu_sfx_* : menu sound effects via the MSU-1 DAC */
#include "module.h" /* module_idle: the open card module (PCM / NSF player, SPC7110 RTC) */
#include "gameopt.h"
#include "gameinfo.h" /* gameinfo_fmv_idle_check : stop a lingering FMV when its screen closes */
#include "cheat.h"
#include "cheatedit.h"
#include "trainer.h"
#include "savestate.h"
#include "manual.h"
#include "sufami.h"
#include "nesave.h"
#include "nes.h"
#include "netblk.h"
#include "radio.h"
#include "bgaudio.h"
#include "nowplay.h"
#include "wdiag.h"
#include "bserase.h"
#include "savetrack.h"
#include "bsx_dl.h"
#include "xc.h"     /* xc_session_reset: Link Play on the xc core */

/* the pack autosave's CRC piece: the radio's pump runs between two (snes_main_loop) */
#define BS_PACK_CRC_PIECE 0x1000
/* ...and the SaveRAM autosave's while a RetroAchievements host follows the game (ra_follow): the host reads
   the game's memory every frame over the USB, which waits out a pass, and a 32 KB save summed in one pass
   (~20 ms every 25 ms) cost it ~1 frame in 5 (Pokemon Yellow: 81.6 % of the frames evaluated, 100 % with
   the autosave off).  4 KB is ~2.5 ms; the save then waits 8 passes more for its five equal sums. */
#define RA_SRAM_CRC_PIECE 0x1000
_Static_assert(SRAM_REGION_SIZE % BS_PACK_CRC_PIECE == 0 && BS_PACK_SIZE % SRAM_REGION_SIZE == 0,
               "a pass is whole pieces");

_Static_assert(BS_ERASE_PACK_SIZE == BS_PACK_SIZE, "bserase.h pack size");

uint32_t saveram_crc, saveram_crc_old;
savetrack_t bs_pack; /* BS Memory Pack autosave: slotted .mpk, or the BS-X base unit's pack */
uint8_t bs_pack_erase_seq; /* last-seen FPGA flash-erase seq counter (status bits12-11) */
uint8_t sram_crc_valid;
uint8_t sram_crc_init;
uint32_t sram_crc_romsize;
uint8_t crc_valid;

extern snes_romprops_t romprops;
extern int snes_boot_configured;

extern cfg_t CFG;

volatile int reset_changed;
volatile int reset_pressed;

mcu_status_t STM = {
  .rtc_valid = 0xff,
  .num_recent_games = 0,
  .pairmode = 0,
  .num_favorite_games = 0
};

snes_status_t STS = {
  .is_u16 = 0,
  .u16_cfg = 0xff,
  .has_satellaview = 0
};

// These rom hashes are all based on unheadered contents in sram.
// Known conflicts with crc32 implementation.  Match count is always 2.
// 0x06F5FCAD, 0x2DCCDC2F, 0x47AC91A5, 0x566A91FD
// 0x61506060, 0x6D869DD1, 0x7B55EA0F, 0x81C1BA16
// 0xD8841B4B, 0xDEFABA49, 0xE7E44192
/* base/size are cartridge SaveRAM offsets, so both fit a uint16_t (largest entry
   below is 0x7c00 / 0x2000); they widen on the way into romprops. */
typedef struct { uint32_t crc; uint16_t base; uint16_t size; } SramOffset;
const SramOffset SramOffsetTable[] = {
  // GSU
  { 0x5cb1755a, 0x7c00, 0x0400 }, // yoshi's island (us)
  { 0x42115ad4, 0x7c00, 0x0400 }, // yoshi's island (us) 1.1
  { 0x08f007cc, 0x7c00, 0x0400 }, // yoshi's island (eu)
  { 0x8a699987, 0x7c00, 0x0400 }, // yoshi's island (eu) 1.1
  { 0xb9b78a85, 0x7c00, 0x0400 }, // yoshi's island (jp)
  { 0x82efeef5, 0x7c00, 0x0400 }, // yoshi's island (jp) 1.1
  { 0x7c8fb8d3, 0x7c00, 0x0400 }, // yoshi's island (jp) 1.2

  // SA1
  { 0x0acd464f, 0x0000, 0x2000 }, // super mario rpg (us)
  { 0x44604774, 0x0000, 0x2000 }, // super mario rpg (jp)

  { 0x9897b7b6, 0x1F00, 0x0100 }, // kirby super star (us)
  { 0xdf749c91, 0x1F00, 0x0100 }, // kirby super star (eu)
  { 0x045c941a, 0x1F00, 0x0100 }, // hoshi no kirby super deluxe (jp)

  { 0xfdcd089c, 0x5E00, 0x0200 }, // kirby's dreamland (us)
  { 0x52707a84, 0x5E00, 0x0200 }, // hoshi no kirby 3 (jp)

  { 0xb7ad7461, 0x0100, 0x0C00 }, // marvelous (jp)
  { 0xb803d023, 0x0100, 0x0C00 }, // marvelous 1.06 (us)
  { 0x7a76f989, 0x0100, 0x0C00 }, // marvelous 1.07 (us Tashi-DackR)
  { 0x186dddd3, 0x0100, 0x0C00 }  // marvelous 1.07 (us DackR)
};

/* Before any save written on a reset: wait for the CONSOLE to let go of its reset line.
   Pulling the plug drops that line while the cartridge still runs for some milliseconds, and
   a long reset (Reset to menu 1..3) is reported the moment the line goes low -- so the saves
   below used to start inside the power cut, and a .srm opened with FA_CREATE_ALWAYS was left
   at 0 bytes when the MCU died before the close.  Waiting here, the MCU dies in this loop and
   the card keeps the old file.  Our own drive is released first, so the pin reads the
   console's line and not ours; a reset issued by the cartridge (combo, USB MENU_RESET, the
   in-game menu) finds the line already high and passes straight through, and a reset held
   down by the user saves when the button is let go (the menu came up only then anyway: the
   wait at the end of prepare_reset).  The line must read high for several samples in a row,
   so a glitch while the console's power decays does not count as a release.  No time limit
   on purpose: a limit would only matter in a power cut, where the MCU dies first, and
   saving while the line is still low is exactly the bug.  The SNES runs for those few
   microseconds before it is held again, as it already did between two passes of
   get_snes_reset_state. */
void snes_wait_reset_release(void) {
  uint8_t high = 0;
  snes_reset(0);
  while(high < 8) {
    delay_us(SNES_RELEASE_RESET_DELAY_US);
    high = get_snes_reset() ? 0 : high + 1;
  }
}

void prepare_reset() {
  /* The game is about to restart with freshly initialised WRAM, so a live search
     would be comparing against values that no longer mean anything. (A bare RESET
     button press does not come through here -- that case is documented.) */
  trainer_invalidate(TRAINER_NOTICE_RESET);
  snes_wait_reset_release();   /* every save below comes after this: see above */
  snes_reset(1);
  delay_ms(SNES_RESET_PULSELEN_MS);
  /* Link Play (netblk.h, LPARM): nothing of the session reaches the card, whatever the cart --
     but the session's save RAM when its host shared one (LP_F_KEEP), and only that */
  uint8_t lp = linkplay_on;
  if(lp && linkplay_keep_due()) linkplay_on = 0;   /* save_srm's own guard (it writes the Link Play save,
                                                      the load's live slot); the next load decides again */
  if(romprops.sramsize_bytes && fpga_test() == FPGA_TEST_TOKEN && !linkplay_on) {
    writeled(1);
    save_srm(file_lfn, romprops.ramsize_bytes, SRAM_SAVE_ADDR);
    writeled(0);
  }
  if(lp) goto saved;
  /* the Memory Pack -- slotted .mpk, or the BS-X base unit's (.sfc city) writable pack with
     the over-the-air downloads -- only when the card misses something: no 1MB write of an
     unchanged pack on every reset (savetrack.h).  Read raw: the SNES is in reset, and
     calc_sram_crc would bail.  A change the autosave's scans already saw needs no CRC to be
     known: straight to the write, which compares with the card itself -- the CRC of the 1 MB
     over the FPGA was most of the wait between leaving the Town and the menu. */
  uint8_t slot = (romprops.fpga_features & FEAT_BSSLOT) ? 1 : 0;
  if((slot || romprops.bsx_baseunit) && fpga_test() == FPGA_TEST_TOKEN) {
    uint32_t addr = slot ? BS_PACK_ADDR : SRAM_BSX_BASE_PACK_ADDR;
    if(savetrack_reset_known_dirty(&bs_pack)) {
      writeled(1);
      savetrack_reset_written_nocrc(&bs_pack, save_mpk(file_lfn, addr));
      writeled(0);
    } else {
      uint32_t crc = calc_sram_crc_raw(addr, BS_PACK_SIZE, 0);
      if(savetrack_reset_dirty(&bs_pack, crc)) {
        writeled(1);
        savetrack_reset_written(&bs_pack, crc, save_mpk(file_lfn, addr));
        writeled(0);
      }
    }
  }
  /* Sufami Turbo Slot B: the companion minicart's own battery, flushed here beside the
     pack above because the SNES is already halted.  Only when it actually changed. */
  sufami_slotb_flush_inreset();
  /* NES battery PRG-RAM, same reason: the core is held with the SNES, read it raw */
  nesave_flush_inreset(file_lfn);
  nes_pal_persist();
#ifdef CONFIG_FDS
  /* the game's session module, same reason (MODULE_CTL_HELD): the FDS disk save (fdsdisk.bin) writes now if the
     stamp moved, with every read bounded (no fpga_test first); the SPC7110 RTC ignores it */
  module_ctl(MODULE_CTL_HELD);
#endif
  /* the savestate slot picked in the game; LAST, since ss_base rereads file_lfn */
  savestate_slot_persist();
saved:
  // don't save SGB RTC since we are in reset and it may be undefined
  rdyled(1);
  readled(1);
  writeled(1);
  snes_reset(0);
  while(get_snes_reset());
  snes_reset(1);
  fpga_dspx_reset(1);
  delay_ms(200);
  /* AFTER the flush above: clearing this first would throw away the Slot B save. */
  sufami_clear();
  netblk_exit();
}

void snes_init() {
  /* put reset level on reset pin */
  CLEAR_BIT(SNES_RESET_REG, SNES_RESET_BIT);
  /* reset the SNES */
  snes_reset(1);
}

/* A reset that restarts the running program (the button with ShortReset2Menu off or a short
   press in its "Duration" mode, the reset combo, a reset over USB) has to restart the
   Satellaview BIOS when the BS-X Town is loaded -- but the cartridge's MMC registers
   ($00-0F:5000, bsx.v) do not see the reset: after a program the Town started (from the
   house, or "play now") they still map the program, the reset vector comes from it, and the
   screen is garbage.  Put the boot mapping back with the console held in reset (every caller
   holds it), so the BIOS boots and the city comes back. */
void bsx_reset_mapping(void) {
  if(romprops.mapper_id == 3 && romprops.bsx_baseunit) set_bsx_regs(BSX_MMC_BOOT_SET, BSX_MMC_BOOT_RESET);
}

/* Everything that has to be put back while the console is held in reset, before the
   program starts again (every caller holds it). */
void snes_reset_held(void) {
  /* Link Play: what follows can take a while (the window to the RAM, up to 128 KB; the xc core's
     RAM, ~0.35 s): an MSU-1 track's DAC is held over it (a no-op when none plays) */
  uint8_t lp = linkplay_on;
  bsx_reset_mapping();
  savestate_reset_abort();
  if(lp) msu_dac_hold();
  /* Link Play on the xc core (netblk.h, THE MAP, map 3): the console's reset does not reach the
     soft CPU, which would stay in the middle of the game while the kernel starts its handshake */
  if(romprops.has_xc && lp) xc_session_reset();
  linkplay_reset();            /* Link Play: the session's save RAM, from the host's window (netblk.h, LP_APPLY) */
  if(lp) msu_dac_release();
  nes_pal_persist();
}

void snes_reset_pulse() {
  snes_reset(1);
  snes_reset_held();
  delay_ms(SNES_RESET_PULSELEN_MS);
  snes_reset(0);
}

/*
 * sets the SNES reset state.
 *
 *  state: put SNES in reset state when 1, release when 0
 */
void snes_reset(int state) {
  GPIO_DIR(SNES_RESET_REG, SNES_RESET_BIT, state);
}

static uint8_t reset_hook_skip;

static void snes_reset_skip_check(void) {
  uint8_t branch = snescmd_readbyte(SNESCMD_RESET_HOOK + 1);
  tick_t starttime;
  snescmd_writebyte(reset_hook_skip, SNESCMD_RESET_HOOK + 1);
  snes_reset(1);
  snes_reset_held();
  snes_set_mcu_cmd(0);
  delay_ms(SNES_RESET_PULSELEN_MS);
  snes_reset(0);
  starttime = getticks();
  while(snes_get_mcu_cmd() != SNES_CMD_RESET_LOOP_PASS
        && getticks() <= starttime + SNES_RESET_LOOP_TIMEOUT
        && fpga_test() == FPGA_TEST_TOKEN);
  snes_set_mcu_cmd(0);
  snescmd_writebyte(branch, SNESCMD_RESET_HOOK + 1);
}

/*
 * provides a mini reset environment to speed reset for clock synchronization
 *
 * returns: upon loop exit returns the current non-reset related command
 */
uint8_t resetButtonState = 0;
uint8_t snes_reset_loop(void) {
  uint8_t cmd = 0;
  tick_t starttime = getticks();
  tick_t resettime = starttime;
  while(fpga_test() == FPGA_TEST_TOKEN) {
    cmd = snes_get_mcu_cmd();
    if(cmd) {
      printf("snes_reset_loop: cmd=%hhx\n", cmd);
    }
    if(cmd == SNES_CMD_RESET_LOOP_FAIL) {
      snes_set_mcu_cmd(0);
      cmd = 0;
      if(getticks() > starttime + SNES_RESET_LOOP_TIMEOUT) {
        snes_reset_skip_check();
        break;
      }
      snes_reset_pulse();
      resettime = getticks();
    } else if(cmd == SNES_CMD_RESET_LOOP_PASS) {
      snes_set_mcu_cmd(0);
      cmd = 0;
      break;
    } else if(cmd) {
      break;
    } else if(getticks() > resettime + SNES_RESET_LOOP_TIMEOUT) {
      break;
    }
  }

  if (romprops.has_combo) {
    printf("combo reset: resetButtonState: %hhx\n", resetButtonState);

    if (resetButtonState) {
      // if we are not in ROM slot 0 then reload
      uint8_t romslot = sram_readbyte((romprops.mapper_id == 0 || romprops.mapper_id == 2) ? 0xFFD9 : 0x7FD9);
      if (romslot) load_rom(file_lfn, SRAM_ROM_ADDR, LOADROM_WITH_RESET);
    }
  }

  resetButtonState = 0;

  return cmd;
}

/*
 * gets the SNES reset state.
 *
 * returns: 1 when reset, 0 when not reset
 */
uint8_t get_snes_reset() {
  return !BITBAND(SNES_RESET_REG->GPIO_I, SNES_RESET_BIT);
}

/* CFG.reset_to_menu == RESET_TO_MENU_DURATION: "Duration" mode. Modes 1..3 make
   EVERY press a long reset, which short-circuits the physical detection below
   (double press within 230ms / ~1s held). Mode 4 keeps that detection alive, so
   a SHORT press just resets the running game while a LONG one goes back to the
   menu exactly like mode 3 (Rom). Everything downstream already treats it as a
   menu mode (main.c uses >= 2, snes/main.a65 uses >= 2, snes/filesel.a65 >= 3).
   The BS-X Town follows the option like any other game: a BIOS restarted by the button
   comes back without its broadcast, so modes 1..3 leave for the menu on every press there
   too (the pack and the base unit's SRAM are flushed by prepare_reset on the way out). */
#define RESET_TO_MENU_DURATION  4

uint8_t get_snes_reset_state(void) {

  static tick_t rising_ticks;
  tick_t rising_ticks_tmp = getticks();

  static uint8_t resbutton=0, resbutton_prev=0;
  static uint8_t pushes=0, reset_flag=0;

  uint8_t first_detection=0;

  uint8_t result=SNES_RESET_NONE;

  /* first check: Had the reset been pushed?
     If yes: - check for igr's double reset time and ...
             - release  */
  if(reset_flag) {
    /* 230ms are gone (time for igr's double reset)
       if time is exceeded, set pushes and reset_flag to zero  */
    if(rising_ticks_tmp > rising_ticks + 22) {
      pushes = 0;
      reset_flag = 0;
    }

    /* release reset from the sd2snes-side */
    snes_reset(0);
    delay_us(SNES_RELEASE_RESET_DELAY_US);
  }

  /* now start new cycle */
  resbutton = get_snes_reset(); /* SNES in reset? */

  if(resbutton) { /* Yes (e.g. reset-button is pressed) */

    uint8_t rtm = cfg_is_reset_to_menu();
    result = (rtm && rtm != RESET_TO_MENU_DURATION) ? SNES_RESET_LONG : SNES_RESET_SHORT;
    reset_flag = 1;

    if(!resbutton_prev) { /* push, reset tick-timer */
      pushes++;
      rising_ticks = getticks();
      if(pushes == 1) {
        first_detection = 1;
      }
      if(pushes == 2) { /* second push within 230ms -> initiate long reset */
        result = SNES_RESET_LONG;
      }
    }

    if(rising_ticks_tmp > rising_ticks + 99) { /* a (normal) long reset is detected */
      result = SNES_RESET_LONG;
    }

   /* no need to have the reset_flag set anymore
      also reset the number of pushes */
    if(result == SNES_RESET_LONG){
      pushes = 0;
      reset_flag = 0;
    }
  }

  if(reset_flag) {
    snes_reset(1);
    if(first_detection)
      delay_ms(190);
    else
      delay_ms(SNES_RESET_PULSELEN_MS);
  }

  resbutton_prev = resbutton;
  return result;
}

/*
 * SD2SNES game loop.
 * monitors SRAM changes and other things
 */
uint32_t diffcount = 0, samecount = 0, didnotsave = 0, save_failed = 0, last_save_failed = 0, saveram_offset = 0;
uint8_t sram_valid = 0;
uint8_t snes_main_loop() {
  recalculate_sram_range();

  /* Link Play (netblk.h, LPARM): the session writes nothing to the card.  The scans below stop
     with CFG.enable_autosave, which the mode turned off for this game. */
  if(linkplay_on) goto scans;

  /* save the GB RTC if enabled */
  sgb_gtc_save(file_lfn);

  /* Sufami Turbo Slot B battery.  A separate scan on purpose: the SaveRAM CRC below
     covers Slot A only, so a linkable title writing into the companion cart -- the
     whole point of the second slot -- would otherwise never reach the card. */
  sufami_slotb_autosave();

  /* the game's session module, if it has one: the SPC7110 RTC-4513 backup (rtc7110.bin),
     which writes the card only on a change, or the FDS disk save (fdsdisk.bin) */
  module_idle();

  /* NES battery PRG-RAM (the core's own PSRAM window; no-op without a battery .nes) */
  nesave_tick(file_lfn);

scans:
  /* BS-X base unit (.sfc city): the in-game SRAM autosave (calc_sram_crc / sram_reliable /
     save_srm below) reads the SAVERAM through the FPGA every loop; during a download
     RECEPTION that MCU<->FPGA traffic contends with the Town's bus + the flash-write of the
     save -> the reception corrupts and the city crashes on return.  Gate it OFF here -- the
     base cart SRAM (name/settings) is persisted on RESET instead (prepare_reset), which is
     enough since it changes rarely. */
  if(romprops.sramsize_bytes && CFG.enable_autosave && !romprops.bsx_baseunit) {
#ifdef CONFIG_RA_SNAP
    uint32_t crc_bytes = min(romprops.sramsize_bytes - saveram_offset, ra_follow ? RA_SRAM_CRC_PIECE : SRAM_REGION_SIZE);
#else
    uint32_t crc_bytes = min(romprops.sramsize_bytes - saveram_offset, SRAM_REGION_SIZE);
#endif
    saveram_crc = calc_sram_crc(SRAM_SAVE_ADDR + romprops.srambase + saveram_offset, crc_bytes, saveram_crc);
    saveram_offset += crc_bytes;
    sram_valid = sram_reliable();
    if(crc_valid && sram_valid) {
      if (saveram_offset >= romprops.sramsize_bytes) {
        if(save_failed) didnotsave++;
        if(saveram_crc != saveram_crc_old) {
          if(samecount) {
            diffcount=1;
          } else {
            diffcount++;
            didnotsave++;
          }
          samecount=0;
        }
        if(saveram_crc == saveram_crc_old) {
          samecount++;
        }
        if(diffcount>=1 && samecount==5) {
          printf("SaveRAM CRC: 0x%04lx; saving %s\n", saveram_crc, file_lfn);
          writeled(1);
          save_srm(file_lfn, romprops.ramsize_bytes, SRAM_SAVE_ADDR);
          last_save_failed = save_failed;
          save_failed = file_res ? 1 : 0;
          didnotsave = save_failed ? 25 : 0;
          /* refresh the in-game SAVES-tab block: FatFs just stamped the .srm with the
             RTC time, so an f_stat re-read is byte-consistent with load-time staging. */
          if(!save_failed) saveinfo_stage(file_lfn);
          writeled(0);
        }
        if(didnotsave>50) {
          printf("periodic save (sram contents keep changing or previous save failed)\n");
          diffcount=0;
          writeled(1);
          save_srm(file_lfn, romprops.ramsize_bytes, SRAM_SAVE_ADDR);
          last_save_failed = save_failed;
          save_failed = file_res ? 1 : 0;
          didnotsave = save_failed ? 25 : 0;
          if(!save_failed) saveinfo_stage(file_lfn);
          writeled(!last_save_failed);
        }
        saveram_offset = 0;
        saveram_crc_old = saveram_crc;
        
        printf("crc=%lx crc_valid=%d sram_valid=%d diffcount=%ld samecount=%ld, didnotsave=%ld\n", saveram_crc, crc_valid, sram_valid, diffcount, samecount, didnotsave);

        saveram_crc = 0;
      }
    }
  } else {
    diffcount = 0;
    samecount = 0;
    didnotsave = 0;
    saveram_offset = 0;
    saveram_crc_old = 0;
    saveram_crc = 0;
  }

  /* BS pack flash erase: the FPGA flips status-word bit12 when the game issues a block
     erase ($20/$D0) or chip erase ($A7/$D0).  The FPGA can't do a 64KB fill, so the MCU
     does it: fill the block (bits 10..7) -- or the whole pack on a chip erase -- with 0xFF.  Runs
     independent of autosave so delete works regardless; the change then rides the
     autosave path below to persist.  bs_pack_erase_toggle is synced at load.
     Slotted .mpk only: the BS-X cart's own pack (mapper 3) is erased by the FPGA itself
     (main.v BS_ERASE_*, on the same erase seq), because an MCU memset racing the Town's
     program writes during a download wiped the just-written directory (Error 21). */
  if(romprops.fpga_features & FEAT_BSSLOT) {
    uint16_t bs_st = fpga_status();
    uint8_t seq = (bs_st >> 11) & 0x3;       /* status bits 12-11 */
    if(seq != bs_pack_erase_seq) {
      bs_pack_erase_seq = seq;
      uint8_t blk = ((bs_st >> 8) & 0x7) | (((bs_st >> 7) & 1) << 3); /* bits 10-8 + bit7 */
      /* 0xF is block 15 or a chip erase: ask the core which (bserase.h) */
      int8_t all = (blk == 0xF) ? fpga_bs_erase_all(seq) : 0;
      uint32_t off, len;
      bs_erase_span(blk, all, &off, &len);
      sram_memset(BS_PACK_ADDR + off, len, 0xFF);
    }
  }

  /* pack autosave: chunked-CRC scan like SaveRAM above, over the 1MB pack -- the slotted
     .mpk, or the BS-X base unit's (.sfc city) with the over-the-air downloads; the decisions
     are in savetrack.h.  The baseline is seeded at load so an unchanged pack isn't
     rewritten; with autosave off the scan stops but the baseline stays for prepare_reset.
     The city, while it receives a program or writes it into the pack (the Town tuned to the
     armed channel, bsx_dl.h), gets neither the scan's PSRAM reads nor the card write: the
     scan starts over when it leaves, and the pack must then stay the same for
     SAVETRACK_STABLE scans.  The 64 KB of a pass go in 4 KB pieces with the radio's pump
     between them (a 64 KB read outlasts the 23 ms pad at the seam of its ring); save_mpk
     writes only the blocks that changed, holding the DAC meanwhile (a clean pause, not a
     stale ring). */
  uint8_t slot = (romprops.fpga_features & FEAT_BSSLOT) ? 1 : 0;
  if((slot || romprops.bsx_baseunit) && CFG.enable_autosave
     && !(romprops.bsx_baseunit && bsx_dl_receiving())) {
    uint32_t addr = slot ? BS_PACK_ADDR : SRAM_BSX_BASE_PACK_ADDR;
    uint32_t crc_bytes = min(BS_PACK_SIZE - bs_pack.offset, SRAM_REGION_SIZE);
    uint8_t valid = 1;
    for(uint32_t n = 0; n < crc_bytes; n += BS_PACK_CRC_PIECE) {
      bs_pack.crc = calc_sram_crc(addr + bs_pack.offset + n, BS_PACK_CRC_PIECE, bs_pack.crc);
      valid &= crc_valid;
      radio_game_service();
    }
    bs_pack.offset += crc_bytes;
    if(valid && sram_reliable()) {
      if(bs_pack.offset >= BS_PACK_SIZE && savetrack_scan_done(&bs_pack)) {
        printf("BS pack CRC: 0x%04lx; saving %s\n", bs_pack.crc_old, file_lfn);
        writeled(1);
        savetrack_written(&bs_pack, save_mpk(file_lfn, addr));
        writeled(0);
      }
    } else {
      savetrack_restart(&bs_pack);
    }
  } else {
    savetrack_idle(&bs_pack);
  }

  WD_SITE(WD_SITE_GET_CMD);
  return snes_get_mcu_cmd();
}

/*
 * Commands the in-game TAB menu (igmenu.bin) and the cheat overlay issue while a
 * game runs.  Served here, ONCE, because there are TWO game loops: the normal one
 * (main.c) and the parallel MSU-1 one (msu1_loop, msu1.c).  The MSU loop used to
 * let these fall through to its default arm, which ACKs (freeing the shell's
 * bounded spin) without doing the work -- so on any MSU-1 title the GUIDES viewer,
 * the SAVES slot selector, the cheat name window and the master cheat switch all
 * looked alive and did nothing.  Keeping one body is also what stops the two loops
 * from drifting again as commands are added.
 *
 * Returns 1 when the command was served; 0 leaves it to the caller's own switch
 * (resets and anything loop-specific, which differ between the two loops).
 *
 * msu_dac_hold/release bracket the arms that block on the SD card: the DAC buffer
 * is 2 KB (~11.6 ms) and a page stage blocks far longer, so a playing MSU-1 track
 * would re-wrap the last buffer audibly.  Both are no-ops when nothing is playing,
 * which is always the case outside an MSU-1 game.
 */
/* noinline: ovl/ovlreach.py checks the overlay rules from this function as a root */
uint8_t __attribute__((noinline)) game_cmd_serve(uint8_t cmd) {
  /* Link Play (netblk.h, LPARM): the in-game shell (hook, menu, savestate handler) that issues every
     command below is not installed in the mode, so one that still comes is stray -- a stale request,
     the USB, or, on map 3 (FEAT_CMD_UNLOCK: the BRAM is the game's), any write of the 65816 to
     $2A00 -- and is answered without doing anything.  Several of them write PSRAM that is the
     game's own on some cores: the cheat records ($D00000-$D3FFFF) and the guide pages
     ($C30000-$C6FFFF) lie inside the xc core's soft CPU image (xc.c), whose hook a stray write would
     undo; savestates touch the card and the console. */
  if(linkplay_on) switch(cmd) {
    case SNES_CMD_SAVESTATE:
    case SNES_CMD_LOADSTATE:
    case SNES_CMD_CHEAT_REPROGRAM:
    case SNES_CMD_ENABLE_CHEATS:
    case SNES_CMD_DISABLE_CHEATS:
    case SNES_CMD_CHEAT_NAMES_WINDOW:
    case SNES_CMD_TRAINER_CHEAT:
    case SNES_CMD_SET_SRM_SLOT:
    case SNES_CMD_GAMEOPT:
    case SNES_CMD_CHEAT_EDIT:
    case SNES_CMD_MANUAL_ZPAGE:
    case SNES_CMD_MANUAL_S1PAGE:
      return 1;
  }
#ifdef CONFIG_RA_SNAP
  /* RetroAchievements hardcore (cheat.c): the handler and the menu that issue these
     are gone, this only makes sure nothing slips through */
  if(ra_hardcore) switch(cmd) {
    case SNES_CMD_SAVESTATE:
    case SNES_CMD_LOADSTATE:
    case SNES_CMD_CHEAT_REPROGRAM:
    case SNES_CMD_TRAINER_CHEAT:
    case SNES_CMD_CHEAT_EDIT:
      return 1;
    case SNES_CMD_DISABLE_CHEATS:
      cheat_enable(1);   /* the FPGA already turned the switch off: the client's routine rides on it */
      return 1;
  }
#endif
  switch(cmd) {
    case SNES_CMD_SAVESTATE:
      msu_dac_hold();
      save_backup_state();
      msu_dac_release();
      break;
    case SNES_CMD_LOADSTATE:
      msu_dac_hold();
      load_backup_state();
      msu_dac_release();
      /* The trainer's search is NOT dropped here: this command only fires when the
         wanted slot is not resident yet (a resident one is replayed without the MCU),
         so the savestate handler re-baselines the snapshot itself on every real load
         (ss_trainer_rebase). The trainer's storage is outside $F0-$F4. */
      break;
    case SNES_CMD_CHEAT_REPROGRAM:
      cheat_reprogram_from_mirror();
      break;
    case SNES_CMD_ENABLE_CHEATS:
    case SNES_CMD_DISABLE_CHEATS:
      /* Master cheat switch (L+R+Start+A / +B combos, and X on the in-game CHEATS
         tab). The FPGA has ALREADY flipped cheat_enable by the time we get here --
         cheat.v decodes the very write to MCU_CMD that delivered this command -- so
         nothing here needs to touch the switch to make it take effect. What we do is
         keep the MCU's own view consistent: CFG.enable_cheats is what cheat_program()
         re-applies, so without this a later reprogram (e.g. closing the overlay after
         toggling a cheat) would silently undo the combo. Runtime only: NOT persisted
         to config.yml (writing the SD with the SNES frozen in the overlay is the
         documented way to wedge the MCU). */
      CFG.enable_cheats = (cmd == SNES_CMD_ENABLE_CHEATS) ? 1 : 0;
      sram_writebyte(CFG.enable_cheats ? 1 : 0, SRAM_CHEAT_MASTER_ADDR);
      break;
    case SNES_CMD_CHEAT_NAMES_WINDOW:
      /* in-game cheat overlay: stage the sliding 64-name window at the requested base
         (MCU_PARAM low 16 = absolute base index) from the $D00000 records so ALL cheats
         can be listed. Bounded (64 reads, no SD); the caller's snes_set_mcu_cmd(0) ACKs. */
      cheat_stage_names_window((int)(snes_get_mcu_param() & 0xffff));
      break;
    case SNES_CMD_TRAINER_CHEAT:
      /* in-game TRAINER tab: APPLY redeploys the freezes from the pin table; SAVE
         turns the requested address into a real cheat through the editor's own ADD
         and rewrites the .yml (the same frozen-SNES SD write as SNES_CMD_CHEAT_EDIT).
         Sibling calls, not nested: the stack peaks at the deepest one. See
         src/trainer.h. */
      msu_dac_hold();
      if(trainer_serve_request() && cheat_edit_serve(1)) {
        trainer_save_done();
        if(cheat_yaml_save_current())
          sram_writebyte(CHEAT_EDIT_RES_SAVEFAIL, SRAM_CHEAT_EDIT_ADDR + CHEAT_EDIT_OFS_RESULT);
      }
      msu_dac_release();
      break;
    case SNES_CMD_SET_SRM_SLOT:
      /* in-game SAVES tab: persist the selected SRAM slot to the sidecar (consumed on
         the NEXT game load) + refresh the status block. NEVER changes the live session
         slot -> an in-game switch cannot misroute an autosave. Bounded (1 f_write +
         f_stat loop). */
      msu_dac_hold();
      srm_slot_save(file_lfn, (uint8_t)(snes_get_mcu_param() & 0x03));
      saveinfo_stage(file_lfn);
      msu_dac_release();
      break;
    case SNES_CMD_GAMEOPT:
      /* in-game game options screen: persist the option to the game's per-game file and
         apply it to the running game at once (gameopt.c) -- the same frozen-SNES SD write as
         SET_SRM_SLOT.  current_filename: the ROM load_rom loaded, which nothing else
         writes. */
      msu_dac_hold();
      gameopt_command(game_sidecar_src((uint8_t*)current_filename),
                      snescmd_readbyte(SNESCMD_MCU_PARAM + 9),
                      snescmd_readbyte(SNESCMD_MCU_PARAM + 10),
                      snescmd_readbyte(SNESCMD_MCU_PARAM + 11), 1);
      msu_dac_release();
      break;
    case SNES_CMD_CHEAT_EDIT:
      /* in-game CHEATS tab: add / edit / delete a cheat (request in the CHEAT_EDIT
         block), redeploy live, then rewrite the game's cheat .yml -- the same
         frozen-SNES SD write SET_SRM_SLOT and SAVESTATE already do.  Sibling calls
         (see menucmd.c) keep the stack at max(edit, save). */
      msu_dac_hold();
      if(cheat_edit_serve(1) && cheat_yaml_save_current())
        sram_writebyte(CHEAT_EDIT_RES_SAVEFAIL, SRAM_CHEAT_EDIT_ADDR + CHEAT_EDIT_OFS_RESULT);
      msu_dac_release();
      break;
    case SNES_CMD_MANUAL_ZPAGE: {
      /* in-game guides viewer, scrollable 2x zoom: stage ONE WHOLE 2x page (<=119KB)
         into PSRAM $C5/$C6. MCU_PARAM: [0] = compacted guide (0..7), [1] = zoom page
         (== the 1x block index). After this the viewer pans with pure PSRAM->VRAM DMA
         and issues NO further commands until it turns the page, which is exactly why
         the pan cannot stall. Bounded + fail-safe. */
      uint32_t p = snes_get_mcu_param();
      msu_dac_hold();
      manual_stage_zpage((uint8_t)(p & 0xff),              /* guide (compacted) */
                         (uint16_t)((p >> 8) & 0xffff),    /* block or zoom page */
                         (uint8_t)((p >> 24) & 0xff));     /* mode: bit0 = page */
      msu_dac_release();
      break;
    }
    case SNES_CMD_MANUAL_S1PAGE: {
      /* in-game guides viewer, scrollable 1x: stage one whole scale-1 page so the 1x
         view pans over the page instead of jumping band to band. Its PSRAM region is
         separate from the 2x page, so both stay resident and Y toggles instantly.
         MCU_PARAM: [0] = guide, [1..2] = page. Bounded + fail-safe. */
      uint32_t p = snes_get_mcu_param();
      msu_dac_hold();
      manual_stage_s1page((uint8_t)(p & 0xff), (uint16_t)((p >> 8) & 0xffff));
      msu_dac_release();
      break;
    }
    default:
      return 0;   /* not ours: the caller's switch decides */
  }
  return 1;
}

/*
 * SD2SNES menu loop.
 * monitors menu selection. return when selection was made.
 */
#define PV_IDLE 5   /* turns of the idle loop (~20 ms each) before a preview starts */
uint8_t menu_main_loop() {
  static uint8_t pv_want, pv_idle, pv_on;   /* the unlock sound's preview: asked, idle turns, playing */
  uint8_t cmd = 0;
  /* MCU_CMD is cleared by the caller, BEFORE it raises MCU_CMD_RDY (main.c) */
  while(!cmd) {
    if(!get_snes_reset()) {
      while(!sram_reliable())printf("hurr\n");
      cmd = snes_get_mcu_cmd();
      {
        /* navigation sound effects live in their OWN mailbox byte, fully
           outside the MCU_CMD/SNES_CMD handshake (sharing it raced the real
           commands - a readdir clobbered blips, and a blip-consume once erased
           a racing SYSINFO command). Value = effect+1; anything else (e.g.
           power-on garbage) is consumed and ignored. Missing .pcm files just
           stay silent (menu_sfx_play). */
        uint8_t fx;
        fpga_set_snescmd_addr(SNESCMD_SFX_MAILBOX);
        fx = fpga_read_snescmd();
        if(fx) {
          snescmd_writebyte(0, SNESCMD_SFX_MAILBOX);
          /* "Menu sounds" toggle (CFG_ENABLE_MENU_SFX): gate HERE, on the menu's own
             copy of the CFG block (BSRAM) rather than ours, which only catches up on
             SAVE_CFG -- so flipping the option takes effect at once, also in the
             onboarding tour, which previews the answer before it is saved. While FMV
             audio loops on the DAC the nav blips are suppressed (single DAC) - the
             mailbox is still drained so none queue up for when the clip stops. */
          if((fx <= 4 || fx == 9) && sram_readbyte(SRAM_MENU_CFG_ADDR + offsetof(cfg_t, enable_menu_sfx))
             && !menu_music_active()) {
            printf("sfx %u\n", fx);
            if(fx < 9 || !menu_sfx_play(menu_sfx_files[MENU_SFX_INVITE]))
              menu_sfx_play(menu_sfx_files[fx < 9 ? fx - 1 : 1]);
          } else if(fx >= 5 && fx <= 8) {
            /* 5..8: Settings previews RetroAchievements unlock sound 1..4 (link.a65 ra_grey_snd),
               whatever "Menu sounds" says: the user asked to hear it.  Not at once: the pick's
               SAVE_CFG comes with it and writes the card for a while, with nobody at the DAC's
               pump; the sound starts once the loop has been idle for a few turns (below). */
            if(pv_on) { ra_sfx_preview_end(); pv_on = 0; }
            pv_want = fx - 4;
            pv_idle = 0;
          }
        }
      }
    }
    if(get_snes_reset()) {
      /* console reset sensed: the SNES will re-run the menu in place - full SFX
         teardown NOW so the feature set is back to the menu's own before its
         re-init (reset-safety; see menu_sfx_shutdown in msu1.c). */
      menu_sfx_shutdown();
      cmd = 0;
    }
    /* The unlock sound's preview: started after PV_IDLE turns without a command, with the DAC
       free (no clip's sound, no player); ended when it played out, and by any command -- a
       command may write the card or leave the menu, and a new pick starts over. */
    if(cmd) {
      if(pv_on) { ra_sfx_preview_end(); pv_on = 0; }
      pv_idle = 0;
    } else if(pv_on) {
      if(menu_music_ended() || !menu_music_active()) { ra_sfx_preview_end(); pv_on = 0; }
    } else if(pv_want && ++pv_idle >= PV_IDLE) {
      if(!menu_music_active() && !menu_music_locked()) {
        pv_on = ra_sfx_preview(pv_want);
        printf("sfx preview %u%s\n", pv_want, pv_on ? "" : " failed");
      }
      pv_want = 0;
    }
    gameinfo_fmv_idle_check();   /* stop a lingering FMV if its info screen closed quietly */
    int mod_busy = module_idle(); /* the open card module: the PCM / NSF player's status block, a
                                     file manager copy (no-op when none) */
    radio_idle();                 /* internet radio: the block and the end of a session (no-op when none) */
    bgaudio_idle();
    nowplay_idle();
    netblk_host_watch();          /* a USB host gone quiet: its area goes (netblk.h) */
    /* While an effect is playing the FPGA drains a DAC half-buffer every ~6 ms
       (44.1 kHz) - far faster than this 20 ms poll - so busy-service the DAC to
       the same ~20 ms budget instead of sleeping (verbatim pattern from the
       proven msu1-menu branch). No-op when idle: plain 20 ms sleep as before. */
    if(menu_sfx_active() || gameinfo_crc_on) {
      tick_t until = getticks() + MS_TO_TICKS(20);
      /* Pump the DAC, but re-check for a command each pass and bail the instant one arrives:
         otherwise a pending CMD_FMV_NEXT waits out the whole 20 ms burst, stretching the FMV
         frame interval and drifting the video ~25% behind the audio. The info screen's ROM
         CRC runs here too, one sector per pass, so the DAC is serviced between sectors. */
      do {
        menu_sfx_pump();
        menu_music_work();   /* a QOA clip: decode the next step ahead of the FPGA fetcher */
        gameinfo_crc_step();
        if(!cmd && !get_snes_reset()) cmd = snes_get_mcu_cmd();
        /* The radio's host puts ~176 KB/s of PCM in the ring by USB PUTs, each of which waits for a
           pass of the handler: serve it as soon as it is queued, not once per 20 ms pass. */
        if(!cmd && radio_active() && usbint_cmd_pending()) cmd = usbint_handler();
      } while(!cmd && getticks() < until);
    } else if(!mod_busy) {     /* a module with work queued (a copy) runs again at once */
      /* The 20 ms nap goes in 1 ms steps and ends as soon as the USB interrupt has queued a
         host command: usbint_handler() only runs after the nap, so a host talking to the menu
         waited up to 20 ms on every command. The test is a RAM flag the interrupt sets, never
         a PSRAM read; with no host the loop still turns once every ~20 ms. */
      for(int ms = 20; ms && !usbint_cmd_pending(); ms--) sleep_ms(1);
    }
    cli_entrycheck();
    if (!cmd) {
      cmd = usbint_handler();
    }
  }
  return cmd;
}

void get_selected_name(uint8_t* fn) {
  uint32_t cwdaddr;
  uint32_t fdaddr;
  char *dot;
  cwdaddr = snes_get_mcu_param();
  fdaddr = snescmd_readlong(SNESCMD_MCU_CMD + 0x08);
  printf("cwd addr=%lx  fdaddr=%lx\n", cwdaddr, fdaddr);
  uint16_t count = sram_readstrn(fn, cwdaddr, 256);
  if(count && fn[count-1] != '/') {
    fn[count] = '/';
    count++;
  }
  sram_readstrn(fn+count, fdaddr+6+SRAM_MENU_ADDR, 256-count);
  /* restore hidden file extension */
  if((dot=strchr((char*)fn, 1))) {
    *dot = '.';
  }
}

static void vsnes_bootprint(int line, int center, void *fmt, va_list arglist) {
  char bootmsg[33];
  int count;

  if(line > SNES_BOOTPRINT_MAX_LINES - 1) {
    printf("snes_bootprint: illegal line %d (range: 0..%d)\n", line, SNES_BOOTPRINT_MAX_LINES - 1);
    return;
  }

  bootmsg[sizeof(bootmsg) - 1] = 0;
  if(center) {
    char msgtmp[33];
    count = vsnprintf(msgtmp, sizeof(msgtmp) - 1, fmt, arglist);
    int centerpos = ((sizeof(bootmsg) - 1) / 2) - (strlen(msgtmp) / 2);
    vsnprintf(bootmsg + centerpos, sizeof(bootmsg) - 1 - centerpos, fmt, arglist);
    memset(bootmsg, ' ', centerpos);
    memset(bootmsg + centerpos + count, ' ', 32 - centerpos - count);
  } else {
    count = vsnprintf(bootmsg, sizeof(bootmsg) - 1, fmt, arglist);
    memset(bootmsg + count, ' ', 32 - count);
  }
  bootmsg[32] = 0;
  if(!snes_boot_configured) {
    fpga_rompgm();
    snes_reset(1);
#ifdef CONFIG_MK2
    /* the program is a card file on this board (load_bootrle): without it, or without
       fpga_mini, the SNES stays in reset -- it would run whatever the PSRAM holds -- and
       the LED siren tells why (led_error) */
    if(!load_bootrle(SRAM_MENU_ADDR) && !fpga_boot_led) fpga_boot_led = 2;
#else
    load_bootrle(SRAM_MENU_ADDR);
#endif
    sram_memset(SRAM_CMD_ADDR, SNES_BOOTPRINT_MAX_LINES*33, 0);
    set_saveram_mask(0x1fff);
    set_rom_mask(0x3fffff);
    set_mapper(0x7);
#ifdef CONFIG_MK2
    if(!fpga_boot_led)
#endif
    snes_reset(0);
    snes_boot_configured = 1;
    sleep_ms(200);
  }
  printf("snes_bootprint, line %d: \"%s\"\n", line, bootmsg);
  sram_writeblock(bootmsg, SRAM_CMD_ADDR + 33 * line, 33);
}

void snes_bootprint(int line, void* fmt, ...) {
  int center = 0;
  va_list arglist;

  va_start(arglist, fmt);
  vsnes_bootprint(line, center, fmt, arglist);
  va_end(arglist);
}

void snes_bootprint_center(int line, void *fmt, ...) {
  int center = 1;
  va_list arglist;

  va_start(arglist, fmt);
  vsnes_bootprint(line, center, fmt, arglist);
  va_end(arglist);
}

void snes_bootclear() {
  for(int line = 0; line < SNES_BOOTPRINT_MAX_LINES; line++) {
    snes_bootprint(line, "                                \0");
  }
}

void snes_bootprint_version() {
  hwinfo_t hwinfo;
  get_hwinfo(&hwinfo);
  snes_bootprint(0,"   v" CONFIG_VERSION);
  snes_bootprint_center(23, "%s Rev.%s", hwinfo.modelname, hwinfo.revname);
}

void snes_menu_errmsg(int err, void* msg) {
  sram_writeblock(msg, SRAM_CMD_ADDR+1, 64);
  sram_writebyte(err, SRAM_CMD_ADDR);
}

uint8_t snes_get_last_game_index() {
  return sram_readbyte(SRAM_PARAM_ADDR);
}

uint8_t snes_get_mcu_cmd() {
  fpga_set_snescmd_addr(SNESCMD_MCU_CMD);
  return fpga_read_snescmd();
}

void snes_set_mcu_cmd(uint8_t cmd) {
  fpga_set_snescmd_addr(SNESCMD_MCU_CMD);
  fpga_write_snescmd(cmd);
}

uint8_t snes_get_snes_cmd() {
  fpga_set_snescmd_addr(SNESCMD_SNES_CMD);
  return fpga_read_snescmd();
}

void snes_set_snes_cmd(uint8_t cmd) {
  fpga_set_snescmd_addr(SNESCMD_SNES_CMD);
  fpga_write_snescmd(cmd);
}

void echo_mcu_cmd() {
  snes_set_snes_cmd(snes_get_mcu_cmd());
}

uint32_t snes_get_mcu_param() {
  fpga_set_snescmd_addr(SNESCMD_MCU_PARAM);
  return (fpga_read_snescmd()
         | ((uint32_t)fpga_read_snescmd() << 8)
         | ((uint32_t)fpga_read_snescmd() << 16)
         | ((uint32_t)fpga_read_snescmd() << 24));
}

void snescmd_writeshort(uint16_t val, uint16_t addr) {
  fpga_set_snescmd_addr(addr);
  fpga_write_snescmd(val & 0xff);
  fpga_write_snescmd(val >> 8);
}

void snescmd_writebyte(uint8_t val, uint16_t addr) {
  fpga_set_snescmd_addr(addr);
  fpga_write_snescmd(val);
}

uint8_t snescmd_readbyte(uint16_t addr) {
  fpga_set_snescmd_addr(addr);
  return fpga_read_snescmd();
}

uint16_t snescmd_readshort(uint16_t addr) {
  uint16_t data = 0;
  fpga_set_snescmd_addr(addr);
  data = fpga_read_snescmd();
  data |= (uint16_t)fpga_read_snescmd() << 8;
  return data;
}

uint32_t snescmd_readlong(uint16_t addr) {
  uint32_t data = 0;
  fpga_set_snescmd_addr(addr);
  data = fpga_read_snescmd();
  data |= (uint32_t)fpga_read_snescmd() << 8;
  data |= (uint32_t)fpga_read_snescmd() << 16;
  data |= (uint32_t)fpga_read_snescmd() << 24;
  return data;
}

void snes_get_filepath(uint8_t *buffer, uint16_t length) {
  uint32_t path_address = snescmd_readlong(SNESCMD_MCU_PARAM);
  sram_readstrn(buffer, path_address, length-1);
printf("%s\n", buffer);
}

uint16_t snescmd_writeblock(void *buf, uint16_t addr, uint16_t size) {
  fpga_set_snescmd_addr(addr);
  uint16_t count=size;
  while(count--) {
    fpga_write_snescmd(*(uint8_t*)buf++);
  }
  return size;
}

uint16_t snescmd_readblock(void *buf, uint16_t addr, uint16_t size) {
  fpga_set_snescmd_addr(addr);
  uint16_t count=size;
  uint16_t i = 0;
  while(count--) {
    ((uint8_t*)buf)[i++] = fpga_read_snescmd();
  }
  return size;
}

uint64_t snescmd_gettime(void) {
  fpga_set_snescmd_addr(SNESCMD_MCU_PARAM);
  uint8_t data[12];
  for(int i=0; i<12; i++) {
    data[11-i] = fpga_read_snescmd();
  }
  return srtctime2bcdtime(data);
}

uint16_t snescmd_readstrn(void *buf, uint16_t addr, uint16_t size) {
  fpga_set_snescmd_addr(addr);
  uint16_t elemcount = 0;
  uint16_t count = size;
  uint8_t* tgt = buf;
  while(count--) {
    if(!(*(tgt++) = fpga_read_snescmd())) break;
    elemcount++;
  }
  tgt--;
  if(*tgt) *tgt = 0;
  return elemcount;
}

#define BRAM_SIZE (256 - (SNESCMD_INGAME_HOOK - SNESCMD_MCU_CMD))

/* Offset of the stub's `sta @NMI_PAD` inside the hook image, and the four bytes it
   must contain. The stub opens php / rep #$20 / pha / lda @$004218 / sta @NMI_PAD,
   so the store starts at byte 8. It is checked, not assumed: the FPGA fills branch
   offsets that are relative to fixed addresses in this stub, so if a future edit ever
   moves the store, patching blind would corrupt the hook for every game. */
#define HOOK_PADSTORE_OFF (8)

/* EnableIngamePad2: replace that store with `jsl @hx_pad` (also four bytes, so
   nothing in the stub moves) and the in-game gestures start listening to the
   controller in port 2 as well -- see snes/hookxlate.a65 for the arbitration rules.
   Off (the default) leaves the image byte-for-byte as it has always been, so the
   extra ~30 cycles per hook entry are paid only by someone who asked for them.
   The menu publishes hx_pad's far address in its header; the capability BIT is what
   says so, since an older menu has RESET's own opcodes at that address and they read
   back as a plausible bank-$C1 pointer. */
extern sgb_romprops_t sgb_romprops;

static void snescmd_patch_pad2(uint8_t *bram) {
  uint8_t far[3];
  uint8_t *st = bram + HOOK_PADSTORE_OFF;

  /* An NTT Data keypad in port 1 (seen by the menu) needs hx_pad too: its ID nibble is
     4, so its raw word never matches a gesture. hx_pad reads CFG itself and leaves port 2
     alone when EnableIngamePad2 is off. */
  if(!CFG.enable_ingame_pad2 && sram_readbyte(SRAM_PAD1_ID_ADDR) != PAD_ID_NTT) return;
  /* hx_pad sits in the menu's bank $C1, which only the SNES cores map to the menu: on
     the SGB core $C1 is the SGB BIOS, so the jsl would run BIOS bytes inside the NMI.
     (The console players never run this stub.) */
  if(sgb_romprops.has_sgb) return;
  if(st[0] != ASM_STA_ABSLONG
     || st[1] != (SNESCMD_NMI_PAD & 0xff)
     || st[2] != (SNESCMD_NMI_PAD >> 8)
     || st[3] != 0x00) {
    printf("pad2: nmihook layout changed, not patching\n");
    return;
  }
  if(!(menu_cap_feat() & MENU_CAP_FEAT_HXPAD)) {
    printf("pad2: menu does not publish hx_pad\n");
    return;
  }
  sram_readblock(far, SRAM_MENU_ADDR + MENU_ADDR_HXPAD, sizeof(far));
  if(far[2] != MENU_HXPAD_BANK) {
    printf("pad2: hx_pad in bank %02x, expected %02x\n", far[2], MENU_HXPAD_BANK);
    return;
  }
  st[0] = ASM_JSL;
  st[1] = far[0];
  st[2] = far[1];
  st[3] = far[2];
}

/* The late-NMI check (snes/nmihook.a65, nmi_late_ext): an NMI the CPU takes outside vblank,
   because a DMA it was halted on ran past it, goes straight back to the game, and the costly
   part of the hook waits for the next NMI in vblank.  The block sits in the menu image
   HOOK_LATE_SRC_OFF bytes after the stub (utils/hookcheck.py checks it) and runs at
   SNESCMD_NMI_LATE_EXT.  It opens with the stub's own pad store, so the store at
   HOOK_PADSTORE_OFF becomes `jmp SNESCMD_NMI_LATE_EXT` + $00: the pad is still read where it
   always was, the block goes back to the stub's branch1, every byte the FPGA serves stays where
   it is, and the jmp keeps the store's last two bytes, so the block can put the store back
   with one word when the game turns out to be hooked through the IRQ.  Only a plain store is
   replaced (EnableIngamePad2's `jsl @hx_pad` keeps the stub as it was), and a menu without the
   block (its first bytes are that same store and the vblank test) leaves the stub alone. */
#define HOOK_LATE_SRC_OFF (0xcd)
#define HOOK_LATE_SIZE    (48)

static void snescmd_install_late(uint8_t *bram, uint16_t bram_src) {
  static const uint8_t store[4] = { ASM_STA_ABSLONG, SNESCMD_NMI_PAD & 0xff, SNESCMD_NMI_PAD >> 8, 0x00 };
  uint8_t ext[HOOK_LATE_SIZE];
  uint8_t *st = bram + HOOK_PADSTORE_OFF;
  if(memcmp(st, store, sizeof(store))) return;
  sram_readblock(ext, SRAM_MENU_ADDR + bram_src + HOOK_LATE_SRC_OFF, sizeof(ext));
  if(memcmp(ext, store, sizeof(store)) || ext[4] != ASM_LDA_ABSLONG) return;
  snescmd_writeblock(ext, SNESCMD_NMI_LATE_EXT, sizeof(ext));
  st[0] = ASM_JMP_ABS;
  st[1] = SNESCMD_NMI_LATE_EXT & 0xff;
  st[2] = SNESCMD_NMI_LATE_EXT >> 8;
  st[3] = 0x00;
}

void snescmd_prepare_nmihook() {
  uint16_t bram_src = sram_readshort(SRAM_MENU_ADDR + MENU_ADDR_BRAM_SRC);
  uint8_t bram[BRAM_SIZE];
  sram_readblock(bram, SRAM_MENU_ADDR + bram_src, BRAM_SIZE);
  snescmd_patch_pad2(bram);
  snescmd_install_late(bram, bram_src);
  /* Which port the stub published is per-frame state, and this region survives a
     reset: clear it here, with the fresh stub, so a game that starts with the feature
     off can never inherit a 1 from the previous one and send the savestate matcher
     to $421A. */
  sram_writeshort(0, SRAM_HX_PAD_SRC_ADDR);
  sram_writeshort(0, SRAM_HX_PAD2_ADDR);
//  snescmd_writeblock(bram, SNESCMD_HOOKS, 40);
  snescmd_writeblock(bram, SNESCMD_INGAME_HOOK, BRAM_SIZE);
  reset_hook_skip = bram[SNESCMD_RESET_HOOK + 1 - SNESCMD_INGAME_HOOK];
}

void status_load_to_menu() {
  sram_writeblock(&STM, SRAM_MCU_STATUS_ADDR, sizeof(mcu_status_t));
}

void status_save_from_menu() {
  sram_readblock(&STS, SRAM_SNES_STATUS_ADDR, sizeof(snes_status_t));
}

/*
   The goals of this function are the following:
   - detect a small, fixed set of popular games where the save location is a known, strict subset of sram.
     this avoids switching to the periodic save to sd mode.
   - revert to full sram save if there is any change in the rom.  this includes minor hacks that don't change save location.
   - not support any user control beyond rom modification.
     user control is very error prone: bad crc when rom is modified, incorrect save region definition, etc.
   - very limited rom hack coverage.  if the hack changes then it will no longer benefit without an updated crc.

   The full sram location is still loaded and saved.  The restricted bounds are only used to detect when to save.
*/
// FIXME do the CRC in FPGA while loading
void recalculate_sram_range() {
  static uint32_t crc = 0;
  static uint32_t cur_addr = 0;
  static uint32_t end_addr = 0;

  /* Only a game that SramOffsetTable can match is worth the hash: the table lists SA-1 and
     Super FX titles only, all with SaveRAM, and the result only moves the autosave's CRC
     window, which a Link Play session (no autosave) never scans.  The hash reads the whole
     ROM, 64 KB per snes_main_loop pass with the USB server waiting: ~110 ms of every
     ~270 ms on the Mk.II, for ~11 s after loading a 2.5 MB ROM.  An entry for another
     chip needs this test widened. */
  if (!sram_crc_valid
      && (linkplay_on || !romprops.sramsize_bytes || !(romprops.has_sa1 || romprops.has_gsu))) {
    sram_crc_valid = 1;
    return;
  }

  if (!sram_crc_valid && sram_valid) {
    /*
      there is a very small chance of collision.  there are several ways to avoid this:
      - incorporate (concatenate) checksum16 or other information
      - use a better hash function like sha-256
     */

    if (sram_crc_init) {
      printf("\nCalculating rom hash for: base=%06lx, size=%ld\n", SRAM_ROM_ADDR + romprops.load_address, sram_crc_romsize);
      crc = 0;
      cur_addr = SRAM_ROM_ADDR + romprops.load_address;
      end_addr = cur_addr + sram_crc_romsize;
      sram_crc_init = 0;
    }

    /*
      Pick a small enough transfer size where USB transfers don't lose connection during ROM load.
      It's possible that we switch to periodic save before this is complete.  This is ok because
      it will switch back if the rom bounds change and the new SaveRAM CRC stops changing.
    */
    uint32_t crc_bytes = min(end_addr - cur_addr, SRAM_REGION_SIZE);
    crc = calc_sram_crc(cur_addr, crc_bytes, crc);
    cur_addr += crc_bytes;

    if (crc_valid && end_addr && cur_addr >= end_addr) {
      printf("\nFinished rom hash: %08lx\n", crc);

      for (uint32_t i = 0; i < (sizeof(SramOffsetTable)/sizeof(SramOffset)); i++) {
        if (crc == SramOffsetTable[i].crc) {
          romprops.srambase = SramOffsetTable[i].base;
          romprops.sramsize_bytes = SramOffsetTable[i].size;
          printf("Rom hash match: base=%lx size=%lx\n", romprops.srambase, romprops.sramsize_bytes);

          // reset some current crc state
          saveram_crc = 0;
          //saveram_crc_old = 0; // leave as-is incase we currently match
          saveram_offset = 0;
          break;
        }
      }

      cur_addr = 0;
      end_addr = 0;
      sram_crc_init  = 1;
      sram_crc_valid = 1;
    }
  }
}
