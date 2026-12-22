#ifndef _CFG_H
#define _CFG_H

#include <stdint.h>
#include <stdbool.h>

#define CFG_FILE ("/sd2snes/config.yml")
#define LAST_FILE ((const uint8_t*)"/sd2snes/lastgame.cfg")
#define FAVORITES_FILE     ((const uint8_t*)"/sd2snes/favorites.cfg")
#define AUTOBOOT_FILE      ((const uint8_t*)"/sd2snes/autoboot.cfg")

/* Per-list caps for the recent/favorite game lists (listed_game_cap() in cfg.c
   picks one by filename).  MAX_LISTED_GAMES = max of the two: it sizes the shared
   on-stack scratch buffers (fntmp[][256], write_indices[]) in cfg.c, and the SNES
   SRAM mirror regions (LAST_GAME / FAVORITE_GAMES) must hold this many 256-byte
   entries -- keep memmap.i65 in lockstep when raising it. */
#define MAX_RECENT_GAMES    10
#define MAX_FAVORITE_GAMES  20
#define MAX_LISTED_GAMES    20

#define CFG_VIDMODE_MENU                 ("VideoModeMenu")
#define CFG_VIDMODE_GAME                 ("VideoModeGame")
#define CFG_PAIR_MODE_ALLOWED            ("PairModeAllowed")
#define CFG_BSX_USE_USERTIME             ("BSXUseUsertime")
#define CFG_BSX_TIME                     ("BSXTime")
#define CFG_R213F_OVERRIDE               ("R213fOverride")
#define CFG_ENABLE_INGAME_HOOK           ("EnableIngameHook")
#define CFG_ENABLE_INGAME_BUTTONS        ("EnableIngameButtons")
#define CFG_ENABLE_HOOK_HOLDOFF          ("EnableHookHoldoff")
#define CFG_ENABLE_SCREENSAVER           ("EnableScreensaver")
#define CFG_SCREENSAVER_TIMEOUT          ("ScreensaverTimeout")
#define CFG_SORT_DIRECTORIES             ("SortDirectories")
#define CFG_HIDE_EXTENSIONS              ("HideExtensions")
#define CFG_CX4_SPEED                    ("Cx4Speed")
#define CFG_GSU_SPEED                    ("GSUSpeed")
#define CFG_SKIN_NAME                    ("SkinName")
#define CFG_CONTROL_TYPE                 ("ControlType")
#define CFG_MSU_VOLUME_BOOST             ("MSUVolumeBoost")
#define CFG_1CHIP_TRANSIENT_FIXES        ("1CHIPTransientFixes")
#define CFG_BRIGHTNESS_LIMIT             ("BrightnessLimit")
#define CFG_ENABLE_RST_TO_MENU           ("ShortReset2Menu")
#define CFG_LED_BRIGHTNESS               ("LEDBrightness")
#define CFG_ENABLE_CHEATS                ("EnableCheats")
#define CFG_RESET_PATCH                  ("ResetPatch")
#define CFG_ENABLE_INGAME_SAVESTATE      ("EnableIngameSavestate")
#define CFG_LOADSTATE_DELAY              ("LoadstateDelay")
#define CFG_ENABLE_SAVESTATE_SLOTS       ("EnableSavestateSlots")
#define CFG_INGAME_BUTTONS_SAVE_STATE    ("IngameButtonsSaveState")
#define CFG_INGAME_BUTTONS_LOAD_STATE    ("IngameButtonsLoadState")
#define CFG_INGAME_BUTTONS_CHANGE_STATE  ("IngameButtonsChangeState")
#define CFG_INGAME_BUTTONS_MENU          ("IngameButtonsMenu")
// TODO #define CFG_INGAME_BUTTONS_SAVESTATES_EXCLUSIVE
#define CFG_SGB_ENABLE_INGAME_HOOK       ("SGBEnableIngameHook")
#define CFG_SGB_ENABLE_STATE             ("SGBEnableState")
#define CFG_SGB_VOLUME_BOOST             ("SGBVolumeBoost")
#define CFG_SGB_ENH_OVERRIDE             ("SGBEnhOverride")
#define CFG_SGB_SPR_INCREASE             ("SGBSprIncrease")
#define CFG_SGB_CLOCK_FIX                ("SGBClockFix")
#define CFG_SGB_BIOS_VERSION             ("SGBBiosVersion")
#define CFG_ENABLE_AUTOSAVE              ("EnableAutoSave")
#define CFG_ENABLE_AUTOSAVE_MSU1         ("EnableMSU1AutoSave")
#define CFG_SHOW_COVERS                  ("ShowCovers")
#define CFG_LANGUAGE                     ("Language")
#define CFG_ENABLE_MENU_MUSIC            ("EnableMenuMusic")
#define CFG_COVERS_IN_LISTS              ("ShowCoversInLists")
#define CFG_ENABLE_MENU_SFX              ("EnableMenuSFX")
#define CFG_MENU_MUSIC_FILE              ("MenuMusicFile")
#define CFG_SORT_FAVORITES               ("SortFavorites")
#define CFG_SHOW_GAME_INFO               ("ShowGameInfo")
#define CFG_GAME_INFO_VIDEO              ("GameInfoVideo")
#define CFG_GAME_INFO_MUSIC             ("GameInfoMusic")
#define CFG_ENABLE_CHEAT_OVERLAY         ("EnableCheatOverlay")
#define CFG_BUS_COMPAT                   ("BusCompat")
#define CFG_A26_VIDEO_WIDTH              ("A26VideoWidth")
#define CFG_CC_TIME_LIMIT                ("CompCartTimeLimit")
#define CFG_MENU_MUSIC_RANDOM            ("MenuMusicRandom")
#define CFG_MENU_MUSIC_FOLDER            ("MenuMusicFolder")
#define CFG_TEXT_OUTLINE                 ("TextOutline")
#define CFG_TEXT_ANTIALIAS               ("TextAntiAlias")
#define CFG_ASK_CLOCK_ON_BOOT            ("AskClockOnBoot")
#define CFG_OPEN_MSU_FOLDERS             ("OpenMsuFolders")
#define CFG_SHOW_SD2SNES_FOLDER          ("ShowSd2snesFolder")
#define CFG_GBC_MODE                     ("GbcMode")
#define CFG_GBC_SYNC                     ("GbcSync")
#define CFG_ENABLE_INGAME_PAD2           ("EnableIngamePad2")
#define CFG_GBC_STRETCH                  ("GbcStretch")
#define CFG_ONBOARDING_VERSION           ("OnboardingVersion")
#define CFG_BOOT_INTRO                   ("BootIntro")
#define CFG_WARN_EXPERIMENTAL            ("WarnExperimental")
#define CFG_BROWSER_ICONS                ("BrowserIcons")
#define CFG_PLAYER_REPEAT                ("PlayerRepeat")
#define CFG_GB_ROTATE_BUTTONS            ("GbRotateButtons")
#define CFG_STOP_MUSIC_GAME_INFO         ("StopMusicOnGameInfo")
#define CFG_LOCK_CODE                    ("LockCode")
#define CFG_FONT_NAME                    ("FontName")
#define CFG_THEME_USE_FONT               ("ThemeUseFont")
#define CFG_THEME_USE_SOUND              ("ThemeUseSound")
#define CFG_THEME_USE_MUSIC              ("ThemeUseMusic")
#define CFG_RA_ENABLE                    ("RetroAchievements")
#define CFG_RA_HARDCORE                  ("RetroAchievementsHardcore")
#define CFG_LINK_CLOCK                   ("LinkClock")
#define CFG_RA_SOUND                     ("RetroAchievementsSound")
#define CFG_BSX_AUTO_TRANSLATE           ("BsxAutoTranslate")
#define CFG_LAUNCH_IRIS                  ("LaunchIris")
#define CFG_CC_TIME_SECONDS              ("CompCartTimeSeconds")
#define CFG_CONSOLE_TURBO                ("ConsoleTurbo")
#define CFG_ENABLE_SS_THUMBS             ("EnableSsThumbs")
#define CFG_POWER_ON_LAST_GAME           ("PowerOnLastGame")
#define CFG_HWTEST_NEXT_BOOT             ("HwtestNextBoot")

