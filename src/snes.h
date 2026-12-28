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

   snes.h: SNES hardware control and monitoring
*/

#ifndef SNES_H
#define SNES_H

#define SNES_CMD_LOADROM             (0x01)
#define SNES_CMD_SETRTC              (0x02)
#define SNES_CMD_SYSINFO             (0x03)
#define SNES_CMD_LOADLAST            (0x04)
#define SNES_CMD_LOADSPC             (0x05)
#define SNES_CMD_LOADFAVORITE        (0x06)
#define SNES_CMD_SET_ALLOW_PAIR      (0x07)
#define SNES_CMD_SET_VIDMODE_GAME    (0x08)
#define SNES_CMD_SET_VIDMODE_MENU    (0x09)
#define SNES_CMD_READDIR             (0x0a)
#define SNES_CMD_FPGA_RECONF         (0x0b)
#define SNES_CMD_LOAD_CHT            (0x0c)
#define SNES_CMD_SAVE_CHT            (0x0d)
#define SNES_CMD_SAVE_CFG            (0x0e)
#define SNES_CMD_MSU_PROBE           (0x10) /* info screen Up/Down stepping onto a folder: MCU_PARAM carries cwd+direntry like LOADROM; answers MCU_PARAM+7 = 'M' when the folder may open as its MSU-1 game (dir_may_open_as_msu), so only such a folder costs a READDIR. The menu zeroes +7 first, so a firmware without the handler answers "no". Non-booting. Lockstep with CMD_MSU_PROBE in snes/memmap.i65 */
#define SNES_CMD_MSU_PROBE_PAGE      (0x11) /* browser, before drawing a page: MCU_PARAM+0..2 = the page's first entry in the directory table (SNES address = PSRAM address), +3 = row count. The firmware settles the MSU-1 icon mark of the unprobed subfolders among them (msu_probe_page). Lockstep with CMD_MSU_PROBE_PAGE in snes/memmap.i65 */
#define SNES_CMD_LED_BRIGHTNESS      (0x12)
#define SNES_CMD_ADD_FAVORITE_ROM    (0x13)
#define SNES_CMD_ADD_FAVORITE_RECENT (0x14)
#define SNES_CMD_REMOVE_FAVORITE_ROM (0x15)
#define SNES_CMD_REMOVE_RECENT_ROM   (0x16)
#define SNES_CMD_SET_AUTOBOOT_ROM    (0x17) /* set autoboot from file browser selection */
#define SNES_CMD_SET_AUTOBOOT_FAV    (0x18) /* set autoboot from favorites list (index in MCU_PARAM) */
#define SNES_CMD_SET_AUTOBOOT_RECENT (0x19) /* set autoboot from recent games list (index in MCU_PARAM) */
#define SNES_CMD_CLR_AUTOBOOT_ROM    (0x1a) /* clear autoboot ROM setting */
#define SNES_CMD_LOAD_AUTOBOOT       (0x1b) /* boot into the stored autoboot ROM */
#define SNES_CMD_LOAD_COVER          (0x1c) /* stage sibling .cov for the highlighted ROM */
#define SNES_CMD_QUERY_IPS_PATCHES   (0x1d) /* find IPS patches for selected ROM */
#define SNES_CMD_LOAD_MENU_SPC       (0x1e) /* stage /sd2snes/menu.spc for background menu music */
#define SNES_CMD_LOAD_COVER_RECENT   (0x1f) /* stage downscaled .cov for recent game (index in MCU_PARAM) */
#define SNES_CMD_LOAD_COVER_FAVORITE (0x20) /* stage downscaled .cov for favorite game (index in MCU_PARAM) */
#define SNES_CMD_DELETE_FILE         (0x21) /* delete selected file */
#define SNES_CMD_DELETE_SRM          (0x22) /* delete SRM save file for selected ROM */
#define SNES_CMD_TOGGLE_CHT          (0x23) /* MCU_PARAM low byte: cheat index. XORs flag bit in PSRAM record. */
#define SNES_CMD_LOAD_CHT_FAV        (0x24) /* MCU_PARAM low byte: favorite index. Resolve path via cfg_get_listed_game(FAVORITES_FILE, ...) then cheat_yaml_load. */
#define SNES_CMD_SAVE_CHT_FAV        (0x25) /* MCU_PARAM low byte: favorite index. Resolve path via cfg_get_listed_game(FAVORITES_FILE, ...) then cheat_yaml_save. */
#define SNES_CMD_DELETE_FILE_FAV     (0x26) /* MCU_PARAM low byte: favorite index. Resolve path via FAVORITES_FILE, delete the ROM, then drop the list entry. */
#define SNES_CMD_DELETE_SRM_FAV      (0x27) /* MCU_PARAM low byte: favorite index. Resolve path via FAVORITES_FILE, delete only the .srm (ROM stays in favorites). */
#define SNES_CMD_DELETE_FILE_RECENT  (0x28) /* MCU_PARAM low byte: recent index. Resolve path via LAST_FILE, delete the ROM, then drop the list entry. */
#define SNES_CMD_DELETE_SRM_RECENT   (0x29) /* MCU_PARAM low byte: recent index. Resolve path via LAST_FILE, delete only the .srm (ROM stays in recents). */
#define SNES_CMD_LOAD_CHT_RECENT     (0x2a) /* MCU_PARAM low byte: recent index. Resolve path via LAST_FILE then cheat_yaml_load. */
#define SNES_CMD_SAVE_CHT_RECENT     (0x2b) /* MCU_PARAM low byte: recent index. Resolve path via LAST_FILE then cheat_yaml_save. */
#define SNES_CMD_SET_THEME           (0x2c) /* selected .thm (any visible folder): get_selected_name -> store full path in CFG.skin_name, then reload menu */
#define SNES_CMD_CLR_THEME           (0x2d) /* clear the menu theme back to the baked default, then reload menu */
#define SNES_CMD_SET_MENU_SPC        (0x2e) /* selected .spc (any visible folder): get_selected_name -> store full path in CFG.bgm_name, enable music, then reload menu (in-place restart black-screened; see main.c) */
#define SNES_CMD_CLR_MENU_SPC        (0x2f) /* clear CFG.bgm_name -> revert menu BGM to the /sd2snes/menu.spc fallback */
/* WiFi-in-menu commands: the menu has written a request into WIFI_BLK (layout WQ_* in
   netblk.h); the firmware only numbers it for the host on the USB port (netblk_wifi_req)
   and ACKs. The opcode the menu sends is a hint, the request's op byte is what counts. */
