#include <string.h>
#include <stdlib.h>
#include <stddef.h>

#include "cfg.h"
#include "config.h"
#include "uart.h"
#include "fileops.h"
#include "memory.h"
#include "yaml.h"
#include "rtc.h"
#include "snes.h"
#include "util.h"
#include "gameopt.h"
#include "cfglist.h"
#include "cfgint.h"
#include "fontname.h"

/* The SNES menu pokes config bytes by hard-coded offset (snes/memmap.i65,
   CFG_*=CFG_ADDR+$nn).  Pinning the C layout to that map is what stops an
   inserted or resized field from silently desyncing menu and firmware: without
   it the menu keeps writing the old offsets, which is a wrong value at runtime,
   not a build failure.  EVERY CFG_* in memmap.i65 has a line here and every
   field has a CFG_*; add a field, add a line. */
_Static_assert(offsetof(cfg_t, vidmode_menu) == 0x00, "cfg_t.vidmode_menu must stay at CFG_ADDR+$00");
_Static_assert(offsetof(cfg_t, vidmode_game) == 0x01, "cfg_t.vidmode_game must stay at CFG_ADDR+$01");
_Static_assert(offsetof(cfg_t, pair_mode_allowed) == 0x02, "cfg_t.pair_mode_allowed must stay at CFG_ADDR+$02");
_Static_assert(offsetof(cfg_t, bsx_use_usertime) == 0x03, "cfg_t.bsx_use_usertime must stay at CFG_ADDR+$03");
_Static_assert(offsetof(cfg_t, bsx_time) == 0x04, "cfg_t.bsx_time must stay at CFG_ADDR+$04");
_Static_assert(offsetof(cfg_t, r213f_override) == 0x10, "cfg_t.r213f_override must stay at CFG_ADDR+$10");
_Static_assert(offsetof(cfg_t, enable_ingame_hook) == 0x11, "cfg_t.enable_ingame_hook must stay at CFG_ADDR+$11");
_Static_assert(offsetof(cfg_t, enable_ingame_buttons) == 0x12, "cfg_t.enable_ingame_buttons must stay at CFG_ADDR+$12");
_Static_assert(offsetof(cfg_t, enable_hook_holdoff) == 0x13, "cfg_t.enable_hook_holdoff must stay at CFG_ADDR+$13");
_Static_assert(offsetof(cfg_t, enable_screensaver) == 0x14, "cfg_t.enable_screensaver must stay at CFG_ADDR+$14");
_Static_assert(offsetof(cfg_t, screensaver_timeout) == 0x15, "cfg_t.screensaver_timeout must stay at CFG_ADDR+$15");
_Static_assert(offsetof(cfg_t, sort_directories) == 0x17, "cfg_t.sort_directories must stay at CFG_ADDR+$17");
_Static_assert(offsetof(cfg_t, hide_extensions) == 0x18, "cfg_t.hide_extensions must stay at CFG_ADDR+$18");
_Static_assert(offsetof(cfg_t, cx4_speed) == 0x19, "cfg_t.cx4_speed must stay at CFG_ADDR+$19");
_Static_assert(offsetof(cfg_t, skin_name) == 0x1A, "cfg_t.skin_name must stay at CFG_ADDR+$1A");
_Static_assert(offsetof(cfg_t, control_type) == 0x9A, "cfg_t.control_type must stay at CFG_ADDR+$9A");
_Static_assert(offsetof(cfg_t, msu_volume_boost) == 0x9B, "cfg_t.msu_volume_boost must stay at CFG_ADDR+$9B");
_Static_assert(offsetof(cfg_t, onechip_transient_fixes) == 0x9C, "cfg_t.onechip_transient_fixes must stay at CFG_ADDR+$9C");
_Static_assert(offsetof(cfg_t, brightness_limit) == 0x9D, "cfg_t.brightness_limit must stay at CFG_ADDR+$9D");
_Static_assert(offsetof(cfg_t, gsu_speed) == 0x9E, "cfg_t.gsu_speed must stay at CFG_ADDR+$9E");
_Static_assert(offsetof(cfg_t, reset_to_menu) == 0x9F, "cfg_t.reset_to_menu must stay at CFG_ADDR+$9F");
_Static_assert(offsetof(cfg_t, led_brightness) == 0xA0, "cfg_t.led_brightness must stay at CFG_ADDR+$A0");
_Static_assert(offsetof(cfg_t, enable_cheats) == 0xA1, "cfg_t.enable_cheats must stay at CFG_ADDR+$A1");
_Static_assert(offsetof(cfg_t, reset_patch) == 0xA2, "cfg_t.reset_patch must stay at CFG_ADDR+$A2");
_Static_assert(offsetof(cfg_t, enable_ingame_savestate) == 0xA3, "cfg_t.enable_ingame_savestate must stay at CFG_ADDR+$A3");
_Static_assert(offsetof(cfg_t, loadstate_delay) == 0xA4, "cfg_t.loadstate_delay must stay at CFG_ADDR+$A4");
_Static_assert(offsetof(cfg_t, enable_savestate_slots) == 0xA5, "cfg_t.enable_savestate_slots must stay at CFG_ADDR+$A5");
_Static_assert(offsetof(cfg_t, ingame_buttons_savestate) == 0xA6, "cfg_t.ingame_buttons_savestate must stay at CFG_ADDR+$A6");
_Static_assert(offsetof(cfg_t, ingame_buttons_loadstate) == 0xA8, "cfg_t.ingame_buttons_loadstate must stay at CFG_ADDR+$A8");
_Static_assert(offsetof(cfg_t, ingame_buttons_changestate) == 0xAA, "cfg_t.ingame_buttons_changestate must stay at CFG_ADDR+$AA");
_Static_assert(offsetof(cfg_t, sgb_enable_ingame_hook) == 0xAC, "cfg_t.sgb_enable_ingame_hook must stay at CFG_ADDR+$AC");
_Static_assert(offsetof(cfg_t, sgb_enable_state) == 0xAD, "cfg_t.sgb_enable_state must stay at CFG_ADDR+$AD");
_Static_assert(offsetof(cfg_t, sgb_volume_boost) == 0xAE, "cfg_t.sgb_volume_boost must stay at CFG_ADDR+$AE");
_Static_assert(offsetof(cfg_t, sgb_enh_override) == 0xAF, "cfg_t.sgb_enh_override must stay at CFG_ADDR+$AF");
_Static_assert(offsetof(cfg_t, sgb_spr_increase) == 0xB0, "cfg_t.sgb_spr_increase must stay at CFG_ADDR+$B0");
_Static_assert(offsetof(cfg_t, sgb_clock_fix) == 0xB1, "cfg_t.sgb_clock_fix must stay at CFG_ADDR+$B1");
_Static_assert(offsetof(cfg_t, sgb_bios_version) == 0xB2, "cfg_t.sgb_bios_version must stay at CFG_ADDR+$B2");
_Static_assert(offsetof(cfg_t, show_tribute) == 0xB3, "cfg_t.show_tribute must stay at CFG_ADDR+$B3");
_Static_assert(offsetof(cfg_t, enable_autosave) == 0xB4, "cfg_t.enable_autosave must stay at CFG_ADDR+$B4");
_Static_assert(offsetof(cfg_t, enable_autosave_msu1) == 0xB5, "cfg_t.enable_autosave_msu1 must stay at CFG_ADDR+$B5");
_Static_assert(offsetof(cfg_t, show_covers) == 0xB6, "cfg_t.show_covers must stay at CFG_ADDR+$B6");
_Static_assert(offsetof(cfg_t, language) == 0xB7, "cfg_t.language must stay at CFG_ADDR+$B7");
_Static_assert(offsetof(cfg_t, patch_verify_rsvd) == 0xB8, "cfg_t.patch_verify_rsvd must stay at CFG_ADDR+$B8");
_Static_assert(offsetof(cfg_t, enable_menu_music) == 0xB9, "cfg_t.enable_menu_music must stay at CFG_ADDR+$B9");
_Static_assert(offsetof(cfg_t, covers_in_lists) == 0xBA, "cfg_t.covers_in_lists must stay at CFG_ADDR+$BA");
_Static_assert(offsetof(cfg_t, enable_menu_sfx) == 0xBB, "cfg_t.enable_menu_sfx must stay at CFG_ADDR+$BB");
_Static_assert(offsetof(cfg_t, bgm_name) == 0xBC, "cfg_t.bgm_name must stay at CFG_ADDR+$BC");
_Static_assert(offsetof(cfg_t, sort_favorites) == 0x13C, "cfg_t.sort_favorites must stay at CFG_ADDR+$13C");
_Static_assert(offsetof(cfg_t, enable_cheat_overlay) == 0x13D, "cfg_t.enable_cheat_overlay must stay at CFG_ADDR+$13D");
_Static_assert(offsetof(cfg_t, show_game_info) == 0x13E, "cfg_t.show_game_info must stay at CFG_ADDR+$13E");
_Static_assert(offsetof(cfg_t, wifi_rsvd) == 0x13F, "cfg_t.wifi_rsvd must stay at CFG_ADDR+$13F");
_Static_assert(offsetof(cfg_t, game_info_video) == 0x140, "cfg_t.game_info_video must stay at CFG_ADDR+$140");
_Static_assert(offsetof(cfg_t, game_info_music) == 0x141, "cfg_t.game_info_music must stay at CFG_ADDR+$141");
_Static_assert(offsetof(cfg_t, bps_copier_rsvd) == 0x142, "cfg_t.bps_copier_rsvd must stay at CFG_ADDR+$142");
_Static_assert(offsetof(cfg_t, clear_ppu_rsvd) == 0x143, "cfg_t.clear_ppu_rsvd must stay at CFG_ADDR+$143");
_Static_assert(offsetof(cfg_t, bus_compat) == 0x144, "cfg_t.bus_compat must stay at CFG_ADDR+$144");
_Static_assert(offsetof(cfg_t, enable_game_manual) == 0x145, "cfg_t.enable_game_manual must stay at CFG_ADDR+$145");
_Static_assert(offsetof(cfg_t, enable_sram_slots) == 0x146, "cfg_t.enable_sram_slots must stay at CFG_ADDR+$146");
_Static_assert(offsetof(cfg_t, ingame_buttons_menu) == 0x147, "cfg_t.ingame_buttons_menu must stay at CFG_ADDR+$147");
_Static_assert(offsetof(cfg_t, a26_video_width) == 0x149, "cfg_t.a26_video_width must stay at CFG_ADDR+$149");
_Static_assert(offsetof(cfg_t, cc_time_limit) == 0x14a, "cfg_t.cc_time_limit must stay at CFG_ADDR+$14A");
_Static_assert(offsetof(cfg_t, menu_music_random) == 0x14b, "cfg_t.menu_music_random must stay at CFG_ADDR+$14B");
_Static_assert(offsetof(cfg_t, menu_music_folder) == 0x14c, "cfg_t.menu_music_folder must stay at CFG_ADDR+$14C");
_Static_assert(offsetof(cfg_t, text_outline_mode) == 0x1cc, "cfg_t.text_outline_mode must stay at CFG_ADDR+$1CC");
_Static_assert(offsetof(cfg_t, text_antialias_mode) == 0x1cd, "cfg_t.text_antialias_mode must stay at CFG_ADDR+$1CD");
_Static_assert(offsetof(cfg_t, ask_clock_on_boot) == 0x1ce, "cfg_t.ask_clock_on_boot must stay at CFG_ADDR+$1CE");
_Static_assert(offsetof(cfg_t, open_msu_folders) == 0x1cf, "cfg_t.open_msu_folders must stay at CFG_ADDR+$1CF");
_Static_assert(offsetof(cfg_t, show_sd2snes_folder) == 0x1d0, "cfg_t.show_sd2snes_folder must stay at CFG_ADDR+$1D0");
_Static_assert(offsetof(cfg_t, gbc_mode) == 0x1d1, "cfg_t.gbc_mode must stay at CFG_ADDR+$1D1");
_Static_assert(offsetof(cfg_t, gbc_sync) == 0x1d2, "cfg_t.gbc_sync must stay at CFG_ADDR+$1D2");
_Static_assert(offsetof(cfg_t, enable_ingame_pad2) == 0x1d3, "cfg_t.enable_ingame_pad2 must stay at CFG_ADDR+$1D3");
_Static_assert(offsetof(cfg_t, gbc_stretch) == 0x1d4, "cfg_t.gbc_stretch must stay at CFG_ADDR+$1D4");
_Static_assert(offsetof(cfg_t, onboarding_version) == 0x1d5, "cfg_t.onboarding_version must stay at CFG_ADDR+$1D5");
_Static_assert(offsetof(cfg_t, boot_intro) == 0x1d6, "cfg_t.boot_intro must stay at CFG_ADDR+$1D6");
_Static_assert(offsetof(cfg_t, warn_experimental) == 0x1d7, "cfg_t.warn_experimental must stay at CFG_ADDR+$1D7");
_Static_assert(offsetof(cfg_t, browser_icons) == 0x1d8, "cfg_t.browser_icons must stay at CFG_ADDR+$1D8");
_Static_assert(offsetof(cfg_t, player_repeat) == 0x1d9, "cfg_t.player_repeat must stay at CFG_ADDR+$1D9");
_Static_assert(SRAM_MENU_CFG_ADDR + offsetof(cfg_t, player_repeat) == SRAM_CFG_PLAYER_REPEAT_ADDR,
               "SRAM_CFG_PLAYER_REPEAT_ADDR (memmap.h) must name cfg_t.player_repeat");
