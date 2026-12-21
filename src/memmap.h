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

   memmap.h: PSRAM/BSRAM address map, shared with the SNES side
*/

/* THESE ADDRESSES ARE AN INTERFACE.  Every SRAM_, SS_ and MENU_ constant here is
   in LOCKSTEP with a define of the same meaning in snes/memmap.i65: the menu and
   the in-game shells read and write these very addresses, so moving one side alone
   shows up as garbage on screen, or a silently swallowed store, with no build
   error.  The whole map stays in this one file -- the bookkeeping comments in the
   free $FF0701..$FF07FF gap name their neighbours, which only holds while every
   claim on the gap can be read side by side.

   DO NOT include this from patch.c, patch.h, patch_copier.h, patchmeta.h, atari.c,
   atari.h or snes.h: the host test harness compiles those against
   a shim memory.h, which replaces memory.h wholesale.

   Macros only -- no storage.  The includes are link_abi.h: the addresses a host on
   the USB port reads and writes, kept in a file of their own under a license a host
   program of any kind can follow; they are part of this map all the same; and
   netblk.h, for the sizes of the blocks a host shares with the menu (LFRIEND_SIZE). */

#ifndef MEMMAP_H
#define MEMMAP_H

#include "link_abi.h"
#include "netblk.h"

#define MENU_ADDR_BRAM_SRC           (0xFF00)
/* 4-byte capability marker the menu image carries inside its own header area: 'S','2',
   capability version, reserved. Read ONCE per SNES_CMD_SYSINFO entry (sysinfo.c). A menu
   built before the v2 sysinfo block has plain code bytes there, so its absence means "this
   menu still expects 13 pre-formatted text lines" and the firmware writes the legacy
   update-your-menu line instead. Lockstep with MENU_CAP_MARKER in snes/memmap.i65. */
#define MENU_ADDR_SYSINFO_CAPS       (0xFF02)
#define MENU_CAP_MAGIC0              ('S')
#define MENU_CAP_MAGIC1              ('2')
#define MENU_CAP_SYSINFO_VER         (1)  /* lowest marker version that consumes sysinfo_blk_t */
/* The marker's 4th byte ($C0FF05) is a FEATURE BITMASK, read together with the magic.
   Bit 0 means the menu publishes the far address of hx_pad (3 bytes, lo/hi/bank) at
   MENU_ADDR_HXPAD -- what snescmd_prepare_nmihook patches over the stub's
   `sta @NMI_PAD` when EnableIngamePad2 is on. An older menu has RESET's own opcodes
   there, which read back as a plausible bank-$C1 address, so the bit is the only safe
   test. Lockstep with MENU_CAP_FEAT_HXPAD in snes/memmap.i65. */
#define MENU_CAP_FEAT_HXPAD          (0x01)
#define MENU_CAP_FEAT_EXPWARN        (0x02) /* the menu answers SRAM_EXP_ASK_ADDR (the experimental-core warning); an
                                                    older menu never would, so the firmware only asks when this bit is set */
#define MENU_CAP_FEAT_GOPT           (0x04) /* the menu publishes at 0xFF09 what the in-game game options screen reads of it
                                                    (snes/header.a65); the firmware does not read it. Lockstep with memmap.i65 */
#define MENU_CAP_FEAT_RA             (0x08) /* the menu has the RetroAchievements settings: the mode comes from CFG.ra_enable /
                                                    CFG.ra_hardcore, not the host (netblk_menu publishes it as NB_CAP_RA_CFG,
                                                    ra_snap_reset obeys it). Lockstep with memmap.i65 */
#define MENU_CAP_FEAT_FWCHAN         (0x10) /* the menu has the update channel's row (Settings > Link > Firmware updates):
                                                    netblk_menu publishes it as NB_CAP2_FWCHAN. Lockstep with memmap.i65 */
#define MENU_CAP_FEAT_FONTTXT        (0x20) /* the menu prints the host's names (the cloud account's, a room's other player,
                                                    the link cable's) in its font's codes, not ASCII alone: netblk_menu publishes
                                                    it as NB_CAP2_FONTTXT. Lockstep with memmap.i65 */
#define MENU_CAP_FEAT_VIDEO          (0x40) /* the menu writes the console's video standard at every boot ($213F bit 4 into
                                                    ST_IS_PAL, SRAM_SNES_STATUS_ADDR +3, snes_status_t.is_pal): netblk.c publishes
                                                    it as NB_CAP2_PAL. Lockstep with memmap.i65 */
#define MENU_CAP_FEAT_SDKASK         (0x80) /* the menu asks the game SDK's question (EXP_KIND_SDK, snes/sdkask.a65): the
                                                    firmware asks for the user's answer only when it is set (memory.c
                                                    load_sdk_consent). Lockstep with memmap.i65 */
/* The marker's SECOND feature byte, $C0FF14 (right after the game options' pointers at $C0FF09-13): valid only
   when the marker's version byte ($C0FF04) is MENU_CAP_VER_FEAT2 or more -- an older menu has RESET's first
   opcode there.  Version 2 keeps every meaning of version 1 (sysinfo.c takes ">= 1").  The firmware reads it
   at every menu load (netblk.c menu_cap_feat2).  Lockstep with MENU_CAP_FEAT2 in snes/memmap.i65. */
#define MENU_ADDR_FEAT2              (0xFF14)
#define MENU_CAP_VER_FEAT2           (2)
#define MENU_CAP_FEAT2_FRIENDS       (0x01) /* the menu has the friends' screens and follows LFRIEND: netblk_menu publishes it as
                                                    NB_CAP3_FRIENDS. Lockstep with memmap.i65 */
#define MENU_CAP_FEAT2_MATCH         (0x02) /* the menu has the screens of finding players (open rooms, available, the quick
                                                    match): netblk_menu publishes it as NB_CAP3_MATCH. Lockstep with memmap.i65 */
#define MENU_ADDR_HXPAD              (0xFF06)
#define MENU_HXPAD_BANK              (0xC1) /* bank byte the menu stamps at MENU_ADDR_HXPAD+2; a literal on that side too (IPS output cannot carry a segment-type extern). Only read here to sanity-check the pointer. Lockstep with MENU_HXPAD_BANK in snes/memmap.i65. */

#define SRAM_ROM_ADDR                (0x000000L)
#define SRAM_SAVE_ADDR               (0xE00000L)
/* Sufami Turbo Slot B battery SRAM: 512 KB above the Slot A window (SRAM_SAVE_ADDR)
   so the two minicarts can never alias whatever sizes they declare.  address.v
   derives the same base by ORing bit 19 into SAVERAM_ADDR, which has it hardwired
   to 0.  Lockstep with ST_SAVERAM_B in verilog/sd2snes_base/address.v. */
#define SUFAMI_SLOTB_SAVE_ADDR       (0xE80000L)
/* The Link Play window of the GSU core (netblk.h, "Link Play", THE MAP, NB_LPMAP_GSU): with $2BB2's Ex
   bits the game's $E0-$EF reads and writes PSRAM $E8-$EF (the RTL ORs in bit 19: $E8-$EF mirrors
   $E0-$E7), so a host reaches what the game sees at $Ex:yyyy at the USB address
   $Ex:yyyy | SRAM_LP_WIN_GSU_BIAS (the same as + the BIAS for $E0-$E7 only).  The same PSRAM as
   SUFAMI_SLOTB_SAVE_ADDR: the two never meet, a Sufami Turbo cart runs on the base core and a GSU game
   has no Slot B.  Lockstep with the GSU core's address.v (verilog/sd2snes_gsu, LPMAP). */
#define SRAM_LP_WIN_GSU_ADDR         (0xE80000L)
#define SRAM_LP_WIN_GSU_BIAS         (0x080000L)
/* Minicart ROM windows, one megabyte each, on boundaries the FPGA can OR in rather
   than add.  The BIOS sits at 0 masked to its own 256 KB.
   Lockstep with the 24'h100000 / 24'h700000 constants in address.v. */
#define SUFAMI_SLOTA_ROM_ADDR        (0x100000L)
#define SUFAMI_SLOTA_BIOS_ADDR       (0x000000L)
#define SUFAMI_SLOTB_ROM_ADDR        (0x700000L)
/* A minicart is at most 1 MB (header byte 0x36 counts 128 KB units); the FPGA ORs
   the window base in, so a bigger mask would alias into it. */
#define SUFAMI_ROM_MASK_MAX          (0x0FFFFFL)
/* Even a minicart that declares no battery gets 8 KB mapped: the ST BIOS dispatches
   INTO Slot A SaveRAM (below $8000), so an unmapped window hangs the boot.  Mapped is
   not saved -- romprops.sramsize_bytes stays 0 and no file is made. */
#define SUFAMI_SLOTA_SCRATCH_SIZE    (0x2000L)

#define SRAM_MENU_ADDR               (0xC00000L)
/* Menu mode only, MCU only: the PSRAM index of one directory (dirindex.c), at the top of the
   ROM area.  The QOA clip soundtrack decodes into the ROM area below it (MENUQOA_MAX); a game
   load or the memory test overwrite it, and both drop the index first. */
#define SRAM_DIRINDEX_SIZE           (0x21000L)
#define SRAM_DIRINDEX_ADDR           (SRAM_MENU_ADDR - SRAM_DIRINDEX_SIZE)
/* Menu mode only, MCU only: the NSF player's tune memory (nsf.h's backing store: NES RAM,
   $6000 RAM, up to 256 ROM banks of 4 KB), right below the directory index.  The player's
   PCM ring takes the ROM area under it (src/modules/nsfplay/nsfmod.c).  Stays above the dirindex, so opening a
   tune does not drop the index. */
#define SRAM_NSF_BK_SIZE             (0x110000L)
#define SRAM_NSF_BK_ADDR             (SRAM_DIRINDEX_ADDR - SRAM_NSF_BK_SIZE)
/* Browser directory buffer. Moved $C2 -> $DB when the menu image grew to 3 banks
   ($C0-$C2): the pointer table lives here, the string table one bank up (scan_dir
   keeps the base+0x10000 relation), growing until SRAM_DIR_STRINGS_END. Banks
   $DB-$DF are idle in BOTH modes, so unlike the old $C3-$C7 home the listing now
   even survives a game (the entries the SNES stores are offsets relative to
   SRAM_MENU_ADDR, so every consumer followed the move for free). Lockstep with
   ROOT_DIR in snes/memmap.i65. */
/* The first-boot tour's welcome clip (menucmd.c SNES_CMD_ONB_WELCOME): welcome.fmv,
   TIME-SHARED with the cheat/patch/directory banks $D0-$DF. Only the tour (booted in
   place of the menu) stages it, and while the tour runs none of those is in use; the
   menu reload after it rebuilds what it needs. Lockstep with WEL_BASE in
   snes/onboarding/onb_memmap.i65. */
#define SRAM_LANG_STAGE_ADDR         (0xD00000L) /* SNES_CMD_LOAD_LANG stages /sd2snes/lang/<code>.bin here for the menu to copy into WRAM $7F; time-shared with the cheat records like the welcome clip (menu mode, nothing else live there at that moment). Lockstep with LANG_STAGE in snes/memmap.i65 */
#define SRAM_LANG_STAGE_MAX          (0xDF00L)   /* = CJK_LANG_MAX: what fits in $7F2000..$7FFEFF */
#define SRAM_ONB_WELCOME_ADDR        (0xD00000L)
#define SRAM_ONB_WELCOME_MAX         (0x70000L)  /* $D0-$D6 (the clip is ~400 KB): $D7-$DA hold the menu effects while the tour runs */
/* The menu's sound effects while the tour runs (msu1.c menu_sfx_window, main.c): the tour's image
   takes $C0-$CF, over their usual window (SRAM_MENU_SFX_ADDR), and the tour plays them too. Same
   256 KB, in the cheat/patch banks the tour leaves idle, between the welcome clip and the directory
   listing. */
#define SRAM_ONB_SFX_ADDR            (0xD70000L)
#define SRAM_DIR_ADDR                (0xDB0000L)
#define SRAM_DIR_STRINGS_END         (0xE00000L) /* string table may grow to here (SRAM_SAVE_ADDR) */
/* In-game TAB menu (igmenu.bin) staging base -- bank $C8 is idle in both modes.
   Used to piggyback on SRAM_DIR_ADDR back when that was $C20000 and dormant
   in-game; now that $C2 is the menu's third (resident) bank the shell has its own
   bank. Lockstep with IGMENU_* in snes/memmap.i65 and snes/igmenu.a65 (.link page $c8). */
#define SRAM_IGMENU_ADDR             (0xC80000L)
#define SRAM_COVER_ADDR              (0xC90000L) /* bank C9: per-ROM cover preview staging */
#define SRAM_GAMEINFO_TILES_ADDR     (0xCA0000L) /* bank CA: game-info DirectColor 8bpp tiles (up to ~48KB) */
#define SRAM_GAMEINFO_TMAP_ADDR      (0xCB0000L) /* bank CB: game-info 16-bit BG tilemap */
#define SRAM_GAMEINFO_CJK_ADDR       (0xCBC000L) /* the game-info screen's CJK glyphs (a Japanese/Chinese title or description): 64 bytes each, up to GI_CJK_MAX, drawn by the firmware (gameinfo.c) and uploaded by the menu's glyph cache as glyphs 640+ (lead $FF). Lockstep with GI_CJK_SHEET in snes/memmap.i65 */
#define SRAM_MENU_SFX_ADDR           (0xCC0000L) /* banks CC..CF (256 KB, free during menu, below cheats @D0):
                                                    one SHARED budget, bump-allocated, holding the preloaded
                                                    nav-SFX PCM bodies the FPGA sfxdma engine streams into the
                                                    DAC (msu1.c menusfx).  It used to be four fixed 64 KB slots,
                                                    which capped a single effect at 0.371 s and left anything
                                                    longer silent; sharing lets one effect run to ~1.49 s (~2.97 s kept mono, L == R) as
                                                    long as the other three are short.  Anything that overwrites
                                                    this window must call menu_sfx_forget(), which rewinds the
                                                    allocator as well as dropping the cache (memtest.c).
                                                    In a game the window is idle (every game load drops the
                                                    cache, menu_sfx_shutdown) and holds the RetroAchievements
                                                    unlock sound (netblk.h RA_SFX, msu1.c game_sfx_play): no
                                                    core maps a ROM or a save there (the largest ROM is 8 MB,
                                                    the in-game menu and guides stay in $C3-$C8, the cheats
                                                    in $D0-$D8, the save RAM from $E00000). */

/* 0xFF0C00-0xFF0C07: savestate diagnostics (reject counter + watchdog breadcrumb +
   partial-sample gate breadcrumbs + the fill-wait throttle counter), owned and zeroed
   by the menu handler (ss_init, snes/savestate.i65). Reserved here so MCU-side
   allocations skip the range (the _Static_asserts below see these two, not the comment). */
#define SRAM_SS_DIAG_ADDR            (0xFF0C00L)
#define SRAM_SS_DIAG_BYTES           (8)
/* 0xFF0C40-0xFF0C4F: the card overlay load timing probe of a measurement build
   (make OVL_TIMING=1, ovl.c): 4 words the MCU publishes for USB, nothing on the SNES side
   reads them.  Comment-only lockstep note in snes/memmap.i65. ($FF0C30 is a breadcrumb
   the menu's measurement builds use, free in the menu mode.) */
