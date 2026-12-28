/* sd2snes - menu command handlers (MCU side). See menucmd.h. */

#include <string.h>
#include "config.h"
#include "uart.h"
#include "ff.h"
#include "fileops.h"
#include "diskio.h"   /* ff_sd_offload / sd_offload_tgt: the welcome clip streams with SD DMA */
#include "fpga.h"
#include "fpga_spi.h"
#include "filetypes.h"
#include "memory.h"
#include "netblk.h"
#include "linkmenu.h"  /* the game of an online room (card overlay 4) */
#include "radio.h"
#include "bgaudio.h"
#include "nowplay.h"
#include "snes.h"
#include "cover.h"
#include "gameinfo.h"
#include "smc.h"
#include "sufami.h"
#include "cfg.h"
#include "patch.h"
#include "patchmeta.h"
#include "cheat.h"
#include "cheatedit.h"
#include "theme.h"
#include "manual.h"
#include "memtest.h"
#include "msu1.h"     /* menu_music_locked: the DAC claim menucmd_fmv_gate honours */
#include "pcmplay.h"
#include "module.h"
#include "menucmd.h"
#include "led.h"
#include "menuovl.h"
#include "menuaux.h"
#include "fileman.h"
#include "gameopt.h"
#include "snesamp.h"
#include "ovl.h"      /* a patched list launch needs ovl2 (menucmd_launch_rom) */
#include "msupack.h"  /* the MSU-1 pack the patch query listed and LOADROM picks */
#include "util.h"
#include "timer.h"    /* getticks: seed for the random menu-music draw */
#include "rtc.h"      /* get_bcdtime: mixed into that seed when the RTC is valid */

uint8_t msupack_count;   /* resident: the LOADROM after the query reads them (msupack.h) */
uint32_t msupack_rom;

extern volatile cfg_t CFG;
extern volatile mcu_status_t STM;
extern volatile snes_status_t STS;
extern snes_romprops_t romprops;

/* Keeps a handler's 256-byte path buffer out of its caller's frame.  menucmd_dispatch
   sits under EVERY menu command, so a buffer the optimizer folds into it is paid on
   paths that never touch it -- and stack+heap headroom here is a couple of KB. */
#define NO_INLINE __attribute__((noinline))

/* Drop any Recent/Favorite list entries whose ROM file no longer exists, then
   re-publish both lists + status to the SNES.  Called after every ROM delete
   (browser / favorites / recents) so a now-missing game can't linger in those
   lists and hang the loader when opened.  The boot-time check (main) covers
   files removed on a PC between sessions.  cfg_validity_check rewrites a .cfg
   (keeping a .bak) only when something actually changed. */
void revalidate_game_lists(void) {
  cfg_validity_check_listed_games(LAST_FILE);
  STM.num_recent_games = cfg_dump_listed_games_for_snes(LAST_FILE, SRAM_LASTGAME_ADDR, 1);
  cfg_validity_check_listed_games(FAVORITES_FILE);
  STM.num_favorite_games = cfg_dump_listed_games_for_snes(FAVORITES_FILE, SRAM_FAVORITEGAMES_ADDR, 0);
  status_load_to_menu();
}

/* Resolve the Recents/Favorites entry at the index in MCU_PARAM (low byte) to
   the name its sidecar files (.srm/.yml) are keyed off: the PATCH for a
   patched entry (consistent with in-game current_ips_srm_source), the base
   ROM otherwise.  Raw entry lands in file_lfn; patchpath is caller scratch. */
static NO_INLINE char *listed_game_sidecar_source(const uint8_t *listfile) {
  /* The result is returned in the global file_lfn (not a caller stack buffer) and
     the scratch patchpath is OUR local, popped on return.  This matters: the cheat
     menu reaches cheat_yaml_load()/cheat_yaml_save() through this on the recents/
     favorites path, and those carry a large frame (cheat_record_t + yaml_token_t).
     Keeping a 256-byte buffer alive in the *caller* across that call added enough
     depth to overflow the LPC1756's ~4 KB stack into .bss (recents cheats showed
     "no cheats"/hung; the shallower browser path was fine).  Resolving here and
     returning a global keeps the cheat-load stack as shallow as the browser. */
  char patchpath[256];
  cfg_get_listed_game_raw(listfile, file_lfn,
                          listed_game_resolve_index(listfile, snes_get_mcu_param() & 0xff));
  if(cfg_parse_patch_entry((char*)file_lfn, patchpath, sizeof(patchpath))) {
    /* patched entry: the sidecar key is the patch path -- move it into file_lfn */
    strlcpy_nul((char*)file_lfn, patchpath, sizeof(file_lfn));
  }
  return (char*)file_lfn;
}

/* Where a command's target comes from: cover, info screen, autoboot, favorites,
   cheats and delete each exist in a browser flavour and one per game list, and this
   is the only thing that differs between them. */
const uint8_t *sel_list(sel_src_t s) {
  return (s == SEL_FAV) ? FAVORITES_FILE : LAST_FILE;
}

/* The list index the menu left in MCU_PARAM, mapped back to storage order.
   Identity for recents; only sorted favorites permute. */
uint8_t sel_index(sel_src_t s) {
  if(s == SEL_BROWSER) return 0;   /* no list index: MCU_PARAM holds the browser selection */
  return listed_game_resolve_index(sel_list(s), snes_get_mcu_param() & 0xff);
}

/* Put the target's path in file_lfn.  `raw` keeps a patched list entry's
   "<rom>\t<patch>" tag, which the browser has no equivalent of.  For the browser
   MCU_PARAM is filled like LOADROM's params (cwd + selected entry), so
   get_selected_name works for all of these. */
void sel_name(sel_src_t s, int raw) {
  if(s == SEL_BROWSER) {
    get_selected_name(file_lfn);
  } else if(raw) {
    cfg_get_listed_game_raw(sel_list(s), file_lfn, sel_index(s));
  } else {
    cfg_get_listed_game(sel_list(s), file_lfn, sel_index(s));
  }
}

/* The name the target's sidecar files (.srm/.yml) are keyed off.  For a list entry
   that is the PATCH of a patched game (see listed_game_sidecar_source); the browser
   has no tag to parse. */
NO_INLINE char *sel_sidecar(sel_src_t s) {
  if(s == SEL_BROWSER) {
    get_selected_name(file_lfn);
    return (char*)file_lfn;
  }
  return listed_game_sidecar_source(sel_list(s));
}

/* Box art for the highlighted game.  load_cover is bounded + fail-safe; all three
   sources share the $C9 staging area. */
static void cover_from(sel_src_t s) {
  sel_name(s, 0);
  load_cover(file_lfn, SRAM_COVER_ADDR);
}

/* Pre-boot info screen: parse /sd2snes/info/<rom>.yml + stage cover/screenshot.
   Bounded + fail-safe and does NOT boot, so there is no NACK -- the menu polls the
   GAMEINFO status in $FF6000. */
static void gameinfo_from(sel_src_t s) {
  sel_name(s, 0);
  gameinfo_load(file_lfn);
  /* publish MANUAL_GUIDES/MANUAL_META for this game so the info screen can show the
     "X: Guides" footer and open the viewer before booting. Cached on the path: the
     screen restages on every Up/Down and a full probe is a directory pass. */
  manual_stage_meta_cached(file_lfn);
  gameinfo_fmv_touch();
}

/* Load/save the cheat YAML.  On the list paths the SNES rewrites MCU_PARAM with the
   list index right before sending these: the cheat toggle handler clobbers it. */