_Static_assert(offsetof(cfg_t, gb_rotate_buttons) == 0x1da, "cfg_t.gb_rotate_buttons must stay at CFG_ADDR+$1DA");
_Static_assert(offsetof(cfg_t, stop_music_game_info) == 0x1db, "cfg_t.stop_music_game_info must stay at CFG_ADDR+$1DB");
_Static_assert(offsetof(cfg_t, lock_code) == 0x1dc, "cfg_t.lock_code must stay at CFG_ADDR+$1DC");
_Static_assert(offsetof(cfg_t, font_name) == 0x1e1, "cfg_t.font_name must stay at CFG_ADDR+$1E1");
_Static_assert(offsetof(cfg_t, theme_use_font) == 0x261, "cfg_t.theme_use_font must stay at CFG_ADDR+$261");
_Static_assert(offsetof(cfg_t, theme_use_sound) == 0x262, "cfg_t.theme_use_sound must stay at CFG_ADDR+$262");
_Static_assert(offsetof(cfg_t, theme_use_music) == 0x263, "cfg_t.theme_use_music must stay at CFG_ADDR+$263");
_Static_assert(offsetof(cfg_t, ra_enable) == 0x264, "cfg_t.ra_enable must stay at CFG_ADDR+$264");
_Static_assert(offsetof(cfg_t, ra_hardcore) == 0x265, "cfg_t.ra_hardcore must stay at CFG_ADDR+$265");
_Static_assert(offsetof(cfg_t, link_clock) == 0x266, "cfg_t.link_clock must stay at CFG_ADDR+$266");
_Static_assert(offsetof(cfg_t, ra_sound) == 0x267, "cfg_t.ra_sound must stay at CFG_ADDR+$267");
_Static_assert(offsetof(cfg_t, bsx_auto_translate) == 0x268, "cfg_t.bsx_auto_translate must stay at CFG_ADDR+$268");
_Static_assert(offsetof(cfg_t, launch_iris) == 0x269, "cfg_t.launch_iris must stay at CFG_ADDR+$269");
_Static_assert(offsetof(cfg_t, cc_time_seconds) == 0x26a, "cfg_t.cc_time_seconds must stay at CFG_ADDR+$26A");
_Static_assert(offsetof(cfg_t, console_turbo) == 0x26b, "cfg_t.console_turbo must stay at CFG_ADDR+$26B");
_Static_assert(offsetof(cfg_t, enable_ss_thumbs) == 0x26c, "cfg_t.enable_ss_thumbs must stay at CFG_ADDR+$26C");
_Static_assert(offsetof(cfg_t, power_on_last_game) == 0x26d, "cfg_t.power_on_last_game must stay at CFG_ADDR+$26D");
_Static_assert(offsetof(cfg_t, hwtest_next_boot) == 0x26e, "cfg_t.hwtest_next_boot must stay at CFG_ADDR+$26E");
/* The whole struct is blitted to the BSRAM: its end must stay below the next region. */
_Static_assert(SRAM_MENU_CFG_ADDR + sizeof(cfg_t) <= SRAM_CHEAT_FLAGS_ADDR,
               "cfg_t runs into SRAM_CHEAT_FLAGS_ADDR (memmap.h)");