#define SNES_CMD_WIFI_SCAN           (0x30) /* request: scan for networks */
#define SNES_CMD_WIFI_GET            (0x31) /* request: status (also the generic "a request is queued") */
#define SNES_CMD_WIFI_CONNECT        (0x32) /* request: connect to the ssid/password in the payload */
#define SNES_CMD_WIFI_FORGET         (0x33) /* request: forget the saved network */
/* game-info commands live at 0x34-0x37 (WiFi owns 0x30-0x33) */
#define SNES_CMD_GAME_INFO           (0x34) /* parse /sd2snes/info/<rom>.yml + stage cover/screenshot for the pre-boot info screen (non-booting; like LOAD_COVER) */
#define SNES_CMD_GAME_INFO_RECENT    (0x35) /* like GAME_INFO but for the recent game at the index in MCU_PARAM (resolved via LAST_FILE) */
#define SNES_CMD_GAME_INFO_FAVORITE  (0x36) /* like GAME_INFO but for the favorite game at the index in MCU_PARAM (resolved via FAVORITES_FILE) */
#define SNES_CMD_FMV_NEXT            (0x37) /* pre-boot info screen FMV pump: stream the next <rom>.fmv frame into the band tile bank ($CA0000) for the menu to re-DMA (gameinfo_fmv_next). Non-booting. */
#define SNES_CMD_GI_DESC_FULL        (0x38) /* info-screen "full description" (Y): re-scan the .yml with a streaming reader and stage the COMPLETE (untruncated) description into SRAM_GAMEINFO_DESCEXT_ADDR ($FF7600). Non-booting (gameinfo_desc_full). */
#define SNES_CMD_RESTORE_CLASSIC     (0x39) /* apply the classic (pre-2.16) look from the fixed path THEME_CLASSIC (/sd2snes/classic.thm), then reload menu. NACKs without touching CFG.skin_name when the file is missing (see main.c) */
#define SNES_CMD_EXPORT_PATCHED_ROM  (0x3a) /* patch selector context menu: load the ROM, apply the patch at MCU_PARAM+7 (1..IPS_MAX_PATCHES) and write a .sfc next to it named after the PATCH FILE ("Foo (USA) - [BR].ips" -> "Foo (USA) - [BR].sfc"), then reload the menu. Refused up front (PATCH_EXPORT_EXISTS) when that .sfc already exists. Takes tens of seconds; the SNES stays in reset throughout. */
#define SNES_CMD_PATCH_META_SAVE     (0x3b) /* patch selector: rewrite /sd2snes/patches/<BB>/<stem>.yml from the flags bytes the menu edited (IPS_FLAGS_BASE) plus the last live scan, pruning entries whose patch is gone. MCU_PARAM holds cwd+direntry like LOADROM. Non-booting. Was 0x39 while this branch was developed in parallel with RESTORE_CLASSIC, which took that opcode first. */
#define SNES_CMD_EXPORT_CHECK        (0x3c) /* pre-flight for EXPORT_PATCHED_ROM: same MCU_PARAM contract (+7 = patch index), but only answers "would the .sfc collide?" -- writes PATCH_EXPORT_NONE (free) or PATCH_EXPORT_EXISTS (taken; the existing path is staged in SRAM_EXPORT_PATH_ADDR) to SRAM_EXPORT_RESULT_ADDR, then ACKs $55. The answer rides the persistent byte, NOT an $aa on SNES_CMD -- the menu loop re-arms $55 right after, the same race SRAM_LOAD_NACK_ADDR exists for. Non-booting: lets the menu refuse IN PLACE (modal over the live patch dialog) instead of tearing the screen down and cold-booting just to say no. */
#define SNES_CMD_MEMTEST             (0x3d) /* "Memory test" (menu): walk the data/address lines of the PSRAM and of the 4 Mbit SRAM and publish the findings in SRAM_MEMTEST_ADDR (src/memtest.h). Always the full test (~60s): the line walk, then a write/verify sweep of every cell in both arrays, skipped when the walk already failed. MCU_PARAM+7 is ignored (menus still write $5a there, the byte that selected the full test on firmware that offered a walk-only mode). Reconfigures the FPGA to fpga_test and holds the SNES in reset throughout, so the reloaded menu is what reports the result -- same shape as EXPORT_PATCHED_ROM. Refuses IN PLACE (writes MEMTEST_STATE_NOCORE, ACKs $55, SNES left running) when /sd2snes/fpga_test.<ext> is not on the card, so a missing core costs no blind reload. */
#define SNES_CMD_PLAY_PCM            (0x3e) /* menu PCM player: play the selected .pcm (an MSU-1 audio track) on the cartridge DAC. MCU_PARAM carries cwd+direntry exactly like LOADROM; the handler is get_selected_name + pcmplay_start. Non-booting and non-reloading -- the menu stays up and the player screen reads progress from PCMPLAY_BLK, which the MCU republishes once per menu-loop pass with no command of its own. Lockstep with CMD_PLAY_PCM in snes/memmap.i65. */
#define SNES_CMD_PCM_CTL             (0x3f) /* menu PCM player transport: MCU_PARAM low byte = PCMPLAY_CTL_* (0 stop, 1 pause, 2 resume). Pause only freezes the DAC read pointer, keeping the file open and the position (see pcmplay_pause). Non-booting. Lockstep with CMD_PCM_CTL in snes/memmap.i65. */