#define SRAM_OVL_TIMING_ADDR         (0xFF0C40L)
#define SRAM_OVL_TIMING_BYTES        (16)
#define SRAM_NUM_CHEATS              (0xFF0700L)
#define SS_SCENE_GATE_ADDR           (0xFF0702L) /* 1 byte armed on EVERY game load (savestate.c, before the core gate, so it is never stale) = "this game needs the overlay probe gated on scene liveness". Keyed by core+checksum; today only Super Mario RPG (US) on the SA-1 core. When 1, the probe in snes/savestate.a65 additionally requires the FPGA's scene_fresh bit at $F90720 (cheat.v: the S-CPU wrote the pad to SA-1 IRAM $3010/$3011 or polled $4218/$4219 in the last ~49-73ms) before it opens the overlay -- the NMI hook also fires during scene transitions where the frame loop is parked mid-RPC, and opening there hangs the game on resume (proven in hardware on Mk.II). Takes the first byte of the $FF0702..$FF0707 gap (NUM_CHEATS is a short at $FF0700-01; CHEAT_WIN_BASE follows at $FF0708); $FF0704..$FF0707 now hold the in-game menu combo pair, so the gap is FULL. Lockstep with SS_SCENE_GATE in snes/memmap.i65. */
#define SS_OVL_APUFIX_GATE_ADDR      (0xFF0703L) /* 1 byte armed on EVERY game load (savestate.c) = "re-run this game's savestate_fixes.yml code when the in-game overlay CLOSES". Keyed by header checksum only, like the yml itself; today only Star Ocean (13B8). The fix blobs re-sync a WRAM shadow of the APU handshake with the live $214x port, but until now they only ran on savestate save/load (audio_fix in snes/savestate.a65). Star Ocean spins on that shadow with an UNBOUNDED loop inside its V-IRQ handler (LDA $2140 : CMP $2140 : BNE : EOR $4A : BPL, three sites reached from $C0:0221), so any drift across an overlay open/close deadlocks the handler on resume -- the picture stays exactly as the overlay restored it and the game never repopulates OAM (its sprites vanish), which is the reported field-scene freeze. Running the blob once more on close makes the spin pass. Opt-in per game on purpose: a blob is free-form code (some entries write immediates, one writes $2140 itself), so firing it on every overlay close for the whole library would be a far wider behaviour change. Lockstep with SS_OVL_APUFIX_GATE in snes/memmap.i65. */
#define SRAM_MENU_COMBO_ADDR         (0xFF0704L) /* 2 bytes armed on every game load (cheat.c) = the pad combo that opens the in-game menu (CFG.ingame_buttons_menu, default $4230). ss_init patches it into the two probe operands; the mid-frame IRQ pre-check reads this address directly, since it can run before ss_init does. Never 0 (cfg_load rejects it): a zero mask matches every entry and kills the anti-freeze fast exit. Lockstep with MENU_COMBO in snes/memmap.i65. */
#define SRAM_MENU_COMBO_INV_ADDR     (0xFF0706L) /* 2 bytes = ~SRAM_MENU_COMBO_ADDR. Stale-publication check: a new m3nu.bin can run against an old MCU that never writes here, and this region survives resets, so a nonzero word alone proves nothing. ss_init requires (combo ^ inv) == $FFFF and uses $4230 otherwise. Fills the $FF0704..$FF0707 gap -- $FF0718..$FF071F are NOT free (the OBC1/S-DD1/CX4 gates, CHEAT_MASTER, SS_STAGED_SLOT, PATCH_HDR_SEL, LOAD_NACK and the export result, defined further down): the next allocation goes after SRAM_ONB_START_ADDR, at $FF07EA or above. Lockstep with MENU_COMBO_INV in snes/memmap.i65. */
#define SRAM_CHEAT_WIN_BASE_ADDR     (0xFF0708L) /* in-game cheat overlay: absolute base index of the 64-name window RESIDENT in SRAM_CHEAT_NAMES_ADDR ($FF8000). The MCU is the sole writer (base 0 at game load, the requested base on each CMD_CHEAT_NAMES_WINDOW); the overlay reads it to map an absolute cheat index to its window slot ((idx - base)*CHEAT_NAME_LEN). In the $FF0702..$FF070F gap (SS_SCENE_GATE takes $FF0702, SS_OVL_APUFIX_GATE $FF0703, the in-game menu combo pair $FF0704..$FF0707 -- that gap is now full). Lockstep with CHEAT_WIN_BASE in snes/memmap.i65. */
#define SRAM_CHEAT_OVL_GATE_ADDR     (0xFF0710L) /* 1 byte the firmware arms at game load = CFG.enable_cheat_overlay (user toggle only -- the per-core gate is core_has_snapshot in savestate.c, which decides whether the handler is installed at all). The in-game overlay probe (snes/savestate.a65) reads it; 0 => don't open. Lives in the free $FF0701..$FF07FF gap between NUM_CHEATS and CHEAT_NAMES. */
#define SRAM_SS_THUMB_GATE_ADDR      (0xFF0711L) /* 1 byte: SS_THUMB_ON = savestate thumbnails on (CFG.enable_ss_thumbs), written at every game load (savestate_program) and with every Saves screen answer (saves_command). The save path renders the STHM block only then (snes/ssthumb.a65), and the in-game STATES tab and the Saves screen only show SRAM_SS_THUMBS_ADDR then. Lockstep with SS_THUMB_GATE in snes/memmap.i65. */
#define SS_THUMB_ON                  (0xA5)
#define SS_DSP_GATE_ADDR             (0xFF0712L) /* 1 byte armed at game load = (fpga_conf==FPGA_DSP && !has_st0010). The savestate handler reads it to decide whether to capture/restore the DSP1-4 internal state. Lockstep with SS_DSP_GATE in snes/memmap.i65; same free $FF0701..$FF07FF gap. */
#define SS_SA1_GATE_ADDR             (0xFF0713L) /* 1 byte armed at game load = (Mk.III && fpga_conf==FPGA_SA1). The savestate handler reads it to decide whether to capture/restore the SA-1 internal state (IRAM/BW-RAM/register-file). 0 on Mk.II (the SA-1 FPGA savestate window constant-folds away there). Lockstep with SS_SA1_GATE in snes/memmap.i65; same free $FF0701..$FF07FF gap. */
#define SS_GSU_GATE_ADDR             (0xFF0714L) /* 1 byte armed at game load = (fpga_conf==FPGA_GSU), on Mk.II AND Mk.III -- the GSU savestate window is un-gated from ifdef MK3, unlike SA-1. Lockstep with SS_GSU_GATE in snes/memmap.i65; same free $FF0701..$FF07FF gap. */
#define SRAM_IGMENU_GATE_ADDR        (0xFF0715L) /* 1 byte the firmware arms in igmenu_stage() at game load when /sd2snes/igmenu.bin is present AND validates (magic "IGMN" + version == IGMENU_ABI_VERSION, which lives with the loader in src/igmenu.h, + crc16). The in-game overlay hook ($C0) reads it; 0 => single-tab fail-safe. Free $FF0701..$FF07FF gap, after SS_GSU_GATE. Lockstep with IGMENU_GATE in snes/memmap.i65. */
#define SRAM_SS_SLOT_STATUS_ADDR     (0xFF0716L) /* 1 byte: bitmask of existing savestate files, bit N-1 = slot N (1..4) has <rom>0N.state on SD. Staged by the firmware at game load (savestate.c), read by the in-game STATES tab (igmenu.bin). Lockstep with SS_SLOT_STATUS in snes/memmap.i65. */
#define SRAM_SRM_SLOT_STATUS_ADDR    (0xFF0717L) /* 1 byte: bitmask of existing battery-SRAM slot files. When EnableSramSlots is ON, bit i = slot i (i=0..3: <stem>.srm, <stem>.02/03/04.srm) exists on SD; when OFF, bit0 = the legacy <stem>.srm exists (bits1-3 clear). Staged by saveinfo_stage() at game load and refreshed after autosave; read by the in-game SAVES tab (igmenu.bin). Free $FF0701..$FF07FF gap, after SS_SLOT_STATUS. Lockstep with SRM_SLOT_STATUS in snes/memmap.i65. */
#define SRAM_HX_PAD_SRC_ADDR         (0xFF07E2L) /* 2 bytes (high byte always 0). Which controller port the nmihook stub published in NMI_PAD this frame: 0 = port 1 or the feature is off, 1 = port 2. Written by hx_pad (snes/hookxlate.a65) on every hook entry when EnableIngamePad2 patched the stub, read by ss_input so the savestate matcher looks at the same port. The MCU only ZEROES it, at every game load (cheat.c), because this region survives resets and a stale 1 would aim the matcher at the wrong pad. Lockstep with HX_PAD_SRC in snes/memmap.i65. */
#define SRAM_HX_PAD2_ADDR            (0xFF07E4L) /* 2 bytes: the last $421A sample hx_pad took outside the auto-joypad fill window (see HX_PAD2 in snes/memmap.i65 for why a live read is not usable inside the stub). The MCU only zeroes it, at every game load, together with SRAM_HX_PAD_SRC_ADDR. */
#define SRAM_OVL_STATUS_ADDR         (0xFF07EAL) /* 1 byte, written at every menu load (main.c) before the SNES runs: 0 = both card overlays (/sd2snes/ovl1.<img|im3|stm>, ovl2.*) loaded, MENU_ERR_SUPPLFILE = a file is missing, MENU_ERR_OVL = present but refused (corrupt or from another firmware build). The menu shows a popup with SRAM_OVL_NAME_ADDR once and zeroes this byte (snes/ovlwarn.a65), so warm resets inside the menu do not repeat it. Lockstep with OVL_STATUS in snes/memmap.i65. */
#define SRAM_OVL_NAME_ADDR           (0xFF07EBL) /* 9 bytes: the overlay's file name ("ovl1.im3", NUL-terminated), written with SRAM_OVL_STATUS_ADDR when that is not 0. Lockstep with OVL_NAME in snes/memmap.i65. */
#define SRAM_OVL_NAME_LEN            9
#define SRAM_PAD1_ID_ADDR            (0xFF07FEL) /* 1 byte the MENU writes every frame: the ID nibble of controller port 1; PAD_ID_NTT = an NTT Data keypad (NDK10). Read at game load by snescmd_prepare_nmihook: the stub's pad store then goes through hx_pad, which drops the keypad's ID nibble so the hook gestures match. Zeroed here at every menu load, since an older menu never writes it and this region survives resets. Lockstep with PAD1_ID in snes/memmap.i65. */
#define PAD_ID_NTT                   (0x04) /* the NTT Data keypad's controller ID nibble (serial bits 13-16 = 0100). Lockstep with snes/memmap.i65. */
#define SRAM_EXP_ASK_ADDR            (0xFF07E6L) /* 1 byte: EXP_ASK_MAGIC while the firmware waits, inside the
                                                    game-load prerequisite check, for the user to confirm an
                                                    experimental console core (NES, Master System, Atari 2600,
                                                    Game Boy Color). The menu polls it in game_handshake's wait,
                                                    shows the warning and answers in SRAM_EXP_ANSWER_ADDR. The menu
                                                    zeroes it when it sends the launch command, the firmware when it
                                                    gets the answer. Lockstep with EXP_ASK in snes/memmap.i65. */
#define SRAM_EXP_ANSWER_ADDR         (0xFF07E7L) /* 1 byte: 0 = no answer yet, 1 = start, 2 = back to the menu,
                                                    3 = start and don't warn again (clears CFG.warn_experimental).
                                                    Lockstep with EXP_ANSWER in snes/memmap.i65. */
#define SRAM_ONB_START_ADDR          (0xFF07E8L) /* RESERVATION ONLY -- the firmware never reads or writes it. 2 bytes
                                                    the menu writes before CMD_LOAD_ONBOARDING (snes/onboarding/
                                                    onboarding_gate.a65): +0 = the release section the tour starts at
                                                    (Settings > tour, 0 = from the start), +1 = ONB_START_MAGIC; the gate
                                                    writes 0. The tour reads it on every boot of its own (a music reset
                                                    keeps it), so it is never cleared there. Lockstep with ONB_START in
                                                    snes/memmap.i65 and snes/onboarding/onb_memmap.i65. */
#define SRAM_EXP_KIND_ADDR           (0xFF07F4L) /* 1 byte the firmware writes with every EXP_ASK_MAGIC: EXP_KIND_FDS for a
                                                    Famicom Disk System game (the box adds how to change the disk side),
                                                    0 for the other cores. A menu that does not know it never reads it.
                                                    Lockstep with EXP_KIND in snes/memmap.i65. */
#define EXP_KIND_FDS                 (0xFD)
#define EXP_KIND_SDK                 (0x5D) /* the game SDK's question instead (sdk_abi.h, THE USER'S ANSWER): may this game
                                                    use the internet?  The game's title is at SRAM_EXP_TITLE_ADDR.  Answers:
                                                    EXP_ANSWER_START = allow, EXP_ANSWER_SDK_DENY, 2 = back to the menu,
                                                    EXP_ANSWER_SDK_NOBOX = the menu could not show the box (its bank is gone):
                                                    started closed, nothing stored */
#define EXP_ASK_MAGIC                (0x5A)
#define EXP_ANSWER_START             (1)
#define EXP_ANSWER_START_NOWARN      (3)
#define EXP_ANSWER_SDK_DENY          (4)
#define EXP_ANSWER_SDK_NOBOX         (5)
#define SRAM_SAVEINFO_ADDR           (0xFF0730L) /* in-game SAVES tab (igmenu.bin) staging block, 48 bytes ($FF0730-$FF075F -- ABOVE the BPS/copier breadcrumbs $FF0720-$FF072E, below the free tail of the $FF0701..$FF07FF gap). Layout: +0 flags (bit0 = game has SRAM, bit1 = .srm exists on SD, bit2 = autosave enabled), +1 size string (16B ASCII NUL-term, e.g. "8 KB"), +17 datetime string (24B ASCII NUL-term, e.g. "2026-07-16 11:30"), +42 = selected/next SRAM slot (0..3; sidecar value, 0 when EnableSramSlots OFF), +41/+43..47 reserved. The slot occupancy bitmask lives separately at SRAM_SRM_SLOT_STATUS_ADDR $FF0717. Strings pre-formatted by the MCU (ASCII == font codes for digits/letters). Staged at game load; refreshed after a successful in-game autosave. Lockstep with SAVEINFO in snes/memmap.i65. */
/* --- in-game manual viewer, SCROLLABLE 1x page (scale-1 twin of the 2x page). 256px wide = 32
 * tiles = 1024B per row, so a 29-row ring is 928 tiles and fits ONE BG layer -- no split, no
 * window, unlike the 2x. A whole page (<=MAN_S1_MAX_ROWS=64 rows = 512px at 1x) fits in bank C3,
 * which is exactly the space the retired 8bpp block used to occupy; 1024 divides 65536, so no row
 * ever straddles a bank. 1x and 2x are BOTH resident, so toggling between them is instant. */
