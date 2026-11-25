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
   a Sufami Turbo cart), and no more than the window holds. */
static inline uint8_t lp_stageable(uint32_t sramsize, uint32_t ramsize, uint8_t sufami) {
  return sramsize && ramsize && ramsize <= LP_SAVE_MAX && !sufami;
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