#define SNES_CMD_SAVESTATE           (0x40)
#define SNES_CMD_LOADSTATE           (0x41)
#define SNES_CMD_CHEAT_REPROGRAM     (0x42) /* in-game cheat overlay: reconcile BSRAM flag mirror ($FF0500) into the canonical PSRAM records and re-deploy all cheats live (no reboot) */
#define SNES_CMD_TRAINER_CHEAT       (0x43) /* in-game TRAINER tab: serve the pending request in the trainer meta block ($FA4038, TR_REQ). The payload does NOT ride in MCU_PARAM (12 bytes, the request needs 9): the tab owns the block and $FA is writable in-game through the IS_PATCH identity window, so it fills TR_REQ/TR_REQ_OFF/TR_REQ_VAL and this command carries nothing. APPLY = the tab changed its pin table ($FA4100): redeploy, and cheat_program() emits the frozen pins as WRAM patches at $2AD8 ahead of the .yml cheats (so a freeze obeys the master switch and survives CMD_CHEAT_REPROGRAM, without ever becoming a cheat record). SAVE = add the address to the cheat list through the cheat editor's ADD and rewrite the .yml (result in CHEAT_EDIT +1). ACK = snes_set_mcu_cmd(0). Lockstep with CMD_TRAINER_CHEAT in snes/memmap.i65 */
#define SNES_CMD_SET_SRM_SLOT        (0x44) /* in-game SAVES tab: persist the selected battery-SRAM slot (MCU_PARAM low byte = 0..3) to SaveGameSlot of the game's per-game file (gameopt.h); refreshes SAVEINFO+42/SRM_SLOT_STATUS $FF0717. NEVER changes the live session slot (applies on the next game load). ACK = snes_set_mcu_cmd(0). Bounded (one f_write + 4 f_stat); lockstep with CMD_SET_SRM_SLOT in snes/memmap.i65 */
#define SNES_CMD_MANUAL_S1PAGE       (0x46) /* in-game guides viewer, SCROLLABLE 1x: stage one whole scale-1 page (256px wide, 4bpp) into PSRAM $C30000/$C4B000/$C4C000 so the 1x view pans continuously over the page instead of jumping band to band. MCU_PARAM[0] = compacted guide, [1..2] = page u16 LE. Its PSRAM region is separate from the 2x page, so both stay resident and toggling is instant. Lockstep with CMD_MANUAL_S1PAGE in snes/memmap.i65 */
#define SNES_CMD_MANUAL_ZPAGE        (0x45) /* in-game guides viewer, scrollable 2x zoom: stage ONE whole 2x page (tiles split BG1/BG2 halves, prebuilt tilemap words, 128-colour palette) into PSRAM $C5/$C6. MCU_PARAM[0] = compacted guide (0..7), [1] = zoom page (== 1x block index), [2..3] rsvd; ACK = the standard snes_set_mcu_cmd(0) clear. Once staged, panning is pure PSRAM->VRAM DMA with NO further MCU traffic. Bounded (sequential sector-aligned reads + retry); lockstep with CMD_MANUAL_ZPAGE in snes/memmap.i65 */
#define SNES_CMD_LOAD_ONBOARDING     (0x49) /* first-boot gate (snes/onboarding/onboarding_gate.a65): cold-boot ONBOARDING_FILENAME (the tour ROM) in place of the menu -- the same reload path a theme change takes (onboarding_pending + menu_reload). NACK $aa, menu stays live, when the file is missing. Lockstep with snes/memmap.i65 */
#define SNES_CMD_ONBOARDING_DONE     (0x4a) /* sent by the TOUR ROM when it ends: cfg_get_from_menu (the tour writes its choices straight into the CFG block), onboarding_done = 1, cfg_save, reload the menu. Lockstep with snes/memmap.i65 + snes/onboarding/onb_memmap.i65 */
#define SNES_CMD_LOAD_LANG           (0x4c) /* a CJK menu language (snes/cjk.a65): MCU_PARAM = its 2-letter code; stage /sd2snes/lang/<code>.bin at SRAM_LANG_STAGE_ADDR, magic written only for a whole file (zeroed first, so a missing file or an old firmware that ACKs it as unknown reads as no file). The menu copies it into WRAM $7F. Lockstep with CMD_LOAD_LANG in snes/memmap.i65 */
#define SNES_CMD_MOD_OPEN            (0x4d) /* open a card module (module.h) on the selected file: MCU_PARAM carries cwd+direntry like CMD_PLAY_PCM, MCU_PARAM+7 = the MODULE_ID_*. The module publishes its own status block; SRAM_MODULE_STATUS says whether it loaded. Lockstep with CMD_MOD_OPEN in snes/memmap.i65. */
#define SNES_CMD_GAMEOPT             (0x51) /* per-game options (gameopt.h): MCU_PARAM+9 = GAMEOPT_OP_*, +10 = option, +11 = value. From the menu, +8 = where the game is (0 browser, 1 recents, 2 favorites; +0..7 as for that family's other commands); in game, the running game (the value takes effect at once). Answers in GAMEOPT_BLK. Lockstep with CMD_GAMEOPT in snes/memmap.i65. */
#define SNES_CMD_THEME_INFO          (0x53) /* before the box shown for a .thm: theme_info(selected entry) */
#define SNES_CMD_RADIO               (0x54) /* internet radio (radio.h): MCU_PARAM+0 = RADIO_OP_START / RADIO_OP_STOP.  The menu has put WIFI_OP_RADIO_START / _STOP in WIFI_BLK first; the firmware arms (or releases) the DAC and then numbers that request for the host (netblk_wifi_req). Non-booting. Old firmware ACKs it as unknown: the menu sees no RADIO_BLK magic. Lockstep with CMD_RADIO in snes/memmap.i65 */
#define SNES_CMD_CLR_FONT            (0x52) /* back to the menu's own font: clear CFG.font_name (the .sfn), then reload menu */
#define SNES_CMD_INTRO_MSU           (0x57) /* the menu's power-on intro (snes/introclip.a65): stream /sd2snes/intro.msu (msu1conv video) through the MSU-1 data port and intro.pcm as its audio track, until SNES_CMD_INTRO_END (msu1_intro, msu1.c). The echo comes first, then the MCU stays in that loop; MCU_CMD_RDY after the end. Lockstep with snes/memmap.i65 */
#define SNES_CMD_INTRO_END           (0x58)
#define SNES_CMD_LINK_GAME           (0x59) /* the game an online room is for (netblk.h, "Rooms"): MCU_PARAM+8 = where the game is (0 browser, 1 recents, 2 favorites; +0..7 as for that family's other commands). The firmware writes the file's path, its class and LR_G_RES in LROOM and starts the game info screen's CRC32 job on it (GI_CRC). Non-booting. An older firmware ACKs it as unknown: the menu finds LR_G_RES as it left it. Lockstep with CMD_LINK_GAME in snes/memmap.i65 */
#define SNES_CMD_LINK_FP             (0x5a) /* the fingerprint of the game a context menu opens on (netblk.h, "Rooms": SNES_CMD_LINK_FP and LPFP): MCU_PARAM+8 = where the game is (0 browser, 1 recents, 2 favorites; +0..7 as for that family's other commands), +9 = the header classes to read (bit n-1 = LF_HDR n). The firmware writes LR_FP_* in LROOM, LR_FP_RES last: one f_open and a few bytes read, no CRC32 job. Non-booting. An older firmware ACKs it as unknown: the menu finds LR_FP_RES as it left it. Lockstep with CMD_LINK_FP in snes/memmap.i65 */
#define SNES_CMD_BGAUDIO             (0x5b) /* background audio of the menu (bgaudio.h): MCU_PARAM+8 = BGA_OP_*.  BGA_OP_SPC: the .spc the SPC player plays goes on behind the menu (+0..7 as for SNES_CMD_LOADSPC, +9..10 = the seconds it has played); BGA_OP_RADIO: the radio session goes on behind the menu.  Non-booting; the menu waits for the $55.  Old firmware ACKs it as unknown (the SPC plays on as the menu's music would, without moving on).  Lockstep with CMD_BGAUDIO in snes/memmap.i65 */
#define SNES_CMD_HWTEST_CHECK        (0x5c) /* the hardware test submenu's SNES test (snes/hwtest.a65): is HWTEST_ROM on the card?  The answer goes where a refused load leaves its popup (SRAM_CMD_ADDR = MCU_ERR_CODE): MENU_ERR_OK, or MENU_ERR_SUPPLFILE and the path (MCU_ERR_MSG).  Non-booting.  The menu parks $FF there first: an older firmware ACKs the command as unknown and leaves it, and the menu never sends HWTEST_BOOT then.  Lockstep with CMD_HWTEST_CHECK in snes/memmap.i65 */
#define SNES_CMD_THEME_PV            (0x5e)
#define SNES_CMD_HWTEST_BOOT         (0x5d) /* ...and its launch, through game_handshake like LOADROM: HWTEST_ROM loaded as a game of its own, not one of the user's (no Recents, no patch), and with what would change what it measures off for the session (LOAD_BARE_CFG, memory.h).  Lockstep with CMD_HWTEST_BOOT in snes/memmap.i65 */
#define SNES_CMD_HWTEST_POWERON      (0x5f)
#define SNES_CMD_SNESAMP             (0x60) /* play the music of a folder with SNESAMP (snesamp.h), through game_handshake like LOADROM: MCU_PARAM as for LOADROM, or +4..7 = 0 for a folder without a file to start with (MENU_ERR_NOMUSIC if it has none).  Mk.III and Pro only.  Lockstep with CMD_SNESAMP in snes/memmap.i65 */
#define HWTEST_ROM                   "/sd2snes/voultar-analyzer.sfc"
#define BGA_OP_SPC                   1
#define BGA_OP_RADIO                 2
#define SNES_CMD_FM                  (0x50) /* the browser's file manager: MCU_PARAM+8 = FM_OP_* (fileman.h); +0..7 the cwd pointer / selected entry as for a launch. Ops that run in the card module fileops.bin answer in FM_STAT, the rest in FM_CLIPINFO. */
#define SNES_CMD_SAVES               (0x4f) /* the saves screen: MCU_PARAM+8 = where the game is (0 browser, 1 recents, 2 favorites; +0..7 as for the other commands of that family), +9 = SAVES_OP_*, +10 = kind << 4 | slot, +11 = the destination slot of a copy. Answers in SAVES_BLK (memory.h). */
#define SNES_CMD_MOD_CTL             (0x4e) /* the open module's own control: MCU_PARAM+0..1 handed to it as is (the NSF player: NSFPLAY_CTL_*, MCU_PARAM+1 = the 1-based song). Lockstep with CMD_MOD_CTL in snes/memmap.i65. */
#define SNES_CMD_ONB_WELCOME         (0x4b) /* the tour's welcome clip (snes/onboarding/onb_welcome.a65), MCU_PARAM low byte = the op: 1 STAGE welcome.fmv into PSRAM (SD DMA: the SNES waits in WRAM, like a load), 2 PLAY welcome.pcm (streamed from the card like the info screen's FMV soundtrack, the DAC claimed), 0 STOP it and release the DAC. Old firmware ACKs it as unknown: nothing staged, the tour sees no clip. Lockstep with snes/onboarding/onb_memmap.i65 */
#define SNES_CMD_CHEAT_EDIT          (0x48) /* cheat EDITOR (menu cheat list AND in-game CHEATS tab): serve the request the SNES left in the CHEAT_EDIT block ($FF0800, SRAM_CHEAT_EDIT_ADDR) -- FETCH one record into the block, or ADD (insert at index 0 = the top of the .yml), REPLACE or DELETE a record -- then rewrite the game's cheat .yml on the SD. Served in BOTH dispatchers (menucmd_dispatch and game_cmd_serve, the two-game-loop rule). No MCU_PARAM payload: the block IS the payload (a name + up to 40 code strings). Reply = the block's result byte, written BEFORE the ACK; the SNES pre-zeroes it, so a 0 after the ACK means an old firmware that ACKed a command it does not know. ACK = snes_set_mcu_cmd(0). Bounded (<= 511 slot moves of 1 KB + one .yml rewrite); lockstep with CMD_CHEAT_EDIT in snes/memmap.i65 */
#define SNES_CMD_CHEAT_NAMES_WINDOW  (0x47) /* in-game cheat overlay: stage a sliding 64-name window into SRAM_CHEAT_NAMES_ADDR so ALL cheats (up to CHEAT_RECORD_MAX) can be listed without growing the game-load staging. MCU_PARAM low 16 = absolute base index; the MCU reads the descriptions from the canonical PSRAM records ($D00000+512*i+1 -- the same frozen-SNES $D0 read cheat_reprogram_from_mirror already does) and publishes the new base to SRAM_CHEAT_WIN_BASE_ADDR. ACK = snes_set_mcu_cmd(0). Bounded (64 fixed reads, no SD); lockstep with CMD_CHEAT_NAMES_WINDOW in snes/memmap.i65 */