/* The defaults, as code: a const cfg_t image cost 609 bytes of flash, 512 of them the
   zeros of the four path fields.  memset gives every field not set below its default 0:
   pair_mode_allowed, bsx_use_usertime, enable_hook_holdoff, hide_extensions, cx4_speed,
   control_type, msu_volume_boost, onechip_transient_fixes, gsu_speed, the sgb_* boosts and
   overrides, show_tribute, language, bgm_name, wifi_rsvd, bus_compat, a26_video_width,
   text_outline_mode / text_antialias_mode (follow the theme), show_sd2snes_folder,
   gbc_mode (Auto: .gbc / $0143 bit 7 -> GBC core), gbc_sync (Genlock), enable_ingame_pad2
   (in-game gestures stay controller-1 only), gbc_stretch (hi-colour screens stay 160x144),
   onboarding_version (never seen: the first boot after an update shows the tour prompt),
   player_repeat (the music players move on to the next track), gb_rotate_buttons (Game Boy
   buttons as wired), stop_music_game_info (the menu music keeps playing behind the game
   info), lock_code (no parental lock), font_name (the menu's own font), cc_time_seconds (the
   Competition Cart round is whole minutes). */
void cfg_defaults(cfg_t *c) {
  static const uint8_t bsx_time[] = {0x0, 0x3, 0x5, 0x0, 0x8, 0x1, 0x1, 0x0, 0x3, 0x7, 0x9, 0x9};
  memset(c, 0, sizeof(*c));
  c->vidmode_menu = VIDMODE_60;
  c->vidmode_game = VIDMODE_AUTO;
  memcpy(c->bsx_time, bsx_time, sizeof(bsx_time));
  c->r213f_override = 1;
  c->enable_ingame_hook = 1;      /* on out of the box: savestates and the in-game menu need it */
  c->enable_ingame_buttons = 1;
  c->enable_screensaver = 1;
  c->screensaver_timeout = 600;
  c->sort_directories = 1;
  memcpy(c->skin_name, "sd2snes.skin", sizeof("sd2snes.skin"));
  c->brightness_limit = 15;
  c->reset_to_menu = 3;           /* ROM: back to the menu in the last game's folder, on the game */
  c->led_brightness = 15;
  c->enable_cheats = 1;
  c->reset_patch = 1;
  c->enable_ingame_savestate = 1;
  c->loadstate_delay = 10;
  c->enable_savestate_slots = 1;
  c->ingame_buttons_savestate = SNES_BUTTON_START | SNES_BUTTON_R;
  c->ingame_buttons_loadstate = SNES_BUTTON_START | SNES_BUTTON_L;
  c->ingame_buttons_changestate = SNES_BUTTON_SELECT;
  c->sgb_clock_fix = 1;
  c->sgb_bios_version = 2;
  c->enable_autosave = 1;
  c->enable_autosave_msu1 = 1;
  c->show_covers = 1;
  c->enable_menu_music = 1;
  c->covers_in_lists = 1;
  c->enable_menu_sfx = 1;
  c->sort_favorites = 1;
  c->enable_cheat_overlay = 1;
  c->show_game_info = 1;
  c->game_info_video = 1;
  c->game_info_music = 1;
  c->bps_copier_rsvd = 1;         /* retired, keeps the byte the old default had */
  c->enable_game_manual = 1;
  c->enable_sram_slots = 1;
  c->ingame_buttons_menu = CFG_DEFAULT_IGM_BUTTONS;
  c->cc_time_limit = 3;           /* 6 minutes, the event setting */
  c->menu_music_random = 1;
  c->theme_use_font = 1;
  c->theme_use_sound = 1;
  c->theme_use_music = 1;
  memcpy(c->menu_music_folder, "/sd2snes/music", sizeof("/sd2snes/music"));
  c->ask_clock_on_boot = 1;
  c->open_msu_folders = 1;
  c->boot_intro = 1;              /* the power-on screen is on out of the box */
  c->warn_experimental = 1;       /* ask before an experimental console core starts */
  c->browser_icons = 1;           /* the file-type icons in the browser */
  c->link_clock = 1;              /* the sd2snes+ Link sets the clock from the network's time */
  c->ra_sound = 1;                /* the RetroAchievements unlock sound */
  c->bsx_auto_translate = 1;      /* the BS-X BIOS in the menu's language, when the card has the patch */
  c->launch_iris = 1;             /* the iris over the menu when a game starts */
  c->console_turbo = 1;
  c->enable_ss_thumbs = 1;
}

cfg_t CFG;
/* why config.yml could not be read (OVL_ERR_*), 0 = it was: the menu-load check names ovl6
   from this even when its header looks good (a corrupt body is refused only at its use).  Set
   by the veneer of cfg_load (ovl/stub6.c); defined here, where a build that links the overlay's
   files directly (no veneers) still finds it. */
uint8_t cfg_load_err;
extern mcu_status_t STM;

const char button_names[] = "BYsSudlrAXLR";

/* ---- config.yml serializer ----------------------------------------------
   config.yml is a flat list of "Key: value" lines; per setting only the byte's
   place in cfg_t and the spelling of its scalar vary, so one table drives both
   directions.  cfg_save walks it in order -- the table order IS the file layout,
   pinned by a host test -- while cfg_load looks each key up
   independently (yaml_get_itemvalue rewinds, so lookup order is free).
   The file carries no prose: the documentation belongs with the menu entry that
   sets the value, not on the card. */
_Static_assert(sizeof(CFG.bgm_name) == CFG_STR_LEN
               && sizeof(CFG.menu_music_folder) == CFG_STR_LEN
               && sizeof(CFG.font_name) == CFG_STR_LEN,
               "every CK_STR field must share one length");

/* The favorites mirror is 20 x 256 bytes and the game info block starts right after
   it: raising a cap on one side only lets the SNES overwrite the other from
   underneath (memory.h <-> snes/memmap.i65 are in lockstep). */
_Static_assert(SRAM_FAVORITEGAMES_ADDR + MAX_FAVORITE_GAMES * 256L <= SRAM_GAMEINFO_ADDR,
               "the favorites SRAM mirror runs into SRAM_GAMEINFO_ADDR");