static void cheats_from(sel_src_t s, int save) {
  /* No 256-byte buffer in this frame: sel_sidecar resolves into the global file_lfn,
     so this stays as shallow as the browser path. */
  char *src = sel_sidecar(s);
  printf(save ? "Save cheats for: %s (src %d)\n" : "Load cheats for: %s (src %d)\n",
         src, (int)s);
  /* the list's save answers in the cheat editor's result byte (the SNES pre-zeroes it;
     a 0 after the $55 is a firmware without the answer): OK also when nothing changed */
  if(save) sram_writebyte(cheat_yaml_save((uint8_t*)src) ? CHEAT_EDIT_RES_SAVEFAIL : CHEAT_EDIT_RES_OK,
                          SRAM_CHEAT_EDIT_ADDR + CHEAT_EDIT_OFS_RESULT);
  else     cheat_yaml_load((uint8_t*)src);
}

/* The saves screen (SNES_CMD_SAVES): the game's saves keyed like delete_srm_for's, the
   action, then SAVES_BLK republished for the screen to redraw from. */
static NO_INLINE void saves_from(void) {
  uint8_t where = snescmd_readbyte(SNESCMD_MCU_PARAM + 8);
  uint8_t op = snescmd_readbyte(SNESCMD_MCU_PARAM + 9);
  uint8_t ks = snescmd_readbyte(SNESCMD_MCU_PARAM + 10);
  uint8_t dst = snescmd_readbyte(SNESCMD_MCU_PARAM + 11);
  saves_command(sel_sidecar(where == 2 ? SEL_FAV : where == 1 ? SEL_RECENT : SEL_BROWSER),
                op, ks >> 4, ks & 0x0f, dst);
}

/* The game options screen (SNES_CMD_GAMEOPT from the menu): the game's per-game file
   keyed like its saves, GAMEOPT_BLK republished. */
static NO_INLINE void gameopt_from(void) {
  uint8_t where = snescmd_readbyte(SNESCMD_MCU_PARAM + 8);
  uint8_t op = snescmd_readbyte(SNESCMD_MCU_PARAM + 9);
  uint8_t idx = snescmd_readbyte(SNESCMD_MCU_PARAM + 10);
  uint8_t val = snescmd_readbyte(SNESCMD_MCU_PARAM + 11);
  sel_src_t s = where == 2 ? SEL_FAV : where == 1 ? SEL_RECENT : SEL_BROWSER;
  sel_name(s, 0);                    /* the ROM decides which options apply to it */
  gameopt_classify((const char*)file_lfn);
  gameopt_command(sel_sidecar(s), op, idx, val, 0);
}

/* SNES_CMD_LINK_GAME / SNES_CMD_LINK_FP (linkmenu.c, card overlay 4): the game a room or a context
   menu is for, in file_lfn -- a list entry raw for LINK_GAME, its ROM part for LINK_FP; or the file
   LR_PATH names already (LR_WHERE_PATH: the card's file a host found for a list entry, netblk.h). */
static NO_INLINE void link_sel(int raw) {
  uint8_t where = snescmd_readbyte(SNESCMD_MCU_PARAM + 8);
  file_lfn[0] = 0;
  if(where == LR_WHERE_PATH) {
    sram_readstrn(file_lfn, SRAM_LROOM_ADDR + LR_PATH, LR_PATH_LEN);
    return;
  }
  sel_name(where == 2 ? SEL_FAV : where == 1 ? SEL_RECENT : SEL_BROWSER, raw);
}

/* Stage where the browser should reopen after a menu reload, and arm the one-shot
   ST_RESTORE_BROWSER flag the SNES reads on the next boot.

   Every theme/BGM action cold-boots the menu (menu_reload -> the outer loop reloads
   m3nu.bin and resets the SNES), and clear_wram fills $7E/$7F with $55, so the menu's
   own dirlog/filesel_sel cannot survive -- only strings in BSRAM do. filesel_nav_restore
   re-navigates the path component by component from these, the same way
   filesel_nav_last does for reset-to-menu.

   `path` = full SD path of the item that was acted on (browser selections), or NULL when
   the action came from the config menu, in which case we reopen the folder the browser is
   sitting in (FILESEL_CWD, which the menu keeps at SRAM_MENU_FILEPATH_ADDR) with no item
   pre-selected. Never reuse SRAM_LASTGAME_DIR/FILE for this: those are rewritten on every
   menu boot by cfg_dump_listed_games_for_snes. */
/* Set by SNES_CMD_LOAD_ONBOARDING: the next menu load (main.c) boots the tour ROM
   instead of the menu.  Cleared by SNES_CMD_ONBOARDING_DONE; a power cycle mid-tour
   also clears it, and the gate asks again because the flag was never saved. */
uint8_t onboarding_pending;
uint8_t menu_handoff;

NO_INLINE void browser_pos_save(const char *path) {
  char dir[256];
  const char *slash = path ? strrchr(path, '/') : NULL;
  if(slash) {
    size_t dir_len = slash - path;
    if(dir_len == 0 || dir_len >= sizeof(dir)) {
      strcpy(dir, "/");
    } else {
      memcpy(dir, path, dir_len);
      dir[dir_len] = 0;
    }
    sram_writestrn((uint8_t*)dir, SRAM_BROWSER_DIR_ADDR, sizeof(dir));
    sram_writestrn((uint8_t*)(slash + 1), SRAM_BROWSER_FILE_ADDR, 256);
  } else {
    /* no path: reopen the browser's current folder, cursor left at the top */
    sram_readstrn(dir, SRAM_MENU_FILEPATH_ADDR, sizeof(dir));
    if(dir[0] != '/') strcpy(dir, "/");
    sram_writestrn((uint8_t*)dir, SRAM_BROWSER_DIR_ADDR, sizeof(dir));
    sram_writestrn((uint8_t*)"", SRAM_BROWSER_FILE_ADDR, 1);
  }
  STM.restore_browser = 1;
}

/* "Create patched ROM" (SNES_CMD_EXPORT_PATCHED_ROM).
 *
 * Lifted out of the command switch because it is a whole procedure rather than a
 * dispatch: it halts the SNES, drives a full load_rom + patch, streams the image
 * out and drags every sidecar across.
 *
 * The ROM path comes in through file_lfn, which the CALLER fills via
 * get_selected_name -- and it must do so only AFTER reading the index out of
 * MCU_PARAM, because get_selected_name goes through set_mcu_addr, which preserves
 * only the low 24 bits.
 *
 * Leaves the SNES HELD IN RESET on every path.  That is deliberate: PSRAM at
 * 0x000000 now holds the exported GAME, so releasing the CPU would boot it and let
 * it run -- reprogramming the PPU and trampling WRAM -- throughout the menu
 * teardown that follows (RTC probe, cfg_save, ...), until the reload's reset pulse
 * cut it off mid-stride.  The caller's menu_reload owns the reset from here: it
 * restores the base core, loads the menu image and issues snes_reset(1)/(0) itself.
 *
 * Returns the PATCH_EXPORT_* code to park for the reloaded browser to report.
 */