#define CFG_MENU_COMBO_MIN_BUTTONS       (3)

typedef enum {
  VIDMODE_60 = 0,
  VIDMODE_50,
  VIDMODE_AUTO
} cfg_vidmode_t;

typedef struct __attribute__ ((__packed__)) _cfg_block {
  uint8_t  vidmode_menu;            /* menu video mode */
  uint8_t  vidmode_game;            /* game video mode */
  uint8_t  pair_mode_allowed;       /* use pair mode if available */
  uint8_t  bsx_use_usertime;        /* use user defined time for BS */
  uint8_t  bsx_time[12];            /* user setting for BS time (in S-RTC format)*/
  uint8_t  r213f_override;          /* override register 213f bit 4 */
  uint8_t  enable_ingame_hook;      /* enable hook routines */
  uint8_t  enable_ingame_buttons;   /* enable in-game buttons in hook routines */
  uint8_t  enable_hook_holdoff;     /* enable temp hook disable after reset */
  uint8_t  enable_screensaver;      /* enable screen saver */
  uint16_t screensaver_timeout;     /* screensaver activate timeout in frames */
  uint8_t  sort_directories;        /* sort directories (slower) (default: on) */
  uint8_t  hide_extensions;         /* hide file extensions (default: off) */
  uint8_t  cx4_speed;               /* Cx4 speed (0: original, 1: no waitstates */
  uint8_t  skin_name[128];          /* file name of selected skin */
  uint8_t  control_type;            /* control type (0: A=OK, B=Cancel; 1: A=Cancel, B=OK) */
  uint8_t  msu_volume_boost;        /* volume boost (0: none; 1=+3.5dB; 2=+6dB; 3=+9dB; 4=+12dB) */
  uint8_t  onechip_transient_fixes; /* override register 2100 bits 3-0 */
  uint8_t  brightness_limit;        /* limit brightness set by register 2100 */
  uint8_t  gsu_speed;               /* GSU speed (0: original, 1: no waitstates */
  uint8_t  reset_to_menu;           /* Go back to menu on reset (0=off, 1=on, 2=folder, 3=rom,
                                       4=duration). 1..3 make EVERY press a long reset (snes.c
                                       short-circuits the physical detection); 4 keeps that
                                       detection alive so a SHORT press just resets the running
                                       game while a LONG one goes to the menu like mode 3. */
  uint8_t  led_brightness;          /* LED brightness (0..15) */
  uint8_t  enable_cheats;           /* initial cheat enable state */
  uint8_t  reset_patch;             /* enable reset patch */
  uint8_t  enable_ingame_savestate; /* enable in-game savestates */
  uint8_t  loadstate_delay;         /* load state delay (frames) */
  uint8_t  enable_savestate_slots;  /* enable savestate slots (select+dpad to change) */
  uint16_t ingame_buttons_savestate; /* save state buttons */
  uint16_t ingame_buttons_loadstate; /* load state buttons */
  uint16_t ingame_buttons_changestate; /* change slot state buttons + dpad */
  uint8_t  sgb_enable_ingame_hook;  /* SGB enable hook routines */
  uint8_t  sgb_enable_state;        /* SGB enable save states if present */
  uint8_t  sgb_volume_boost;        /* SGB volume boost (0: none; 1=+3.5dB; 2=+6dB; 3=+9dB; 4=+12dB) */
  uint8_t  sgb_enh_override;        /* SGB override (disable) the SGB enhancements */
  uint8_t  sgb_spr_increase;        /* SGB increase number of supported visible sprites */
  uint8_t  sgb_clock_fix;           /* SGB timing/clock (true: original/sgb2, false: snes/sgb1) */
  uint8_t  sgb_bios_version;        /* SGB bios firmware version (defined number loads: sgbX_boot.bin and sgbX_snes.bin) */
  uint8_t  show_tribute;            /* reserved: keeps cfg_t aligned with the menu's CFG offset map (CFG_SHOW_TRIBUTE @ $B3) */
  uint8_t  enable_autosave;         /* enable automatic saving when SRAM contents change */
  uint8_t  enable_autosave_msu1;    /* enable opportunistic auto saving when SRAM contents change for MSU1 games */
  uint8_t  show_covers;             /* per-ROM cover preview (Game.cov) in the browser (0: off, 1: large, 2: small) */
  uint8_t  language;                /* menu/firmware language (0: English, 1: Portugues BR, 2: Spanish, 3: German, 4: French, 5: Italian, 6: Russian, 7: Dutch, 8: Japanese, 9: Simplified Chinese) */
  uint8_t  patch_verify_rsvd;       /* CFG @ $B8: RETIRED in 2.17 (was PatchVerifyIntegrity, the BPS CRC re-read; a mismatch still booted the image). The byte stays at $B8 for CFG offset stability; nothing reads it. */
  uint8_t  enable_menu_music;       /* CFG @ $B9: play background menu music (bgm_name if it is an absolute path, else /sd2snes/menu.spc) */
  uint8_t  covers_in_lists;         /* CFG @ $BA: also show covers in the Recent/Favorite lists (sub-option of show_covers) */
  uint8_t  enable_menu_sfx;         /* CFG @ $BB: menu navigation sound effects (MSU-1 DAC, /sd2snes/sfx_*.pcm) */
  uint8_t  bgm_name[128];           /* CFG @ $BC: full SD path of the chosen background-music .spc ("" = use /sd2snes/menu.spc fallback) */
  uint8_t  sort_favorites;          /* CFG @ $13C: show the Favorites list alphabetically (display-only; the .cfg keeps recency order) */
  uint8_t  enable_cheat_overlay;    /* CFG @ $13D: in-game menu (pause via the combo armed from ingame_buttons_menu below, default L+R+Y+Left, to toggle cheats live). This byte carries the user toggle only; the per-core gate is core_has_snapshot in savestate.c, which installs the handler carrying the probe. It runs on base, DSP1-4, SA-1, GSU, OBC1, S-DD1 and CX4 -- only SPC7110 and SGB still lack the machinery it reuses. */
  uint8_t  show_game_info;          /* CFG @ $13E: pre-boot game info screen (cover/screenshot/metadata). 0 = off, 1 = on (auto-show before boot), 2 = context (no auto-show; the ROM's Y context menu gains a "Game info" entry instead). A ROM with no /sd2snes/info entry is NOT skipped: it still gets a filename title, "-" fields and its sibling .cov (gameinfo_load always reports OK on every config; GAMEINFO_STATUS_NONE is unreachable). */
  uint8_t  wifi_rsvd;               /* CFG @ $13F: RESERVED (was EnableWifi, the Wi-Fi master switch of an earlier link; nothing reads it). The byte only keeps the offsets; never reuse it without reading cfg_t. */
  uint8_t  game_info_video;         /* CFG @ $140: play the animated .fmv clip on the game info screen (off -> static .gss snapshot) */
  uint8_t  game_info_music;         /* CFG @ $141: play the clip's .pcm soundtrack (only while the .fmv clip is shown; requires game_info_video) */
  uint8_t  bps_copier_rsvd;         /* CFG @ $142: RETIRED in 2.18 (was EnableBpsCopier, YAML only, default ON): a BPS is now always applied via the FPGA copier when the loaded core carries it, byte-by-byte otherwise. The byte stays at $142 for CFG offset stability; nothing reads it. */
  uint8_t  clear_ppu_rsvd;          /* CFG @ $143: RETIRED in 2.17 (was ClearPpuOnBoot: the menu now clears VRAM/CGRAM/OAM before EVERY launch, game_handshake). The byte stays at $143 for CFG offset stability; nothing reads it. */
  uint8_t  bus_compat;              /* CFG @ $144: bus-timing compat mode. ON restores the pre-1.11.1 (56dd166-reverted) pulse-end-strobe time sharing -> releases the cart databus EARLIER, avoiding bus contention on timing-sensitive 1-CHIP consoles (fixes games that hang or glitch there, e.g. DKC — the Nintendo-logo freeze is just the easiest repro; = v1.11.0 behavior). Default OFF (the wider window mrehkopf reverted TO, which most units need). Drives FPGA featurebits[13] via fpga_set_features. */
  uint8_t  enable_game_manual;      /* CFG @ $145: RETIRED in 2.17 (the EnableGameManual YAML flag and the "Game manual" menu toggle are gone: the guides are always on whenever a <rom>.man exists). The byte stays at $145 for CFG offset stability; nothing reads it. */
  uint8_t  enable_sram_slots;       /* CFG @ $146: multi-slot battery SRAM -- ALWAYS ON since 2.15 (the EnableSramSlots YAML flag and menu toggle were retired; the byte stays at $146 for CFG offset stability and is forced to 1). The in-game SAVES tab selects an active slot (deferred: applies on the next game load), saves route to <stem>.srm (slot 1) / <stem>.0N.srm (slots 2-4) via SaveGameSlot of the game's per-game file (gameopt.h). The live session slot is IMMUTABLE (set once at game load) so an in-game switch can never misroute an autosave. */
  uint16_t ingame_buttons_menu;     /* CFG @ $147: pad combo that opens the in-game menu. Default $4230 =
     L+R+Y+Left. YAML only (no menu entry); the UI strings keep showing the default. Sanitised by
     cfg_check_menu_combo() in cfg.c -- a 0 mask would match every mid-frame IRQ. Armed at game load by
     cheat_program(), not savestate_set_inputs() (that one skips overlay-only mode). */
  uint8_t  a26_video_width;         /* CFG @ $149 (first byte after the WORD at $147): Atari 2600 picture
     width. 0 = 160 px, the native TIA raster 1:1, pillarboxed on the 256 px screen; 1 = 256 px, every 5
     source pixels stretched to 8 so the picture fills the screen. Global toggle, read at .a26 load time
     and shipped to the core as feat16[5] of CHIPFEAT $EF (src/atari.c); the core resamples, so the SNES
     side never sees the difference. mk3-only -- the mk2 core (sd2snes_atari) has no CHIPFEAT
     and always shows 160 px. Default 0. */
  uint8_t  cc_time_limit;           /* CFG @ $14A: Competition Cart (Campus Challenge '92 / PowerFest '94)
     round timer, 0..15 = 3..18 minutes -- the value of the 4-bit DIP bank on the physical event
     boards. Read at load time by smc_id and shipped to the dsp core in dsp_feat[12:8]. Menu entry
     "Competition Cart timer (min)" under Chip options (kv_cc_time_limit shows the minute count);
     YAML key CompCartTimeLimit. Default 3 = 6 minutes, the setting used at the actual events.
     cc_time_seconds (CFG @ $26A) adds seconds to it. */
  uint8_t  menu_music_random;       /* CFG @ $14B: pick a random .spc from menu_music_folder on every
     menu load (boot and every return from a game) instead of playing one fixed track. The draw happens
     in the SNES_CMD_LOAD_MENU_SPC handler, which the menu already fires once per BGM load, so nothing
     new has to be scheduled. Overrides bgm_name while on; choosing a track from the browser context
     menu ("Set as menu music") turns it back OFF, otherwise that choice would be silently ignored.
     An empty/unreadable folder falls back to bgm_name / /sd2snes/menu.spc, so this can never leave
     the menu silent. Default 0. */
  uint8_t  menu_music_folder[128];  /* CFG @ $14C: folder scanned by menu_music_random. YAML only --
     there is no way to type a path with a pad, so the Web Manager owns this field (same precedent as
     the button combos). Must be 128 bytes: CK_STR shares one length across skin_name/bgm_name/this
     one (see the _Static_assert on CFG_STR_LEN in cfg.c). Default "/sd2snes/music". */
  uint8_t  text_outline_mode;       /* CFG @ $1CC: the menu font's dark outline ring. NOT a bool --
     0 = follow the theme (default: the .thm's own OUTLINE_OFF flag decides, which is how it behaved
     before this option existed), 1 = force the ring ON whatever the theme asked for, 2 = force it OFF.
     "Off" rewrites the ring pixels to transparent in the PSRAM copy of the font (theme_font_remap),
     so the backdrop gradient shows through -- a palette tweak cannot do this, because the backdrop
     is an HDMA gradient and any fixed colour leaves a ghost ring. Forcing it ON is free: the remap is
     ADDITIVE, so "on" simply means not running it over the font the menu image already carries. */
  uint8_t  text_antialias_mode;     /* CFG @ $1CD: the font's mid-tone anti-aliasing step. Same three
     states as text_outline_mode (0 theme / 1 on / 2 off) and the same reasoning; "off" folds shade 3
     into the fill colour (theme_font_remap). Default 0. */
  uint8_t  ask_clock_on_boot;       /* CFG @ $1CE: show the "Please set the time" prompt when the
     menu starts and the RTC is marked invalid (ST_RTC_VALID != 0). The firmware keeps flagging the
     RTC invalid until the user really sets it, so without this the prompt comes back on EVERY boot.
     Gated entirely menu-side (snes/main.a65); the RTC itself is untouched, and the "Set clock" menu
     entry keeps working. Default 1. */
  uint8_t  open_msu_folders;        /* CFG @ $1CF: entering (A) a folder whose only ROM has a
     matching <stem>.msu acts like pressing A on that ROM -- the game info screen or the boot, as
     ShowGameInfo decides. scan_dir detects it (one f_stat, only in a folder that holds a .msu) and
     the READDIR reply carries it to the menu in MCU_PARAM+4..7. Default 1. */
  uint8_t  show_sd2snes_folder;     /* CFG @ $1D0: list the sd2snes directory in the browser.
     scan_dir hides it twice over -- by NAME (any directory whose name contains "sd2snes",
     upstream's own rule) and, on most cards, by the hidden/system attributes it carries -- and
     this lifts both, for that directory only: every other hidden/system entry stays hidden.
     A theme/.spc/.pcm inside it is picked like any other file, and INSIDE that tree scan_dir
     also lists the files with no known extension (saves, savestates, sidecars) as TYPE_FILE,
     so saves/ and info/ do not look empty. The menu re-reads the current folder when the
     value changes (filesel_key_x). Default 0. */
  uint8_t  gbc_mode;                /* CFG @ $1D1: which core a Game Boy image boots on --
     0 = Auto (a .gbc extension or $0143 bit 7 goes to the GBC core, a plain DMG image to the
     SGB), 1 = Prefer SGB (only CGB-ONLY images, $0143 == $C0, go to the GBC core -- everything
     the Super Game Boy can run keeps its border and SGB colourisation), 2 = Prefer GBC (every
     Game Boy image). Read at load time by gbc_id() (src/gbc.c), which rewrites the boot ROM,
     the SNES-side image and the FPGA core for that one load; the enum is gbc_mode_t in gbc.h
     and the value IS the clamp max in cfg_items[], so do not renumber. Both boards (the Mk.II
     has its own GBC core, fpga_gbc.bit). YAML GbcMode + menu "Game Boy Color mode" (SGB
     menu). Default 0. */
  uint8_t  gbc_sync;                /* CFG @ $1D2: how the GBC core clocks the Game Boy --
     0 = Genlock (the GB frame is locked to the SNES frame, 60.0988 Hz / +0.62%, so the SNES
     read window never crosses the GB's own vblank and nothing tears), 1 = Exact (the real
     4.194304 MHz; the two frames drift and a snapshot is occasionally skipped, which shows up
     as one frame of lag, never as a torn image). Shipped to the core as CHIPFEAT $EF bit 5
     before it leaves reset (sec. 2 of the GBC core contract, design notes that are not part of
     this repository). Mk.III only: the Mk.II core has no
     genlock and always runs Exact (gbc.c). YAML GbcSync + menu "Game Boy Color sync" (SGB
     menu, greyed on Mk.II). Default 0. */
  uint8_t  enable_ingame_pad2;      /* CFG @ $1D3: also accept the in-game button gestures from the
     controller in PORT 2 (EnableIngamePad2). Default OFF. The six gestures are decoded inside the
     FPGA from the word the nmihook stub writes to NMI_PAD, and that stub only ever read $4218, so
     port 2 was invisible to every hook. With this on, snescmd_prepare_nmihook patches the stub's
     `sta @NMI_PAD` into `jsl @hx_pad` (snes/hookxlate.a65), which arbitrates between the two ports
     -- it never ORs them, since the FPGA compares the word EXACTLY and a merge would let a gesture
     emerge from two players at once. Off leaves the stub byte-for-byte as it has always been, so
     the ~30 extra cycles per hook entry are paid only by someone who asked for this. */
  uint8_t  gbc_stretch;             /* CFG @ $1D4: stretch the GBC core's framebuffer screens
     (the hi-colour mode, wire $03) to 256x192 instead of showing them 160x144 in the middle of
     the screen. 0 = off, 1 = on. Only those screens change: the normal tile path stays 160x144
     either way, so a game that enters and leaves hi-colour visibly changes size. A still
     hi-colour picture comes out clean; an animated one shows 8-line bands, because the
     stretched frame is too big to refresh whole every frame. Handed to the player through the
     "GBCF" config block of the staged gbc_snes.bi3 (gbc_stage_config, src/gbc.c), never to
     the FPGA. Mk.III only (C6): the Mk.II player is always handed 0. YAML GbcStretch + menu "Game Boy Color
     stretch" (SGB menu). Default 0. */
  uint8_t  onboarding_version;      /* CFG @ $1D5: the version of the first-boot tour
     (ONBOARDING_FILENAME) the user has taken or declined; 0 = never. The gate in snes/main.a65
     asks, right before the browser loop, while it is below the menu's ONB_VERSION, and the tour
     then shows only the cards added after it (a release with new cards bumps ONB_VERSION and
     tags them). Written by the gate on B and by the tour itself before
     SNES_CMD_ONBOARDING_DONE. A config.yml without the key shows the tour once. YAML
     OnboardingVersion, no menu entry. Default 0. */
  uint8_t  boot_intro;              /* CFG @ $1D6: show the "ludufre presents" screen (with its
     chime) on the first menu boot after the console is switched on (snes/bootintro.a65). Never on
     a menu reload, a return from a game or the reset button, nor when autoboot starts a game.
     YAML BootIntro + menu "Power-on screen" (browser settings). Default 1. */
  uint8_t  warn_experimental;       /* CFG @ $1D7: ask before a game starts on an experimental
     console core (NES, Master System, Atari 2600, Game Boy Color), after every other load
     check passed (load_confirm_experimental in src/memory.c). The box's "don't warn again"
     answer clears it. YAML WarnExperimental + menu "Experimental core warning" (browser
     settings). Default 1. */
  uint8_t  browser_icons;           /* CFG @ $1D8: the file-type icon at the start of every
     browser row (snes/diricon.a65). Read only by the menu: with 0 the name starts in the icon's
     column again, as before 2.17. YAML BrowserIcons + menu "File type icons" (browser settings).
     Default 1. */
  uint8_t  player_repeat;           /* CFG @ $1D9: the music players (.spc, .pcm, .nsf) repeat the
     track that ends instead of moving on to the next one. Toggled with X on the player screens
     (snes/pcmplay.a65 media_rep_toggle), saved when the player closes; the card modules read the
     live byte (SRAM_CFG_PLAYER_REPEAT_ADDR). YAML PlayerRepeat, no menu entry. Default 0. */
  uint8_t  gb_rotate_buttons;       /* CFG @ $1DA: Game Boy buttons "rotated" a quarter turn on the
     SNES pad, for both Game Boy cores. 0 = as wired (SNES A = GB A, SNES B = GB B), 1 = SNES B
     plays the GB's A and Y alone its B (A keeps the GB's A; X keeps what it did: nothing on the
     SGB, the GB's A on the GBC core) -- the "type B" layout of the SGB's own controller set-up.
     Read at game load, after the image is staged: on the SGB core sgb_stage_config() patches
     the SNES BIOS in PSRAM (src/sgb.c), on the GBC core gbc_stage_config() writes it into the
     player's "GBCF" block (+6). YAML GbRotateButtons + menu "Rotate Game Boy buttons" (SGB
     menu). Default 0. */
  uint8_t  stop_music_game_info;    /* CFG @ $1DB: stop the menu music while the game info screen
     is up and start it again on the way back (snes/gimusic.a65). Stopping an SPC takes a console
     reset, so opening the screen takes about a second longer while it is on. YAML
     StopMusicOnGameInfo + menu "Stop music on game info" (browser settings). Default 0. */
  uint8_t  lock_code[5];             /* CFG @ $1DC..$1E0: the parental lock's code (snes/lock.a65):
     4 to 10 pad buttons, a nibble each, the first in the top nibble of byte 0, each 1..12 (B Y
     Select Start Up Down Left Right A X L R), a 0 nibble ends it.  All zero = no lock; fewer
     than 4 or a nibble above 12 is no lock either (the menu cannot take it).  Only the menu
     reads it and only the menu sets it (Settings > Parental lock).  YAML LockCode, the buttons
     as letters in order ("BYsSudlrAXLR", the in-game combos' alphabet): a parent who forgot
     the code reads or removes the line.  Default none. */
  uint8_t  font_name[128];          /* CFG @ $1E1: full SD path of the chosen .sfn, a menu font
     on its own that main.c writes over the menu image's font at every menu load (theme_font_file,
     theme.c). Picked with A in the browser like a .thm; "" (default) or a missing/bad file = the
     menu's own font. YAML FontName, cleared by Browser settings > Restore default font. */
  uint8_t  theme_use_font;          /* CFG @ $261: the chosen .thm's own font (slot 13) goes on the menu.
     The answer to the box the menu shows when a theme is picked; picking a .sfn or Restore default
     font turns it off, so the last choice is the one that counts. Default 1. YAML ThemeUseFont. */
  uint8_t  theme_use_sound;         /* CFG @ $262: the chosen .thm's own sound effects (slots 15-18) win
     over the menu's. Same box, which sets theme_use_music along with it; picking a .spc leaves it
     alone (the theme's effects stay). Default 1. YAML ThemeUseSound. */
  uint8_t  theme_use_music;         /* CFG @ $263: the chosen .thm's own music (slot 14) wins over the
     menu's. Same box as theme_use_sound; picking a .spc turns only this one off, so the last
     choice of music is the one that counts. Default 1. YAML ThemeUseMusic. */
  uint8_t  ra_enable;               /* CFG @ $264: RetroAchievements for the network board on the USB
     port: off = no per-frame capture at all, and the game says so to the host (NB_GF_RA_OFF).
     Default 0. YAML RetroAchievements; per game through the game options (gameopt.c). With a menu
     that advertises MENU_CAP_FEAT_RA this byte, not the host, decides (ra_snap_reset, cheat.c). */
  uint8_t  ra_hardcore;             /* CFG @ $265: with ra_enable, hardcore instead of softcore (no
     cheats, savestates, in-game menu or hook gestures), only with the host's account connected and
     no patch applied. Default 0. YAML RetroAchievementsHardcore; per game too. */
  uint8_t  link_clock;              /* CFG @ $266: the sd2snes+ Link sets the cart's clock from the
     network's time (when the menu comes up after the Link found the cart, and every few hours in
     the menu). Off = the firmware says so in NETBLK's caps (NB_CAP_CLOCK_MANUAL, netblk.c) and the
     Link leaves the clock alone. Default 1. YAML LinkClock; Settings > Link (a Link that knows it). */
  uint8_t  ra_sound;                /* CFG @ $267: a short sound through the MSU-1 DAC when the host sees a
     RetroAchievements unlock (netblk.h RA_SFX, netblk_ra_sfx_poll): global, no per-game value.  0 = none,
     1..4 = which one: /sd2snes/sfx_achievement.pcm for 1, sfx_achievement<n>.pcm for the others (netblk.c).
     Default 1.  YAML RetroAchievementsSound (a number; the true / false of an older file read as 1 / 0). */
  uint8_t  bsx_auto_translate;      /* CFG @ $268: the BS-X BIOS in the menu's language: at every BS-X
     load the patch /sd2snes/bsx/<code>.bps (en pt es de fr it ru nl zh; Japanese is the BIOS's own
     language) goes over the BIOS just staged, when the card has it and the BIOS is the image the
     patch was made from (bps_apply_staged, patch.c; load_bsx_translate, memory.c).  Default 1.
     YAML BsxAutoTranslate, no menu entry. */
  uint8_t  launch_iris;             /* CFG @ $269: the iris that closes over the menu when a game starts
     (snes/iris.a65, from the menu's game handshake): 0 = the game starts without it.  Only the menu
     reads it.  Default 1.  YAML LaunchIris, no menu entry. */
  uint8_t  cc_time_seconds;         /* CFG @ $26A: seconds added to the Competition Cart round of
     cc_time_limit, 0..59 (anything else loads as 0), for a round that is not whole minutes (a
     reproduction cart's round runs about 6:20, for one).  smc_id ships a round of
     M min S s to the dsp core as M+1 minutes in dsp_feat[12:8] and 60-S in dsp_feat[14:13],[7:4]
     (where the core's seconds counter starts); 0 sends exactly what whole minutes always sent.
     Menu entry "Competition Cart timer (sec)" under Chip options, right below the minutes;
     per game too.  YAML CompCartTimeSeconds.  Default 0. */
  uint8_t  console_turbo;
  uint8_t  enable_ss_thumbs;
  uint8_t  power_on_last_game;
  uint8_t  hwtest_next_boot;
} cfg_t;