#define SNES_CMD_RESET               (0x80)
#define SNES_CMD_RESET_TO_MENU       (0x81)
#define SNES_CMD_ENABLE_CHEATS       (0x82)
#define SNES_CMD_DISABLE_CHEATS      (0x83)
#define SNES_CMD_KILL_NMIHOOK        (0x84)
#define SNES_CMD_TEMP_KILL_NMIHOOK   (0x85)
#define SNES_CMD_RESET_LOOP_FAIL     (0x88)
#define SNES_CMD_RESET_LOOP_PASS     (0x89)
#define SNES_CMD_COMBO_TRANSITION    (0x90)

#define SNES_CMD_GAMELOOP            (0xff)

#define MCU_CMD_RDY                  (0x55)
#define MCU_CMD_ERR                  (0xaa)

#define MENU_ERR_OK        (0x0)
#define MENU_ERR_FS        (0x1)
#define MENU_ERR_SUPPLFILE (0x2)
#define MENU_ERR_NOIMPL    (0x3)
#define MENU_ERR_CARDWP    (0x4)
#define MENU_ERR_NOHW      (0x5) /* file type needs hardware this unit lacks (mk3-only cores on mk2) */
#define MENU_ERR_EXPCANCEL (0x6) /* the user backed out of the experimental-core warning (no popup) */
#define MENU_ERR_OVL       (0x7) /* a card overlay (ovl1/ovl2.*) is present but refused: corrupt or from another firmware build */
#define MENU_ERR_NOMUSIC   (0x8) /* no music in the folder (SNES_CMD_SNESAMP) */