static uint8_t patch_export_command(uint8_t xidx) {
  uint8_t result = PATCH_EXPORT_FAILED;

  /* A Game Boy ROM is staged behind the SGB BIOS at a different base, so
     exporting it would write out the BIOS, not the game. */
  if(xidx >= 1 && xidx <= IPS_MAX_PATCHES && !path_is_gb((char*)file_lfn)) {
    uint32_t rom_bytes;

    ips_pending_index = xidx;
    sram_readstrn(current_ips_srm_source,
                  SRAM_IPS_TEXT_ADDR + IPS_PATH_BASE
                  + (uint32_t)(xidx - 1) * IPS_PATH_LEN,
                  sizeof(current_ips_srm_source));

    /* Refuse a name collision HERE, before the SNES is halted and before the
       multi-second load_rom+patch: re-running an export is almost always an
       accident, and the old answer -- silently minting "<...> 2.sfc" -- duplicated
       a multi-MB ROM and split its saves off under the new stem.  The SNES is
       still alive spinning in pcr_wait; the menu reload the caller issues either
       way is what recovers it, and the reloaded browser reports EXISTS.
       (PSRAM reads with the menu live are the norm; nothing here remaps.) */
    if(patch_export_exists(current_ips_srm_source)) {
      result = PATCH_EXPORT_EXISTS;
    } else {
      /* STOP THE SNES FIRST.  It is spinning inside patch_create_rom, executing the
         MENU out of PSRAM -- and load_rom reprograms the cartridge mapping for the
         game (set_rom_mask, set_mapper) LONG before its own assert_reset.  The moment
         that remap lands, the code under the spinning CPU changes and it runs off
         into whatever the new mapping exposes, scribbling over the PPU (the shredded
         header rows).  The normal boot path is immune because the SNES waits in the
         WRAM trampoline at $7EF000, off the cartridge entirely; the export has no
         trampoline, so it must halt the CPU. */
      assert_reset();

      current_ips_flags = sram_readbyte(SRAM_IPS_LIST_ADDR + IPS_FLAGS_BASE + xidx - 1);
      patch_export_size = 0;
      patch_last_ok = 0;
      bps_status = BPS_ST_NONE;   /* a load that stops before the patch must not read an old one */
      rom_export_active = 1;   /* keep the SNES in reset across the dump */
      rom_bytes = load_rom(file_lfn, SRAM_ROM_ADDR, LOADROM_WITH_RESET);
      rom_export_active = 0;
      /* A game's session module (the SPC7110 RTC) holds the block the export's card
         overlay loads into: stop it now, as the menu reload that follows would. */
      module_drop();

      /* load_rom boots on through a failed patch by design; the export must not.
         Writing the .sfc from an unpatched (or half-patched) image hands the user a
         file that lies about what it contains -- and for a failed BPS
         patch_export_size is 0, so it would be the pristine ROM verbatim.
         A BPS also says what the ROM has to be before (refused by bps_apply when it is
         not: BADSRC) and after (the file is checked as it is written: BADCRC). */
      int wr = 0;
      if(rom_bytes && patch_last_ok)
        wr = patch_export_write(current_ips_srm_source,
                                SRAM_ROM_ADDR + romprops.load_address,
                                patch_export_size ? patch_export_size
                                                  : romprops.romsize_bytes,
                                bps_status == BPS_ST_OK ? &bps_target_crc : NULL);
      if(bps_status == BPS_ST_BADSRC) result = PATCH_EXPORT_BADSRC;
      if(wr < 0) result = PATCH_EXPORT_BADCRC;
      if(wr > 0) {
        /* Bring the cover, info screen, guides, cheats and saves along, so the new
           entry is not a bare ROM the user has to re-decorate by hand.  MUST run
           before current_ips_srm_source is cleared below: the saves and states of a
           patched session are filed under the PATCH's name.
           current_filename: load_rom stashes the path of the ROM it loaded
           there and nothing else touches it. */
        result = patch_export_copy_assets((uint8_t*)current_filename,
                                          current_ips_srm_source)
               ? PATCH_EXPORT_OK : PATCH_EXPORT_PARTIAL;
      }
    }
  }

  ips_pending_index = 0;
  current_ips_srm_source[0] = '\0';
  current_ips_flags = 0;
  return result;
}

/* The info screen's Up/Down stepped onto a folder (snes/gameinfo.a65, gnav_msu_dir): answer
   MCU_PARAM+7 = 'M' when it may open as its MSU-1 game.  MCU_PARAM is set like LOADROM, so
   get_selected_name yields "<cwd>/<folder>/"; the menu zeroed +7, and every other outcome
   leaves it at "no". */
static NO_INLINE void msu_probe(void) {
  uint8_t path[256];
  get_selected_name(path);
  size_t n = strlen((char*)path);
  if(n > 1 && path[n-1] == '/') path[n-1] = 0;
  if(CFG.open_msu_folders && dir_may_open_as_msu(path))
    snescmd_writebyte('M', SNESCMD_MCU_PARAM + 7);
}

/* Commands issued FROM the pre-boot info screen, i.e. the ones that must NOT stop a running FMV.
   Everything else means the SNES left that screen (see the call site in the menu loop).
     - FMV_NEXT                        : the pump itself
     - GAME_INFO / _RECENT / _FAVORITE : a different game selected while the screen stays up
     - GI_DESC_FULL                    : Y = full description, drawn OVER the still-playing clip.
                                         Stopping here killed the video AND its audio for good
                                         (nothing ever re-opens the .fmv) -- that was the bug.
     - MANUAL_S1PAGE / MANUAL_ZPAGE    : the manual viewer opened from the info screen; the same
                                         reasoning applies on the way back out of it.
   MSU_PROBE / READDIR are NOT here although Up/Down on the screen sends them while stepping
   across folders: they stop the clip, and the step reloads the panel whenever it sent one. */
static int cmd_keeps_fmv(uint8_t cmd) {
  return cmd == SNES_CMD_FMV_NEXT
      || cmd == SNES_CMD_GAME_INFO
      || cmd == SNES_CMD_GAME_INFO_RECENT
      || cmd == SNES_CMD_GAME_INFO_FAVORITE
      || cmd == SNES_CMD_GI_DESC_FULL
      || cmd == SNES_CMD_WIFI_GET          /* the sheet's RetroAchievements line (netblk.h, WIFI_OP_RA_GAME) */
      || cmd == SNES_CMD_MANUAL_S1PAGE
      || cmd == SNES_CMD_MANUAL_ZPAGE;
}

/* FMV plays only while the info screen is up. Any command the info screen itself does NOT
   issue (see cmd_keeps_fmv) means the SNES left the screen -> stop it (close the file + the
   DAC clip) so the DAC frees up for the browser's nav SFX. No-op if no FMV is active.
   (Returning to the Favorites/Recents list issues NO command -> the idle watchdog in snes.c
   covers it.) */
/* The first-boot tour's welcome clip: the video into PSRAM for the tour to play
   (snes/onboarding/onb_welcome.a65), the jingle stays on the card (SNES_CMD_ONB_WELCOME).
   SD DMA straight into PSRAM, like a ROM load: the tour waits in WRAM meanwhile.  The
   magic is zeroed first and again on a read error, so a missing, oversized or broken
   file leaves no clip behind and the tour skips it. */
#define ONB_WELCOME_STAGE  1
#define ONB_WELCOME_PLAY   2
#define ONB_WELCOME_PCM    "/sd2snes/welcome.pcm"

void menucmd_fmv_gate(uint8_t cmd) {
  /* The PCM player owns the DAC through the same menu_music_* engine, and it issues
     commands this gate does not know (play, pause, resume).  Without this guard the gate
     stopped the player's own track on its own transport command -- pressing pause killed
     the clip, and the screen then reported a read error (hardware).  Guarding on "the
     player is live" rather than listing its opcodes also keeps the gate correct for the
     CMD_PLAY_PCM that STARTS it: at that point the player is not active yet, so a real
     FMV still gets stopped, which is exactly what should happen. */
  int keep = cmd_keeps_fmv(cmd);
  bgaudio_gate(cmd);
  nowplay_cmd(cmd);
  /* the ROM CRC job of the info screen: before the lock test, since the PCM player that holds
     the lock is a card module, and its state takes the FRAME the job's file lives in */
  if(!keep)
    gameinfo_crc_cancel();
  if(menu_music_locked())
    return;
  if(!keep)
    gameinfo_fmv_stop();
}