#define CFGI(k, field, kind, clamp) { k, offsetof(cfg_t, field), kind, clamp }
const cfg_item_t cfg_items[] = {
  CFGI(CFG_PAIR_MODE_ALLOWED,           pair_mode_allowed,          CK_BOOL,    0),
  CFGI(CFG_VIDMODE_MENU,                vidmode_menu,               CK_NUM,     0),
  CFGI(CFG_VIDMODE_GAME,                vidmode_game,               CK_NUM,     0),
  CFGI(CFG_BSX_USE_USERTIME,            bsx_use_usertime,           CK_BOOL,    0),
  CFGI(CFG_BSX_TIME,                    bsx_time,                   CK_BSXTIME, 0),
  CFGI(CFG_R213F_OVERRIDE,              r213f_override,             CK_BOOL,    0),
  CFGI(CFG_1CHIP_TRANSIENT_FIXES,       onechip_transient_fixes,    CK_BOOL,    0),
  CFGI(CFG_BRIGHTNESS_LIMIT,            brightness_limit,           CK_NIB,     0),
  CFGI(CFG_ENABLE_RST_TO_MENU,          reset_to_menu,              CK_NUM,     0x41),
  CFGI(CFG_ENABLE_CHEATS,               enable_cheats,              CK_BOOL,    0),
  CFGI(CFG_ENABLE_INGAME_HOOK,          enable_ingame_hook,         CK_BOOL,    0),
  CFGI(CFG_ENABLE_INGAME_BUTTONS,       enable_ingame_buttons,      CK_BOOL,    0),
  CFGI(CFG_ENABLE_HOOK_HOLDOFF,         enable_hook_holdoff,        CK_BOOL,    0),
  CFGI(CFG_RESET_PATCH,                 reset_patch,                CK_BOOL,    0),
  CFGI(CFG_ENABLE_INGAME_SAVESTATE,     enable_ingame_savestate,    CK_NUM,     0),
  CFGI(CFG_LOADSTATE_DELAY,             loadstate_delay,            CK_NUM,     0),
  CFGI(CFG_ENABLE_SAVESTATE_SLOTS,      enable_savestate_slots,     CK_BOOL,    0),
  CFGI(CFG_INGAME_BUTTONS_SAVE_STATE,   ingame_buttons_savestate,   CK_BUTTONS, 0),
  CFGI(CFG_INGAME_BUTTONS_LOAD_STATE,   ingame_buttons_loadstate,   CK_BUTTONS, 0),
  CFGI(CFG_INGAME_BUTTONS_CHANGE_STATE, ingame_buttons_changestate, CK_BUTTONS, 0),
  CFGI(CFG_SGB_ENABLE_INGAME_HOOK,      sgb_enable_ingame_hook,     CK_BOOL,    0),
  CFGI(CFG_SGB_ENABLE_STATE,            sgb_enable_state,           CK_BOOL,    0),
  CFGI(CFG_SGB_VOLUME_BOOST,            sgb_volume_boost,           CK_NUM,     0),
  CFGI(CFG_SGB_ENH_OVERRIDE,            sgb_enh_override,           CK_BOOL,    0),
#ifdef CONFIG_MK3
  /* The one key the mk2 and mk3 firmwares genuinely disagree about. */
  CFGI(CFG_SGB_SPR_INCREASE,            sgb_spr_increase,           CK_BOOL,    0),
#endif
  CFGI(CFG_SGB_CLOCK_FIX,               sgb_clock_fix,              CK_BOOL,    0),
  CFGI(CFG_SGB_BIOS_VERSION,            sgb_bios_version,           CK_NUM,     0),
  CFGI(CFG_ENABLE_SCREENSAVER,          enable_screensaver,         CK_BOOL,    0),
  CFGI(CFG_SORT_DIRECTORIES,            sort_directories,           CK_BOOL,    0),
  CFGI(CFG_HIDE_EXTENSIONS,             hide_extensions,            CK_BOOL,    0),
  CFGI(CFG_LED_BRIGHTNESS,              led_brightness,             CK_NUM,     0xFF),
  CFGI(CFG_CX4_SPEED,                   cx4_speed,                  CK_NUM,     0),
  CFGI(CFG_GSU_SPEED,                   gsu_speed,                  CK_NUM,     0x10),
  CFGI(CFG_MSU_VOLUME_BOOST,            msu_volume_boost,           CK_NUM,     0),
  CFGI(CFG_ENABLE_AUTOSAVE,             enable_autosave,            CK_BOOL,    0),
  CFGI(CFG_ENABLE_AUTOSAVE_MSU1,        enable_autosave_msu1,       CK_BOOL,    0),
  CFGI(CFG_SHOW_COVERS,                 show_covers,                CK_NUM,     0x21),
  CFGI(CFG_COVERS_IN_LISTS,             covers_in_lists,            CK_BOOL,    0),
  /* An unclamped value leaves cur_lang past the last column of every dispatch
     table in the menu. */
  CFGI(CFG_LANGUAGE,                    language,                   CK_NUM,     0x90),
  CFGI(CFG_ENABLE_MENU_MUSIC,           enable_menu_music,          CK_BOOL,    0),
  CFGI(CFG_ENABLE_MENU_SFX,             enable_menu_sfx,            CK_BOOL,    0),
  CFGI(CFG_SORT_FAVORITES,              sort_favorites,             CK_BOOL,    0),
  CFGI(CFG_ENABLE_CHEAT_OVERLAY,        enable_cheat_overlay,       CK_BOOL,    0),
  CFGI(CFG_INGAME_BUTTONS_MENU,         ingame_buttons_menu,        CK_BUTTONS, 0),
  CFGI(CFG_BUS_COMPAT,                  bus_compat,                 CK_BOOL,    0),
  CFGI(CFG_A26_VIDEO_WIDTH,             a26_video_width,            CK_NUM,     0x10),
  CFGI(CFG_CC_TIME_LIMIT,               cc_time_limit,              CK_NUM,     0xf3),
  CFGI(CFG_SKIN_NAME,                   skin_name,                  CK_STR,     0),
  CFGI(CFG_MENU_MUSIC_FILE,             bgm_name,                   CK_STR,     0),
  CFGI(CFG_SHOW_GAME_INFO,              show_game_info,             CK_NUM,     0x21),
  CFGI(CFG_GAME_INFO_VIDEO,             game_info_video,            CK_BOOL,    0),
  CFGI(CFG_GAME_INFO_MUSIC,             game_info_music,            CK_BOOL,    0),
  CFGI(CFG_MENU_MUSIC_RANDOM,           menu_music_random,          CK_BOOL,    0),
  CFGI(CFG_MENU_MUSIC_FOLDER,           menu_music_folder,          CK_STR,     0),
  CFGI(CFG_TEXT_OUTLINE,                text_outline_mode,          CK_NUM,     0x20),
  CFGI(CFG_TEXT_ANTIALIAS,              text_antialias_mode,        CK_NUM,     0x20),
  CFGI(CFG_ASK_CLOCK_ON_BOOT,           ask_clock_on_boot,          CK_BOOL,    0),
  CFGI(CFG_OPEN_MSU_FOLDERS,            open_msu_folders,           CK_BOOL,    0),
  CFGI(CFG_SHOW_SD2SNES_FOLDER,         show_sd2snes_folder,        CK_BOOL,    0),
  /* 0 Auto / 1 Prefer SGB / 2 Prefer GBC -- out of range is not a core the
     firmware knows how to load, so clamp back to Auto. */
  CFGI(CFG_GBC_MODE,                    gbc_mode,                   CK_NUM,     0x20),
  CFGI(CFG_GBC_SYNC,                    gbc_sync,                   CK_BOOL,    0),
  CFGI(CFG_ENABLE_INGAME_PAD2,          enable_ingame_pad2,         CK_BOOL,    0),
  CFGI(CFG_GBC_STRETCH,                 gbc_stretch,                CK_BOOL,    0),
  CFGI(CFG_ONBOARDING_VERSION,          onboarding_version,         CK_NUM,     0),
  CFGI(CFG_BOOT_INTRO,                  boot_intro,                 CK_BOOL,    0),
  CFGI(CFG_WARN_EXPERIMENTAL,           warn_experimental,          CK_BOOL,    0),
  CFGI(CFG_BROWSER_ICONS,               browser_icons,              CK_BOOL,    0),
  CFGI(CFG_PLAYER_REPEAT,               player_repeat,              CK_BOOL,    0),
  CFGI(CFG_GB_ROTATE_BUTTONS,           gb_rotate_buttons,          CK_BOOL,    0),
  CFGI(CFG_STOP_MUSIC_GAME_INFO,        stop_music_game_info,       CK_BOOL,    0),
  CFGI(CFG_LOCK_CODE,                   lock_code,                  CK_SEQ,     0),
  CFGI(CFG_FONT_NAME,                   font_name,                  CK_STR,     0),
  CFGI(CFG_THEME_USE_FONT,              theme_use_font,             CK_BOOL,    0),
  CFGI(CFG_THEME_USE_SOUND,             theme_use_sound,            CK_BOOL,    0),
  CFGI(CFG_THEME_USE_MUSIC,             theme_use_music,            CK_BOOL,    0),
  CFGI(CFG_RA_ENABLE,                   ra_enable,                  CK_BOOL,    0),
  CFGI(CFG_RA_HARDCORE,                 ra_hardcore,                CK_BOOL,    0),
  CFGI(CFG_LINK_CLOCK,                  link_clock,                 CK_BOOL,    0),
  CFGI(CFG_RA_SOUND,                    ra_sound,                   CK_NUM,     0x41),
  CFGI(CFG_BSX_AUTO_TRANSLATE,          bsx_auto_translate,         CK_BOOL,    0),
  CFGI(CFG_LAUNCH_IRIS,                 launch_iris,                CK_BOOL,    0),
  CFGI(CFG_CC_TIME_SECONDS,             cc_time_seconds,            CK_MAX,     59),
  CFGI(CFG_CONSOLE_TURBO,               console_turbo,              CK_BOOL,    0),
  CFGI(CFG_ENABLE_SS_THUMBS,            enable_ss_thumbs,           CK_BOOL,    0),
  CFGI(CFG_POWER_ON_LAST_GAME,          power_on_last_game,         CK_BOOL,    0),
  CFGI(CFG_HWTEST_NEXT_BOOT,            hwtest_next_boot,           CK_BOOL,    0)
};
#undef CFGI