#define SRAM_MANUAL_S1TILES_ADDR     (0xC30000L) /* scale-1 tile row r at +r*1024. Bank C3 is idle in menu mode since the dir buffer moved to $DB (it used to be the browser string table). Lockstep with MANUAL_S1TILES in snes/memmap.i65. */
#define SRAM_MANUAL_S1TMAP_ADDR      (0xC4B000L) /* prebuilt tilemap, row r at +r*64 (32 entries) */
#define SRAM_MANUAL_S1PAL_ADDR       (0xC4C000L) /* 8 palettes x 16 BGR555 -> CGRAM 0..127 */
#define SRAM_MANUAL_SHELLSAVE_ADDR   (0xC40000L) /* in-game manual viewer: the $C8 shell saves its mode-5 state here before taking the PPU ($2139/$213B readback: VRAM $0000-$5FFF words + CGRAM 512B) and restores from it on viewer exit. Bank C4, dormant in-game. Lockstep with MANUAL_SHELLSAVE in snes/memmap.i65. */
/* --- in-game manual viewer, SCROLLABLE 2x zoom page (banks C5/C6, idle in-game like C3/C4).
 * ONE whole 2x page (512 x up-to-448, 4bpp, <=56 tile rows) is staged here by manual_stage_zpage on
 * SNES_CMD_MANUAL_ZPAGE, so panning over it costs the SNES nothing but PSRAM->VRAM DMA -- there is
 * NO per-row MCU traffic, which is what makes the pan smooth and unable to stall.
 * The 512px width does not fit one BG layer (a tilemap entry's character field is 10 bits = 1024
 * tiles max), so each tile row is split: cols 0-31 on BG1, cols 32-63 on BG2, joined by a window.
 * No DMA ever crosses a bank boundary (the A-bus does not increment the bank). Lockstep with the
 * MANUAL_Z* defines in snes/memmap.i65. */
/* A zoom page is a WHOLE PDF PAGE at 2x (up to MAN_Z_MAX_ROWS=96 tile rows = 768px), NOT a 1x
 * band -- cutting it at band boundaries made the view JUMP half-way down every page. The two
 * tile halves are sized so they exactly fill $C50000..$C7FFFF, and 1024 divides 65536, so no
 * row ever straddles a bank (the DMA A-bus does not increment the bank). The tilemap and
 * palette live in the $C46200..$C4FFFF hole above the shellsave. */
/* Bank C5 is also the menu image's 6th bank in menu mode (the strings of bank C4's code, behind the
   magic "LNK5"): the 2x page below takes it whole, the menu checks the magic before it reads the bank
   and FM_OP_BANK (fileman.c fm_bank) reads it back from the card with C3 and C4. */
#define SRAM_MANUAL_ZTILES_A_ADDR    (0xC50000L) /* BG1 half (cols 0-31) of tile row r at +r*1024; 96 rows -> $C50000-$C67FFF (bank break at row 64, exact) */
#define SRAM_MANUAL_ZTILES_B_ADDR    (0xC68000L) /* BG2 half (cols 32-63) of tile row r at +r*1024; 96 rows -> $C68000-$C7FFFF (bank break at row 32, exact) */
#define SRAM_MANUAL_ZTMAP_ADDR       (0xC47000L) /* prebuilt tilemap entries, row r at +r*128 = 32 words BG1 then 32 words BG2 (entry = tile | pal<<10, tile = MAN_Z_TILE0 + (r % MAN_Z_RING_ROWS)*32 + col). The MCU bakes these so the SNES never builds map words on the CPU mid-scroll. 96 rows = 12288B. */
#define SRAM_MANUAL_ZPAL_ADDR        (0xC4A000L) /* 8 palettes x 16 BGR555 = 256B -> CGRAM 0..127 */
#define SRAM_MANUAL_META_ADDR        (0xFF0760L) /* in-game guides viewer meta block, 16B staged at game load by manual.c (after SAVEINFO $FF0730-5F): +0 flags (bit0 = >=1 valid guide present, bit1 = transient read-error latch read by the viewer, bit2 = a zoom page is staged and ready in $C5/$C6), +1 npages of guide 0, +2 meta_abi (=2, firmware<->igmenu.bin data-contract sanity; the shell degrades to "no guides" if != this), +3 staged 1x page, +4 block-in-page, +5 content_rows, +6 zoom nrows (tile rows in the staged zoom page, 1..56), +7..8 zoom pix_h u16 LE (2x pixel height -- the viewer clamps vertical scroll to pix_h-224 so padding never shows), +9 staged zoom page, +10 staged zoom guide, +11..15 reserved. Per-guide metadata (nblocks/zoom/titles) lives in MANUAL_GUIDES $FF9000. Read by the GUIDES tab. Lockstep with MANUAL_META in snes/memmap.i65. */
#define SS_OBC1_GATE_ADDR            (0xFF0718L) /* 1 byte armed at game load = (fpga_conf==FPGA_OBC1), on Mk.II AND Mk.III -- the OBC1 is purely reactive, so the handler captures/restores the SNES-visible $7800-$7FFF window directly over the bus (no chip halt/scan window). Free $FF0701..$FF07FF gap, after SRM_SLOT_STATUS. Lockstep with SS_OBC1_GATE in snes/memmap.i65. */
#define SS_SDD1_GATE_ADDR            (0xFF0719L) /* 1 byte armed at game load = (fpga_conf==FPGA_SDD1), on Mk.II AND Mk.III -- the S-DD1 decompressor FSM is never mid-transfer at an NMI boundary, so the handler captures/restores the bus-visible config block ($4800-$4807) directly over the bus (no chip halt/scan window). Free $FF0701..$FF07FF gap, after SS_OBC1_GATE. Lockstep with SS_SDD1_GATE in snes/memmap.i65. */
#define SS_CX4_GATE_ADDR             (0xFF071FL) /* 1 byte armed at game load = (fpga_conf==FPGA_CX4), on Mk.II AND Mk.III. The savestate handler reads it to decide whether to capture/restore the CX4: the core is asked to halt early and runs to its next clean boundary (run-to-stop), then the handler reaches its state through the $E8:00xx scan window plus the native $00:6000-$7FFF space, and REPLAYS the program cache instead of capturing it. Free $FF0701..$FF07FF gap, after EXPORT_RESULT -- the last byte before the BPS breadcrumbs at $FF0720. Lockstep with SS_CX4_GATE in snes/memmap.i65. */
#define SRAM_LOAD_NACK_ADDR          (0xFF071DL) /* 1 = this game load was refused (missing chip BIOS / unimplemented chip). Set by load_abort_missing BEFORE the 0xaa it writes to SNES_CMD, and never cleared by the MCU: that 0xaa lasts only until the menu loop re-arms MCU_CMD_RDY (0x55 == the ACK) on its next iteration, which is far too short a window for the SNES to catch now that game_handshake runs the iris before waiting for an answer. The SNES clears this byte just before sending the command and tests it afterwards. Free $FF0701..$FF07FF gap, after PATCH_HDR_SEL. Lockstep with LOAD_NACK in snes/memmap.i65. */
#define SRAM_EXPORT_PATH_ADDR        (0xFF4D00L) /* full SD path of the ROM the last "create patched ROM" wrote, 256 B. Parked in the free gap between SRAM_LASTGAME_FILE_ADDR's 256 bytes and IPS_LIST at 0xFF5000, because the menu reload rewrites SRAM_LASTGAME_DIR/FILE from the recents list before the SNES boots -- so the export cannot just fill those in directly; the reload path copies from here afterwards. Was 0xFF4B00 until the browser-restore feature landed on that same "free" address from another branch; it now owns 0xFF4B00/0xFF4C00, so this moved up to 0xFF4D00. 0xFF4E00 is the NSF player's block (128 B), 0xFF4E80 the module status byte; 0xFF4E90 the saves screen's (296 B), 0xFF4FC0 its file sizes (36 B), then free up to IPS_LIST. */
#define SRAM_MODULE_STATUS           (0xFF4E80L) /* MODULE_ST_* (module.h): what the last SNES_CMD_MOD_OPEN did, 1 B. Lockstep with MODULE_STATUS in snes/memmap.i65. */
#define SRAM_SAVES_ADDR              (0xFF4E90L) /* the saves screen's block (SAVES_BLK), 296 B: header + the 4 battery saves + the 4 savestates of one game + its Link Play save (the menu's only), each with its date and size as text (layout: SAVES_* in memory.h). The firmware writes it for SNES_CMD_SAVES (menu) and with the in-game SAVES tab's staging (saveinfo_stage, battery saves only); the menu zeroes the magic before the command. Lockstep with SAVES_BLK in snes/memmap.i65. */
#define SRAM_EXP_TITLE_ADDR          (0xFF4FE4L) /* SRAM_EXP_TITLE_LEN B the firmware writes with EXP_KIND_SDK: the game's title from
                                                    its ROM header, printable ASCII, NUL-terminated (sdkgate.h sdk_title), for the
                                                    question's box (snes/sdkask.a65). Lockstep with EXP_TITLE in snes/memmap.i65. */
#define SRAM_EXP_TITLE_LEN           24
#define SRAM_SAVES_FSIZE_ADDR        (0xFF4FC0L) /* 36 B, MCU only: the exact size of each of SAVES_BLK's 9 files (u32 each, 0 = none), which the block itself only holds as text; saves_entry writes them, the saves screen's cloud column (saves_cloud, savesop.c) compares them with CLOUDIDX. */
#define SRAM_GAMEOPT_ADDR            (0xFF4900L) /* the game's per-game settings (GAMEOPT_BLK), GAMEOPT_BLK_SIZE (168) B, layout GAMEOPT_* in gameopt.h: written at every game load (the in-game menu's options screen) and for every SNES_CMD_GAMEOPT (the menu's); the menu zeroes the magic before the command. The top of the free 0xFF43C0..0xFF49FF gap above NETBLK (it was 32 B at 0xFF4FA0 while it held one option). Lockstep with GAMEOPT_BLK in snes/memmap.i65. */
#define SRAM_NSFPLAY_ADDR            (0xFF4E00L) /* menu NSF player status block, 128 B (nsfplay_blk_t in src/modules/nsfplay/nsfmod.h), in the free tail of the 0xFF4B00..0xFF4FFF gap after EXPORT_PATH. The module is the sole writer (once per menu-loop pass); the menu only zeroes the magic before CMD_MOD_OPEN. Lockstep with NSFPLAY_BLK in snes/memmap.i65. */
#define SRAM_EXPORT_RESULT_ADDR      (0xFF071EL) /* result of the last "create patched ROM" export, reported to the user AFTER the menu reload (the export resets the SNES, so nothing can be shown while it runs): 0 = nothing to report, 1 = written, 2 = failed, 3 = ROM written but a sidecar that existed did not copy, 4 = refused because the .sfc already exists (patch_export_exists, checked before the SNES is halted), 5 = refused because the BPS was made for another ROM (its source CRC-32), 6 = the ROM written was not the BPS target (its CRC-32, taken while writing it; the file was deleted), the menu shows 5 and 6 as the plain failure, 0xff = capability sentinel the MENU pre-loads before SNES_CMD_EXPORT_CHECK (PATCH_EXPORT_PROBE; the firmware must never write it -- the check handler overwrites it unconditionally, so an 0xff surviving the ACK means this firmware has no export). Values are the PATCH_EXPORT_* constants in src/patch.h. The reloaded browser pops a modal and clears it. Free $FF0701..$FF07FF gap, after LOAD_NACK. Lockstep with EXPORT_RESULT in snes/memmap.i65. */
#define SRAM_PATCH_HDR_SEL_ADDR      (0xFF071CL) /* 1 byte: scratch the patch selector's context menu uses to edit one patch's copier-header mode (0 auto, 1 headered, 2 headerless). The menu entry is a plain MTYPE_VALUE over this byte; patchsel_contextmenu seeds it from the patch's flags byte and folds the result back afterwards, which keeps the menu machinery unaware of the packed flags layout. Free $FF0701..$FF07FF gap, after SS_STAGED_SLOT and below the BPS breadcrumbs at $FF0720. Lockstep with PATCH_HDR_SEL in snes/memmap.i65. */
#define SRAM_SS_STAGED_SLOT_ADDR     (0xFF071BL) /* 1 byte: savestate slot whose image is RESIDENT in PSRAM 0xF00000 (1..4; 0 = none). The in-game load is a pure PSRAM->console replay (snes/savestate.a65 load_state -> run_vm), so selecting a slot only changes CS_SLOT -- the handler compares it with this byte and requests a CMD_LOADSTATE when they differ. Written by load_backup_state (on a successful stage) and by save_backup_state (a fresh save leaves that slot's image resident). Lockstep with SS_STAGED_SLOT in snes/memmap.i65. */
#define SRAM_CHEAT_MASTER_ADDR       (0xFF071AL) /* 1 byte: master cheat switch mirror (1 = cheats globally enabled). Published in cheat_program (= CFG.enable_cheats) and re-published when the L+R+Start+A / L+R+Start+B combos are served (main.c). The in-game CHEATS tab reads it for its status line and writes it when X toggles the master; the ACTUAL switch is the FPGA cheat_enable register, which the SNES flips by writing $82/$83 to MCU_CMD (cheat.v decodes that write directly) -- this byte is only the UI mirror. Free $FF0701..$FF07FF gap, after SS_SDD1_GATE. Lockstep with CHEAT_MASTER in snes/memmap.i65. */
#define SRAM_CHEAT_ADDR              (0xD00000L) /* up to 512 cheat records (512 bytes each), spans banks D0..D3 */
#define SRAM_CHEAT_CODE_STRINGS_ADDR (0xD40000L) /* per-code display strings, 12 bytes each. cheat_idx*512 + code_idx*12. Spans D4..D7, leaving D0..D3 free for up to 512 cheat records. */