#define SNES_RELEASE_RESET_DELAY_US (2)
#define SNES_RESET_PULSELEN_MS (5)
#define SNES_RESET_LOOP_TIMEOUT (20) // 10ms steps x20 = 200ms

#define SNES_BOOL_TRUE  (0x01)
#define SNES_BOOL_FALSE (0x00)
#define SNES_BOOL_UNDEF (0xff)

#define SNESCMD_MCU_CMD              (0x2a00)
#define SNESCMD_SNES_CMD             (0x2a02)
#define SNESCMD_MCU_PARAM            (0x2a04)
#define SNESCMD_SFX_MAILBOX          (0x2be0) /* menu sound effects: effect+1 (1-4), 0 = consumed; 5-8 = preview RetroAchievements unlock sound 1-4; 9 = an invitation to play (sfx_invite.pcm, the confirm blip without it). Dedicated byte in the unreferenced $2BB4-$2BEF gap. NOT 0x2a08: MCU_PARAM is a 12-byte region (0x2a04-0x2a0f; settime uses +11) - parking the mailbox inside it corrupted cover request params and saved garbled favorites names. */
#define SNESCMD_MENU_HANDOFF         (0x2be1) /* MENU_HANDOFF_MAGIC = this menu load came from the onboarding tour WITHOUT a console reset (the tour waited in WRAM): the S-SMP still runs the music the tour left, and BGM_STATE says what, so the menu's coldboot skips apu_ram_init. Written by main.c on every menu load (0 when it resets), cleared by the menu. Next to SFX_MAILBOX in the unreferenced $2BB4-$2BEF gap. Lockstep with MENU_HANDOFF in snes/memmap.i65 */
#define MENU_HANDOFF_MAGIC           (0xa5)
#define SNESCMD_BOOT_INTRO           (0x2be2) /* BOOT_INTRO_MAGIC = show the "ludufre presents" screen (snes/bootintro.a65) on this menu boot: the first menu load since power-on, with CFG.boot_intro on and no autoboot. Written by main.c on every menu load (0 otherwise) BEFORE the console leaves reset, cleared by the menu as it reads it -- so the reset button in the menu does not replay it. Next to MENU_HANDOFF in the unreferenced $2BB4-$2BEF gap. Lockstep with BOOT_INTRO in snes/memmap.i65 */
#define BOOT_INTRO_MAGIC             (0xb7)
#define SNESCMD_BOOT_CLIP            (0x2be3) /* BOOT_CLIP_MAGIC = /sd2snes/intro.msu is on the card: the menu streams it (SNES_CMD_INTRO_MSU) right after the power-on screen, or alone when that screen is off (snes/introclip.a65). Same rule as BOOT_INTRO: written by main.c on every menu load (0 otherwise) before the console leaves reset, only on the first one since power-on and without autoboot; the menu clears it as it reads it. Lockstep with BOOT_CLIP in snes/memmap.i65 */
#define BOOT_CLIP_MAGIC              (0xc1)
#define SNESCMD_HWTEST_PAD           (0x2be5)
#define HWTEST_PAD_MAGIC             (0xd3)
#define SNESCMD_INGAME_HOOK          (0x2a10)
#define SNESCMD_RESET_HOOK           (0x2a7d)
#define SNESCMD_WRAM_CHEATS          (0x2ad8)
#define SNESCMD_NMI_RESET            (0x2ba0)
#define SNESCMD_NMI_RESET_TO_MENU    (0x2ba2)
#define SNESCMD_NMI_ENABLE_CHEATS    (0x2ba4)
#define SNESCMD_NMI_DISABLE_CHEATS   (0x2ba6)
#define SNESCMD_NMI_KILL_NMIHOOK     (0x2ba8)
#define SNESCMD_NMI_TMP_KILL_NMIHOOK (0x2baa)
#define SNESCMD_BGM_STATE            (0x2af7) /* the menu's music state (BGM_STATE in snes/memmap.i65: 1 = an SPC runs on the S-SMP); the firmware only reads it (bgaudio.c: when a background track starts and stops) */
#define SNESCMD_APU_RETRY            (0x2be4) /* the menu's own byte, reserved here: APU_RETRY_MAGIC = its coldboot already reset the console once because the S-SMP did not answer at the IPL (snes/apugate.a65 apu_cold_check). The firmware never writes it. Lockstep with APU_RETRY in snes/memmap.i65 */
#define SNESCMD_COMBO_VERSION        (0x2bb0)
#define SNESCMD_MAP                  (0x2bb2)
#define SNESCMD_MAP_RD_UNLOCK        (0x02)   /* $2BB2 bit 1: the BRAM window reads for the game (cores with the Link Play map, netblk.h THE MAP) */
/* The identification block: 8 bytes at $00-$3F/$80-$BF:$2BC0, written by load_rom at every game
   load once the core is configured.  The game sees it only when its header asks: the 7 reserved
   bytes of the extended header ($xxB6-$xxBC, ten bytes below the title) hold IDREG_MARK.  The read
   path is then $2BB2 bit 1 on a core with the Link Play map (IDREG_CAP_RO, hook and cheats intact),
   else FEAT_CMD_UNLOCK (hook and cheats off, the window writable).  A game without the mark sees
   what it always did.  VERSION RULE (as NETBLK): add, never move.  In the unreferenced $2BB4-$2BEF gap. */
