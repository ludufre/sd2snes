/* sd2snes - SD card based universal cartridge for the SNES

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

   linkplay.h: the decisions of the Link Play mode (netblk.h, LPARM) and of the rooms' game
   (netblk.h, LROOM), apart from the memory and the card they are taken about: netblk.c and
   menucmd.c apply them, tests/host/linkplay_cli.c checks them.  No firmware include but the
   contract's.
*/

#ifndef LINKPLAY_H
#define LINKPLAY_H

#include <stdint.h>
#include "netblk.h"

/* Bytes of the ROM image summed, and of the save RAM filled, per turn of a game loop: a turn
   must stay short for the USB host and for what feeds the DAC (an MSU-1 track's buffer lasts
   11.6 ms; the PSRAM goes at about 0.7 MB/s, so a slice is about 3 ms). */
#define LP_CRC_SLICE 2048

/* The bytes of the next slice of a job with `left` bytes to go. */
static inline uint32_t lp_slice(uint32_t left) {
  return left > LP_CRC_SLICE ? LP_CRC_SLICE : left;
}

/* The flags of the block read at LPARM; 0 when no host wrote a block there.  A host of the
   first layout (version 1, 8 bytes) is taken as it always was: what v2 added (the shared save,
   LP_F_SAVE / LP_F_KEEP and the bytes from +8) counts only in a block of version 2 or later. */
static inline uint8_t lp_flags(const uint8_t *b) {
  if(b[LP_MAGIC] != 'L' || b[LP_MAGIC + 1] != 'P' || b[LP_VER] < LPARM_VERSION_MIN) return 0;
  return b[LP_VER] >= 2 ? b[LP_FLAGS] : b[LP_FLAGS] & (LP_F_ARM | LP_F_CRC);
}

static inline uint32_t lp_get32(const uint8_t *p) {
  return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* May a load in the mode stage this game's save (LP_F_SAVE)?  A battery, one RAM (not the two of
   a Sufami Turbo cart), and no more than the window holds -- and not Xeno Crisis (`xc`): the
   window (SRAM_LP_SAVE_ADDR, $CC0000) is inside the soft CPU's flash image there (xc.c), so its
   load answers LP_SV_NOSAVE and nothing is ever written over the game. */
static inline uint8_t lp_stageable(uint32_t sramsize, uint32_t ramsize, uint8_t sufami, uint8_t xc) {
  return sramsize && ramsize && ramsize <= LP_SAVE_MAX && !sufami && !xc;
}

/* Does the block `b` ask for the window to go to the RAM at this reset (LP_APPLY)?  A v2 host's
   request not carried out yet -- or carried out, while the session's KEEP is not latched (`keep`):
   until the session runs every reset starts the game from the window again, so a reset of the
   console between the host's request and its own (the button) cannot leave the game's writes in. */
static inline uint8_t lp_apply_due(const uint8_t *b, uint8_t keep) {
  return (lp_flags(b) & LP_F_ARM) && b[LP_VER] >= 2 && b[LP_APPLY] && (b[LP_APPLY] != b[LP_APPLY_DONE] || !keep);
}

/* At the way out of a game in the mode: does the session's RAM, of CRC32 `now`, go to the card?
   With the KEEP latched (`keep`, LP_KEEP_CRC `kept`), if the session changed it. */
static inline uint8_t lp_keep_due(uint8_t keep, uint32_t kept, uint32_t now) {
  return keep && now != kept;
}

/* The bytes of the ROM image a load left in PSRAM: the file's without its copier header
   (`file`).  NOT the size the cartridge is mapped with (`mapped`, the FPGA's ROM mask plus one,
   always a power of two): a 2.5 MB game is mapped as 4 MB, and what follows its image in PSRAM
   is whatever the loads before it left there.  The mapped size only bounds the sum, for the
   loads whose file is not one image from 0 (a combo's slots) or is unknown. */