#define SRAM_CHEAT_TITLE_ADDR        (0xD80000L) /* 64 bytes: cheat window title source, in the cheat region past any plausible cheat count. v2 layout = SRAM_CHEAT_TITLE_MARKER, then the ROM basename WITHOUT its extension, NUL-terminated (62 chars max). No prefix and no clipping: the menu prepends its own localized "Cheats for " and does the width clipping, so neither the language nor the window geometry is baked in here. */
#define SRAM_CHEAT_TITLE_MARKER      (0x02)      /* first byte of the v2 title. Non-printable on purpose: an older firmware wrote a printable "Cheats for ..." string, so the menu can tell the two layouts apart by looking at byte 0 alone. Lockstep with snes/cheatmenu.a65. */
#define SRAM_CHEAT_YML_PATH_ADDR     (0xD80100L) /* 256 B, MCU-ONLY (the SNES never reads it): the resolved SD path of the cheat .yml the LAST cheat_yaml_load() opened (or tried to). Written by cheat_yaml_title_and_open, read back by cheat_yaml_save_current, which is how an add/edit/delete served in-game or from the cheat list rewrites the very file the list came from without re-resolving the sidecar source (browser path = the ROM, recents/favorites path = the patch of a patched entry). Empty string when path_asset() could not build the name. Sits after the 64-byte CHEAT_TITLE; $D9 is the next user. */
#define SRAM_CHEAT_YML_SRC_ADDR      (0xD80040L)
#define SRAM_CHEAT_LABELS_ADDR       (0xD81000L)
#define SRAM_CHEAT_LISTS_ADDR        (0xD83000L)
#define SRAM_CHEAT_LISTS_END         (0xD90000L)
#define SRAM_MSU_PACK_ADDR           (0xD80200L) /* 256 B, MCU-ONLY (the SNES never reads it): the MSU-1 pack the running game plays, picked in the pre-boot pack list or carried by a Recents/Favorites entry -- the full SD path of that pack's .msu WITHOUT the extension ("<dir>/<pack folder>/<msu stem>"), to which msu1_check appends ".msu" and each track "-<n>.pcm". Valid only while msu_pack_key (msu1.c) matches the path of the ROM being loaded, so a game booted any other way (USB, Link) never inherits it. Game mode, like the cheat .yml path before it. */
#define SRAM_MSUPACK_LIST_ADDR       (0xDA8000L) /* the pre-boot MSU-1 pack list (msupack.c; layout MSUPACK_* in msupack.h): the dialog's title, row 0 and rows, which the menu READS (lockstep with MSUPACK_TITLE/ROW0/NAMES in snes/memmap.i65), then the display order and the staged pack paths, MCU-only. Menu mode, 32 KB right above the patch scan scratch (SRAM_IPS_SCRATCH_ADDR, <= 254*129 B), which it must never reach. */
#define SRAM_CHEAT_EDIT_ADDR         (0xFF0800L) /* 512 B request/reply block of the cheat EDITOR (add / edit / delete from the menu cheat list AND the in-game CHEATS tab), served on SNES_CMD_CHEAT_EDIT by cheat_edit_serve (src/cheatedit.c). The block IS the payload and ALSO the editor's working buffer on the SNES side (MCU_PARAM is 12 bytes; the SNES can write $FF in both modes -- menu mapper: $F0-$FF saveram; in-game: IS_PATCH). Layout (CHEAT_EDIT_OFS_* in cheatedit.h, lockstep with CE_* in snes/memmap.i65): +0 op, +1 result, +2 idx u16 LE, +4 flags (bit0 = name changed), +5 numcodes, +8 name[64] NUL-terminated, +72 codes[40][10] (9 chars + NUL) -> ends at +472. Takes the free $FF0800..$FF0BFF range below the savestate diagnostics at $FF0C00. */
#define CHEAT_EDIT_BYTES             (512)
#define SRAM_CHEAT_FLAGS_ADDR        (0xFF0500L) /* 512 bytes BSRAM mirror of cheat flag byte 0 (cheats 0..511). SNES reads/writes here for instant visual toggle. */
#define SRAM_CHEAT_NAMES_ADDR        (0xFF8000L) /* in-game cheat overlay: first CHEAT_NAME_INGAME_MAX names, CHEAT_NAME_INGAME_LEN bytes each (63 visible + NUL), staged at game load. 64*64 = 4 KB -> FF8000..FF8FFF (free area above SRAM_GAMEINFO_DESCEXT $FF7600, below scratchpad $FFFF00). Lockstep with CHEAT_NAMES in snes/memmap.i65. */
#define SRAM_MEMTEST_ADDR            (0xFF0780L) /* RAM connection test result, 56 bytes of memtest_blk_t in a 64-byte reservation ($FF0780..$FF07BF; $FF07C0..$FF07FF is what remains of the free $FF0701..$FF07FF gap, after MANUAL_S1META $FF0770-$FF077F). Layout and semantics live in src/memtest.h; the menu reads it through the MT_* offsets in snes/memmap.i65. Like EXPORT_RESULT this is a PERSISTENT byte region and for the same reason: the test reconfigures the FPGA and holds the SNES in reset from start to finish, so the result can only be reported after the menu cold-boots, and the reload does not touch $FF07xx. The MENU also writes here (it parks MEMTEST_STATE_RUNNING as a capability sentinel before the command), which is why it is in $FF -- the menu mapper only makes banks $F0-$FF writable. Lockstep with MEMTEST_BLK in snes/memmap.i65. */
#define SRAM_PCMPLAY_ADDR            (0xFF07C0L) /* menu PCM player (.pcm / MSU-1) status block, 32 B in the tail of the free $FF0701..$FF07FF gap, right after the MEMTEST reservation. Layout and semantics live in src/pcmplay.h; the menu reads it through the PCM_* offsets in snes/memmap.i65. The MCU is the SOLE writer and republishes it once per menu-loop pass WITHOUT a command (like SAVEINFO) -- a per-frame command would not survive the ~20 ms handshake cadence and would starve the DAC pump. The MENU only zeroes the magic before CMD_PLAY_PCM, as a capability sentinel (an old dispatcher ACKs unknown commands). Lockstep with PCMPLAY_BLK in snes/memmap.i65. */
#define SS_SHADOW_PEND_ADDR          (0xFF07E0L) /* RESERVATION ONLY -- the firmware never reads or writes it. The S-DD1 shadow-open latch of the savestate handler (SS_SHADOW_PEND in snes/memmap.i65): set by the overlay probe, consumed before saveinputloop, cleared by ss_init on every game load with A in 16 bits, so $FF07E0..$FF07E1 are both taken. It lives here so the non-overlap guards below see it: it was first placed at $FF0760 with no MCU-side define, landed on MANUAL_META, and ss_init zeroed the guides' present bit on every game load (the in-game GUIDES tab said "not found" for every game). Lockstep with SS_SHADOW_PEND in snes/memmap.i65. */
#define SRAM_MANUAL_S1META_ADDR      (0xFF0770L) /* scale-1 (1x) scrollable page meta, 16B right after MANUAL_META: +0 flags (bit0 = a 1x page is staged and ready), +1 nrows, +2..3 pix_h u16 LE (the viewer clamps vertical scroll to pix_h-224), +4 staged page, +5 staged guide, +6..7 scale-1 page count u16 LE. Lockstep with MANUAL_S1META in snes/memmap.i65. */
#define SRAM_MANUAL_GUIDES_ADDR      (0xFF9000L) /* in-game guides list, 260B ($FF9000..$FF9103) staged at game load by manual.c (free area above CHEAT_NAMES $FF8000-$FF8FFF, below scratchpad $FFFF00). Layout: +0 count (0..8), +1 selected (active guide; SNES writes it; default 0), +2..3 rsvd, then record[8] of 32B each at +4: +0 present (1=valid; the list is compacted so 0..count-1 are present), +1 nn (0=".man", 2..8=".0N.man"), +2 flags (raw .man header flags: bit0 = LEGACY quadrant zoom -- IGNORED, never produced any more; bit1 = scrollable zoom section present), +3 npages, +4 nblocks u16 LE, +6 zoom_pages u16 LE (= nblocks when bit1 is set, else 0; a zoom page IS a 1x block rendered at 2x), +8 title[24] font-encoded NUL-term (copied raw from the .man header). Read by the GUIDES tab. Lockstep with MANUAL_GUIDES in snes/memmap.i65. */
#define IGMENU_PERSIST_MAGIC_ADDR    (0xF4819EL) /* in-game menu session gate = the SNES-side man_pos_magic (PSRAM bank $F4), which keeps the remembered manual reading position AND the last-open tab across overlay close/reopen. Cleared to 0 here on every game load (manual_stage_meta) so position/tab never LEAK across games -- PSRAM $F4 survives a short power-cycle, so relying on stale-PSRAM alone was not enough. Lockstep with man_pos_magic / MN_POS_MAGIC in snes/igmenu.a65. */

/* ---- in-game RAM trainer (src/trainer.c, snes/trainer.i65) ---------------
   PSRAM banks $FA-$FC, the only contiguous SNES-visible hole big enough for a
   128 KiB WRAM snapshot plus a candidate bitmap. Why it is safe:
     - no other region in this header or in snes/memmap.i65 lives in $FA-$FC;
       the only tokens in the range were the dead SS_CODE/SS_DATA defines that
       snes/savestate.i65 marked "should be unused" (retired with this block).
     - the savestate image is $F00000..$F4FFFF and the FPGA mirrors are $F5-$F9,
       so init()'s sram_memset(0xF70000, 0x30000, 0) ends EXACTLY at $FA0000.
     - inside the in-game IS_PATCH window ($C0-$FF identity, held while the hook
       owns snescmd_unlock) only $F905xx/$F907xx (and $F90720 on the SA-1 core)
       are served by the FPGA; $FA-$FC is plain PSRAM on every core.
     - RAM0 is 16 MB on BOTH boards (see MT_RAM0_SIZE in src/memtest.c), so this
       does not fork Mk.II vs Mk.III.
   Like $F4 it is NOT cleared at game load and survives a short power-cycle, so
   the block is gated by its own magic, which trainer_stage() zeroes every load. */
#define SRAM_TRAINER_BITMAP_ADDR     (0xFA0000L) /* candidate bitmap: 131072 bits = 16 KiB, bit n = "WRAM offset n is still a candidate" (byte n>>3, bit n&7, LSB = lowest offset). */
#define TRAINER_BITMAP_BYTES         (16384)
#define SRAM_TRAINER_META_ADDR       (0xFA4000L) /* trainer_blk_t (src/trainer.h): magic "TRNR" + search state + the request fields (the pins live at SRAM_TRAINER_PINS_ADDR). 64 B in a bank with 47 KiB to spare. */
#define TRAINER_META_BYTES           (64)
#define SRAM_TRAINER_PINS_ADDR       (0xFA4100L) /* trainer_pin_t[TRAINER_PIN_MAX] (src/trainer.h): the addresses the user froze or set, 8 x 8 B. Past the tab's own scratch ($FA4040..$FA4095, snes/trainer_defs.i65). The SNES owns it; cheat_program() reads the FROZEN ones through trainer_program_freezes(). Emptied by trainer_stage() on every load. Lockstep with TR_PINS in snes/memmap.i65. */
#define TRAINER_PINS_BYTES           (64)
#define SRAM_TRAINER_SNAP_LO_ADDR    (0xFB0000L) /* previous-value snapshot of WRAM $7E0000-$7EFFFF. Bank-identity with $7E so the scan is `lda @$7E0000,x` / `cmp @$FB0000,x` with no address arithmetic. */
#define SRAM_TRAINER_SNAP_HI_ADDR    (0xFC0000L) /* previous-value snapshot of WRAM $7F0000-$7FFFFF (bank-identity with $7F). */
/* RESERVATION ONLY -- the firmware never reads or writes it.  Menu time, the snapshot bank above is idle (the
   trainer runs with a game, and every load starts its session over: trainer_stage), so the MENU builds the list of
   Settings > Link > Link Play there (snes/lpgames.a65: a show_menu table and one record a game, from the Link's
   answers to WIFI_OP_LP_GAMES), and in the same room the time zone's lists and the radio's stations (snes/link.a65,
   WIFI_OP_TZ_LIST and WIFI_OP_RADIO_LIST: never open together with it).  Lockstep with LPG_TAB / LPG_REC / RLS_TAB in
   snes/memmap.i65. */
#define SRAM_LPGAMES_ADDR            (0xFB0000L)
#define LPGAMES_BYTES                (0x6A00L)   /* table + LPG_MAX records of LPG_RECSZ (192) */
/* RESERVATION ONLY -- the firmware never reads or writes it.  The saves screen's list of the cloud's
   copies (snes/saves.a65: its state, the show_menu table and the rows' texts, built from CLOUDVER), in
   the same idle bank above the Link Play list.  Lockstep with CVMENU in snes/memmap.i65. */
#define SRAM_CVMENU_ADDR             (0xFB8000L)
#define CVMENU_BYTES                 (0x1000L)
/* RESERVATION ONLY -- the firmware never reads or writes it.  The menu's lists of friends and finding players
   (netblk.h "Friends and finding players"), each a show_menu table and its records like the Link Play list's
   (SRAM_LPGAMES_ADDR), in two rooms of their own: the friends' list stays open UNDER the Link Play list (picking
   the game of an invitation), and its sister screens open OVER it, never two of them together (Players, the open
   rooms, the marked games), so neither can share LPG_TAB's room nor the other's.  Menu time these banks are idle
   (the trainer's, a game's time only), and they are in $F0-$FF, where the menu writes.  Two banks ($FB, $FC): the
   menu's list reader takes the bank as a parameter.
     FRLIST   the friends (Main menu > Link > Friends), $FB9000, above the saves screen's CVMENU: the table of
              FRLIST_ROWS rows at +0 (4 + 160 x 23 + 1 B, in $1000), records of 128 B from +$1000 (the fixed rows, a
              window of the list: netblk.h WQ_FRL_WIN_N entries at most, and the window's rows "more" and "back to
              the start")
     MMLIST   Players, the open rooms and the marked games, $FC8000, above PXMENU: the Link Play list's layout (120
              rows, records of 192 B: LPGAMES_BYTES)
   Lockstep with FRLIST / MMLIST in snes/memmap.i65. */
#define SRAM_FRLIST_ADDR             (0xFB9000L)
#define FRLIST_BYTES                 (0x6000L)
#define FRLIST_ROWS                  (160)
#define SRAM_MMLIST_ADDR             (0xFC8000L)
#define MMLIST_BYTES                 (0x6A00L)
/* RESERVATION ONLY -- the firmware never reads or writes it.  Menu time the trainer's snapshot of WRAM $7F is
   idle as well, so the MENU keeps the state of its "Cloud patches" screens there (snes/patches.a65: the rows of
   the filter shown, the lines it composes, and the copy of WRAM $7E9000-$7EBFFF and $7ED200-$7EE7FF the picture
   screen puts back after its setup_gfx).  $FC0400-$FC04AF is the online room's lobby of 3 to 5 (snes/roomn.a65:
   RN_NAMES, RN_NAMESN, RN_TXTS), never open with those screens.  Lockstep with PXM_* in snes/memmap.i65. */
#define SRAM_PXMENU_ADDR             (0xFC0000L)
#define PXMENU_BYTES                 (0x8000L)

/* Pristine copy of the 4 KiB menu font, taken the first time theme_font_edges()
   remaps it for the current menu image. The remap only ever CLEARS high-plane
   bits (see theme_font_remap), so turning an edge back on -- or swapping which
   one is off -- can only be served from an untouched original; without this the
   two text-edge options could only be applied by reloading the whole menu, which
   threw the user out of the settings screen they were standing in. Lives in the
   spare half of the trainer bank: nothing clears $FA (the game-load mirror wipe
   sram_memset(0xF70000, 0x30000, 0) stops exactly at $FA0000), the trainer block
   itself ends at $FA403F, and the two never coexist anyway -- the trainer is
   game-time state and this is menu-time state. Re-captured on every menu load,
   because theme_apply() clears the "captured" flag along with theme_font_flags. */
#define SRAM_FONT_ORIG_ADDR          (0xFA8000L)
/* The savestate thumbnails of the 4 slots (ssthumb.c), SS_THUMB_STRIDE apart: the STHM block
   (utils/ssthumb.py) a .state carries at SS_THUMB_BLOCK_OFF, valid when it starts with "STHM"
   and SS_THUMB_VERSION.  Staged at every game load and for the Saves screen, the magic last;
   the save path copies the block it renders into the saved slot.  Read by the in-game STATES
   tab and the Saves screen.  Past the trainer's row buffer, below the font copy; both modes.
   Lockstep with SS_THUMBS in snes/memmap.i65. */
#define SRAM_SS_THUMBS_ADDR          (0xFA5000L)
#define SS_THUMB_STRIDE              (0x800L)
#define SS_THUMB_BYTES               (1992)
#define SS_THUMB_VERSION             (1)
#define SS_THUMB_BLOCK_OFF           (0x41100L)
#define FONT_ORIG_BYTES              (0x1000)