#define SNESCMD_NMI_LATE_EXT         (0x2b52) /* the in-game hook's late-NMI check (snes/nmihook.a65 nmi_late_ext), copied by snescmd_prepare_nmihook: just past the longest WRAM cheat chain (SNESCMD_WRAM_CHEATS + 6 * CHEAT_WRAM_MAX + 1 = 0x2b51), below SNESCMD_NMI_RESET. Lockstep with NMI_LATE_EXT in snes/memmap.i65 */
#define SNESCMD_IDREG                (0x2bc0)
#define IDREG_SIZE                   (8)
#define IDREG_MAGIC                  (0x53)   /* +0 'S'; +1 its complement.  Neither is $2B nor $00, the open bus of $2Bxx */
#define IDREG_VERSION                (3)      /* +2.  Version 1 (3.0b33-b35) had its complement at +3, caps at +4 and the board at +5; version 2 had +5..+7 reserved */
#define IDREG_CAP_HOOK               (0x01)   /* +3: the in-game NMI hook is armed for this game (menu, savestates, gestures) */
#define IDREG_CAP_MSU1               (0x02)   /* +3: MSU-1 is on (FEAT_MSU1) */
#define IDREG_CAP_LINK               (0x04)   /* +3: an sd2snes+ Link wrote its host area this boot (netblk.h, HOST AREA) */
#define IDREG_CAP_RO                 (0x08)   /* +3: opened by $2BB2 bit 1 (read-only); 0 = by FEAT_CMD_UNLOCK */
#define IDREG_CAP_SDK                (0x10)   /* +3: the game SDK's mailbox is open (sdk_abi.h); +5 = IDREG_SDK_*, +6 = its bank (v3) */
#define IDREG_BOARD_MK2              (0)      /* +4, low nibble; the high nibble is reserved (0).  +5 IDREG_SDK_*, +6 the mailbox bank or 0 (v3), +7 reserved, 0 */
#define IDREG_BOARD_MK3              (1)
#define IDREG_BOARD_STM32            (2)
#define IDREG_MARK                   "SD2SNES"  /* 7 bytes, no NUL, in snes_header_t.fixed_00 */
#define SNESCMD_NMI_PAD              (0x2bf0) /* word the nmihook stub writes the pad to. The FPGA latches both halves and compares the WORD against the six hard-wired gestures (verilog/<core>/cheat.v), so this is the only channel a gesture can arrive on. Lockstep with NMI_PAD in snes/memmap.i65. */
#define SNESCMD_NMI_ENABLE_BUTTONS   (0x2bfc)
#define SNESCMD_NMI_DISABLE_WRAM     (0x2bfe)
#define SNESCMD_NMI_WRAM_PATCH_COUNT (0x2bff)
#define SNESCMD_EXE                  (0x2c00)

