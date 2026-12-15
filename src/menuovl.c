/* Menu commands served from card overlay 2 (src/ovl/ovl2.mk): the one-off actions on a browser
   or list entry and the patch dialog's (the switch of menuovl_cmd at the end lists them), each
   run once per action and never between two covers of the browser.  They sit with the patch
   code they call (the export's inventory of a ROM's sidecars, the patch sidecar).  The firmware
   keeps one veneer for the lot (menuovl_cmd in ovl/stub2.c), which answers what a refused
   command answers when the overlay is missing. */
#include <string.h>
#include "config.h"
#include "uart.h"
#include "ff.h"
#include "fileops.h"
#include "filetypes.h"
#include "memory.h"
#include "snes.h"
#include "cfg.h"
#include "patch.h"
#include "patchmeta.h"
#include "gameopt.h"
#include "menucmd.h"
#include "menuovl.h"
#include "util.h"

extern volatile mcu_status_t STM;

#define NO_INLINE __attribute__((noinline))

/* For a PATCHED list entry, delete only the patch (.ips/.bps) and drop the entry by
   index -- the base ROM is shared.  Otherwise delete the ROM; revalidate_game_lists()
   then drops it from BOTH lists by file existence.  A dead entry hangs the loader
   when opened, so the browser flavour relies on that too. */
static NO_INLINE void delete_file_from(sel_src_t s) {
  if(s == SEL_BROWSER) {
    get_selected_name(file_lfn);
  } else {
    const uint8_t *listfile = sel_list(s);
    uint8_t idx = sel_index(s);
    char patchpath[256];
    cfg_get_listed_game_raw(listfile, file_lfn, idx);
    if(cfg_parse_patch_entry((char*)file_lfn, patchpath, sizeof(patchpath))) {
      printf("Delete patch: %s (src %d)\n", patchpath, (int)s);
      if(f_unlink((TCHAR*)patchpath) != FR_OK) {
        snescmd_writebyte(0xaa, SNESCMD_SNES_CMD);
      }
      cfg_remove_listed_game(listfile, idx);
      revalidate_game_lists();
      return;
    }
  }
  printf("Delete file: %s (src %d)\n", file_lfn, (int)s);
  if(f_unlink((TCHAR*)file_lfn) != FR_OK) {
    snescmd_writebyte(0xaa, SNESCMD_SNES_CMD);
  } else {
    /* The ROM is gone, so its presentation sidecars describe nothing: cover, info
       screen, guides, clip and cheats go with it (patch_unlink_rom_assets shares the
       export's inventory).  Battery saves, memory packs and savestates stay -- "delete
       save" is its own action and lost progress does not come back.
       Gated on the file being a ROM: the browser also deletes .spc/.thm/.pcm, and one
       of those sharing a game's stem would otherwise wipe that game's assets. */
    SNES_FTYPE t = filetype_by_ext((const char*)file_lfn);
    if(t == TYPE_ROM || t == TYPE_NES
#ifdef CONFIG_FDS
       || t == TYPE_FDS
#endif
       ) {
      printf("Deleted %d asset(s) of %s\n", patch_unlink_rom_assets(file_lfn), file_lfn);
    }
  }
  revalidate_game_lists();
}

/* Delete the battery-SRAM save(s) for `srmsrc`; the ROM/patch and the list entry stay.
   Wipes ALL slots + the slots it starts with -- neither the browser nor the lists have a slot
   UI.  Slot 0 (legacy <stem>.srm) drives the NACK; the rest are best-effort. */
static NO_INLINE void delete_srm_for(const char *srmsrc, int src) {
  printf("Delete SRM for: %s (src %d)\n", srmsrc, src);
  for(uint8_t s = 0; s < SRM_SLOT_COUNT; s++) {
    uint8_t srmfile[256];
    char ext[8];
    srm_slot_ext(ext, sizeof(ext), s);
    /* path_asset DIRECT, not memory.c's append_save_basename: that one re-applies
       current_ips_srm_source, which survives from the last LOADED game into the menu loop and
       would make this delete the previous game's patch save instead of the selected entry. */
    /* A name too long to fit leaves the buffer EMPTY; unlinking that would either fail oddly or,
       worse on some paths, act on the wrong name. Treat it as "nothing deleted" and NACK slot 0,
       same as a failed unlink -- the menu already knows how to report that. */
    if(path_asset((char*)srmfile, sizeof(srmfile), SAVE_BASEDIR, srmsrc, ext) < 0) {
      printf("SRM path too long for %s\n", srmsrc);
      if(s == 0) snescmd_writebyte(0xaa, SNESCMD_SNES_CMD);
      continue;
    }
    printf("SRM path: %s\n", srmfile);
    FRESULT r = f_unlink((TCHAR*)srmfile);
    if(s == 0 && r != FR_OK) {
      snescmd_writebyte(0xaa, SNESCMD_SNES_CMD);
    }
  }
  gameopt_slots_set(srmsrc, 0, 0);   /* and the slots it starts with go back to 1 */
}

/* RAW so the patch tag is stored in autoboot.cfg (round-trips on NUL);
   SNES_CMD_LOAD_AUTOBOOT re-applies the patch at boot. */
static void set_autoboot_from(sel_src_t s) {
  sel_name(s, 1);
  printf("Set autoboot ROM: %s (src %d)\n", file_lfn, (int)s);
  cfg_set_autoboot_rom(file_lfn);
  STM.autoboot_enabled = 1;
  status_load_to_menu();
}