/* A theme's animated background (.thm v2, slots 9-12), written by theme_apply on every menu
   load and read by the menu's background (snes/menubg.a65). Menu-time only, like the font
   copy just below it. Layout: +0 magic, written last: "TBG1" = the theme's background, "TBG0" =
   a theme without one (no background at all), 0 = no theme (the built-in one), +4 params (8 B), +$10 palette (32 B), +$40 tiles (2048 B), +$840 map (2048 B).
   Lockstep with THEME_BG in snes/memmap.i65. */
#define SRAM_THEME_BG_ADDR           (0xFA9000L)
#define THEME_BG_BYTES               (0x1040)

#define SRAM_SKIN_ADDR               (0xF00000L)

#define SRAM_SPC_DATA_ADDR           (0xFD0000L)
#define SRAM_SPC_HEADER_ADDR         (0xFE0000L)
#define SRAM_SAVESTATE_HANDLER_ADDR  (0xFE1000L)

#define SRAM_MENU_FILEPATH_ADDR      (0xFF0000L)
#define SRAM_MENU_CFG_ADDR           (0xFF0100L)
/* The live CFG byte the music players' card modules read (cfg_t.player_repeat, CFG @ $1D9;
   checked against cfg_t in cfg.c). The menu flips it with X while a player is open and the
   firmware's own copy only catches up at SNES_CMD_SAVE_CFG, so the modules read it here. */
#define SRAM_CFG_PLAYER_REPEAT_ADDR  (0xFF02D9L)
#define SRAM_CMD_ADDR                (0xFF1000L)
#define SRAM_PARAM_ADDR              (0xFF1004L)
/* $FF1010..$FF103F (inside the snes_menu_errmsg string, $FF1001..$FF1040 -- SRAM_MCU_ERR_MSG_BYTES after the code
   byte at SRAM_CMD_ADDR): the menu copies the localized first line of the card-overlay popup here (MCU_ERR_TPL in
   snes/memmap.i65, ovlwarn.a65) -- menu only, while no command is pending, after the 9-byte overlay name. */
#define SRAM_MCU_ERR_MSG_BYTES       (64)
#define SRAM_MCU_ERR_TPL_ADDR        (0xFF1010L)
#define SRAM_MCU_ERR_TPL_BYTES       (48)
#define SRAM_MCU_STATUS_ADDR         (0xFF1100L)
#define SRAM_SNES_STATUS_ADDR        (0xFF1110L)
#define SRAM_SYSINFO_ADDR            (0xFF1200L) /* System Information screen: the packed sysinfo_blk_t defined below (152 B of the 544 B free up to LAST_GAME $FF1420). Lockstep with SYSINFO_BLK / SI2_* in snes/memmap.i65. */
#define SRAM_LASTGAME_ADDR           (0xFF1420L)
#define SRAM_LASTGAME_DIR_ADDR       (0xFF1F00L)
/* WiFi request queue (WIFI_BLK): the menu's requests to the host on the USB port and the
   host's answers, 437 B (0xFF4000..0xFF41B4) in the free gap left when favorites moved off
   the old 0xFF4000 slot to 0xFF6000 -- no longer aliases SRAM_SYSINFO_ADDR, so the WiFi and
   sysinfo screens can coexist. Layout = WQ_* in src/netblk.h; lockstep with WIFI_BLK in
   snes/memmap.i65. LAST_GAME_FILE (0xFF4A00) stays clear above it. */
/* SRAM_WIFI_ADDR: link_abi.h */
/* The network block (NETBLK, netblk.h): what a host on the USB port reads to follow the
   cartridge -- mode, game, events -- plus an area the host writes.  NETBLK_SIZE (512) B,
   0xFF41C0..0xFF43BF, in the free gap between the WiFi block and GAMEOPT.  The firmware is
   the only writer of all but the host area.  Lockstep with NETBLK / NB_* in snes/memmap.i65. */
#define SRAM_NETBLK_ADDR             (0xFF41C0L)
/* The internet radio's block (RADIO_BLK), 320 B (radio.h: layout RD_* / RH_*; the firmware writes
   +0..+127, the host on the USB port +128..+319, the menu only reads), in the free gap above
   NETBLK.  Lockstep with RADIO_BLK in snes/memmap.i65. */
/* SRAM_RADIO_ADDR: link_abi.h */
/* The RetroAchievements unlock sound's mailbox (RA_SFX, netblk.h: RS_* / RA_SFX_SIZE), 8 B: the host on
   the USB port asks, the firmware answers; the menu never touches it.  The last 8 B of the free
   0xFF43C0..0xFF43FF gap between NETBLK and RADIO_BLK, so NETBLK can still grow into the rest.  Lockstep
   with RA_SFX in snes/memmap.i65 (a reservation). */
/* SRAM_RA_SFX_ADDR: link_abi.h */
/* The Link Play block (LPARM, netblk.h: LP_* / LPARM_SIZE), 32 B: the host on the USB port arms the
   Link Play mode of the next game load and asks for the ROM's CRC32 and the save to share; the
   firmware answers in its own bytes; the menu never touches it.  The first 32 B of the
   0xFF43C0..0xFF43FF gap.  Lockstep with LPARM in snes/memmap.i65 (a reservation). */
/* SRAM_LPARM_ADDR: link_abi.h */
/* LPX (netblk.h: LPX_* / LPX_SIZE), 8 B: the firmware's second identity of the game a Link Play load
   ran (XCCRC); the menu never touches it.  In the 0xFF43C0..0xFF43FF gap, between LPARM and RA_SFX.
   Lockstep with LPX in snes/memmap.i65 (a reservation).  SRAM_LPX_ADDR: link_abi.h.
   And the copy of the firmware's BRAM a host keeps on map 3 (SRAM_LP_KEEP3_ADDR, link_abi.h, 516 B):
   PSRAM above the SRAM chip's window of the xc core (MCU $E00000-$E7FFFF) and above any sa1 BW-RAM,
   where no game load puts anything (the menu's RIXS tables end at $E90000, CLOUDIDX starts at $EC0000). */
/* The Link Play mode's staging window for the save it shares (netblk.h, LP_F_SAVE): the game's save
   file as a load would read it, LP_SAVE_MAX bytes at most, for the host to copy.  The menu's effect
   window (SRAM_MENU_SFX_ADDR), which is idle in a game; in the mode RetroAchievements is off and the
   unlock sound is refused (netblk.c rs_play), so nothing else comes there.  Who stages stops the
   effects and calls menu_sfx_forget(). */
/* SRAM_LP_SAVE_ADDR: link_abi.h */
/* The radio's diagnostics (radio.h, RADIO_DIAG), 64 B right after RADIO_BLK: firmware-written, read by
   the host; the menu never touches it.  Lockstep with RADIO_DIAG in snes/memmap.i65 (a reservation). */
/* SRAM_RADIO_DIAG_ADDR: link_abi.h */
/* The text of menu rows the host on the USB port names (LINKTXT, netblk.h: LT_* / LINKTXT_SIZE), 192 B
   right after RADIO_DIAG: host-written, printed by the menu where it is; the firmware never touches
   it.  Lockstep with LINKTXT in snes/memmap.i65. */
#define SRAM_LINKTXT_ADDR            (0xFF4580L)
/* The rooms block (LROOM, netblk.h: LR_* / LROOM_SIZE), 448 B right after LINKTXT: the host on the USB
   port writes the room's state in +0..+95, the menu its own bytes at +96, the firmware what
   SNES_CMD_LINK_GAME and SNES_CMD_LINK_FP found from +104 on.  Lockstep with LROOM in snes/memmap.i65. */
/* SRAM_LROOM_ADDR: link_abi.h */
/* The fingerprints of the games a Link Play room can be for (LPFP, netblk.h: LF_* / LPFP_SIZE), 256 B
   right after LROOM: host-written, read by the menu to grey the context row of a game that is none
   of them; the firmware only zeroes it (at boot, and when the host goes quiet in the menu).
   Lockstep with LPFP in snes/memmap.i65. */
/* SRAM_LPFP_ADDR: link_abi.h */
/* Favorites mirror, 20*256 = 0x1400 bytes -> 0xFF6000..0xFF73FF.  Relocated out of
   the old 0xFF4000 slot (which only fit 10 entries before LAST_GAME_FILE) into the
   free gap past IPS_LIST so growing to 20 needed only this one address (kept in
   lockstep with FAVORITE_GAMES in snes/memmap.i65).  The old 0xFF4000 slot now hosts
   SRAM_WIFI_ADDR (437 B), at 0xFF41C0 SRAM_NETBLK_ADDR (512 B) and, at 0xFF4900, SRAM_GAMEOPT_ADDR; 0xFF43E8..0xFF43F7 stays free (LPX takes 0xFF43E0..0xFF43E7) (LROOM takes 0xFF4640..0xFF47FF, LPFP 0xFF4800..0xFF48FF) (LPARM takes 0xFF43C0..0xFF43DF, RA_SFX 0xFF43F8..0xFF43FF) (RADIO_BLK takes 0xFF4400..0xFF453F, RADIO_DIAG 0xFF4540..0xFF457F, LINKTXT 0xFF4580..0xFF463F).  MAX_FAVORITE_GAMES
   (cfg.h) sizes this; nothing else lives up to SCRATCHPAD. */
#define SRAM_FAVORITEGAMES_ADDR      (0xFF6000L)
/* base ROM basename of the most recent game, for reset_to_menu==3 (Rom) pre-select.
   Distinct from SRAM_LASTGAME_ADDR[0] (the recents *display* name, which for a
   patch-aware "<rom>\t<patch>" entry is the patch name and would never match a
   TYPE_ROM entry in the folder). Lives in the (now fully) free gap before
   IPS_LIST (0xFF5000); the favorites list was moved off 0xFF4000 to 0xFF6000. */
#define SRAM_LASTGAME_FILE_ADDR      (0xFF4A00L)
/* Browser position to restore on the NEXT menu boot, staged by browser_pos_save() when a
   theme/BGM action forces a menu reload (the reload cold-boots the SNES, and clear_wram
   fills $7E/$7F with $55, so dirlog/filesel_sel can't survive -- only strings in BSRAM do).
   DIR is the folder to reopen, FILE the basename to put the cursor on ("" = folder only).
   Consumed by filesel_nav_restore (snes/filesel.a65) gated on ST_RESTORE_BROWSER.
   Deliberately NOT reusing SRAM_LASTGAME_DIR/FILE: those are rewritten every menu boot by
   cfg_dump_listed_games_for_snes(). Sits in the verified-free gap 0xFF4B00..0xFF4FFF,
   clear of the ESP's WiFi block. Lockstep with BROWSER_DIR/BROWSER_FILE in snes/memmap.i65.
   NOTE: SRAM_EXPORT_PATH_ADDR shares this gap at 0xFF4D00 -- the two features were built in
   parallel and both originally claimed 0xFF4B00. Anything else taking a slice of
   0xFF4B00..0xFF4FFF has to check all three. */
#define SRAM_BROWSER_DIR_ADDR        (0xFF4B00L)
#define SRAM_BROWSER_FILE_ADDR       (0xFF4C00L)
/* IPS/BPS patch list staged by ips_find_patches(), SNES-WRITABLE half: +0 num_patches,
   +1..15 reserved, +IPS_FLAGS_BASE(16) one flags byte per patch (PATCH_FLAG_* -- type
   and the user's header-mode override), 254 of them -> 0xFF5000..0xFF510D. The rest of
   0xFF5000..0xFF5FFF is free (this used to be the WHOLE list, and its 4096-byte budget
   under the favorites mirror at 0xFF6000 is exactly what capped it at 16 patches).
   THE FLAGS CANNOT MOVE OUT OF 0xF0-0xFF. In menu mode (mapper 7) the FPGA only makes
   banks $F0-$FF writable by the SNES -- address.v, IS_SAVERAM = &SNES_ADDR[23:20], and
   IS_PATCH needs an unlock that only the in-game hooks raise. The menu's Y context menu
   WRITES this byte (sta @IPS_FLAGS,x in snes/patch.a65), so anywhere else the store is
   swallowed and the header-mode override silently never persists. Same reason
   SRAM_CHEAT_FLAGS_ADDR 0xFF0500 exists instead of the SNES poking 0xD00000 directly.
   Lockstep with IPS_LIST in snes/memmap.i65 and the layout comment in src/patch.h. */
#define SRAM_IPS_LIST_ADDR           (0xFF5000L)
/* EXPORT_NAME: the name of the patched-ROM export.  +0 'E', +1 'N' (the menu, with a name picked: the
   export takes +16), +2 the firmware's flags (EXN_F_*, written by the check), +16 the name the menu picked
   (EXN_LEN, no extension), +144 the patch file's stem, +272 that stem without the ROM's (empty: none),
   +400 / +444 the two as the menu shows them (EXN_SHOW).  Lockstep with EXPORT_NAME in snes/memmap.i65. */
#define SRAM_EXPORT_NAME_ADDR        (0xFF5400L)
#define EXN_FLAGS                    2
#define EXN_NAME                     16
#define EXN_FULL                     144
#define EXN_SHORT                    272
#define EXN_FULLD                    400
#define EXN_SHORTD                   444
#define EXN_LEN                      128
#define EXN_SHOW                     44
#define EXN_BYTES                    488
#define EXN_F_SHORT                  0x01
#define EXN_F_LONG                   0x02
#define EXN_F_NAMES                  0x80
/* GIFILE (netblk.h): the file whose CRC32 the info screen's title row shows, for the USB host --
   GI_CRC's 12 bytes, then the file's whole path, written once the CRC is ready (gameinfo.c).
   272 B in the free part of the IPS list's page, past its flags (0xFF510D).  MCU and host only:
   the menu never reads it. */
/* SRAM_GIFILE_ADDR: link_abi.h */
/* LPOLICY (netblk.h): the host's policy (what its online services may do) and its message, 256 B in
   the free part of the IPS list's page, past its flags and below GIFILE.  Host-written; the menu reads
   it and writes its ack (+10); the firmware reads it at game load (ra_snap_reset) and only zeroes its
   magic, where it zeroes the host area.  Lockstep with LPOLICY in snes/memmap.i65. */
/* SRAM_LPOLICY_ADDR: link_abi.h */
/* LFRIEND (netblk.h): the friend requests and the invitations waiting for this console, LFRIEND_SIZE B right after
   LPOLICY, in the same free part of the IPS list's page.  Host-written (+0..+95, +128..+191); the menu reads it and
   writes its own bytes (+96..+127); the firmware only zeroes its magic, where it zeroes LPOLICY's.  Lockstep with LFRIEND in
   snes/memmap.i65.  SRAM_LFRIEND_ADDR: link_abi.h. */
/* The read-only half of the same list: +IPS_NAME_BASE(0) display slots
   (254*IPS_NAME_LEN=12192; each slot is a 42-byte name plus an "IPS"/"BPS" badge at
   +IPS_NAME_BADGE), +IPS_PATH_BASE(0x3000) full SD paths (254*IPS_PATH_LEN=48768 -> ends
   at 61056, inside the bank). Names are 12 KB and could never have fitted the 4096 bytes
   at 0xFF5000; banks $D9..$DF are free (cheat records D0..D3, code strings D4..D7,
   CHEAT_TITLE 64B at D80000, save at 0xE00000) and the whole 0xC00000..0xFFFFFF PSRAM
   window maps 1:1 onto SNES banks $C0..$FF, which the menu already READS from ($C90000
   covers, $D00000 cheats, $D80000 cheat title). One bank also keeps every 16-bit offset
   the 65816 computes (patchsel_slot_addr does idx*48 + !IPS_NAMES) in range. The paths
   are MCU-only. Lockstep with IPS_NAMES in snes/memmap.i65. */