#define ASM_LDA_IMM      (0xa9)
#define ASM_LDA_ABSLONG  (0xaf)
#define ASM_STA_ABSLONG  (0x8f)
#define ASM_ORA_IMM      (0x09)
#define ASM_AND_IMM      (0x29)
#define ASM_EOR_IMM      (0x49)
#define ASM_RTS          (0x60)
#define ASM_RTL          (0x6b)
#define ASM_JSL          (0x22)
#define ASM_JMP_ABS      (0x4c)

#define SNES_BUTTON_LRET (0x3030)
#define SNES_BUTTON_LREX (0x2070)
#define SNES_BUTTON_LRSA (0x10b0)
#define SNES_BUTTON_LRSB (0x9030)
#define SNES_BUTTON_LRSY (0x5030)
#define SNES_BUTTON_LRSX (0x1070)

#define SRAM_REGION_SIZE (0x10000)

#define COMBO_VERSION    (0x1)

#define SNES_NUM_BUTTONS (12)

#define SNES_BOOTPRINT_MAX_LINES (24)

enum snes_button_bits {
  SNES_BUTTON_B       = 0x8000,
  SNES_BUTTON_Y       = 0x4000,
  SNES_BUTTON_SELECT  = 0x2000,
  SNES_BUTTON_START   = 0x1000,
  SNES_BUTTON_UP      = 0x0800,
  SNES_BUTTON_DOWN    = 0x0400,
  SNES_BUTTON_LEFT    = 0x0200,
  SNES_BUTTON_RIGHT   = 0x0100,
  SNES_BUTTON_A       = 0x0080,
  SNES_BUTTON_X       = 0x0040,
  SNES_BUTTON_L       = 0x0020,
  SNES_BUTTON_R       = 0x0010
};