static inline uint32_t lp_image_size(uint32_t file, uint32_t mapped) {
  return (file && file <= mapped) ? file : mapped;
}

/* What tells one loaded ROM image from another without reading it: the file's path and the
   image's size (FNV-1a over the path).  Never 0, which stands for "no image". */
static inline uint32_t lp_image_key(const uint8_t *path, uint32_t size) {
  uint32_t h = 0x811c9dc5u ^ size;
  while(*path) h = (h ^ *path++) * 0x01000193u;
  return h | 1;
}

/* May the CRC32 known for the image of key `known` (all of its `done` bytes summed) stand for
   the image just loaded?  Not for a patched one: the patch is not in the key. */
static inline uint8_t lp_crc_reuse(uint32_t known, uint32_t done, uint32_t key, uint32_t size, uint8_t patched) {
  return !patched && known == key && done >= size;
}

/* The bytes of the next slice of a sum that has `off` of `size` bytes behind it. */
static inline uint32_t lp_crc_slice(uint32_t size, uint32_t off) {
  return lp_slice(size - off);
}

/* Does the block `b` ask for a fill to start (again, from the top)?  Its LP_FILL_REQ moved
   past the LP_FILL_DONE answered, and is not the request being served (`req`, with `left`
   bytes to go): a request that moves in the middle of a fill starts over with its own byte,
   and only the last one is answered. */
static inline uint8_t lp_fill_start(const uint8_t *b, uint32_t left, uint8_t req) {
  return b[LP_FILL_REQ] != b[LP_FILL_DONE] && !(left && b[LP_FILL_REQ] == req);
}

/* The host is gone: no command since boot (heard 0), or none for `limit` ticks.  Signed: the
   stamp may be a tick ahead of the clock (usbint_last_heard). */
static inline uint8_t lp_host_gone(uint32_t heard, uint32_t now, uint32_t limit) {
  return !heard || (int32_t)(now - heard) >= (int32_t)limit;
}

/* A game in the mode goes on only while the block stays armed and its host is there. */
static inline uint8_t lp_must_leave(uint8_t flags, uint8_t host_gone) {
  return host_gone || !(flags & LP_F_ARM);
}

/* RetroAchievements on a load whose hooks and cheats are not staged (memory.c init: the xc core,
   whose soft CPU image covers that PSRAM).  No capture can run there either way; in the mode the
   GAME_START has to say so (NB_GF_RA_OFF), as ra_snap_reset does for every other core, or the
   host's RetroAchievements takes the game up while it loads and the session is refused. */
static inline uint8_t lp_unstaged_ra_off(uint8_t linkplay) {
  return linkplay != 0;
}

/* ---- The map (netblk.h, "Link Play", THE MAP: NB_H_LPMAP) ---- */

/* What the configured core is, for the map: one of the cores whose $2BB2 opens the windows on PSRAM
   at their own address, the GSU core (it says itself whether it has the map: the probe), a core
   whose BRAM the game reaches with FEAT_CMD_UNLOCK while the host's code lives in the ROM image
   (sa1; xc only when this load hooked the soft CPU's firmware, xc.c xc_lp_ready), or any other.
   netblk.c sorts the core files into these (lp_core_now). */
#define LP_CORE_OTHER   0
#define LP_CORE_IDENT   1
#define LP_CORE_GSU     2
#define LP_CORE_ROMBLOB 3

/* The probe: FPGA_CMD_CONFIG_READ of group 'L', index 0.  A GSU core built with the map (LPMAP)
   answers LP_PROBE_GSU; every other bitstream answers 0 to a group it does not know. */
#define LP_PROBE_GROUP 0x4C
#define LP_PROBE_INDEX 0
#define LP_PROBE_GSU   0x02

/* NB_LPMAP_* of a game on core class `core`, whose probe answered `probe` (read only on the GSU core). */
/* netblk.c: the map of the core the last game load configured (linkplay_core), NB_LPMAP_* */
uint8_t linkplay_map(void);