#define SRAM_IPS_TEXT_ADDR           (0xD90000L)
/* Scan scratch for ips_find_patches(): IPS_MAX_PATCHES patch_entry_t in DIRECTORY
   ARRIVAL order, read back through patch_order[] (patch.c) to get alphabetical order.
   MCU-only, the menu never reads it. This is where the old ips_entries[] AHB array
   went: at 129 bytes an entry it could not hold 254 of them (the AHB region is 16 KB
   with a few hundred bytes to spare). Valid until the next scan, same as ips_scan_count.
   Bank $DA, right above the text half. */
#define SRAM_IPS_SCRATCH_ADDR        (0xDA0000L)
/* Ceiling for every write the patcher makes into the staged ROM image. It used to be
   SRAM_SAVE_ADDR, which let a malformed IPS offset or an absurd BPS target_size scribble
   over the cheat records at 0xD00000 -- and, once the patch list moved down here, over
   the list itself while the very same patch is being applied. Nothing legitimate comes
   close: the largest SNES ROM is 8 MB, and the BPS source backup lands at
   rom_base + target_size. */
#define SRAM_PATCH_TOP               (SRAM_CHEAT_ADDR)
/* packed gameinfo_meta_t for the pre-boot info screen (see gameinfo.h). Sits AFTER the
   favorites mirror (0xFF6000..0xFF73FF) -- it must NOT overlap it, or opening a favorite's
   info panel clobbers the favorites list (lockstep with GAMEINFO in snes/memmap.i65). */
#define SRAM_GAMEINFO_ADDR           (0xFF7400L)
/* full (untruncated) info-screen description, char[2048] NUL-terminated, staged on demand
   by SNES_CMD_GI_DESC_FULL (the "full description" Y mode). The struct's description[256]
   above is capped by the YAML parser (YAML_BUFLEN); this region carries the complete text,
   read with a streaming line scanner outside the YAML parser. A 1st byte of 0 = invalid ->
   the menu falls back to the struct's description[256]. Sits after the struct's end
   ($FF75C5, once publisher[40] was appended) and before SRAM_SCRATCHPAD ($FFFF00); lockstep with GI_DESC_EXT in
   snes/memmap.i65. */
#define SRAM_GAMEINFO_DESCEXT_ADDR   (0xFF7600L)
/* The ROM's CRC32 on the info screen's title row (gameinfo_crc_*): 12 bytes right after
   gameinfo_meta_t -- the 8 hex digits + NUL, then the state, then the magic 'C','R' (both
   written LAST, so the menu never sees "ready" over a half-written text). Lockstep with
   GI_CRC in snes/memmap.i65. */
#define SRAM_GAMEINFO_CRC_ADDR       (0xFF75C8L)
/* The full title (char[128], font-encoded, NUL-terminated) the title row scrolls: the struct's
   title[40] stays for older menus. Valid only with the GI_CRC magic. Lockstep with GI_TITLEX. */
#define SRAM_GAMEINFO_TITLEX_ADDR    (0xFF7E00L)
/* The last 8 ROM CRCs as {key, crc} pairs (MCU-only, gameinfo.c), so revisiting a game is
   instant. The key carries ff_wgen and the mount id: a write to the card or another card makes
   every entry stale. */
#define SRAM_GAMEINFO_CRCCACHE_ADDR  (0xFF7E80L)
#define SRAM_SCRATCHPAD              (0xFFFF00L)
#define SRAM_DIRID                   (0xFFFFF0L)
#define SRAM_RELIABILITY_SCORE       (0x100)

/* BS 8M Memory Pack: 1MB in PSRAM at 0x900000, mapped LoROM $C0-$DF / HiROM $E0-$EF
   when FEAT_BSSLOT is set (0x900000 must match BS_PACK_HIT in address.v).  SD: .mpk */
#define BS_PACK_ADDR  0x900000
#define BS_PACK_SIZE  0x100000

/* ---- BS-X cart (mapper 3), game mode -----------------------------------------------------
   The BIOS sits in the cart-ROM window address.v maps at $00-$3F/$80-$BF; the Memory Pack the
   SNES reads, programs and erases is one writable copy (every mapper-3 pack view resolves
   there, and a flash download saves into it); the base unit's own 512 KB PSRAM (BSX_IS_PSRAM:
   the Town's working copies, a dest-1 download) is a SEPARATE region right above the pack -- two
   chips on the real hardware, so nothing written to the PSRAM may appear in (or be saved with)
   the pack; volatile, cleared on every BS-X load.  The broadcast stream lives in the BS_PACK_ADDR
   megabyte:
   the page window (bsxpage.bin / a live feed: Directory, Town Status, Channel Map, data) in its
   lower half, and above it the over-the-air download -- the ring bsx.v serves the $218C data and
   (at ring + 0x8100) the $218B prefix table from, then the two mailboxes of bsx_dl.c.  Lockstep
   with verilog/sd2snes_base: address.v (0x800000 / 0x400000 / 0x500000 / 0x900000) and main.v (the
   prefetcher reads 0x980000 + ring offset). */
#define SRAM_BSX_BIOS_ADDR           (0x800000L)
#define SRAM_BSX_BIOS_SIZE           (0x100000L)
#define SRAM_BSX_BASE_PACK_ADDR      (0x400000L)
#define SRAM_BSX_BASE_PACK_SIZE      (0x100000L)
#define SRAM_BSX_PSRAM_ADDR          (0x500000L)      /* address.v BSX_IS_PSRAM (receiver cores) */
#define SRAM_BSX_PSRAM_SIZE          (0x080000L)
/* The internet radio's ring while the Town runs (radio.h, "the Town"): 2 MiB of PCM and the 2 KB pad
   after it, MCU and host only.  No view of the mapper-3 decoder (address.v) lands here, and in a game
   the ROM area at SRAM_ROM_ADDR is not free (recalculate_sram_range hashes it), hence a region of
   its own.  Size = RADIO_RING + RADIO_PAD (radio.c asserts it). */
#define SRAM_BSX_RADIO_ADDR          (0x580000L)
#define SRAM_BSX_RADIO_SIZE          (0x200800L)
/* A second copy of the BIOS while its translation patch is applied at load (memory.c
   load_bsx_translate): inside the radio's ring, which nothing uses before the Town runs. */
#define SRAM_BSX_XLATE_ADDR          (0x600000L)
#define SRAM_BSX_PAGE_ADDR           (BS_PACK_ADDR)   /* bsxpage.bin: 512 KB */
#define SRAM_BSX_PAGE_SIZE           (0x080000L)
#define SRAM_BSX_DL_RING_ADDR        (0x980000L)      /* bsx.v: 0x980000 + bs_dl_offset (17 bits) */
#define SRAM_BSX_DL_RING_SIZE        (0x020000L)
#define SRAM_BSX_DL_MBOX_ADDR        (0x9A0000L)      /* descriptor, host -> MCU, 13 B */
#define SRAM_BSX_DL_STATUS_ADDR      (0x9A0010L)      /* status, MCU -> host, 18 B (layout in bsx_dl.h) */
#define BSX_DL_MBOX_BYTES            (13)
#define BSX_DL_STATUS_BYTES          (18)

/* ---- file manager (fileman.h): menu mode only ----------------------------------------
   The BSRAM blocks sit in the free $FFA000.. stretch above MANUAL_GUIDES ($FF9000-$FF9103,
   staged at game load -- the file manager never runs in game mode).  The PSRAM ones are in
   $E1-$E7: SRAM_SAVE_ADDR's banks hold the game's save RAM in game mode only (the save is
   written to the card before the menu loads), so in menu mode nothing else is there; a game
   load overwrites them, which is fine because the clipboard is firmware RAM (fileman.h). */
#define SRAM_FM_MARKS_ADDR           (0xFFA000L) /* 2048 B: selection bitmap, SNES-written, bit i = directory entry i. Lockstep with FM_MARKS in snes/memmap.i65. */
#define FM_MARKS_BYTES               (2048)
#define SRAM_FM_STAT_ADDR            (0xFFA800L) /* 256 B: fm_stat_t, written by fileops.bin. Lockstep with FM_STAT. */
#define SRAM_FM_NAME_ADDR            (0xFFA900L) /* 256 B: the new name for rename / mkdir, SNES-written. Lockstep with FM_NAME. */
#define SRAM_FM_CLIPINFO_ADDR        (0xFFAA00L) /* 8 B: what the clipboard icon shows, firmware-written. Lockstep with FM_CLIPINFO. */
/* The search by name on the card's ROM index (romsrch.h, the card module romidx.bin): its block, the menu's query
   and request in, the module's state out.  Lockstep with RIXS_BLK in snes/memmap.i65. */
#define SRAM_RIXS_ADDR               (0xFFAC00L)
#define RIXS_BYTES                   (0x100L)
/* Background audio of the menu (bgaudio.h): a .spc of a folder that goes on playing behind the menu
   after its player closed.  +0 'B','G' (written at every menu load: a byte the menu trusts only
   with it, since this region survives resets), +2 BGP_F_* flags for the menu, +16 the track's
   full path (BGPLAY_PATH_LEN B, firmware only).  The firmware is the sole writer.  Lockstep with
   BGPLAY_BLK in snes/memmap.i65. */
#define SRAM_BGPLAY_ADDR             (0xFFAD00L)
#define SRAM_BGPLAY_PATH_ADDR        (SRAM_BGPLAY_ADDR + 16)
#define BGPLAY_PATH_LEN              256
#define BGPLAY_BYTES                 (16L + BGPLAY_PATH_LEN)
#define SRAM_THEMEPV_ADDR            (0xFFB000L)
#define THEMEPV_BYTES                (0x120L)
#define SRAM_THEMEPV_MENU_ADDR       (SRAM_THEMEPV_ADDR + 277L)
#define THEMEPV_MENU_BYTES           (6L)
/* ... and its results (a show_menu table, a record a result), MENU mode only: in a game these banks are save RAM
   (the Sufami Turbo's Slot B, a big SA-1 BW-RAM), as CLOUDIDX's above them; between the file manager's PSRAM and
   CLOUDIDX.  The menu trusts them only by its search's seq.  Lockstep with RIXS_TAB / RIXS_REC in snes/memmap.i65. */
#define SRAM_RIXS_TAB_ADDR           (0xE80000L)
#define SRAM_RIXS_REC_ADDR           (0xE81000L)
#define SRAM_RIXS_END                (0xE90000L)
#define SRAM_FM_CLIP_ADDR            (0xE10000L) /* the clipboard: header + names (fileman.h), up to SRAM_FM_CLIP_END */
#define SRAM_FM_CLIP_END             (0xE40000L)
#define SRAM_FM_VIEW_ADDR            (0xE40000L) /* text viewer lines, FM_VIEW_MAXLINES x FM_VIEW_STRIDE. Lockstep with FM_VIEW. */
#define SRAM_FM_WORK_ADDR            (0xE60000L) /* fileops.bin's own PSRAM: the folder-walk stack and the viewer's window offsets, up to SRAM_FM_WORK_END */
#define SRAM_FM_WORK_END             (0xE80000L)
/* CLOUDIDX (netblk.h): what the cloud holds of the card's saves, published by the host on the
   USB port, 32 KB, menu mode only.  In a game these banks are save RAM (SRAM_SAVE_ADDR, the Sufami
   Turbo's Slot B from SUFAMI_SLOTB_SAVE_ADDR, a big SA-1 BW-RAM): the firmware zeroes the magic at
   every game load, before the save RAM goes in, and the host writes it only in menu mode.  Above
   the file manager's PSRAM, which is the only menu-mode tenant of these banks. */
/* SRAM_CLOUDIDX_ADDR: link_abi.h */
/* PATCHPIC and PATCHLIST (netblk.h): one cloud patch entry's picture (8 KB) and the cloud's patch list for a
   ROM (one bank), published by the host on the USB port in MENU mode only for the "Cloud patches" screens.
   In a game both are save RAM, as CLOUDIDX's: the menu trusts them only by the seq of its own request and
   the firmware never reads them.  Between CLOUDIDX and RALOOK.  Lockstep with snes/memmap.i65. */
#define SRAM_PATCHPIC_ADDR           (0xEC8000L)
#define SRAM_PATCHLIST_ADDR          (0xED0000L)
/* CLOUDVER (netblk.h): the cloud's copies of a kind's four save slots, for the saves screen's "Restore
   from the cloud...", 4 KB, written by the host in MENU mode only for WIFI_OP_CLOUD_VERS and trusted by
   the seq of the menu's request (save RAM in a game, as PATCHPIC's).  Right after PATCHPIC's 8 KB.
   Lockstep with CLOUDVER in snes/memmap.i65. */
/* SRAM_CLOUDVER_ADDR: link_abi.h */
/* RALOOK (netblk.h): the RALIST block of a game LOOKED UP for the menu's game info screen, published by
   the host on the USB port in MENU mode only, one bank.  In a game the bank is save RAM, as CLOUDIDX's:
   the firmware zeroes the magic at boot and at every game start and never reads the block.  Above
   CLOUDIDX, below the theme.  Lockstep with RALOOK in snes/memmap.i65. */
/* SRAM_RALOOK_ADDR: link_abi.h */
/* RALIST (netblk.h): the RetroAchievements list of the game running, published by the host on the
   USB port for the in-game menu, one bank, GAME mode only.  The firmware never reads it: it zeroes
   the magic once per boot and at every game start, and the in-game menu (bank $C8, which sees
   $C0-$FF one to one while it runs) reads the block straight from here.  Bank $DE is the tail of
   the browser's string table in menu mode (SRAM_DIR_ADDR: a directory needs over 128 KB of names
   to reach it) and idle in a game; like the host's capture area in $DF, what a game leaves here is
   rebuilt by the READDIR of the next menu load.  Lockstep with RALIST in snes/memmap.i65. */
/* SRAM_RALIST_ADDR: link_abi.h */

/* Non-overlap guards: a region grown onto its neighbour becomes a build error.
   Only regions with a size stated in the comments above are covered. */
/* The menu's 5th bank, $C4, is code and strings below $C47000 (snes/link.a65 and what is
   linked after it) and the guide viewer's tilemaps and palettes from $C47000 up.  Because the
   viewer writes nothing of $C4 below that line in menu mode, the menu's $C4 code is never
   overwritten while the menu runs and needs no restaging after a guide (unlike $C3, which the
   1x tiles take).  snes/utils/bankcheck.py fails the menu build on any byte linked at
   $C47000+; this is the viewer's side.  A MANUAL_* region below $C47000 would have to clear the
   bank's magic (LNK1 at $C40000) too, so that c4_bank_ok asks for the bank back. */
_Static_assert(SRAM_MANUAL_ZTMAP_ADDR >= 0xC47000L && SRAM_MANUAL_ZPAL_ADDR >= 0xC47000L
               && SRAM_MANUAL_S1TMAP_ADDR >= 0xC47000L && SRAM_MANUAL_S1PAL_ADDR >= 0xC47000L,
               "the guide viewer must stay out of $C40000-$C46FFF: the menu's bank $C4 code lives there");