enum snes_reset_state { SNES_RESET_NONE = 0, SNES_RESET_SHORT, SNES_RESET_LONG };

typedef struct __attribute__ ((__packed__)) _mcu_status {
  uint8_t rtc_valid;
  uint8_t num_recent_games;
  uint8_t pairmode;
  uint8_t num_favorite_games;
  uint8_t autoboot_enabled;        /* 1 if an autoboot ROM is configured */
  uint8_t reset_to_menu_active;    /* 1 if this boot is a reset-to-menu (not cold power-on) */
  uint8_t favorites_full;          /* 1 if the last "add favorite" was refused (list at MAX_FAVORITE_GAMES) */
  /* ORDER IS THE WIRE FORMAT: this struct is copied verbatim to ST_MCU_ADDR and the
     menu reads it by fixed offset (snes/memmap.i65).  Append only, and update the
     matching ST_* define in the same commit. */
  uint8_t restore_browser;         /* +7. 1 if this menu boot follows a theme/BGM change: reopen SRAM_BROWSER_DIR_ADDR
                                      and put the cursor on SRAM_BROWSER_FILE_ADDR (see browser_pos_save). One-shot,
                                      cleared in RAM right after status_load_to_menu() publishes it. */
  uint8_t is_mk2;                  /* +8. 1 on Mk.II (LPC1754). Board identity, published on
                                      every boot: m3nu.bin is ONE binary shared across configs,
                                      so anything the mk2 firmware cannot carry has to be gated
                                      at RUNTIME from here. The menu greys the Game Boy
                                      Color rows with it (mfunc_isenabled_gbc).
                                      Lockstep with ST_IS_MK2. */
} mcu_status_t;

typedef struct __attribute__ ((__packed__)) _snes_status {
  uint8_t is_u16;
  uint8_t u16_cfg;
  uint8_t has_satellaview;
  uint8_t is_pal;                  /* +3. $213F bit 4 as the menu read it at its boot: non-zero = a 50 Hz
                                      console.  Only from a menu with MENU_CAP_FEAT_VIDEO (an older one
                                      never writes it).  Lockstep with ST_IS_PAL in snes/memmap.i65. */
} snes_status_t;

extern uint8_t crc_valid;
extern uint8_t resetButtonState;

void prepare_reset(void);
void snes_init(void);
void snes_reset_pulse(void);
void bsx_reset_mapping(void);
void snes_reset_held(void);
void snes_wait_reset_release(void); /* the console's reset line high again (snes.c) */
void snes_reset(int state);
uint8_t get_snes_reset(void);
uint8_t get_snes_reset_state(void);
uint8_t snes_reset_loop(void);
uint8_t snes_main_loop(void);
/* serves the in-game shell / overlay commands shared by BOTH game loops (main.c and
   msu1_loop); returns 0 for commands the caller must handle itself. See snes.c. */
uint8_t game_cmd_serve(uint8_t cmd);
uint8_t menu_main_loop(void);
void get_selected_name(uint8_t* lfn);
void snes_bootprint(int line, void* fmt, ...);
void snes_bootclear(void);
void snes_bootprint_version(void);
void snes_bootprint_center(int line, void *fmt, ...);
void snes_menu_errmsg(int err, void* msg);
uint8_t snes_get_last_game_index(void);
uint8_t snes_get_mcu_cmd(void);
void snes_set_mcu_cmd(uint8_t cmd);
uint8_t snes_get_snes_cmd(void);
void snes_set_snes_cmd(uint8_t cmd);
void echo_mcu_cmd(void);
uint32_t snes_get_mcu_param(void);
void snescmd_writeshort(uint16_t val, uint16_t addr);
void snescmd_writebyte(uint8_t val, uint16_t addr);
uint16_t snescmd_writeblock(void *buf, uint16_t addr, uint16_t size);
uint16_t snescmd_readshort(uint16_t addr);
uint8_t snescmd_readbyte(uint16_t addr);
uint32_t snescmd_readlong(uint16_t addr);
uint16_t snescmd_readblock(void *buf, uint16_t addr, uint16_t size);
uint64_t snescmd_gettime(void);
uint16_t snescmd_readstrn(void *buf, uint16_t addr, uint16_t size);
void snescmd_prepare_nmihook(void);
void snes_get_filepath(uint8_t *buffer, uint16_t length);
void status_load_to_menu(void);
void status_save_from_menu(void);
void recalculate_sram_range(void);
#endif