#define CFG_NITEMS (sizeof(cfg_items) / sizeof(cfg_items[0]))
const unsigned cfg_nitems = CFG_NITEMS;

/* The byte options (true/false and numbers) by their cfg_t offset: the per-game file
   (gameopt.c) takes their keys, values and clamps from here, never a copy. */
static const cfg_item_t *cfg_byte_item(uint16_t off) {
  for(unsigned i = 0; i < CFG_NITEMS; i++)
    if(cfg_items[i].off == off && cfg_items[i].kind <= CK_MAX) return &cfg_items[i];
  return NULL;
}

const char *cfg_key_at(uint16_t off, uint8_t *isbool) {
  const cfg_item_t *it = cfg_byte_item(off);
  if(isbool) *isbool = it && it->kind == CK_BOOL;
  return it ? it->key : NULL;
}

/* A scalar as cfg_load stores it: non-zero is true, a nibble is masked, and the range
   check is on the long, both ways, before the narrowing (see the clamp note above). */
uint8_t cfg_scalar(const cfg_item_t *it, long v) {
  if(it->kind == CK_BOOL) return v != 0;
  if(it->kind == CK_NIB)  return v & 0xf;
  if(it->kind == CK_MAX)  return (v < 0 || v > it->clamp) ? 0 : (uint8_t)v;
  if(it->clamp && (v < 0 || v > (long)(it->clamp >> 4))) return it->clamp & 0xf;
  return (uint8_t)v;
}

uint8_t cfg_scalar_at(uint16_t off, long v) {
  const cfg_item_t *it = cfg_byte_item(off);
  return it ? cfg_scalar(it, v) : 0;
}

/* cfg_load could not run (its card overlay is missing or from another build): the session
   goes on with the defaults, and config.yml is NEVER written -- the user's file would be
   overwritten with them.  It is read again on the next power-on. */
static uint8_t cfg_save_blocked;
void cfg_load_failed(void) {
  cfg_defaults(&CFG);
  cfg_save_blocked = 1;
}

int cfg_save() {
  char buttons[13];

  if(cfg_save_blocked) return 0;

  gameopt_swap();      /* a game's own values never reach config.yml: the globals go */
  file_open((uint8_t*)CFG_FILE, FA_CREATE_ALWAYS | FA_WRITE);
  f_puts("---\n", &file_handle);
  for(unsigned i = 0; i < CFG_NITEMS; i++) {
    const cfg_item_t *it = &cfg_items[i];
    const uint8_t *p = (const uint8_t*)&CFG + it->off;
    const char *str;

    switch(it->kind) {
      case CK_NUM:
      case CK_NIB:
      case CK_MAX:
        f_printf(&file_handle, "%s: %d\n", it->key, *p);
        continue;
      case CK_BSXTIME: {
        uint64_t bcdtime = srtctime2bcdtime((uint8_t*)p);
        f_printf(&file_handle, "%s: %06lX%08lX\n", it->key,
                 (uint32_t)(bcdtime >> 32), (uint32_t)(bcdtime & 0xffffffffLL));
        continue;
      }
      case CK_SEQ: {
        unsigned i;
        for(i = 0; i < 10; i++) {
          uint8_t n = (p[i >> 1] >> ((i & 1) ? 0 : 4)) & 0xf;
          if(!n || n > 12) break;
          buttons[i] = button_names[n - 1];
        }
        buttons[i] = 0;
        str = buttons;
        break;
      }
      case CK_BUTTONS: {
        /* uint16_t at an odd offset in a packed struct: copy it out first. */
        uint16_t bits;
        memcpy(&bits, p, sizeof(bits));
        cfg_buttons_bits2string(bits, buttons);
        str = buttons;
        break;
      }
      case CK_STR:
        str = (const char*)p;
        break;
      case CK_BOOL:
        str = *p ? "true" : "false";
        break;
      default:  /* a kind without a writer: emit nothing rather than guess */
        continue;
    }
    f_printf(&file_handle, "%s: %s\n", it->key, str);
  }
  file_close();
  gameopt_swap();
  return 0;
}

/* Cap for a given list file.  Favorites holds more entries than Recents; the
   shared list functions below pick the right cap by filename.  Compare by
   CONTENT (not pointer): FAVORITES_FILE expands to a string literal whose
   merging across call sites is not guaranteed. */
int listed_game_cap(const uint8_t *listfilename) {
  return !strcmp((const char*)listfilename, (const char*)FAVORITES_FILE)
       ? MAX_FAVORITE_GAMES : MAX_RECENT_GAMES;
}

/* Favorites display-time sort permutation: favorite_sort_map[displayed position] =
   index of that entry in favorites.cfg (insertion order).  Rebuilt by every
   favorites dump (cfg_dump_listed_games_for_snes); favorite_sort_count = its length
   (0 when the toggle is off, so the mapping is identity).  The file is never
   reordered, so turning the toggle off restores the original insertion order. */
static uint8_t favorite_sort_map[MAX_FAVORITE_GAMES];
static uint8_t favorite_sort_count = 0;

uint8_t listed_game_resolve_index(const uint8_t *listfile, uint8_t menu_idx) {
  if(CFG.sort_favorites
     && !strcmp((const char*)listfile, (const char*)FAVORITES_FILE)
     && menu_idx < favorite_sort_count) {
    return favorite_sort_map[menu_idx];
  }
  return menu_idx;
}