_Static_assert(SRAM_SAVEINFO_ADDR + 48 <= SRAM_MANUAL_META_ADDR,
               "SAVEINFO (48 B) must stay below MANUAL_META");
_Static_assert(SRAM_MANUAL_META_ADDR + 16 <= SRAM_MANUAL_S1META_ADDR,
               "MANUAL_META (16 B) must stay below MANUAL_S1META");
_Static_assert(SRAM_MANUAL_S1META_ADDR + 16 <= SRAM_MEMTEST_ADDR,
               "MANUAL_S1META (16 B) must stay below MEMTEST");
_Static_assert(SRAM_MEMTEST_ADDR + 64 <= SRAM_PCMPLAY_ADDR,
               "MEMTEST (64 B reserved) must stay below PCMPLAY");
_Static_assert(SRAM_PCMPLAY_ADDR + 32 <= SS_SHADOW_PEND_ADDR,
               "PCMPLAY (32 B reserved) must stay below SS_SHADOW_PEND");
_Static_assert(SS_SHADOW_PEND_ADDR + 2 <= SRAM_HX_PAD_SRC_ADDR,
               "SS_SHADOW_PEND (2 B: ss_init clears it as a word) must stay below HX_PAD_SRC");
_Static_assert(SRAM_HX_PAD2_ADDR + 2 <= SRAM_EXP_ASK_ADDR && SRAM_EXP_ANSWER_ADDR + 1 <= SRAM_ONB_START_ADDR
               && SRAM_ONB_START_ADDR + 2 <= 0xFF0800L,
               "EXP_ASK/EXP_ANSWER/ONB_START must stay after HX_PAD2, inside the free $FF0701..$FF07FF gap");
_Static_assert(SRAM_OVL_NAME_ADDR + SRAM_OVL_NAME_LEN <= SRAM_EXP_KIND_ADDR && SRAM_EXP_KIND_ADDR + 1 <= SRAM_PAD1_ID_ADDR,
               "EXP_KIND (1 B) must stay between OVL_NAME and PAD1_ID");
_Static_assert(SRAM_ONB_START_ADDR + 2 <= SRAM_PAD1_ID_ADDR && SRAM_PAD1_ID_ADDR + 1 <= 0xFF0800L,
               "PAD1_ID (1 B) must stay after ONB_START, inside the free $FF0701..$FF07FF gap");
_Static_assert(SRAM_ONB_START_ADDR + 2 <= SRAM_OVL_STATUS_ADDR && SRAM_OVL_STATUS_ADDR + 1 <= SRAM_OVL_NAME_ADDR
               && SRAM_OVL_NAME_ADDR + SRAM_OVL_NAME_LEN <= SRAM_PAD1_ID_ADDR,
               "OVL_STATUS (1 B) and OVL_NAME (9 B) must stay between ONB_START and PAD1_ID");
_Static_assert(SRAM_HX_PAD_SRC_ADDR + 2 <= SRAM_HX_PAD2_ADDR && SRAM_HX_PAD2_ADDR + 2 <= 0xFF0800L,
               "HX_PAD_SRC and HX_PAD2 (2 B each, written as words by the hook stub) must stay inside the free $FF0701..$FF07FF gap");
/* The one-byte flags packed at $FF0710..$FF071F. The port-2 words above once sat on top of
   four of them, so every byte of the row is spelled out here. */
_Static_assert(SRAM_CHEAT_OVL_GATE_ADDR == 0xFF0710L && SRAM_SS_THUMB_GATE_ADDR == 0xFF0711L
               && SS_DSP_GATE_ADDR == 0xFF0712L && SS_SA1_GATE_ADDR == 0xFF0713L
               && SS_GSU_GATE_ADDR == 0xFF0714L && SRAM_IGMENU_GATE_ADDR == 0xFF0715L
               && SRAM_SS_SLOT_STATUS_ADDR == 0xFF0716L && SRAM_SRM_SLOT_STATUS_ADDR == 0xFF0717L
               && SS_OBC1_GATE_ADDR == 0xFF0718L && SS_SDD1_GATE_ADDR == 0xFF0719L
               && SRAM_CHEAT_MASTER_ADDR == 0xFF071AL && SRAM_SS_STAGED_SLOT_ADDR == 0xFF071BL
               && SRAM_PATCH_HDR_SEL_ADDR == 0xFF071CL && SRAM_LOAD_NACK_ADDR == 0xFF071DL
               && SRAM_EXPORT_RESULT_ADDR == 0xFF071EL && SS_CX4_GATE_ADDR == 0xFF071FL,
               "the $FF0710..$FF071F flag row is full: one owner per byte");
_Static_assert(SRAM_CHEAT_EDIT_ADDR >= 0xFF0800L && SRAM_CHEAT_EDIT_ADDR + CHEAT_EDIT_BYTES <= SRAM_SS_DIAG_ADDR,
               "CHEAT_EDIT (512 B) must sit between the $FF07xx gap and the savestate diagnostics at $FF0C00");
_Static_assert(SRAM_OVL_TIMING_ADDR >= SRAM_SS_DIAG_ADDR + SRAM_SS_DIAG_BYTES
               && SRAM_OVL_TIMING_ADDR + SRAM_OVL_TIMING_BYTES <= SRAM_CMD_ADDR,
               "the overlay timing probe (16 B) must sit after the savestate diagnostics and below SRAM_CMD");
_Static_assert(SRAM_MCU_ERR_TPL_ADDR >= SRAM_CMD_ADDR + 1 + SRAM_OVL_NAME_LEN
               && SRAM_MCU_ERR_TPL_ADDR + SRAM_MCU_ERR_TPL_BYTES <= SRAM_CMD_ADDR + 1 + SRAM_MCU_ERR_MSG_BYTES
               && SRAM_CMD_ADDR + 1 + SRAM_MCU_ERR_MSG_BYTES <= SRAM_MCU_STATUS_ADDR,
               "MCU_ERR_TPL (48 B) must sit inside the error message, after the overlay name, below MCU_STATUS");
_Static_assert(SRAM_CHEAT_YML_PATH_ADDR + 256 <= SRAM_MSU_PACK_ADDR && SRAM_MSU_PACK_ADDR + 256 <= SRAM_IPS_TEXT_ADDR,
               "the MSU-1 pack path (256 B) sits between the cheat .yml path and the patch list text");
_Static_assert(SRAM_IPS_SCRATCH_ADDR + 254L * 129L <= SRAM_MSUPACK_LIST_ADDR && SRAM_MSUPACK_LIST_ADDR + 0x8000L <= SRAM_DIR_ADDR,
               "the MSU-1 pack list (32 KB) sits between the patch scan scratch and the directory table");
_Static_assert(SRAM_CHEAT_TITLE_ADDR + 64 <= SRAM_CHEAT_YML_PATH_ADDR,
               "CHEAT_TITLE (64 B) must stay below CHEAT_YML_PATH");
_Static_assert(SRAM_CHEAT_TITLE_ADDR + 64 <= SRAM_CHEAT_YML_SRC_ADDR && SRAM_CHEAT_YML_SRC_ADDR + 12 <= SRAM_CHEAT_YML_PATH_ADDR,
               "CHEAT_YML_SRC (12 B) must sit between CHEAT_TITLE and CHEAT_YML_PATH");
_Static_assert(SRAM_CHEAT_LABELS_ADDR >= SRAM_MSU_PACK_ADDR + 256 && SRAM_CHEAT_LABELS_ADDR + 512 * 16 <= SRAM_CHEAT_LISTS_ADDR
               && SRAM_CHEAT_LISTS_END <= SRAM_IPS_TEXT_ADDR,
               "CHEAT_LABELS (8 KB) and CHEAT_LISTS must sit between the MSU-1 pack path and the patch list text");
_Static_assert(SRAM_CHEAT_NAMES_ADDR + 64 * 64 <= SRAM_MANUAL_GUIDES_ADDR,
               "CHEAT_NAMES (64 names x 64 B) must stay below MANUAL_GUIDES");
_Static_assert(SRAM_MANUAL_GUIDES_ADDR + 260 <= SRAM_SCRATCHPAD,
               "MANUAL_GUIDES (260 B) must stay below the scratchpad");
_Static_assert(SRAM_BROWSER_DIR_ADDR + 256 <= SRAM_BROWSER_FILE_ADDR,
               "BROWSER_DIR (256 B) must stay below BROWSER_FILE");
_Static_assert(SRAM_BROWSER_FILE_ADDR + 256 <= SRAM_EXPORT_PATH_ADDR,
               "BROWSER_FILE (256 B) must stay below EXPORT_PATH");
_Static_assert(SRAM_NOWPLAY_ADDR >= SRAM_EXPORT_NAME_ADDR + EXN_BYTES && SRAM_NOWPLAY_ADDR + 256 <= SRAM_GIFILE_ADDR,
               "NOWPLAY and the firmware's .pcm name after it sit between the export's name block and GIFILE");
_Static_assert(SRAM_EXPORT_NAME_ADDR >= SRAM_LFRIEND_ADDR + LFRIEND_SIZE && SRAM_EXPORT_NAME_ADDR + EXN_BYTES <= SRAM_GIFILE_ADDR
               && EXN_SHORTD + EXN_SHOW == EXN_BYTES && EXN_FULLD == EXN_SHORT + EXN_LEN,
               "the export's name block sits between LFRIEND and GIFILE");
_Static_assert(SRAM_EXPORT_PATH_ADDR + 256 <= SRAM_NSFPLAY_ADDR,
               "EXPORT_PATH (256 B) must stay below NSFPLAY");
_Static_assert(SRAM_NSFPLAY_ADDR + 128 <= SRAM_MODULE_STATUS,
               "NSFPLAY (128 B) must stay below MODULE_STATUS");
_Static_assert(SRAM_MODULE_STATUS + 1 <= SRAM_SAVES_ADDR,
               "MODULE_STATUS must stay below SAVES");
_Static_assert(SRAM_SAVES_ADDR + 296 <= SRAM_SAVES_FSIZE_ADDR && SRAM_SAVES_FSIZE_ADDR + 36 <= SRAM_IPS_LIST_ADDR,
               "SAVES (296 B) and its file sizes (36 B) must stay below IPS_LIST");
_Static_assert(SRAM_SAVES_FSIZE_ADDR + 36 <= SRAM_EXP_TITLE_ADDR && SRAM_EXP_TITLE_ADDR + SRAM_EXP_TITLE_LEN <= SRAM_IPS_LIST_ADDR,
               "EXP_TITLE must stay between the saves screen's file sizes and IPS_LIST");
_Static_assert(SRAM_WIFI_ADDR + 437 <= SRAM_NETBLK_ADDR,
               "the WiFi block (437 B) must stay below NETBLK");
_Static_assert(SRAM_NETBLK_ADDR + 512 <= SRAM_GAMEOPT_ADDR,
               "NETBLK (512 B) must stay below GAMEOPT");
_Static_assert(SRAM_NETBLK_ADDR + 512 <= SRAM_RADIO_ADDR && SRAM_RADIO_ADDR + 320 <= SRAM_GAMEOPT_ADDR,
               "RADIO_BLK (320 B) must sit between NETBLK and GAMEOPT");
_Static_assert(SRAM_NETBLK_ADDR + 512 <= SRAM_RA_SFX_ADDR && SRAM_RA_SFX_ADDR + 8 <= SRAM_RADIO_ADDR,
               "RA_SFX (8 B) must sit between NETBLK and RADIO_BLK");
_Static_assert(SRAM_NETBLK_ADDR + 512 <= SRAM_LPARM_ADDR && SRAM_LPARM_ADDR + 32 <= SRAM_RA_SFX_ADDR,
               "LPARM (32 B) must sit between NETBLK and RA_SFX");
_Static_assert(SRAM_LPARM_ADDR + 32 <= SRAM_LPX_ADDR && SRAM_LPX_ADDR + 8 <= SRAM_RA_SFX_ADDR,
               "LPX between LPARM and RA_SFX");
_Static_assert(SRAM_LP_KEEP3_ADDR >= SRAM_RIXS_END && SRAM_LP_KEEP3_ADDR + 516 <= SRAM_CLOUDIDX_ADDR
               && SRAM_LP_KEEP3_ADDR >= SRAM_SAVE_ADDR + 0x80000L,
               "map 3's LPK1 copy: above the SRAM chip's window and the BW-RAM, below CLOUDIDX");
_Static_assert(SRAM_ONB_WELCOME_ADDR + SRAM_ONB_WELCOME_MAX <= SRAM_ONB_SFX_ADDR
               && SRAM_ONB_SFX_ADDR + 0x40000L <= SRAM_DIR_ADDR,
               "the tour's effect window (256 KB) sits between the welcome clip and the directory listing");
_Static_assert(SRAM_LP_SAVE_ADDR == SRAM_MENU_SFX_ADDR, "the Link Play save (link_abi.h) is the effect window's start");
_Static_assert(SRAM_LP_SAVE_ADDR + 0x20000 <= 0xD00000L, "the Link Play save's window (128 KB) stays in the effect window $CC-$CF");
_Static_assert(SRAM_RADIO_ADDR + 320 <= SRAM_RADIO_DIAG_ADDR && SRAM_RADIO_DIAG_ADDR + 64 <= SRAM_GAMEOPT_ADDR,
               "RADIO_DIAG (64 B) must sit between RADIO_BLK and GAMEOPT");
_Static_assert(SRAM_RADIO_DIAG_ADDR + 64 <= SRAM_LINKTXT_ADDR && SRAM_LINKTXT_ADDR + 192 <= SRAM_GAMEOPT_ADDR,
               "LINKTXT (192 B) must sit between RADIO_DIAG and GAMEOPT");
_Static_assert(SRAM_LINKTXT_ADDR + 192 <= SRAM_LROOM_ADDR && SRAM_LROOM_ADDR + 448 <= SRAM_GAMEOPT_ADDR,
               "LROOM (448 B) must sit between LINKTXT and GAMEOPT");
_Static_assert(SRAM_LROOM_ADDR + 448 == SRAM_LPFP_ADDR && SRAM_LPFP_ADDR + 256 <= SRAM_GAMEOPT_ADDR,
               "LPFP (256 B) must follow LROOM and end before GAMEOPT");
_Static_assert(SRAM_GAMEOPT_ADDR + 168 <= SRAM_LASTGAME_FILE_ADDR,
               "GAMEOPT (168 B) must stay below LAST_GAME_FILE");
_Static_assert(SRAM_NSF_BK_SIZE >= 0x2800L + 256L * 4096,
               "the NSF backing store holds RAM + 256 banks (nsf.h)");
_Static_assert(SRAM_LPOLICY_ADDR >= SRAM_IPS_LIST_ADDR + 16 + 254 && SRAM_LPOLICY_ADDR + 256 <= SRAM_GIFILE_ADDR,
               "LPOLICY (256 B) must sit past the IPS list's flags and below GIFILE");
_Static_assert(SRAM_LFRIEND_ADDR >= SRAM_LPOLICY_ADDR + 256 && SRAM_LFRIEND_ADDR + LFRIEND_SIZE <= SRAM_GIFILE_ADDR,
               "LFRIEND must sit past LPOLICY and below GIFILE");