/* The four ways a game gets launched: the browser (LOADROM), the Recents and
   Favorites lists, and autoboot.  They differ only in where the ROM path comes from
   and how the patch is recovered -- the browser gets the patch index from the pre-boot
   dialog, the other three carry it inside the list entry -- so everything from the
   Slot B staging down is shared.

   Returns the loaded size; 0 means the load was aborted and the NACK is already out.
   The caller MUST stay in the menu loop then: dropping into in-game mode while the
   SNES is still in the menu desyncs the two. */
uint32_t menucmd_launch_rom(uint8_t cmd) {
  uint32_t filesize;
  /* Sufami Turbo Slot B pick from the boot-time selector, latched out of MCU_PARAM+7
     before get_selected_name overwrites the parameter area.  Only the browser path
     sets it; the list-driven loads leave it at SUFAMI_SEL_SIDECAR. */
  uint8_t sufami_sel = SUFAMI_SEL_SIDECAR;

  /* Start from "no patch" on every path: autoboot relies on it when the stored entry
     is empty; the other three overwrite it below.  Same for the MSU-1 pack: the one next
     to the ROM unless this launch picks (or its list entry carries) another. */
  load_picks_reset(NULL);

  if(cmd == SNES_CMD_LOADROM) {
    /* Read the IPS patch index BEFORE get_selected_name so that the
       MCU_PARAM+7 byte is not overwritten.  set_mcu_addr() only uses
       the lower 24 bits, so the index byte at offset +7 is safe. */
    ips_pending_index = snescmd_readbyte(SNESCMD_MCU_PARAM + 7);
    get_selected_name(file_lfn);
    /* For a .st minicart that index is the Slot B pick, not a patch: the
       pre-boot dialog is shared between the two jobs (see sufami_query_slotb).
       Consume it here and clear the patch index so nothing downstream tries to
       apply a patch that was never in the list. */
    if(path_is_st((const char*)file_lfn)) {
      sufami_sel = ips_pending_index;
      ips_pending_index = 0;
    }
    /* The MSU-1 pack list's pick (MCU_PARAM+8), when this selection had one: an older
       menu never writes the byte, and it only counts up to what the query published. */
    {
      uint8_t pack = snescmd_readbyte(SNESCMD_MCU_PARAM + 8);
      file_buf[0] = 0;
      if(pack && pack <= msupack_count && msupack_rom == msu_pack_hash((const char*)file_lfn))
        msupack_pick(pack);
      msupack_count = 0;
    }
    printf("Selected name: %s (patch idx=%d)\n", file_lfn, ips_pending_index);
    /* Build the SRM-override path from the IPS file's full SD path. */
    current_ips_flags = 0;
    if(ips_pending_index > 0 && ips_pending_index <= IPS_MAX_PATCHES) {
      sram_readstrn(current_ips_srm_source,
                    SRAM_IPS_TEXT_ADDR + IPS_PATH_BASE
                    + (uint32_t)(ips_pending_index - 1) * IPS_PATH_LEN,
                    sizeof(current_ips_srm_source));
      /* Kept in MCU RAM so a recore reload can re-stage it (see memory.c). */
      current_ips_flags = sram_readbyte(SRAM_IPS_LIST_ADDR + IPS_FLAGS_BASE
                                        + (uint32_t)(ips_pending_index - 1));
      printf("Patch SRM source: %s (flags %02x)\n", current_ips_srm_source,
             current_ips_flags);
    }
    /* Record into Recents BEFORE the load.  This DOES sit on the critical
       path -- it is SD write traffic (stream the list, write a .tmp, unlink,
       rename) and the SNES is parked in game_handshake until load_rom hands
       it the 0x55 -- but moving it after the load broke it: Recents stopped
       updating and, with it, the reset-to-menu "return to the last ROM"
       navigation that reads the same list.  The stall it costs is hidden the
       right way instead, by starting the iris as soon as the command is sent
       (snes/main.a65) rather than by shortening the MCU's work.
       For a patched launch, store "<rom>\t<patch_basename>" so the list
       shows/relaunches the patch (cfg_add_listed_game_patched appends the tag
       with bounded strncat and dedups on the whole string; cwd qualification
       still applies to the leading ROM part, and an over-long entry degrades
       to base-only inside the helper). */
    /* ... and an MSU-1 pack's tag, left in file_buf by msupack_pick. */
    cfg_add_listed_game_patched(LAST_FILE, file_lfn,
                                current_ips_srm_source[0]
                                  ? path_leaf((const char*)current_ips_srm_source) : NULL,
                                (const char*)file_buf, true);
  } else if(cmd == SNES_CMD_HWTEST_BOOT) {
    /* the hardware test submenu's SNES test: never in Recents, never patched, bare (memory.h) */
    strcpy((char*)file_lfn, HWTEST_ROM);
    if(f_stat((const TCHAR*)file_lfn, NULL) != FR_OK) {
      load_abort_missing(LOADROM_WAIT_SNES, MENU_ERR_SUPPLFILE, HWTEST_ROM);
      goto aborted;
    }
    load_bare = 1;
#ifdef CONFIG_SNESAMP
  } else if(cmd == SNES_CMD_SNESAMP) {
    /* the music player: never in Recents either; its ROM lists the folder in init() */
    strcpy((char*)file_lfn, SNESAMP_ROM);
    if(f_stat((const TCHAR*)file_lfn, NULL) != FR_OK) {
      load_abort_missing(LOADROM_WAIT_SNES, MENU_ERR_SUPPLFILE, path_leaf(SNESAMP_ROM));
      goto aborted;
    }
    char *silent = snesamp_request();
    if(silent) {
      load_abort_missing(LOADROM_WAIT_SNES, MENU_ERR_NOMUSIC, silent);
      goto aborted;
    }
#endif
  } else {
    if(cmd == SNES_CMD_LOAD_AUTOBOOT) {
      cfg_get_autoboot_rom(file_lfn);
      printf("Autobooting: %s\n", file_lfn);
      if(!file_lfn[0]) {
        /* nothing stored: NACK so autoboot_cmd_handshake returns cleanly to the
           menu.  Clear the file error state too, or the LED blinks. */
        file_res = FR_OK;
        snescmd_writebyte(0xaa, SNESCMD_SNES_CMD);
        return 0;
      }
    } else {
      /* read RAW so the "<rom>\t<patch>" tag survives the move-to-top */
      const uint8_t *list = (cmd == SNES_CMD_LOADFAVORITE) ? FAVORITES_FILE : LAST_FILE;
      cfg_get_listed_game_raw(list, file_lfn,
                              listed_game_resolve_index(list, snes_get_mcu_param() & 0xff));
      printf("Selected name: %s\n", file_lfn);
    }
    /* RAW entry, tag intact -- a favorite lands in recents too */
    cfg_add_listed_game(LAST_FILE, file_lfn, true);
    /* the patch restage lives in ovl2: without it a patched entry would boot vanilla
       into the base ROM's save, so refuse it with the missing-file popup instead */
    if(strchr((char*)file_lfn, '\t') && !ovl_ensure(OVL_ID_MENU2)) {
      load_abort_missing(LOADROM_WAIT_SNES, MENU_ERR_SUPPLFILE, path_leaf(ovl_file(OVL_ID_MENU2)));
      goto aborted;
    }
    /* re-applies the patch load_rom is about to want; truncates file_lfn to base */
    stage_patch_from_entry((char*)file_lfn);
  }

  /* MUST run before load_rom: it is what resolves and stages the Slot B path
     the load then reads.  Also persists the A+B pair to the .stb sidecar. */
  sufami_stage_slotb(file_lfn, sufami_sel);
  sdk_may_ask = cmd != SNES_CMD_LOAD_AUTOBOOT;   /* the game SDK's question: not on an autoboot */
  filesize = load_rom(file_lfn, SRAM_ROM_ADDR, LOADROM_WITH_SRAM | LOADROM_WITH_RESET | LOADROM_WAIT_SNES);
  sdk_may_ask = 0;
  load_bare = 0;
  if(filesize) {                  /* ROM loaded and SNES reset, leave the menu loop */
    if(exp_warn_dismissed) {      /* "don't warn again" on the experimental-core box */
      exp_warn_dismissed = 0;
      cfg_save();
    }
    if(sdk_consent_commit()) printf("sdk: the answer was not stored\n");
    return filesize;
  }
  /* load aborted (missing chip BIOS etc.): clear the file error state -- or the LED
     blinks -- and NACK, so game_handshake_error shows the message.  The game's per-game
     values leave CFG with it: the menu is back. */
aborted:
  gameopt_restore();
  file_res = FR_OK;
  /* Republish Recents.  The write above happens BEFORE the pre-check, so a refused game
     has already been moved to the top of lastgame.cfg while the SNES-side mirror still
     holds the old order -- and the menu resolves a cover, a game-info query or a retry by
     INDEX into the list the MCU reads.  Left stale, the row the user sees and the entry
     the MCU acts on are different games (the refused .nes shows up as the title below it,
     its cover and its info screen).  Only the dump: the entries themselves are fine, so
     there is nothing to validity-check. */
  STM.num_recent_games = cfg_dump_listed_games_for_snes(LAST_FILE, SRAM_LASTGAME_ADDR, 1);
  status_load_to_menu();
  snescmd_writebyte(0xaa, SNESCMD_SNES_CMD);
  return 0;
}