/* The on-screen display name of a list entry, written to out (>= 256 bytes).
   Mirrors what cfg_dump_listed_games_for_snes shows: a patch-aware
   "<rom>\t<patch>" entry displays the patch basename without extension; a plain
   entry displays the ROM basename.  An entry that carries an MSU-1 pack
   ("<rom>\t<patch>\t<folder>/<stem>", the patch possibly empty) adds the pack's
   label in brackets -- what its folder has past the ROM stem, as in the pack list --
   so the same game with two packs is two rows the user can tell apart.  Used both
   for the SNES dump and to derive the sort key, so the two never diverge. */
static void listed_game_display_key(const TCHAR *entry, TCHAR *out) {
  TCHAR tmp[256];
  strlcpy_nul(tmp, entry, sizeof(tmp));
  char *tab = strchr(tmp, '\t');
  char *pack = tab ? strchr(tab + 1, '\t') : NULL;
  char *disp;
  if(pack) *pack++ = 0;
  if(tab) *tab = 0;
  if(tab && tab[1]) {
    disp = tab + 1;
    char *dot = strrchr(disp, '.');
    if(dot) *dot = 0;
  } else {
    disp = (char*)path_leaf(tmp);
  }
  strlcpy_nul(out, disp, 256);
  if(pack) {
    char *slash = strchr(pack, '/');
    size_t n = strlen(out);
    if(slash) *slash = 0;              /* the folder: the stem inside it says nothing */
    pack = (char*)msupack_label(pack, name_stem_len(path_leaf(tmp)));
    if(n + 3 + strlen(pack) < 256) {
      strcpy(out + n, " [");
      strcat(out, pack);
      strcat(out, "]");
    }
  }
}

/* The recent/favorite list functions below are STREAMING: they process one
   entry at a time through a single 256-byte buffer and rewrite the list into a
   temp file (a 2nd FIL) that atomically replaces it.  They must NEVER buffer the
   whole list into a TCHAR[cap][256] array: at cap=20 that is a 5 KB stack frame,
   and the mk2/mk3-LPC1756 MCUs only have ~4 KB of stack (16 KB SRAM minus
   globals) -- the frame overran into .bss and corrupted the lists (phantom
   "0x0B" entries).  Keep these allocation-light.  As a side benefit, entries that
   are not '/'-rooted (empty/garbage) are dropped on any rewrite, self-healing a
   list that an older firmware corrupted. */

/* Build "<listfilename>.tmp" into out (out must be >= strlen(list)+5). */
void listed_game_tmp_path(const uint8_t *listfilename, TCHAR *out, size_t outsz) {
  strlcpy_nul(out, (const char*)listfilename, outsz - 4);
  strncat(out, ".tmp", 5);
}

/* Finish a stream-rewrite: close the temp `dst`, then on success swap it in for
   `listfilename` (drop original, rename temp -> original).  On a write/close
   error the original is left untouched and the temp discarded.  Returns 0 / <0. */
int listed_game_commit(const uint8_t *listfilename, const TCHAR *tmppath, FIL *dst) {
  if(f_close(dst) != FR_OK) {
    f_unlink(tmppath);
    return -1;
  }
  f_unlink((const TCHAR*)listfilename);
  return f_rename(tmppath, (const TCHAR*)listfilename) == FR_OK ? 0 : -1;
}