static inline uint8_t lp_map_kind(uint8_t core, uint8_t probe) {
  if(core == LP_CORE_IDENT) return NB_LPMAP_IDENT;
  if(core == LP_CORE_GSU && probe == LP_PROBE_GSU) return NB_LPMAP_GSU;
  if(core == LP_CORE_ROMBLOB) return NB_LPMAP_ROMBLOB;
  return NB_LPMAP_NONE;
}

/* Does the map have the $2BB2 register (NB_LPMAP_IDENT, NB_LPMAP_GSU)?  The others open the BRAM
   only with FEAT_CMD_UNLOCK, never by a cell the game could write (on map 3 the cell $1B2 is an
   ordinary BRAM byte): who opens the BRAM to a game (the identification block, memory.c
   idreg_open; linkplay_core's $2BB2 = 0) asks this, never "a map at all". */
static inline uint8_t lp_map_has_reg(uint8_t map) {
  return map == NB_LPMAP_IDENT || map == NB_LPMAP_GSU;
}

/* Does a game get FEAT_CMD_UNLOCK from the mode?  On map 3 (`map`, NB_LPMAP_ROMBLOB) in the mode
   (`on`): the host's service and the game's pads and gate are in the BRAM at $2A00-$2BFF.  Out of
   the mode a game of these cores runs as before.  The bit goes into romprops.fpga_features before
   init writes them, and every later write of the feature register (gameopt's live options, the
   MSU-1's) starts from what the FPGA holds, so it stays for the whole game. */
static inline uint8_t lp_map_unlock(uint8_t map, uint8_t on) {
  return on && map == NB_LPMAP_ROMBLOB;
}

/* The video mode the mode gives a game on a console whose SuperCIC is in pair mode: VIDMODE_AUTO
   (cfg.h; netblk.c asserts the two agree), the game's own region (load_set_features:
   cic_pair(romprops.region)).  Two consoles of a session run the same ROM, so in pair mode they
   run it alike whatever their users chose for it; and the firmware knows it in the menu, before
   the room is asked for, from the ROM's header (netblk_room_game). */
#define LP_VIDMODE_GAME 2

/* What the mode changes in a game's settings (cfg_t `c`, over the game's own options at
   linkplay_load): every field is a game option (gameopt.c), so the next load's gameopt_restore puts
   the globals back and config.yml never sees any of it.  The GSU's speed bit is fixed so that two
   consoles of a session run the GSU alike; the game's video mode so that NB_CAP2_PAL, published in
   the menu, is the one the game runs at (lp_cap2_pal). */
#define LP_MODE_CFG(c) do {                                                          \
    (c)->enable_ingame_hook = 0; (c)->enable_autosave = 0;                           \
    (c)->enable_autosave_msu1 = 0; (c)->gsu_speed = 0;                               \
    (c)->vidmode_game = LP_VIDMODE_GAME;                                             \
  } while(0)

/* The video standard of the ROM a room is asked for (netblk_room_game): its header's region, 0 =
   NTSC (60 Hz), 1 = PAL (50 Hz), as smc_id gives romprops.region; LP_REGION_NONE = no SNES ROM
   known (no SNES_CMD_LINK_GAME since the boot, or one that failed, or a file of another console). */
#define LP_REGION_NONE 0xff

/* NB_CAP2_PAL: the video standard the game of a session will run at.
   - The SuperCIC in pair mode (`pair`: the CIC state a game load tests, CIC_PAIR) sets it: in the
     mode that is the ROM's region (LP_VIDMODE_GAME), known for the ROM of the room (`region`).
   - Otherwise the console's own: what a menu that reports it (MENU_CAP_FEAT_VIDEO, `reports`) read
     at its boot ($213F bit 4 into ST_IS_PAL, `pal`).  An older menu does not: 0, as a 60 Hz one.
   In pair mode with no ROM known the menu's reading is all there is (a room always comes after a
   SNES_CMD_LINK_GAME, so a host never meets that case for a session). */