#define HWTEST_STATE       (SRAM_SAVE_ADDR + 0x900)
#define HWTEST_PHASES      (SRAM_SAVE_ADDR + 0xa0c)
#define HWTEST_PHASE_COUNT 0x41
#define HWTEST_POLL_MS     500
#define HWTEST_QUIET_POLLS 240

extern uint32_t samecount, save_failed, saveram_crc_old;
volatile uint8_t hwtest_led;
static uint8_t hwtest_auto, hwtest_watching;

static void hwtest_led_off(void) {
  if(!hwtest_led) return;
  hwtest_led = 0;
  rdyled(1);
  readled(0);
  writeled(0);
}

void hwtest_watch_begin(void) {
  hwtest_watching = hwtest_auto;
  hwtest_auto = 0;
  hwtest_led_off();
}

void hwtest_watch(void) {
  static tick_t last;
  static uint32_t crc;
  static uint8_t quiet;
  uint8_t st[0x20];
  uint8_t led = 0;
  if(!hwtest_watching || (int)(getticks() - last) < MS_TO_TICKS(HWTEST_POLL_MS)) return;
  last = getticks();
  if(hwtest_watching == 1 || saveram_crc_old != crc) {
    hwtest_watching = 2;
    crc = saveram_crc_old;
    quiet = 0;
    hwtest_led_off();
    return;
  }
  if(quiet < HWTEST_QUIET_POLLS) quiet++;
  if(hwtest_led || quiet < 3) return;
  if(quiet == HWTEST_QUIET_POLLS) led = HWTEST_LED_STOP;
  else if(samecount > 5 && !save_failed) {
    sram_readblock(st, HWTEST_STATE, sizeof(st));
    if(st[0x1f] != 0xa5) return;
    if(st[0x1c] == 3) led = HWTEST_LED_STOP;
    else if(st[0x1c] == 4 && st[0x08] == 0x40) {
      uint8_t ph[HWTEST_PHASE_COUNT];
      sram_readblock(ph, HWTEST_PHASES, sizeof(ph));
      if(memchr(ph, 3, sizeof(ph))) led = HWTEST_LED_STOP;
      else if(st[0x06] == 0x39) led = HWTEST_LED_DONE;
    }
  }
  if(led) printf("hwtest: %s\n", led == HWTEST_LED_DONE ? "done" : "stopped");
  hwtest_led = led;
}

static void hwtest_log_archive(void) {
  char log[64], old[64];
  char *nn;
  if(path_asset(log, sizeof(log) - 3, SAVE_BASEDIR, HWTEST_ROM, ".srm") < 0
     || f_stat((const TCHAR*)log, NULL) != FR_OK) return;
  strcpy(old, log);
  nn = strrchr(old, '.');
  strcpy(nn, "-00.srm");
  for(uint8_t i = 1; i < 100; i++) {
    nn[1] = '0' + i / 10;
    nn[2] = '0' + i % 10;
    FRESULT res = f_stat((const TCHAR*)old, NULL);
    if(res == FR_OK) continue;
    if(res == FR_NO_FILE) f_rename((TCHAR*)log, (TCHAR*)old);
    return;
  }
}

uint8_t hwtest_start(void) {
  uint32_t filesize;
  if(f_stat((const TCHAR*)HWTEST_ROM, NULL) != FR_OK) return HWTEST_NOT_RUN;
  printf("hwtest: start\n");
  netblk_loading(1);
  assert_reset();
  hwtest_log_archive();
  strcpy((char*)file_lfn, HWTEST_ROM);
  load_picks_reset(file_lfn);
  load_bare = 1;
  filesize = load_rom(file_lfn, SRAM_ROM_ADDR, LOADROM_WITH_SRAM | LOADROM_WITH_RESET | LOADROM_WITH_FPGA);
  load_bare = 0;
  if(filesize) {
    hwtest_auto = 1;
    return HWTEST_STARTED;
  }
  printf("hwtest: refused\n");
  gameopt_restore();
  netblk_loading(0);
  file_res = FR_OK;
  return HWTEST_REFUSED;
}

uint8_t hwtest_armed_start(void) {
  char val[8];
  if(!CFG.hwtest_next_boot) return HWTEST_NOT_RUN;
  CFG.hwtest_next_boot = 0;
  cfg_save();
  if(!cfg_get_stringvalue(CFG_HWTEST_NEXT_BOOT, val, sizeof(val)) || strcmp(val, "false")) {
    printf("hwtest: still armed on the card\n");
    file_res = FR_OK;
    return HWTEST_NOT_RUN;
  }
  return hwtest_start();
}