/* RAW so a patched entry carries its "<rom>\t<patch>" tag into Favorites. */
static void add_favorite_from(sel_src_t s) {
  sel_name(s, 1);
  printf("Selected name: %s (src %d)\n", file_lfn, (int)s);
  /* returns 1 ONLY when the list is full and the game is not already in it
     (0 = added, <0 = write error).  Report just the full case to the menu so
     it can show a "list full" popup; the dump+status sync below carry it. */
  STM.favorites_full = (cfg_add_listed_game(FAVORITES_FILE, file_lfn, false) == 1);
  STM.num_favorite_games = cfg_dump_listed_games_for_snes(FAVORITES_FILE, SRAM_FAVORITEGAMES_ADDR, 0);
  status_load_to_menu();
}

/* SNES_CMD_REMOVE_RECENT_ROM / _FAVORITE_ROM: drop the entry, republish the list */
static void remove_listed(uint8_t fav) {
  const uint8_t *list = fav ? FAVORITES_FILE : LAST_FILE;
  uint8_t idx = snes_get_mcu_param() & 0xff;
  if(fav) idx = listed_game_resolve_index(list, idx);
  cfg_remove_listed_game(list, idx);
  if(fav) STM.num_favorite_games = cfg_dump_listed_games_for_snes(list, SRAM_FAVORITEGAMES_ADDR, 0);
  else    STM.num_recent_games = cfg_dump_listed_games_for_snes(list, SRAM_LASTGAME_ADDR, 1);
  status_load_to_menu();
}

/* SNES_CMD_EXPORT_CHECK: pre-flight for the patched-ROM export, answered while the menu is
   still fully alive, so a refusal is a modal over the live patch dialog instead of a screen
   teardown + cold boot.  Index read BEFORE get_selected_name: that call goes through
   set_mcu_addr, which only preserves the low 24 bits. */
static NO_INLINE void export_check(void) {
  uint8_t cidx = snescmd_readbyte(SNESCMD_MCU_PARAM + 7);
  uint8_t cres = PATCH_EXPORT_NONE;
  get_selected_name(file_lfn);
  if(cidx >= 1 && cidx <= IPS_MAX_PATCHES && !path_is_gb((char*)file_lfn)) {
    sram_readstrn(current_ips_srm_source,
                  SRAM_IPS_TEXT_ADDR + IPS_PATH_BASE
                  + (uint32_t)(cidx - 1) * IPS_PATH_LEN,
                  sizeof(current_ips_srm_source));
    /* patch_export_exists also stages the existing path in
       SRAM_EXPORT_PATH_ADDR; unread on this path, needed on the fallback. */
    patch_export_names(file_lfn, current_ips_srm_source);
    if(patch_export_exists(current_ips_srm_source))
      cres = PATCH_EXPORT_EXISTS;
    current_ips_srm_source[0] = '\0';
  }
  /* Persistent answer first, $55 after: the menu waits on the $55 and then
     reads EXPORT_RESULT (and one-shots it) -- no transient-NACK race. */
  sram_writebyte(cres, SRAM_EXPORT_RESULT_ADDR);
  snescmd_writebyte(0x55, SNESCMD_SNES_CMD);
}

void menuovl_cmd(uint8_t cmd) {
  switch(cmd) {
    case SNES_CMD_ADD_FAVORITE_ROM:    add_favorite_from(SEL_BROWSER); break;
    case SNES_CMD_ADD_FAVORITE_RECENT: add_favorite_from(SEL_RECENT); break;
    case SNES_CMD_SET_AUTOBOOT_ROM:    set_autoboot_from(SEL_BROWSER); break;
    case SNES_CMD_SET_AUTOBOOT_FAV:    set_autoboot_from(SEL_FAV); break;
    case SNES_CMD_SET_AUTOBOOT_RECENT: set_autoboot_from(SEL_RECENT); break;
    case SNES_CMD_DELETE_FILE:         delete_file_from(SEL_BROWSER); break;
    case SNES_CMD_DELETE_FILE_FAV:     delete_file_from(SEL_FAV); break;
    case SNES_CMD_DELETE_FILE_RECENT:  delete_file_from(SEL_RECENT); break;
    case SNES_CMD_DELETE_SRM:          delete_srm_for(sel_sidecar(SEL_BROWSER), SEL_BROWSER); break;
    case SNES_CMD_DELETE_SRM_FAV:      delete_srm_for(sel_sidecar(SEL_FAV), SEL_FAV); break;
    case SNES_CMD_DELETE_SRM_RECENT:   delete_srm_for(sel_sidecar(SEL_RECENT), SEL_RECENT); break;
    case SNES_CMD_REMOVE_RECENT_ROM:   remove_listed(0); break;
    case SNES_CMD_REMOVE_FAVORITE_ROM: remove_listed(1); break;
    case SNES_CMD_EXPORT_CHECK:        export_check(); break;
    case SNES_CMD_PATCH_META_SAVE:
      /* The menu edited the header-mode field of the staged flags bytes; rewrite
         the sidecar from the scan we still hold (which also prunes entries whose
         patch has since been deleted).  patchmeta_save pairs each staged flags
         byte with its basename through patch_basename_at, so nothing has to be
         folded back by hand here.  Guard on the scan being live so a stale one
         can never be written out under some other ROM's name. */
      if(ips_scan_count) {
        get_selected_name(file_lfn);
        patchmeta_save(file_lfn, SRAM_IPS_LIST_ADDR, ips_scan_count);
      }
      snescmd_writebyte(0x55, SNESCMD_SNES_CMD);
      break;
  }
}