int cfg_save(void);
int cfg_load(void);
void cfg_defaults(cfg_t *c);
/* cfg_load's fallback when it cannot run (card overlay missing): defaults, and cfg_save writes
   nothing for the rest of the session */
void cfg_load_failed(void);
extern uint8_t cfg_load_err;     /* why the last cfg_load could not run (OVL_ERR_*), 0 = it ran */       /* every field to its default (cfg_load starts from these) */

int cfg_validity_check_listed_games(const uint8_t *listfilename);
int cfg_add_listed_game(const uint8_t *listfilename, uint8_t *fn, bool evict_oldest);
/* "<rom>[\t<patch_basename>[\t<pack>]]": either tag may be NULL/empty (a pack with no patch
   is "<rom>\t\t<pack>").  <pack> is the MSU-1 pack's "<folder>/<msu stem>", relative to the
   ROM's directory (msupack.c). */
int cfg_add_listed_game_patched(const uint8_t *listfilename, uint8_t *fn, const char *patch_basename,
                                const char *pack, bool evict_oldest);
int cfg_remove_listed_game(const uint8_t *listfilename, uint8_t index_to_remove);
/* Map an on-screen list index back to the favorites.cfg file index.  Favorites are
   sorted at display time only (the file keeps insertion order, so the toggle is
   reversible); cfg_dump_listed_games_for_snes records the permutation so by-index
   ops resolve the entry the user sees.  Identity for recents / when sort is off. */