uint8_t menucmd_dispatch(uint8_t cmd, uint8_t *menu_reload) {
  switch(cmd) {
    case SNES_CMD_WIFI_SCAN:
    case SNES_CMD_WIFI_GET:
    case SNES_CMD_WIFI_CONNECT:
    case SNES_CMD_WIFI_FORGET:
      netblk_wifi_req();          /* the host on the USB port serves it (netblk.h) */
      return 0;
    case SNES_CMD_RADIO:
      /* internet radio (radio.h): the menu's request for the host is already in WIFI_BLK */
      if(snescmd_readbyte(SNESCMD_MCU_PARAM) == RADIO_OP_START) { radio_start(); return 0; }
      radio_stop();
      if(snescmd_readbyte(SNESCMD_MCU_PARAM + 1)) {
        /* the radio stopped the menu music with a warm reset, which blanked the screen under
           Settings: back to the browser by a menu reload, which also starts the music again */
        browser_pos_save(NULL);
        *menu_reload = 1;
        return cmd;
      }
      return 0;
    case SNES_CMD_BGAUDIO:
      bgaudio_cmd();
      return 0;
    case SNES_CMD_QUERY_IPS_PATCHES:
      query_ips_patches();
      return 0;
    case SNES_CMD_PATCH_META_SAVE:
    case SNES_CMD_EXPORT_CHECK:
      menuovl_cmd(cmd);           /* the patch dialog's sidecar save and export pre-flight */
      return 0;
    case SNES_CMD_EXPORT_PATCHED_ROM: {
      /* Read the index BEFORE get_selected_name, same as LOADROM: that call
         goes through set_mcu_addr, which only preserves the low 24 bits.
         It has to be its own statement, not an argument alongside the call --
         C does not order argument evaluation. */
      uint8_t xidx = snescmd_readbyte(SNESCMD_MCU_PARAM + 7);
      get_selected_name(file_lfn);
      /* The SNES is in reset and cannot read a handshake byte, so the outcome is
         parked here and the reloaded browser pops a modal for it -- the same
         modal machinery the missing-chip-BIOS message uses. */
      sram_writebyte(patch_export_command(xidx), SRAM_EXPORT_RESULT_ADDR);
      /* The menu image in PSRAM was overwritten by the game load either way,
         so the menu has to be cold-booted back; that is also what makes the
         new file show up in the browser listing.  NOTE: returns cmd, not 0 --
         menu_reload only takes effect once the menu loop exits (see SET_THEME). */
      *menu_reload = 1;
      return cmd;
    }
    case SNES_CMD_MEMTEST: {
      /* "Memory test": walk the RAM wiring and report faults.  Two very different
         answers, and which one it is decides whether the SNES survives the command.
         (1) No fpga_test on the card -> nothing has happened yet, so refuse IN PLACE:
             park the code, ACK, and the menu pops a modal over the live screen.  The
             answer rides the persistent block rather than an $aa on SNES_CMD, the same
             race SRAM_LOAD_NACK_ADDR exists for (the menu loop re-arms $55 immediately).
         (2) Otherwise the test reconfigures the FPGA out from under the running menu, so
             HALT THE SNES FIRST -- it is executing the menu out of PSRAM, and the moment
             the test core comes up that code is gone.  Same reasoning as the patched-ROM
             export, minus its trampoline: there is nowhere off-cartridge to park the CPU.
         The result then has to survive to the next boot, which it does: the module
         publishes into $FF07xx and nothing on the reload path writes there.
         The test is the card module memtest.bin (memtest_core halts the SNES for it);
         without the module there is nothing to run, and the menu hears it as case (1). */
      /* MCU_PARAM+7 is NOT read.  Earlier menus put a mode byte there (0 = wiring walk
         only, $5a = walk + cell sweep); every run is the full one now, and the menu keeps
         writing $5a only so that a firmware from before the change runs the same test. */
      int mt = module_open(MODULE_ID_MEMTEST, 0);
      if(mt <= 0) {
        if(mt == MODULE_MISSING) memtest_state(MEMTEST_STATE_NOMODULE);
        snescmd_writebyte(0x55, SNESCMD_SNES_CMD);
        return 0;
      }
      /* NOTE: returns cmd, not 0 -- menu_reload only takes effect once the menu loop
         exits.  The reload is not optional: the FPGA is on the test core, the low PSRAM
         is scribbled over, and the SNES is in reset.  main()'s outer loop puts fpga_base
         back and re-stages the menu image. */
      *menu_reload = 1;
      return cmd;
    }
    case SNES_CMD_HWTEST_CHECK:
      if(f_stat((const TCHAR*)HWTEST_ROM, NULL) == FR_OK)
        sram_writebyte(MENU_ERR_OK, SRAM_CMD_ADDR);
      else
        snes_menu_errmsg(MENU_ERR_SUPPLFILE, HWTEST_ROM);
      return 0;
    case SNES_CMD_HWTEST_POWERON:
      STS.is_u16 = 0;
      if(hwtest_start() != HWTEST_STARTED) *menu_reload = 1;
      return cmd;
    case SNES_CMD_MSU_PROBE:
      msu_probe();
      return 0;
    case SNES_CMD_MSU_PROBE_PAGE:
      /* the browser is about to draw a page: MCU_PARAM+0..2 = its first entry in the
         directory table, +3 = the number of rows (snes/msufolder.a65, msu_probe_visible) */
      msu_probe_page(snescmd_readlong(SNESCMD_MCU_PARAM) & 0xffffff,
                     snescmd_readbyte(SNESCMD_MCU_PARAM + 3));
      return 0;
    case SNES_CMD_PLAY_PCM:
      /* A .pcm was picked in the browser: play it on the cartridge DAC.  MCU_PARAM was
         set up like a ROM launch (cwd + selected entry), so get_selected_name yields the
         full SD path.  Nothing here boots or reloads -- the menu stays live and the
         player screen (snes/pcmplay.a65) reads PCMPLAY_BLK, which the MCU republishes on
         its own once per menu-loop pass.  Fail-safe: a missing / non-"MSU1" file only
         publishes an error state, so a bad file costs a message, not a hang. */
      get_selected_name(file_lfn);
      nowplay_pcm(file_lfn);
      module_open(MODULE_ID_PCM, (const char*)file_lfn);   /* the player is the card module pcmplay.bin */
      return 0;
    case SNES_CMD_PCM_CTL:
      /* Transport for the player above (the module): MCU_PARAM low byte = PCM_CTL_*, the
         seeks carry their target in the bytes after it. */
      module_ctl(snescmd_readlong(SNESCMD_MCU_PARAM));
      return 0;
    case SNES_CMD_MOD_OPEN: {
      /* A card module (module.h) on the selected file, e.g. the NSF player on a .nsf.
         MCU_PARAM like PLAY_PCM, +7 = the module.  Any other command unloads it first
         (module_gate in main.c). */
      uint8_t id = snescmd_readbyte(SNESCMD_MCU_PARAM + 7);
      get_selected_name(file_lfn);
      module_open(id, (const char*)file_lfn);
      return 0;
    }
    case SNES_CMD_MOD_CTL:
      module_ctl(snescmd_readlong(SNESCMD_MCU_PARAM));
      return 0;
    case SNES_CMD_LOAD_MENU_SPC: {
      /* stage background menu music. Use the user-chosen .spc (CFG.bgm_name, a
         full SD path set via SNES_CMD_SET_MENU_SPC) when present, otherwise fall
         back to the fixed /sd2snes/menu.spc. load_spc is graceful: a missing/
         too-small file zeroes the SPC header, which the menu detects and skips. */
      uint8_t *spc = (uint8_t*)(CFG.bgm_name[0] == '/' ? CFG.bgm_name
                                                       : (uint8_t*)"/sd2snes/menu.spc");
      /* Shuffle mode wins over both: draw a fresh track out of CFG.menu_music_folder.
         Nothing has to be scheduled for this -- the menu already issues this command
         once per BGM load, i.e. on the menu boot and on every return from a game, so
         "a new track each time you come back to the menu" falls out of the existing
         handshake.  The draw writes into file_lfn (a menu-mode scratch buffer every
         other handler here fills the same way) and returns 0 for a folder that is
         missing/empty/unset, which leaves the two lines above untouched.
         The chosen theme's own music wins over all of it, without touching those options:
         the next theme, or none, finds them as the user left them. */
      if(bgaudio_stage()) return 0;
      if(theme_music_load()) return 0;
      if(CFG.menu_music_random && menu_spc_pick_random(file_lfn, sizeof(file_lfn))) {
        spc = file_lfn;
      }
      load_spc(spc, SRAM_SPC_DATA_ADDR, SRAM_SPC_HEADER_ADDR);
      return 0;
    }
    case SNES_CMD_ADD_FAVORITE_ROM:
      menuovl_cmd(cmd);
      return 0;
    case SNES_CMD_ADD_FAVORITE_RECENT:
      menuovl_cmd(cmd);
      return 0;
    case SNES_CMD_SET_AUTOBOOT_ROM:
      menuovl_cmd(cmd);
      return 0;
    case SNES_CMD_SET_AUTOBOOT_FAV:
      menuovl_cmd(cmd);
      return 0;
    case SNES_CMD_SET_AUTOBOOT_RECENT:
      menuovl_cmd(cmd);
      return 0;
    case SNES_CMD_DELETE_FILE:
      menuovl_cmd(cmd);
      return 0;
    case SNES_CMD_DELETE_SRM:
      menuovl_cmd(cmd);
      return 0;
    case SNES_CMD_SAVES:
      saves_from();
      return 0;
    case SNES_CMD_FM:
      fileman_command();
      return 0;
    case SNES_CMD_GAMEOPT:
      gameopt_from();
      return 0;
    case SNES_CMD_LINK_GAME:
      link_sel(1);
      link_game_from();
      /* the ROM's region for NB_CAP2_PAL (file_lfn = LR_PATH now); the load's files only for a room's ask */
      netblk_room_game(file_lfn, snescmd_readbyte(SNESCMD_MCU_PARAM + 9) == LR_G_ASK);
      return 0;
    case SNES_CMD_LINK_FP:
      link_sel(0);
      link_fp_from(snescmd_readbyte(SNESCMD_MCU_PARAM + 9));
      return 0;
    case SNES_CMD_DELETE_FILE_FAV:
      menuovl_cmd(cmd);
      return 0;
    case SNES_CMD_DELETE_SRM_FAV:
      menuovl_cmd(cmd);
      return 0;
    case SNES_CMD_DELETE_FILE_RECENT:
      menuovl_cmd(cmd);
      return 0;
    case SNES_CMD_DELETE_SRM_RECENT:
      menuovl_cmd(cmd);
      return 0;
    case SNES_CMD_LOAD_COVER:
      cover_from(SEL_BROWSER);
      return 0;
    case SNES_CMD_LOAD_COVER_RECENT:
      cover_from(SEL_RECENT);
      return 0;
    case SNES_CMD_LOAD_COVER_FAVORITE:
      cover_from(SEL_FAV);
      return 0;
    case SNES_CMD_GAME_INFO:
      gameinfo_from(SEL_BROWSER);
      return 0;
    case SNES_CMD_GAME_INFO_RECENT:
      gameinfo_from(SEL_RECENT);
      return 0;
    case SNES_CMD_GAME_INFO_FAVORITE:
      gameinfo_from(SEL_FAV);
      return 0;
    case SNES_CMD_FMV_NEXT:
      /* info-screen FMV pump: stream the next <rom>.fmv frame into the band tile
         bank ($CA0000). Bounded + fail-safe (no-op if no .fmv open); does NOT boot. */
      gameinfo_fmv_next();
      return 0;
    case SNES_CMD_GI_DESC_FULL:
      /* "full description" (Y) on the info screen: re-scan the last-loaded .yml and
         stage the COMPLETE (untruncated) description into $FF7600. Bounded + fail-safe
         (on any error the region stays invalid -> menu keeps the 256-char copy); no boot. */
      gameinfo_desc_full();
      return 0;
    case SNES_CMD_MANUAL_ZPAGE:
    case SNES_CMD_MANUAL_S1PAGE:
      /* Manual viewer opened from the PRE-BOOT info screen: the same commands the
         in-game GUIDES tab issues, served by the shared dispatcher in snes.c.
         Nothing calls snes_set_mcu_cmd(0) here -- in the menu the ACK is the MCU_CMD
         clear at the TOP of the next menu_main_loop() iteration, which is what the
         viewer's bounded "spin until MCU_CMD == 0" waits for.  So: return 0. */
      game_cmd_serve(cmd);
      return 0;
    case SNES_CMD_LOAD_ONBOARDING:
      /* First-boot gate said yes: boot the tour ROM in place of the menu.  It goes
         through the outer loop's menu load (mapper 7 at SRAM_MENU_ADDR), which is
         what gives the tour the $2A00 command window and the CFG block it writes
         its choices into -- a game load maps neither.  f_stat first, like
         RESTORE_CLASSIC: on a miss stage the popup text (the Settings entry shows
         it) and NACK; the first-boot gate ignores the popup and takes the "no"
         path, so the question is not asked on every boot. */
      if(f_stat((const TCHAR*)ONBOARDING_FILENAME, NULL) != FR_OK) {
        printf("onboarding: %s not found on card\n", ONBOARDING_FILENAME);
        snes_menu_errmsg(MENU_ERR_SUPPLFILE, (void*)path_leaf(ONBOARDING_FILENAME));
        snescmd_writebyte(0xaa, SNESCMD_SNES_CMD);
        return 0;
      }
      onboarding_pending = 1;
      *menu_reload = 1;
      return cmd;
    case SNES_CMD_LOAD_LANG:
      menuaux_cmd(cmd);
      return 0;
    case SNES_CMD_INTRO_MSU:
      msu1_intro();
      return 0;
    case SNES_CMD_ONB_WELCOME:
      /* The tour's welcome clip (snes/onboarding/onb_welcome.a65).  The jingle streams
         from the card like the info screen's FMV soundtrack, not through the FPGA sfxdma
         engine: that one's runaway watchdog ends a one-shot after ~0.4 s.  The DAC is
         claimed so neither FMV watchdog stops it; its loop region is silence, so it goes
         quiet by itself and STOP releases the DAC. */
      switch(snes_get_mcu_param() & 0xff) {
        case ONB_WELCOME_STAGE:
          menuaux_cmd(cmd);       /* the clip into PSRAM (menuaux.c) */
          break;
        case ONB_WELCOME_PLAY:
          menu_music_lock(1);
          if(menu_music_play(ONB_WELCOME_PCM) != 0xA0) menu_music_lock(0);
          break;
        default:
          menu_music_stop();
          menu_music_lock(0);
          break;
      }
      return 0;
    case SNES_CMD_ONBOARDING_DONE:
      /* The tour ended.  It ran as the menu, so this arrives here; its option
         changes, and the tour version now seen, are already in the CFG block.
         MCU_PARAM 1 = it waits in WRAM for the menu: load it without resetting
         the console, so the S-SMP keeps playing the menu music. */
      menu_handoff = (snes_get_mcu_param() & 0xff) == 1;
      cfg_get_from_menu();
      cfg_save();
      onboarding_pending = 0;
      *menu_reload = 1;
      return cmd;
    case SNES_CMD_SET_THEME:
      /* a .thm was picked in the browser (any visible folder). MCU_PARAM was
         set up like LOADROM (cwd + selected entry) so get_selected_name
         yields the full SD path; store it and reload the menu so theme_apply
         patches the gfxptr regions of the fresh menu image. */
      get_selected_name(file_lfn);
      /* a .sfn is a font, the rest a theme, stored with the box's answers.  A file the
         firmware would not apply (an official firmware's .skin, a damaged .thm or .sfn) is
         refused before anything is stored: NACK, no reload, the theme in use stays.  The
         menu can tell it beforehand from THEME_INFO_BAD_OFF (theme_info). */
      if(theme_pick((char*)file_lfn)) {
        snescmd_writebyte(0xaa, SNESCMD_SNES_CMD);
        return 0;
      }
      browser_pos_save((char*)file_lfn); /* come back to this .thm, not to the root */
      *menu_reload = 1; /* leave loop -> outer loop reloads + themes the menu */
      return cmd;
    case SNES_CMD_THEME_PV: {
      int r = theme_pv_cmd(snescmd_readbyte(SNESCMD_MCU_PARAM));
      if(r < 0) {
        snescmd_writebyte(0xaa, SNESCMD_SNES_CMD);
        return 0;
      }
      if(!r) return 0;
      browser_pos_save(NULL);
      *menu_reload = 1;
      return cmd;
    }
    case SNES_CMD_THEME_INFO:
      /* a .thm is about to be picked: what does it bring? MCU_PARAM as for SET_THEME */
      get_selected_name(file_lfn);
      theme_info((char*)file_lfn);
      return 0;
    case SNES_CMD_CLR_THEME:
    case SNES_CMD_CLR_FONT:
      /* revert to the baked-in default look, or (Restore default font) to the
         menu's own font */
      theme_clear(cmd == SNES_CMD_CLR_FONT);
      browser_pos_save(NULL);
      *menu_reload = 1;
      return cmd;
    case SNES_CMD_RESTORE_CLASSIC:
      /* "Restore classic theme": apply the pre-2.16 look, which now ships as a
         regular theme file instead of being the baked default.
         f_stat first: the common update path is "copy firmware + m3nu.bin" without
         refreshing /sd2snes, and writing a skin_name that points at a missing file
         would persist in config.yml while the menu reloaded to no visible effect.
         On miss: leave CFG.skin_name alone, NACK, and stay in the menu loop so the
         SNES pops an error instead of reloading. */
      if(f_stat((const TCHAR*)THEME_CLASSIC, NULL) == FR_OK) {
        theme_select(THEME_CLASSIC);
        browser_pos_save(NULL);
        *menu_reload = 1;
      } else {
        printf("theme: %s not found on card\n", THEME_CLASSIC);
        snes_menu_errmsg(MENU_ERR_SUPPLFILE, THEME_CLASSIC);
        snescmd_writebyte(0xaa, SNESCMD_SNES_CMD);
        return 0;
      }
      return cmd;
    case SNES_CMD_SET_MENU_SPC:
    case SNES_CMD_CLR_MENU_SPC:
      /* a .spc picked in the browser as the menu music, or "Restore music": store it and
         reload the menu, which starts the new BGM cleanly on boot (menuaux.c) */
      menuaux_cmd(cmd);
      *menu_reload = 1; /* leave loop -> outer loop reloads, boots into the new BGM */
      return cmd;
    case SNES_CMD_LOAD_CHT:
      cheats_from(SEL_BROWSER, 0);
      return 0;
    case SNES_CMD_SAVE_CHT:
      cheats_from(SEL_BROWSER, 1);
      return 0;
    case SNES_CMD_LOAD_CHT_FAV:
      cheats_from(SEL_FAV, 0);
      return 0;
    case SNES_CMD_SAVE_CHT_FAV:
      cheats_from(SEL_FAV, 1);
      return 0;
    case SNES_CMD_LOAD_CHT_RECENT:
      cheats_from(SEL_RECENT, 0);
      return 0;
    case SNES_CMD_SAVE_CHT_RECENT:
      cheats_from(SEL_RECENT, 1);
      return 0;
    case SNES_CMD_TOGGLE_CHT: {
      /* toggle the enabled flag for the cheat at the index passed
         in MCU_PARAM low two bytes (16-bit index, supports 0..511).
         The MCU does the bit flip directly in the PSRAM cheat
         record at $D00000+512*idx because the SNES menu mapper
         makes that region read-only. */
      uint32_t idx = snes_get_mcu_param() & 0xffff;
      printf("Toggle cheat idx=%lu\n", (unsigned long)idx);
      cheat_toggle_flag((int)idx);
      return 0;
    }
    case SNES_CMD_RESET_TO_MENU:
      /* USB-triggered menu reload: leave the menu loop so the outer loop
         re-runs load_rom(MENU_FILENAME) and reboots into the fresh menu.bin.
         Lets menu.bin be updated over USB without a physical power-cycle. */
      *menu_reload = 1;
      return cmd;
    case SNES_CMD_CHEAT_EDIT:
      /* Cheat editor (menu cheat list): serve the request in the CHEAT_EDIT block,
         then rewrite the .yml the list was loaded from.  SIBLING calls on purpose:
         the yml writer carries the deep frame (cheat_record_t + path), and nesting
         it under the editor would add the two.  The record set is already updated
         when the save fails, so only the result byte says so. */
      if(cheat_edit_serve(0) && cheat_yaml_save_current())
        sram_writebyte(CHEAT_EDIT_RES_SAVEFAIL, SRAM_CHEAT_EDIT_ADDR + CHEAT_EDIT_OFS_RESULT);
      return 0;
    default:
      printf("unknown cmd: %d\n", cmd);
      break;
  }
  return 0; /* unknown cmd: stay in loop */
}