static inline uint8_t lp_cap2_pal(uint8_t pair, uint8_t region, uint8_t reports, uint8_t pal) {
  if(pair && region != LP_REGION_NONE) return region ? NB_CAP2_PAL : 0;
  return reports && pal ? NB_CAP2_PAL : 0;
}

/* NB_CAP2_LPGSU on this board (netblk.c nb_caps): the Mk.III's fpga_gsu.bi3 carries the map in its
   release (`mk2` = 0, nothing to look at: a bitstream file says nothing of itself until it is
   configured; an older file on the card shows as NB_H_LPMAP = 0 at the load); the Mk.II's only in
   fpga_gsulp.bit (`gsulp` = the file is on the card; the 3A's step 2: fpga_gsu.bit has no room). */
static inline uint8_t lp_cap2_gsu(uint8_t mk2, uint8_t gsulp) {
  return !mk2 || gsulp ? NB_CAP2_LPGSU : 0;
}

/* ---- Rooms (netblk.h, LROOM): the game SNES_CMD_LINK_GAME is told about ---- */

/* LR_CLASS_* of a file, by its name alone: the images a Link Play room can be for (a Super NES
   cartridge dump), the Game Boy ones (the link cable's kind), and everything else the browser
   launches (other consoles, minicarts, containers) or does not (no extension, a folder), which
   no room is for.  The extension is what follows the last dot of the leaf, in any case: its
   letters packed into a word, 0 when there is none or it is longer than four. */
#define LR_EXT(a, b, c)  ((uint32_t)(a) << 16 | (uint32_t)(b) << 8 | (uint32_t)(c))
static inline uint8_t lr_class(const char *path) {
  uint32_t k = 0;
  uint8_t n = 5;                                   /* letters taken; 5 = not in an extension */
  for(; *path; path++) {
    if(*path == '/') n = 5;
    else if(*path == '.') { k = 0; n = 0; }
    else if(n < 5) { k = k << 8 | (uint8_t)(*path | 32); n++; }
  }
  if(n > 4) k = 0;
  if(k == LR_EXT('s', 'f', 'c') || k == LR_EXT('s', 'm', 'c') || k == LR_EXT('s', 'w', 'c') || k == LR_EXT('f', 'i', 'g'))
    return LR_CLASS_SNES;
  if(k == LR_EXT(0, 'g', 'b') || k == LR_EXT('g', 'b', 'c')) return LR_CLASS_GB;
  return LR_CLASS_OTHER;
}

/* A raw Recents/Favorites entry is "<rom path>" or "<rom path>\t<patch name>": cuts it at the
   tab, so `entry` is the ROM's path, and says whether the tab was there (LR_GF_PATCH). */
static inline uint8_t lr_entry_cut(char *entry) {
  for(; *entry; entry++) if(*entry == '\t') { *entry = 0; return LR_GF_PATCH; }
  return 0;
}

/* ---- Rooms: the fingerprint SNES_CMD_LINK_FP reads (netblk.h, "Rooms": SNES_CMD_LINK_FP, LPFP) ---- */

/* The bytes of a copier header in front of a SNES ROM file of `size` bytes: 512 when size % 1024 is 512,
   the rule of the CRC32 a room is asked with (gameinfo.c, GI_CRC).  With the same rule on both sides,
   a file of a listed game's CRC32 holds that game's fingerprint at the offsets below. */
static inline uint32_t lr_fp_skip(uint32_t size) {
  return (size & 1023) == 512 ? 512 : 0;
}

/* Where the 4 bytes of header class `n` (LF_HDR_*) are in a file of `size` bytes, or 0 when the file is
   too short for them (no offset of a class is 0). */
static inline uint32_t lr_fp_at(uint32_t size, uint8_t n) {
  uint32_t at = lr_fp_skip(size) + LF_HDR_OFF(n);
  return at + 4 <= size ? at : 0;
}

#endif