uint8_t listed_game_resolve_index(const uint8_t *listfile, uint8_t menu_idx);
int cfg_get_listed_game(const uint8_t *listfilename, uint8_t *fn, uint8_t index);
int cfg_get_listed_game_raw(const uint8_t *listfilename, uint8_t *fn, uint8_t index);
int cfg_parse_patch_entry(char *entry, char *patchpath, int size);
/* The "<folder>/<msu stem>" MSU-1 pack tag of a raw list entry (its third field), or NULL.
   Ask BEFORE cfg_parse_patch_entry cuts the entry; the pointer stays good after the cut,
   which only ends the ROM part. */
const char *cfg_entry_pack(const char *entry);
uint8_t cfg_dump_listed_games_for_snes(const uint8_t *listfilename, uint32_t address, uint8_t write_lastdir);

uint8_t cfg_is_autoboot_enabled(void);
int cfg_get_autoboot_rom(uint8_t *fn);
int cfg_set_autoboot_rom(const uint8_t *fn);
int cfg_clr_autoboot_rom(void);

void cfg_load_to_menu(void);
void cfg_get_from_menu(void);

void cfg_set_vidmode_menu(cfg_vidmode_t vidmode);
cfg_vidmode_t cfg_get_vidmode_menu(void);

void cfg_set_vidmode_game(cfg_vidmode_t vidmode);
cfg_vidmode_t cfg_get_vidmode_game(void);

void cfg_set_num_recent_games(uint8_t);
uint8_t cfg_get_num_recent_games(void);

void cfg_set_pair_mode_allowed(uint8_t);
uint8_t cfg_is_pair_mode_allowed(void);

void cfg_set_r213f_override(uint8_t);
uint8_t cfg_is_r213f_override_enabled(void);

void cfg_set_onechip_transient_fixes(uint8_t);
uint8_t cfg_is_onechip_transient_fixes(void);

void cfg_set_brightness_limit(uint8_t);
uint8_t cfg_get_brightness_limit(void);

void cfg_set_reset_to_menu(uint8_t);
uint8_t cfg_is_reset_to_menu(void);

void cfg_buttons_bits2string(uint16_t bits, char *out);
uint16_t cfg_buttons_string2bits(char *str);

uint8_t cfg_is_msu1_autosave_enabled(void);

int cfg_get_stringvalue(const char *key, char *target, size_t count);

/* The byte option at cfg_t offset `off` (true/false or a number in config.yml): its key
   (NULL = there is none; *isbool tells which kind), and a scalar stored as cfg_load would. */
const char *cfg_key_at(uint16_t off, uint8_t *isbool);
uint8_t cfg_scalar_at(uint16_t off, long v);

#endif