NO_INLINE void menucmd_export_boot_nav(uint8_t firstboot) {
  /* A just-finished "create patched ROM" wants the browser to open ON the new file.
     This has to run AFTER the recents/favorites dump in main(), which rewrites
     both of those from the recents list.  Reuses the reset-to-menu navigation (filesel_nav_last), which
     walks LASTGAME_DIR component by component and then selects LASTGAME_FILE. */
  /* PSRAM comes up with whatever the last power-on left in it -- nothing zeroes
     $FF07xx -- so clear this byte ONCE, or garbage in it pops "Cannot write
     patched ROM" on a cold start with no export in sight.
     It has to be HERE, not up next to fpga_init(): sram_writebyte drives the FPGA
     memory window and blocks in an UNBOUNDED FPGA_WAIT_RDY, so before fpga_pgm()
     has configured the FPGA that call never returns -- no menu, no USB, dead
     console.  And it has to be gated on firstboot: a real export writes this byte
     and then asks for a menu reload, which re-enters main()'s outer loop, and
     the reloaded browser is exactly who consumes it. */
  if(firstboot) sram_writebyte(PATCH_EXPORT_NONE, SRAM_EXPORT_RESULT_ADDR);
  /* Same story, same window: the memory-test block is persistent PSRAM, so a cold start
     would otherwise render whatever the last power-on left there as a result screen.
     Cleared only on firstboot for the same reason as the byte above -- a real run writes
     this block and THEN asks for the reload that is supposed to display it. */
  /* Same for the PCM player's block: leftover PSRAM here would have the browser think a
     track is playing on a freshly powered-on console. */
  if(firstboot) {
    memtest_state(MEMTEST_STATE_NONE);
    if(CFG.power_on_last_game && CFG.reset_to_menu >= 2) STM.reset_to_menu_active = 1;
  }
  /* OK *and* PARTIAL: a partial export still WROTE the .sfc -- only some sidecar
     failed to copy -- and export_result_check (snes/patch.a65) navigates the
     browser to it in both cases.  Testing == PATCH_EXPORT_OK here left LASTGAME_
     DIR/FILE pointing at the previous entry, so a partial export walked the user
     to the top of Recents instead of to the file just created.
     EXISTS too (the belt-and-braces refusal inside the export, when a file
     appeared between the pre-flight CMD_EXPORT_CHECK and the run): there the
     staged path is the EXISTING .sfc, and landing on it beats dumping the user
     at the top of a fresh browser. */
  uint8_t xres = sram_readbyte(SRAM_EXPORT_RESULT_ADDR);
  if(xres == PATCH_EXPORT_OK || xres == PATCH_EXPORT_PARTIAL
     || xres == PATCH_EXPORT_EXISTS) {
    uint8_t xpath[256];
    sram_readstrn(xpath, SRAM_EXPORT_PATH_ADDR, sizeof(xpath));
    char *xslash = strrchr((char*)xpath, '/');
    if(xslash) {
      sram_writestrn((uint8_t*)(xslash + 1), SRAM_LASTGAME_FILE_ADDR, 256);
      if(xslash == (char*)xpath) {
        sram_writestrn((uint8_t*)"/", SRAM_LASTGAME_DIR_ADDR, 256);
      } else {
        *xslash = 0;
        sram_writestrn(xpath, SRAM_LASTGAME_DIR_ADDR, 256);
      }
    }
  }
}