int cfg_validity_check_listed_games(const uint8_t *listfilename) {
  int cap = listed_game_cap(listfilename);
  int seen = 0, written = 0, bad = 0;
  TCHAR entry[256];
  TCHAR base[256];
  TCHAR tmppath[80];
  FIL dst;
  char *tab;

  /* Pass 1 (read-only): is a rewrite needed?  Triggered by any garbage entry
     (not '/'-rooted) or any entry whose base ROM no longer exists.  Patch-aware
     entries are "<rom>\t<patch>": validate the base ROM ONLY (a temporarily-
     missing patch must not evict the entry), stripping a COPY at the tab. */
  file_open(listfilename, FA_READ);
  if(file_status == FILE_ERR) {
    return 0;
  }
  while(seen < cap) {
    f_gets(entry, 255, &file_handle);
    if(*entry == 0) break;
    seen++;
    if(*entry != '/') { bad = 1; break; }
    strlcpy_nul(base, entry, sizeof(base));
    tab = strchr(base, '\t');
    if(tab) *tab = 0;
    if(f_stat((const TCHAR*)base, NULL) != FR_OK) { bad = 1; break; }
  }
  file_close();
  if(!bad) {
    return 0;
  }

  /* Pass 2: stream the surviving entries into a temp file, then swap it in. */
  listed_game_tmp_path(listfilename, tmppath, sizeof(tmppath));
  if(f_open(&dst, tmppath, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) {
    return 0;
  }
  file_open(listfilename, FA_READ);
  if(file_status != FILE_ERR) {
    while(written < cap) {
      f_gets(entry, 255, &file_handle);
      if(*entry == 0) break;
      if(*entry != '/') continue;
      strlcpy_nul(base, entry, sizeof(base));
      tab = strchr(base, '\t');
      if(tab) *tab = 0;
      if(f_stat((const TCHAR*)base, NULL) != FR_OK) continue;
      f_puts(entry, &dst);
      f_putc(0, &dst);
      written++;
    }
  }
  file_close();
  return listed_game_commit(listfilename, tmppath, &dst);
}

int cfg_add_listed_game_patched(const uint8_t *listfilename, uint8_t *fn,
                                const char *patch_basename, const char *pack, bool evict_oldest) {
  int cap = listed_game_cap(listfilename);
  int count = 0, found = 0, written = 0;
  TCHAR fqfn[256];
  TCHAR entry[256];
  TCHAR tmppath[80];
  FIL dst;
  fqfn[0] = 0;
  if(fn[0] !=  '/') {
    strlcpy_nul(fqfn, (const char*)file_path, sizeof(fqfn));
  }
  strncat(fqfn, (const char*)fn, 256 - strlen(fqfn) - 1);
  /* Patch-aware: append "\t<patch_basename>" when it fits the 255-char entry cap
     (graceful degrade to base-only otherwise; bounded strncat, never snprintf —
     keeps -Werror=format-truncation happy).  The dedup/write below operate on the
     whole fqfn, so a patched entry stays distinct from the plain ROM. */
  {
    /* The MSU-1 pack goes in a third field ("<rom>\t\t<pack>" without a patch).  If both
       tags do not fit, the pack is dropped first: the patch is what the saves are filed
       under. */
    size_t cur = strlen(fqfn);
    size_t plen = patch_basename ? strlen(patch_basename) : 0;
    size_t klen = pack && *pack ? strlen(pack) + 1 : 0;
    if(cur + 1 + plen + klen >= 255) klen = 0;
    if((plen || klen) && cur + 1 + plen + klen < 255) {
      char *d = fqfn + cur;
      *d++ = '\t';
      if(plen) memcpy(d, patch_basename, plen);
      d += plen;
      if(klen) {
        *d++ = '\t';
        memcpy(d, pack, klen - 1);
        d += klen - 1;
      }
      *d = 0;
    }
  }
  /* Pass 1: count valid entries + detect an existing copy (dedup), streaming one
     entry at a time -- see the note above on why we never buffer the whole list.
     A missing list file (FILE_ERR) is an empty list: count stays 0.  Garbage
     entries (not '/'-rooted) are ignored so a corrupted list self-heals. */
  file_open(listfilename, FA_READ);
  if(file_status != FILE_ERR) {
    while(count < cap) {
      f_gets(entry, 255, &file_handle);
      if(*entry == 0) break;
      if(*entry != '/') continue;
      if(!strncasecmp((TCHAR*)fqfn, entry, 255)) found = 1;
      count++;
    }
  }
  file_close();

  if(!evict_oldest && count > (cap - 1) + found) {
    /* List is full and game is not already in list, refuse to add it. */
    return 1;
  }

  /* Pass 2: stream-rewrite -- new entry on top, then the old entries copied
     through one buffer (dropping the moved/duplicate copy and any garbage,
     capped at `cap`) into a temp file that atomically replaces the list. */
  listed_game_tmp_path(listfilename, tmppath, sizeof(tmppath));
  if(f_open(&dst, tmppath, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) return -1;
  f_puts((const TCHAR*)fqfn, &dst);
  f_putc(0, &dst);
  written = 1;
  file_open(listfilename, FA_READ);
  if(file_status != FILE_ERR) {
    while(written < cap) {
      f_gets(entry, 255, &file_handle);
      if(*entry == 0) break;
      if(*entry != '/') continue;                          /* skip garbage */
      if(!strncasecmp((TCHAR*)fqfn, entry, 255)) continue; /* dedup / move-to-top */
      f_puts(entry, &dst);
      f_putc(0, &dst);
      written++;
    }
  }
  file_close();
  /* Contract: 1 == list full (refused above); 0 == added OK; <0 == write error. */
  return listed_game_commit(listfilename, tmppath, &dst);
}

int cfg_add_listed_game(const uint8_t *listfilename, uint8_t *fn, bool evict_oldest) {
  return cfg_add_listed_game_patched(listfilename, fn, NULL, NULL, evict_oldest);
}

int cfg_get_listed_game_raw(const uint8_t *listfilename, uint8_t *fn, uint8_t index) {
  int err = 0;
  fn[0] = 0;
  file_open(listfilename, FA_READ);
  do {
    f_gets((TCHAR*)fn, 255, &file_handle);
    if(fn[0] == 0) break;   /* stop at EOF: an out-of-range index must not loop up to 256 reads */
  } while (index--);
  file_close();
  return err;
}

int cfg_get_listed_game(const uint8_t *listfilename, uint8_t *fn, uint8_t index) {
  int err = cfg_get_listed_game_raw(listfilename, fn, index);
  /* List entries may carry a "<rom>\t<patch>" tag (patch-aware Recents/
     Favorites).  Callers that consume the entry as a plain ROM path get just
     the base ROM here; patch-aware callers use cfg_get_listed_game_raw +
     cfg_parse_patch_entry to recover the patch. */
  char *tab = strchr((char*)fn, '\t');
  if(tab) *tab = 0;
  return err;
}

/* Split a raw list entry of the form "<rom_path>\t<patch_basename>[\t<pack>]" in place.
   Truncates `entry` at the first tab so it becomes the bare base ROM path, and builds
   the patch's full SD path into `patchpath` (= the ROM's directory + the stored
   patch basename; patches always live alongside their ROM, see ips_find_patches).
   Returns 1 when a patch tag was present, 0 otherwise -- an entry with only an MSU-1
   pack ("<rom>\t\t<pack>") is cut to its ROM all the same, and its pack stays where
   cfg_entry_pack finds it. */
int cfg_parse_patch_entry(char *entry, char *patchpath, int size) {
  char *tab = strchr(entry, '\t');
  if(size) patchpath[0] = 0;
  if(!tab) {
    return 0;
  }
  *tab = 0;                            /* entry -> base ROM path */
  const char *patch_basename = tab + 1;
  if(*patch_basename == 0 || *patch_basename == '\t') return 0;
  int n = 0;
  char *slash = strrchr(entry, '/');
  if(slash) {
    int dirlen = (int)(slash - entry) + 1;   /* keep the trailing '/' */
    for(int i = 0; i < dirlen && n < size - 1; i++) patchpath[n++] = entry[i];
  } else if(n < size - 1) {
    patchpath[n++] = '/';
  }
  for(const char *p = patch_basename; *p && *p != '\t' && n < size - 1; p++) patchpath[n++] = *p;
  patchpath[n] = 0;
  return 1;
}

const char *cfg_entry_pack(const char *entry) {
  const char *t = strchr(entry, '\t');
  if(t) t = strchr(t + 1, '\t');
  return (t && t[1]) ? t + 1 : NULL;
}

/**
 * @brief Reads file names from a list file and makes them accessible inside
 *        SNES address space.
 *
 * @param listfilename The file to read the list entries from.
 * @param address The address in SNES address space where the list entries are
 *                to be made accessible.
 * @return uint8_t Number of list entries.
 */
/* Max display-key length buffered when sorting favorites (kept small: up to 20
   keys live on the stack at once -- buffering the full [cap][256] paths was a
   5 KB frame that overran the 16 KB MCUs' stack). Names longer than this only
   truncate in the sorted view; the menu shows far fewer columns anyway. */
#define LISTED_DISP_KEYLEN 64
uint8_t cfg_dump_listed_games_for_snes(const uint8_t *listfilename, uint32_t address, uint8_t write_lastdir) {
  TCHAR fntmp[256];
  TCHAR dirtmp[256];
  int index;
  /* LAST_GAME_DIR (used by reset_to_menu Folder/ROM navigation) belongs ONLY
     to the recent-games list. The favorites dump shares this function but must
     NOT touch LAST_GAME_DIR — otherwise it clobbers the recent game's folder
     with the favorite index-0 folder (e.g. a root favorite resets it to "/"),
     and the menu never returns to a sub-folder game. */
  if(write_lastdir) {
    sram_writebyte(0, SRAM_LASTGAME_DIR_ADDR);  /* default: empty dir path */
    sram_writebyte(0, SRAM_LASTGAME_FILE_ADDR); /* default: empty pre-select name */
  }
  int cap = listed_game_cap(listfilename);
  /* Favorites alphabetical sort is DISPLAY-ONLY: the file keeps its insertion order
     (so turning the toggle off restores it).  Sort an index permutation, dump the
     names in that order, and record favorite_sort_map so the by-index ops
     (cover/play/remove/delete/cheats/autoboot) resolve the entry the user sees via
     listed_game_resolve_index.  Recents are never sorted. */
  if(!strcmp((const char*)listfilename, (const char*)FAVORITES_FILE)) {
    if(CFG.sort_favorites) {
      /* Sort favorites for DISPLAY by their display key.  Buffer only the short
         keys (never the full [cap][256] paths -- that 5 KB frame overran the
         stack), reusing fntmp/dirtmp as the read / display-key scratch.  Garbage
         entries are skipped.  favorite_sort_map maps displayed pos -> file index. */
      TCHAR keys[MAX_LISTED_GAMES][LISTED_DISP_KEYLEN];
      uint8_t order[MAX_LISTED_GAMES];
      int count = 0, i, j;
      file_open(listfilename, FA_READ);
      if(file_status != FILE_ERR) {
        while(count < cap) {
          f_gets(fntmp, 255, &file_handle);
          if(*fntmp == 0) break;
          if(*fntmp != '/') continue;
          listed_game_display_key(fntmp, dirtmp);
          strlcpy_nul(keys[count], dirtmp, LISTED_DISP_KEYLEN);
          count++;
        }
      }
      file_close();
      for(i = 0; i < count; i++) order[i] = (uint8_t) i;
      /* insertion sort the permutation by display key (case-insensitive) */
      for(i = 1; i < count; i++) {
        uint8_t curi = order[i];
        for(j = i - 1; j >= 0; j--) {
          if(strncasecmp(keys[order[j]], keys[curi], LISTED_DISP_KEYLEN) <= 0) {
            break;
          }
          order[j + 1] = order[j];
        }
        order[j + 1] = curi;
      }
      for(i = 0; i < count; i++) {
        fontname_cp((uint8_t*)dirtmp, sizeof(dirtmp), keys[order[i]]);   /* as the font shows it */
        sram_writestrn((uint8_t*)dirtmp, address + 256 * i, 256);
        favorite_sort_map[i] = order[i];
      }
      favorite_sort_count = (uint8_t) count;
      return (uint8_t) count;
    }
    favorite_sort_count = 0; /* toggle off -> identity (display == file order) */
  }
  file_open(listfilename, FA_READ);
  index = 0;
  while(file_status != FILE_ERR && index < cap) {
    f_gets(fntmp, 255, &file_handle);
    if(*fntmp == 0) break;        /* end of list */
    if(*fntmp != '/') continue;   /* skip empty/garbage entries (self-heal) */
    /* Patch-aware entries are "<rom>\t<patch_basename>": display the patch name
       (without the .ips/.bps extension); plain entries display the ROM basename.
       listed_game_display_key works on a COPY, so fntmp stays intact for the
       LAST_GAME_DIR block below (which scans the base part for the last '/'). */
    TCHAR disp[256];
    listed_game_display_key(fntmp, disp);
    /* the menu prints the name, never sends it back (by index, listed_game_resolve_index): in
       the font's codes (fontname.h); dirtmp is scratch until the LAST_GAME_DIR block below */
    fontname_cp((uint8_t*)dirtmp, sizeof(dirtmp), disp);
    sram_writestrn((uint8_t*)dirtmp, address+256*index, 256);
    if(write_lastdir && index == 0) {
      /* write directory + base ROM basename of the most recent game for
         reset_to_menu >= 2 (Folder/Rom) navigation. For a patch-aware
         "<rom>\t<patch>" entry the navigation must target the BASE ROM (the
         part before the tab), not the patch display name written above — so
         temporarily terminate fntmp at the tab while scanning. */
      char *tab = strchr((char*)fntmp, '\t');
      char *base_end = tab ? tab : (fntmp + strlen((const char*)fntmp));
      char base_saved = *base_end;
      *base_end = '\0';
      char *slash = strrchr((const char*)fntmp, '/');
      if(slash != NULL) {
        size_t dir_len = slash - fntmp;
        if(dir_len == 0) {
          sram_writestrn((uint8_t*)"/", SRAM_LASTGAME_DIR_ADDR, 256);
        } else {
          strncpy(dirtmp, fntmp, dir_len);
          dirtmp[dir_len] = '\0';
          sram_writestrn((uint8_t*)dirtmp, SRAM_LASTGAME_DIR_ADDR, 256);
        }
        /* base ROM basename → reset_to_menu==3 pre-select target */
        sram_writestrn((uint8_t*)(slash + 1), SRAM_LASTGAME_FILE_ADDR, 256);
      } else {
        /* bare filename with no directory: folder nav bails (dir empty), but
           still record the name for completeness */
        sram_writestrn((uint8_t*)fntmp, SRAM_LASTGAME_FILE_ADDR, 256);
      }
      *base_end = base_saved;
    }
    index++;
  }
  file_close();
  return (uint8_t) index;
}

/* ---- Autoboot ROM functions ---- */

uint8_t cfg_is_autoboot_enabled() {
  uint8_t fn[4];
  fn[0] = 0;
  file_open(AUTOBOOT_FILE, FA_READ);
  if(file_status != FILE_OK) {
    if(file_res == FR_NO_FILE || file_res == FR_NO_PATH) {
      file_res = FR_OK;
    }
    return 0;
  }
  f_gets((TCHAR*)fn, sizeof(fn), &file_handle);
  file_close();
  return fn[0] != 0;
}

int cfg_get_autoboot_rom(uint8_t *fn) {
  fn[0] = 0;
  file_open(AUTOBOOT_FILE, FA_READ);
  if(file_status != FILE_OK) {
    if(file_res == FR_NO_FILE || file_res == FR_NO_PATH) {
      file_res = FR_OK;
    }
    return 1;
  }
  f_gets((TCHAR*)fn, 255, &file_handle);
  file_close();
  return (fn[0] == 0) ? 1 : 0;
}

int cfg_clr_autoboot_rom() {
  f_unlink((TCHAR*)AUTOBOOT_FILE);
  if(file_res == FR_NO_FILE || file_res == FR_NO_PATH) {
    file_res = FR_OK;
  }
  return 0;
}

/* make binary config available to menu */
void cfg_load_to_menu() {
  sram_writeblock(&CFG, SRAM_MENU_CFG_ADDR, sizeof(cfg_t));
}

/* dump binary config from menu */
void cfg_get_from_menu() {
  gameopt_restore();   /* the menu's copy is the globals: no game's values may stay behind */
  sram_readblock(&CFG, SRAM_MENU_CFG_ADDR, sizeof(cfg_t));
}

void cfg_set_pair_mode_allowed(uint8_t allowed) {
  CFG.pair_mode_allowed = allowed;
}
uint8_t cfg_is_pair_mode_allowed() {
  return CFG.pair_mode_allowed;
}

void cfg_set_r213f_override(uint8_t enable) {
  CFG.r213f_override = enable;
}
uint8_t cfg_is_r213f_override_enabled() {
  return CFG.r213f_override;
}

void cfg_set_onechip_transient_fixes(uint8_t enable) {
  CFG.onechip_transient_fixes = enable;
}
uint8_t cfg_is_onechip_transient_fixes() {
  return CFG.onechip_transient_fixes;
}

void cfg_set_brightness_limit(uint8_t limit) {
  CFG.brightness_limit = limit;
}

uint8_t cfg_get_brightness_limit() {
  return CFG.brightness_limit;
}

void cfg_set_reset_to_menu(uint8_t enable) {
  CFG.reset_to_menu = enable;
}
uint8_t cfg_is_reset_to_menu() {
  return CFG.reset_to_menu;
}

void cfg_set_vidmode_game(cfg_vidmode_t vidmode) {
  CFG.vidmode_game = vidmode;
}

cfg_vidmode_t cfg_get_vidmode_game() {
  return CFG.vidmode_game;
}

void cfg_set_vidmode_menu(cfg_vidmode_t vidmode) {
  CFG.vidmode_menu = vidmode;
}

cfg_vidmode_t cfg_get_vidmode_menu() {
  return CFG.vidmode_menu;
}

/* convert a controller input bit field (16 bits) to config string
   target string *out must have enough space for 12 characters */
void cfg_buttons_bits2string(uint16_t bits, char *out) {
  int j = 0;
//  printf("converted button bits %04X ", bits);
  for(uint8_t i=0; i < 12; i++) {
    if(bits & 0x8000) {
      out[j++] = button_names[i];
    }
    bits <<= 1;
  }
  out[j] = 0;
//  printf(" to string: %s\n", out);
}

/* convert a config buttons string to controller input bit field (16 bits) */
uint16_t cfg_buttons_string2bits(char *str) {
  uint16_t input = 0;
  for(uint8_t x=0; x < SNES_NUM_BUTTONS && str[x]; x++){
    char *p = strchr(button_names, str[x]);
    if(p) input |= 1 << (0xF - (p - button_names));   /* ignore chars not in button_names */
  }
//  printf("converted button string %s to bits: %04X\n", str, input);
  return input;
}

uint8_t cfg_is_msu1_autosave_enabled() {
  return CFG.enable_autosave && CFG.enable_autosave_msu1;
}

int cfg_get_stringvalue(const char *key, char *target, size_t count) {
  yaml_token_t tok;
  int found = 0;
  yaml_file_open(CFG_FILE, FA_READ);
  found = yaml_get_itemvalue(key, &tok);
  if(found) {
    strlcpy_nul(target, tok.stringvalue, count);
  } else if(count) {
    target[0] = 0;
  }
  yaml_file_close();
  return found;
}