_Static_assert(SRAM_GIFILE_ADDR >= SRAM_IPS_LIST_ADDR + 16 + 254 && SRAM_GIFILE_ADDR + 272 <= SRAM_FAVORITEGAMES_ADDR,
               "GIFILE (272 B) must sit past the IPS list's flags and below the favorites mirror");
_Static_assert(SRAM_GAMEINFO_CRC_ADDR + 12 <= SRAM_GAMEINFO_DESCEXT_ADDR
               && SRAM_GAMEINFO_DESCEXT_ADDR + 2048 <= SRAM_GAMEINFO_TITLEX_ADDR
               && SRAM_GAMEINFO_TITLEX_ADDR + 128 <= SRAM_GAMEINFO_CRCCACHE_ADDR
               && SRAM_GAMEINFO_CRCCACHE_ADDR + 64 <= SRAM_CHEAT_NAMES_ADDR,
               "GI_CRC / GI_DESC_EXT (2048 B) / GI_TITLEX (128 B) / the CRC cache (64 B) must stay below CHEAT_NAMES");
_Static_assert(SRAM_SYSINFO_ADDR + 152 <= SRAM_LASTGAME_ADDR,
               "the sysinfo block (152 B) must stay below LAST_GAME");
_Static_assert(SRAM_WIFI_ADDR + 437 <= SRAM_LASTGAME_FILE_ADDR,
               "the WiFi block (437 B) must stay below LAST_GAME_FILE");
_Static_assert(SRAM_TRAINER_BITMAP_ADDR + TRAINER_BITMAP_BYTES <= SRAM_TRAINER_META_ADDR,
               "the trainer bitmap (16 KiB) must stay below the trainer meta block");
_Static_assert(SRAM_TRAINER_META_ADDR + TRAINER_META_BYTES <= SRAM_TRAINER_SNAP_LO_ADDR,
               "the trainer meta block must stay below the WRAM snapshot");
_Static_assert(SRAM_TRAINER_PINS_ADDR >= SRAM_TRAINER_META_ADDR + 0x100L
               && SRAM_TRAINER_PINS_ADDR + TRAINER_PINS_BYTES <= SRAM_FONT_ORIG_ADDR,
               "the trainer pin table must sit past the tab scratch and below the font copy");
_Static_assert(SRAM_TRAINER_SNAP_LO_ADDR + 0x10000L == SRAM_TRAINER_SNAP_HI_ADDR,
               "the two trainer snapshot banks must be adjacent and bank-aligned");
_Static_assert(SRAM_SS_THUMBS_ADDR >= SRAM_TRAINER_PINS_ADDR + 0x200L
               && SRAM_SS_THUMBS_ADDR + 4 * SS_THUMB_STRIDE <= SRAM_FONT_ORIG_ADDR
               && SS_THUMB_BYTES <= SS_THUMB_STRIDE,
               "the savestate thumbnails sit between the trainer's row buffer and the font copy");
_Static_assert(0xF00000L + SS_THUMB_BLOCK_OFF + SS_THUMB_BYTES <= 0xF41900L,
               "the STHM block stays below the renderer's scratch ($F41900..$F44FFF, snes/ssthumb.i65)");
_Static_assert(SRAM_FONT_ORIG_ADDR >= SRAM_TRAINER_META_ADDR + TRAINER_META_BYTES
               && SRAM_FONT_ORIG_ADDR + FONT_ORIG_BYTES <= SRAM_TRAINER_SNAP_LO_ADDR,
               "the pristine font copy must fit in the spare tail of the trainer bank");
_Static_assert(SRAM_THEME_BG_ADDR >= SRAM_FONT_ORIG_ADDR + FONT_ORIG_BYTES
               && SRAM_THEME_BG_ADDR + THEME_BG_BYTES <= SRAM_TRAINER_SNAP_LO_ADDR,
               "the theme background must fit in the spare tail of the trainer bank");
_Static_assert(SRAM_LPGAMES_ADDR >= SRAM_TRAINER_SNAP_LO_ADDR
               && SRAM_LPGAMES_ADDR + LPGAMES_BYTES <= SRAM_TRAINER_SNAP_HI_ADDR,
               "the menu's Link Play list lives in the trainer's (game-time) $7E snapshot bank");
_Static_assert(SRAM_PXMENU_ADDR >= SRAM_TRAINER_SNAP_HI_ADDR
               && SRAM_PXMENU_ADDR + PXMENU_BYTES <= SRAM_TRAINER_SNAP_HI_ADDR + 0x10000L,
               "the menu's cloud patches screens live in the trainer's (game-time) $7F snapshot bank");
_Static_assert(SRAM_TRAINER_SNAP_HI_ADDR + 0x10000L <= SRAM_SPC_DATA_ADDR,
               "the trainer snapshot must stay below the menu SPC data bank");
_Static_assert(SRAM_TRAINER_BITMAP_ADDR >= 0xF70000L + 0x30000L,
               "the trainer state must start at or above the end of init()'s mirror clear");

_Static_assert(SRAM_MANUAL_GUIDES_ADDR + 260 <= SRAM_FM_MARKS_ADDR
               && SRAM_FM_MARKS_ADDR + FM_MARKS_BYTES <= SRAM_FM_STAT_ADDR
               && SRAM_FM_STAT_ADDR + 256 <= SRAM_FM_NAME_ADDR
               && SRAM_FM_NAME_ADDR + 256 <= SRAM_FM_CLIPINFO_ADDR
               && SRAM_FM_CLIPINFO_ADDR + 8 <= SRAM_SCRATCHPAD,
               "the file manager's BSRAM blocks must stay in order between MANUAL_GUIDES and the scratchpad");
_Static_assert(SRAM_RIXS_ADDR >= SRAM_FM_CLIPINFO_ADDR + 8 && SRAM_RIXS_ADDR + RIXS_BYTES <= SRAM_SCRATCHPAD,
               "the ROM search's block sits after the file manager's, below the scratchpad");
_Static_assert(SRAM_BGPLAY_ADDR >= SRAM_RIXS_ADDR + RIXS_BYTES && SRAM_BGPLAY_ADDR + BGPLAY_BYTES <= SRAM_SCRATCHPAD,
               "the background audio's block sits after the ROM search's, below the scratchpad");
_Static_assert(SRAM_THEMEPV_ADDR >= SRAM_BGPLAY_ADDR + BGPLAY_BYTES && SRAM_THEMEPV_ADDR + THEMEPV_BYTES <= SRAM_SCRATCHPAD,
               "the theme preview's block sits after the background audio's, below the scratchpad");
_Static_assert(SRAM_THEMEPV_MENU_ADDR + THEMEPV_MENU_BYTES <= SRAM_THEMEPV_ADDR + THEMEPV_BYTES,
               "the menu's own bytes of the theme preview's block (its cloud list's state) fit in it");
_Static_assert(SRAM_RIXS_TAB_ADDR >= SRAM_FM_WORK_END && SRAM_RIXS_TAB_ADDR + 4 + 23L * 120 + 1 <= SRAM_RIXS_REC_ADDR
               && SRAM_RIXS_REC_ADDR + 512L * 120 <= SRAM_RIXS_END && SRAM_RIXS_END <= SRAM_CLOUDIDX_ADDR,
               "the ROM search's results (RIXS_MAX rows and records) sit between the file manager's PSRAM and CLOUDIDX");
_Static_assert(SRAM_FM_CLIP_ADDR >= SRAM_DIR_STRINGS_END && SRAM_FM_CLIP_END <= SRAM_FM_VIEW_ADDR
               && SRAM_FM_VIEW_ADDR + 2048L * 64 <= SRAM_FM_WORK_ADDR
               && SRAM_FM_WORK_END <= SUFAMI_SLOTB_SAVE_ADDR,
               "the file manager's PSRAM regions must stay above the directory strings and below $E80000");
_Static_assert(SRAM_CLOUDVER_ADDR >= SRAM_PATCHPIC_ADDR + 0x2000L && SRAM_CLOUDVER_ADDR + 0x1000L <= SRAM_PATCHLIST_ADDR,
               "CLOUDVER (4 KB) must sit after PATCHPIC and below PATCHLIST");
_Static_assert(SRAM_CVMENU_ADDR >= SRAM_LPGAMES_ADDR + LPGAMES_BYTES
               && SRAM_CVMENU_ADDR + CVMENU_BYTES <= SRAM_TRAINER_SNAP_HI_ADDR,
               "the saves screen's list of the cloud's copies must sit above the Link Play list, in the snapshot bank");
_Static_assert(SRAM_FRLIST_ADDR >= SRAM_CVMENU_ADDR + CVMENU_BYTES
               && SRAM_FRLIST_ADDR + FRLIST_BYTES <= SRAM_TRAINER_SNAP_HI_ADDR,
               "the friends' list sits above the saves screen's list, in the $7E snapshot bank");
_Static_assert(4 + FRLIST_ROWS * 23 + 1 <= 0x1000 && 0x1000 + FRLIST_ROWS * 128L == FRLIST_BYTES,
               "the friends' list: its table in $1000, then 160 records of 128 B");
_Static_assert(SRAM_MMLIST_ADDR >= SRAM_PXMENU_ADDR + PXMENU_BYTES && MMLIST_BYTES == LPGAMES_BYTES
               && SRAM_MMLIST_ADDR + MMLIST_BYTES <= SRAM_TRAINER_SNAP_HI_ADDR + 0x10000L,
               "the finding players' list sits above the cloud patches' screens, in the $7F snapshot bank");
_Static_assert(SRAM_PATCHPIC_ADDR >= SRAM_CLOUDIDX_ADDR + 0x8000L && SRAM_PATCHPIC_ADDR + 0x2000L <= SRAM_PATCHLIST_ADDR
               && SRAM_PATCHLIST_ADDR + 0x10000L <= SRAM_RALOOK_ADDR,
               "PATCHPIC and PATCHLIST must sit between CLOUDIDX and RALOOK");
_Static_assert(SRAM_THEMEPIC_ADDR == SRAM_PATCHLIST_ADDR + TPC_LIST_OFF && TPC_FILE + TPC_COV_LEN(TPC_PALS) <= TPC_SIZE,
               "THEMEPIC in THEMELIST's bank");
_Static_assert(SRAM_RALOOK_ADDR >= SRAM_CLOUDIDX_ADDR + 0x8000L && SRAM_RALOOK_ADDR + 0x10000L <= SRAM_SKIN_ADDR,
               "RALOOK (one bank) must sit above CLOUDIDX and below the theme");
/* SRAM_SDK_MB_ADDR (link_abi.h, sdk_abi.h): the game SDK's mailbox, the bank after RALOOK and below the
   skin's $F0; the game reaches it through $2BB2's $E0-$EF window (memory.c idreg_open). */
_Static_assert(SRAM_RALOOK_ADDR + 0x10000L <= SRAM_SDK_MB_ADDR && SRAM_SDK_MB_ADDR + 0x10000L <= SRAM_SKIN_ADDR
               && (SRAM_SDK_MB_ADDR >> 20) == 0xE,
               "the SDK mailbox: one bank of $E0-$EF of its own");
_Static_assert(SRAM_CLOUDIDX_ADDR >= SRAM_FM_WORK_END && SRAM_CLOUDIDX_ADDR >= SUFAMI_SLOTB_SAVE_ADDR
               && SRAM_CLOUDIDX_ADDR + 0x8000L <= SRAM_SKIN_ADDR,
               "CLOUDIDX (32 KB) must stay above the file manager's PSRAM and below the theme");
_Static_assert(SRAM_RALIST_ADDR >= SRAM_DIR_ADDR + 0x10000L && SRAM_RALIST_ADDR >= SRAM_PATCH_TOP
               && SRAM_RALIST_ADDR + 0x10000L <= 0xDF0000L,
               "RALIST (one bank) must stay above the directory table and below the host's capture area in $DF");

_Static_assert(SRAM_BSX_BASE_PACK_ADDR + SRAM_BSX_BASE_PACK_SIZE <= SRAM_BSX_PSRAM_ADDR
               && SRAM_BSX_PSRAM_ADDR + SRAM_BSX_PSRAM_SIZE <= SRAM_BSX_RADIO_ADDR
               && SRAM_BSX_RADIO_ADDR + SRAM_BSX_RADIO_SIZE <= SRAM_BSX_BIOS_ADDR
               && SRAM_BSX_BIOS_ADDR + SRAM_BSX_BIOS_SIZE <= SRAM_BSX_PAGE_ADDR
               && SRAM_BSX_PAGE_ADDR + SRAM_BSX_PAGE_SIZE <= SRAM_BSX_DL_RING_ADDR
               && SRAM_BSX_DL_RING_ADDR + SRAM_BSX_DL_RING_SIZE <= SRAM_BSX_DL_MBOX_ADDR
               && SRAM_BSX_DL_MBOX_ADDR + BSX_DL_MBOX_BYTES <= SRAM_BSX_DL_STATUS_ADDR
               && SRAM_BSX_DL_STATUS_ADDR + BSX_DL_STATUS_BYTES <= BS_PACK_ADDR + BS_PACK_SIZE,
               "the BS-X regions (pack, PSRAM, radio ring, BIOS, broadcast page, download ring, mailboxes) must stay in order inside their megabytes");
_Static_assert(SRAM_BSX_XLATE_ADDR >= SRAM_BSX_RADIO_ADDR
               && SRAM_BSX_XLATE_ADDR + SRAM_BSX_BIOS_SIZE <= SRAM_BSX_RADIO_ADDR + SRAM_BSX_RADIO_SIZE,
               "the BIOS copy of the BS-X translation must stay inside the radio's ring");
_Static_assert(BS_PACK_ADDR + BS_PACK_SIZE <= SRAM_NSF_BK_ADDR && SRAM_NSF_BK_ADDR < SRAM_DIRINDEX_ADDR,
               "the BS-X broadcast megabyte must stay below the menu-mode NSF and directory index regions");
_Static_assert(SRAM_BSX_DL_RING_ADDR + 0x8100L + 0x800L <= SRAM_BSX_DL_RING_ADDR + SRAM_BSX_DL_RING_SIZE,
               "the download prefix table (ring + 0x8100, 11-bit index) must fit in the ring");

/* address.v derives the Slot B window by ORing bit 19 into SAVERAM_ADDR: the two
   constants cannot drift apart without the FPGA and the MCU disagreeing. */
_Static_assert(SUFAMI_SLOTB_SAVE_ADDR == (SRAM_SAVE_ADDR | 0x80000L),
               "Sufami Slot B SaveRAM must be SRAM_SAVE_ADDR | bit19 (address.v)");
/* the GSU core's Link Play window is the same bit 19 over the save RAM's base, on another core */
_Static_assert(SRAM_LP_WIN_GSU_ADDR == (SRAM_SAVE_ADDR | 0x80000L) && SRAM_LP_WIN_GSU_ADDR == SRAM_SAVE_ADDR + SRAM_LP_WIN_GSU_BIAS,
               "the GSU core's Link Play window is SRAM_SAVE_ADDR | bit19 (address.v), the BIAS above $E00000");
_Static_assert(SRAM_LP_WIN_GSU_ADDR == SUFAMI_SLOTB_SAVE_ADDR,
               "the GSU core's Link Play window shares Slot B's PSRAM (never the same core)");

#endif
