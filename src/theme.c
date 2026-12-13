/* sd2snes (ludufre fork) - menu THEME loader (MCU side). See theme.h.
 *
 * .thm format (little-endian), produced by utils/pack_theme.py:
 *     off  size  field
 *     0    8     magic  "FXTHEME1"
 *     8    1     version (1, or 2 when the theme has an animated background)
 *     9    1     N = number of regions
 *     10   2     flags  (bit0 = has logo; bit1 = outline off; bit2 = AA off,
 *                        see the font remap notes below)
 *     12   4     reserved
 *     16   N*4   TOC: per region { u8 slot ; u8 _rsv ; u16 length }
 *     ...        payload: region blobs concatenated in TOC order
 *
 * `slot` indexes the menu's _GFXPTR_ table (see snes/const.a65 gfxptr_info):
 *   0 font  1 logo_pal  2 hdma_math_src  3 hdma_bar_color_src  4 hdma_pal_src
 *   5 oam_data_l  6 oam_data_h  7 palette  8 logo_tiles
 * The table is read from the loaded menu PSRAM so this survives menu rebuilds;
 * only theme_slot_max (the per-region byte cap) is build-coupled.
 *
 * Version 2 adds the animated background of the menu body. Its four parts do not live in
 * the menu image: they go to SRAM_THEME_BG_ADDR, which the menu reads when it sets the
 * background up, and count only when all four are there.
 *   9 bg_pal (32)  10 bg_tiles (<=2048)  11 bg_map (2048)  12 bg_params (8)
 *
 * The catalog appends what a theme brings with it, after the visuals so theme_apply seeks over
 * it. None of it is extracted: it is read from the .thm whenever the menu needs it, so the
 * user's own files stay as they are and changing theme undoes everything.
 *   13 font (32 B mask + 4096 B of tiles, a .sfn without its header)  14 music (.spc)
 *   15-18 effects (MSU-1 .pcm: cursor, confirm, back, error)  19 picture for the menu's box (.cov)
 * Slot 20 is a look, so it is applied with the rest and the menu's box does not ask about it:
 *   20 gradient of the game info screen and the in-game menu (same format as slot 4, 55 B). A theme
 *      with a slot 4 and without this one uses its slot 4 on those two screens.
 * The TOC's reserved byte is bits 16-23 of the length: an .spc does not fit in 16 bits, and every
 * older .thm has it at 0.
 */

#include "config.h"
#include <string.h>
#include "uart.h"     /* printf(): see the note in uart.h -- every printf caller includes this */
#include "ff.h"
#include "fileops.h"
#include "memory.h"
#include "cfg.h"
#include "theme.h"
#include "psram_io.h"
#include "cover.h"
#include "msu1.h"
#include "snes.h"

extern cfg_t CFG;

static const char GFXPTR_MAGIC[8] = { '_','G','F','X','P','T','R','_' };
#define THEME_NSLOTS    9       /* _GFXPTR_ entries */
#define THEME_SLOT_BG   9
#define THEME_SLOT_MENU_GRAD  4
#define THEME_GRAD_LEN  55u     /* == theme_slot_max[THEME_SLOT_MENU_GRAD] */

/* The background's parts: slot - THEME_SLOT_BG -> offset and cap in SRAM_THEME_BG_ADDR. */
static const uint16_t theme_bg_off[4] = { 0x10, 0x40, 0x840, 0x04 };
static const uint16_t theme_bg_max[4] = { 32, 2048, 2048, 8 };

/* Font edge remaps: .thm header flags bit1/bit2 ask the MCU to edit the menu
   font's edge pixels, matching what the official editor does to the tiles it
   bakes into a menu.bin -- but WITHOUT the .thm carrying the font. The 2bpp
   font (slot 0) uses pixel value 1 = fill, 2 = the 1px outline ring, 3 = the
   anti-alias step between them:
     bit1 outline off: value 2 -> 0 (transparent), so the HDMA backdrop
                       gradient shows through where the ring was;
     bit2 AA off:      value 3 -> 1 (fill), so the glyph edge is hard.
   Both are applied to the PSRAM copy before the SNES runs its genfonts DMA;
   font.a65 and the ROM are untouched. Flags clear -> no-op.
   NB: the AA-off remap makes the edge hard regardless of the palette. The
   Theme Creator ALSO writes shade 0x03 as the group's own text colour for the
   same effect on firmware that predates this flag; the two agree, so a theme
   built either way looks the same here.

   The same two remaps are also user options (CFG.text_outline /
   CFG.text_antialias), and those apply with OR without a theme. The two sources
   compose by OR -- the user toggle only ever turns an edge OFF in addition to
   what the theme asked for, so a theme that wants no ring keeps its look even
   with the toggles left on. That is why the remap does NOT run inside
   theme_apply anymore: it is theme_font_edges() (called from main.c right after
   theme_apply) that combines the file flags published in theme_font_flags with
   the config, so the "no theme" path gets the toggles too. */
#define SLOT_FONT               0
#define THEME_FLAG_OUTLINE_OFF  0x0002u
#define THEME_FLAG_AA_OFF       0x0004u
#define THEME_FONT_LEN          0x1000u   /* 256 tiles x 16 B == snes/font.a65
                                             asset size == bytes genfonts DMAs.
                                             Kept in sync by pack_theme.py. */
#define THEME_MENU_SIZE         0x30000u  /* snes/Makefile MENU_SIZE (192 KB, 3 banks) */

/* Window of the loaded menu image scanned for the _GFXPTR_ magic. The table's
 * offset shifts with the menu layout: ~0x2EB1 in the old 128px-logo build, but
 * ~0x103C once the header logo went full-width (256px) and const.a65 was
 * reorganised. Start low enough to catch both -- the 8-byte magic won't false-
 * match in code/palette/tile data, and the scan stops at the first hit. */
#define THEME_GFXPTR_SCAN_START  0x0800
#define THEME_GFXPTR_SCAN_END    0x6000

/* Font edge flags of the theme that is live on the current menu image, i.e.
 * (flags & (OUTLINE_OFF|AA_OFF)) of the .thm theme_apply just finished applying.
 * Cleared at the top of every theme_apply so a theme that was removed, skipped
 * or that failed halfway can never leave stale flags behind for
 * theme_font_edges to OR in. */
static uint16_t theme_font_flags;

/* 1 once SRAM_FONT_ORIG_ADDR holds the pristine font of the menu image that is
   currently in PSRAM. Cleared by theme_apply (a fresh image, possibly with a
   different theme font, invalidates the copy). */
static uint8_t theme_font_orig_ok;

/* Per-slot byte cap == the region's size in the fork menu build. Writes are
 * clamped to this so a malformed/oversized theme can never overrun a region
 * into adjacent menu code. 0 == slot is never themed. Keep in sync with
 * utils/pack_theme.py SLOT_MAX. */
static const uint16_t theme_slot_max[THEME_NSLOTS] = {
  0,      /* 0 font (not themed)      */
  64,     /* 1 logo_pal               */
  19,     /* 2 hdma_math_src          */
  8,      /* 3 hdma_bar_color_src     */
  55,     /* 4 hdma_pal_src           */
  96,     /* 5 oam_data_l             */
  9,      /* 6 oam_data_h             */
  512,    /* 7 palette                */
  14336,  /* 8 logo_tiles (full-width 256x56) */
};

/* Stream `len` bytes from the open theme file, writing the first min(len,cap)
 * of them to PSRAM at `dest`. The full `len` is always consumed so the file
 * stays aligned for the next region (cap==0 -> consume only). Bounded by
 * file_buf; returns 1 on success, 0 on read error/short read.
 * The tail past `cap` is SEEKED over rather than read: theme_apply's atomicity
 * guard has already proven every region fits inside fsize, so the seek can
 * never land past EOF (which f_lseek would silently clamp instead of failing). */
static int theme_stream(uint32_t dest, uint32_t len, uint32_t cap) {
  uint32_t keep = (len > cap) ? cap : len;
  if(!psram_stream(&file_handle, dest, keep, 0)) return 0;
  if(len > keep) {
    file_res = f_lseek(&file_handle, file_handle.fptr + (len - keep));
    if(file_res) return 0;
  }
  return 1;
}

/* The header logo is 8bpp, char-base $300, laid out row-major (tile r*COLS+c)
 * over THEME_LOGO_ROWS rows. The full-width region is 32 cols/row; a legacy
 * (non-[full]) theme carries only the 16-col half. Row width is derived from the
 * region cap at runtime so it tracks the menu geometry (not re-hard-coded). */
#define THEME_SLOT_LOGO_TILES  8
#define THEME_LOGO_ROWS        7

/* Place a half-width (cap/2) legacy logo LEFT-ANCHORED in the full-width region:
 * per row, stream the theme's left 16 cols and blank the right 16 cols with
 * transparent (pixel 0 -> backdrop gradient) tiles. A plain linear copy would
 * re-flow the 16-wide rows into the 32-wide grid and scramble the logo. Reuses
 * theme_stream (bounded read+stage) and sram_memset (bounded fill). */
static int theme_stream_logo_left(uint32_t dest, uint32_t cap) {
  uint32_t row_full = cap / THEME_LOGO_ROWS;   /* 2048: one 32-col row */
  uint32_t row_half = row_full / 2;            /* 1024: 16-col half     */
  for(uint32_t r = 0; r < THEME_LOGO_ROWS; r++) {
    uint32_t rowdst = dest + r * row_full;
    if(!theme_stream(rowdst, row_half, row_half)) return 0;  /* left: theme */
    sram_memset(rowdst + row_half, row_half, 0);             /* right: blank */
  }
  return 1;
}

/* Locate "_GFXPTR_" in the loaded menu PSRAM and read its THEME_NSLOTS word
 * pointers (16-bit bank-$C0 offsets) into gfxptr[]. Also reads the byte after
 * the 9 words (`.byt ^font` in snes/const.a65) into *font_bank -- slot 0 (font)
 * lives in bank $C1, so its .word alone can't carry the bank. Past it, "GI" and the
 * word of the game info gradient, into *gi_grad (0 in an image without them, the tour).
 * Returns 1 on ok. */
static int theme_read_gfxptr(uint16_t gfxptr[THEME_NSLOTS], uint8_t *font_bank, uint16_t *gi_grad) {
  uint8_t buf[512];
  const uint32_t step = sizeof(buf) - 8;   /* overlap so the magic isn't split */
  for(uint32_t off = THEME_GFXPTR_SCAN_START; off < THEME_GFXPTR_SCAN_END; off += step) {
    sram_readblock(buf, SRAM_MENU_ADDR + off, sizeof(buf));
    for(uint32_t i = 0; i + 8 <= sizeof(buf); i++) {
      if(!memcmp(buf + i, GFXPTR_MAGIC, 8)) {
        uint8_t words[THEME_NSLOTS * 2 + 1 + 4];   /* 9 words + font bank byte + "GI" + word */
        sram_readblock(words, SRAM_MENU_ADDR + off + i + 8, sizeof(words));
        for(int k = 0; k < THEME_NSLOTS; k++)
          gfxptr[k] = (uint16_t)words[k * 2] | ((uint16_t)words[k * 2 + 1] << 8);
        *font_bank = words[THEME_NSLOTS * 2];  /* .byt ^font after the 9 words */
        {
          const uint8_t *g = words + THEME_NSLOTS * 2 + 1;
          *gi_grad = (g[0] == 'G' && g[1] == 'I') ? (uint16_t)g[2] | ((uint16_t)g[3] << 8) : 0;
        }
        return 1;
      }
    }
  }
  return 0;
}

/* Font edge remap: the menu font is 2bpp, each 8x8 tile = 8 rows of
 * [low-plane byte, high-plane byte]; pixel value = (high<<1)|low. Only the
 * high plane is touched, so every pixel keeps its low bit:
 *   high &= ~low  ->  value 3 (high=1,low=1) becomes 1 (fill)        [AA off]
 *   high &=  low  ->  value 2 (high=1,low=0) becomes 0 (transparent) [ring off]
 * Values 0 and 1 have high=0 already and survive both. Applying both leaves
 * high = 0 throughout: ring gone, AA folded into the fill -- exactly what the
 * official editor's antiAlias() produces with both boxes unchecked.
 * One pass over the whole THEME_FONT_LEN font: read from `src`, stash the bytes
 * untouched at `save` when that is non-zero, then apply the requested remaps and
 * write the result to `dst`. dst == src remaps in place; src == the pristine copy
 * rebuilds from scratch, which is what makes an edge that was removed come back.
 * Chunked to keep the stack small; the buffer size is even so [low,high] pairs
 * never straddle a chunk boundary. */
static __attribute__((noinline))
void theme_font_pass(uint32_t dst, uint32_t src, uint32_t save,
                     int aa_off, int outline_off) {
  uint8_t buf[512];
  uint32_t rp = src, wp = dst, sp = save, remaining = THEME_FONT_LEN;
  while(remaining) {
    uint16_t chunk = (remaining > sizeof(buf)) ? (uint16_t)sizeof(buf)
                                               : (uint16_t)remaining;
    sram_readblock(buf, rp, chunk);
    if(save) sram_writeblock(buf, sp, chunk);
    for(uint16_t i = 0; i + 1 < chunk; i += 2) {
      uint8_t lo = buf[i], hi = buf[i + 1];
      if(aa_off)      hi &= (uint8_t)~lo;   /* AA step   -> fill        */
      if(outline_off) hi &= lo;             /* ring      -> transparent */
      buf[i + 1] = hi;
    }
    sram_writeblock(buf, wp, chunk);
    rp += chunk;
    wp += chunk;
    sp += chunk;
    remaining -= chunk;
  }
}

/* theme_open and theme_open_toc, the checks a .thm/.sfn passes before anything is applied or
   stored, are resident (themereg.c): card overlay 1 has no room for them. */

static int theme_is_sfn(const char *path);
static int theme_sfn_ok(const char *path);

/* The music of the chosen theme on the SPC staging area; 1 when it is there. */
int theme_music_load(void) {
  FIL f;
  uint32_t len, base;
  if(!theme_sound_open(&f, THEME_SLOT_MUSIC, &len)) return 0;
  base = f.fptr;
  f_close(&f);
  return load_spc_region(CFG.skin_name, base, len, SRAM_SPC_DATA_ADDR, SRAM_SPC_HEADER_ADDR) != 0;
}

/* The menu is about to ask about the .thm at `path`: publish what it brings and stage its
   picture where the covers go. No picture is an answer too: the box opens without one. */
void theme_info(const char *path) {
  uint8_t mask = 0, b[16 + THEME_NREGIONS * 4];
  uint32_t off, cov_off = 0;
  int sfn = theme_is_sfn(path);
  uint8_t n = sfn ? 0 : theme_open_toc(path, b, b + 16);
  /* THEME_INFO_BAD: the file is refused (theme_pick would not store it), so the menu
     can say so instead of asking about it */
  uint8_t bad = n ? 0 : !(sfn && theme_sfn_ok(path));
  /* theme_open read the first bytes before it refused them: an official firmware's .skin
     starts with its first chunk's "SNS" (snes/skin-format.md upstream) */
  if(bad && !sfn && !memcmp(b, "SNS", 3)) bad = THEME_INFO_SKIN;
  if(n) {
    file_close();
    off = 16 + (uint32_t)n * 4;
    for(const uint8_t *e = b + 16; n; n--, e += 4) {
      if(e[0] == THEME_SLOT_FONT) mask |= THEME_HAS_FONT;
      else if(e[0] >= THEME_SLOT_MUSIC && e[0] < THEME_SLOT_PREVIEW) mask |= THEME_HAS_SOUND;
      else if(e[0] == THEME_SLOT_PREVIEW) cov_off = off;
      off += theme_toc_len(e);
    }
  }
  if(cov_off && load_cover_region(path, cov_off, SRAM_COVER_ADDR)) mask |= THEME_HAS_PICTURE;
  else load_cover_region(NULL, 0, SRAM_COVER_ADDR);
  uint8_t info[4] = { mask, THEME_INFO_MAGIC[0], THEME_INFO_MAGIC[1], bad };
  sram_writeblock(info, SRAM_COVER_ADDR + THEME_INFO_OFF, sizeof(info));
}

/* noinline: under LTO this is inlined into its single caller and its path buffer
   would sit in that caller's frame for the whole menu loop, under every call chain. */
void __attribute__((noinline)) theme_apply(void) {
  const char *skin = (const char*)CFG.skin_name;
  /* Every exit below leaves the font untouched, so start from "no theme flags":
     theme_font_edges then sees the user toggles only. */
  theme_font_flags = 0;
  /* ...and from "no pristine copy": this is a fresh menu image, so whatever
     SRAM_FONT_ORIG_ADDR holds belongs to the previous one. */
  theme_font_orig_ok = 0;
  /* ...and from "no background": the magic goes back only once a theme's four parts are in */
  sram_memset(SRAM_THEME_BG_ADDR, 4, 0);
  /* skin_name holds the FULL SD path of the chosen .thm (captured from the
     browser selection, so themes can live in any visible folder). Anything not
     an absolute path -- empty, or the "sd2snes.skin" sentinel -- means
     "no theme / baked-in default look". */
  if(skin[0] != '/') return;

  uint8_t hdr[16];
  uint8_t toc[THEME_NREGIONS * 4];
  /* header, region count, TOC and the atomicity guard (the full payload up front, so a
     .thm truncated after the header can't leave the live menu half-themed): theme_open_toc,
     the same check that keeps theme_pick from storing a file this would refuse */
  uint8_t n = theme_open_toc(skin, hdr, toc);
  if(!n) return;
  uint16_t flags = (uint16_t)hdr[10] | ((uint16_t)hdr[11] << 8);

  uint16_t gfxptr[THEME_NSLOTS];
  uint8_t  font_bank = 0;
  uint16_t gi_grad = 0;
  if(!theme_read_gfxptr(gfxptr, &font_bank, &gi_grad)) {
    printf("theme: _GFXPTR_ not found in menu image\n");
    file_close();
    return;
  }

  uint8_t bg_parts = 0;
  uint8_t has_menu_grad = 0, has_gi_grad = 0;
  for(int r = 0; r < n; r++) {
    uint8_t  slot = toc[r * 4];
    uint32_t len  = theme_toc_len(toc + r * 4);
    if(slot >= THEME_SLOT_BG && slot < THEME_SLOT_BG + 4) {
      uint8_t  k   = slot - THEME_SLOT_BG;
      uint32_t dst = SRAM_THEME_BG_ADDR + theme_bg_off[k];
      /* tiles shorter than the region: the rest blank, so a cell past the theme's shows nothing */
      if(len < theme_bg_max[k]) sram_memset(dst + len, theme_bg_max[k] - len, 0);
      if(!theme_stream(dst, len, theme_bg_max[k])) { file_close(); return; }
      bg_parts |= 1 << k;
      continue;
    }
    if(slot == THEME_SLOT_GAME_GRAD) {
      if(!theme_stream(SRAM_MENU_ADDR + gi_grad, len, gi_grad ? THEME_GRAD_LEN : 0)) { file_close(); return; }
      has_gi_grad = 1;
      continue;
    }
    if(slot == THEME_SLOT_MENU_GRAD) has_menu_grad = 1;
    uint16_t cap  = (slot < THEME_NSLOTS) ? theme_slot_max[slot] : 0;
    if(cap == 0 || gfxptr[slot] == 0) {
      /* unknown/unthemable slot: consume payload, keep file aligned */
      if(!theme_stream(0, len, 0)) { file_close(); return; }
      continue;
    }
    /* legacy half-width logo (len == cap/2) on a full-width region: render it
       left-anchored instead of letting a linear copy scramble it. */
    if(slot == THEME_SLOT_LOGO_TILES && (uint32_t)len * 2 == cap) {
      if(!theme_stream_logo_left(SRAM_MENU_ADDR + gfxptr[slot], cap)) {
        printf("theme: logo stream error\n");
        file_close();
        return;
      }
      continue;
    }
    if(!theme_stream(SRAM_MENU_ADDR + gfxptr[slot], len, cap)) {
      printf("theme: stream error slot %u\n", slot);
      file_close();
      return;
    }
  }

  /* A theme made before slot 20 keeps its gradient on the game info screen and in the in-game menu. */
  if(has_menu_grad && !has_gi_grad && gi_grad) {
    uint8_t grad[THEME_GRAD_LEN];
    sram_readblock(grad, SRAM_MENU_ADDR + gfxptr[THEME_SLOT_MENU_GRAD], sizeof(grad));
    sram_writeblock(grad, SRAM_MENU_ADDR + gi_grad, sizeof(grad));
  }

  /* Font edge remaps (flags bit1 outline-off / bit2 AA-off) are NOT done here:
     they have to compose with the user toggles, which also apply when there is
     no theme at all. Publish what this file asked for and let theme_font_edges
     (main.c, right after us) do the single remap pass. Published only on the
     success path, so a theme that bailed halfway leaves the flags at 0. */
  theme_font_flags = flags & (THEME_FLAG_OUTLINE_OFF | THEME_FLAG_AA_OFF);

  /* "TBG1": the theme's background; "TBG0": a theme without one, made for the plain
     gradient (the menu shows no background, not its built-in one) */
  {
    static const uint8_t magic[4] = { 'T', 'B', 'G', '1' };
    uint8_t m[4];
    memcpy(m, magic, 4);
    if(bg_parts != 0x0f) m[3] = '0';
    sram_writeblock(m, SRAM_THEME_BG_ADDR, 4);
  }

  file_close();
  printf("theme: applied %s\n", skin);
}

/* What the last theme_font_edges() actually put into the PSRAM font, so the menu
   can be reloaded when the user flips a toggle: the remap is destructive and only
   a fresh menu image can bring an edge back. Bit0 = AA off, bit1 = outline off. */
static uint8_t theme_font_applied;

/* One edge, resolved: the option is tri-state (0 follow the theme, 1 force the edge
   ON, 2 force it OFF) rather than a bool, because the remap can only ever REMOVE an
   edge. With a plain on/off the theme had to win -- a .thm asking for outline-off
   left the "on" setting doing nothing visible, which reads as a broken option.
   Returns 1 when the edge has to be remapped away. */
static uint8_t theme_edge_off(uint8_t mode, uint16_t theme_flag) {
  if(mode == TEXT_EDGE_OFF) return 1;
  if(mode == TEXT_EDGE_ON)  return 0;
  return theme_flag ? 1 : 0;              /* TEXT_EDGE_THEME */
}

/* The effective remap state, as the two bits above. */
static uint8_t theme_font_wanted(void) {
  uint8_t w = 0;
  if(theme_edge_off(CFG.text_antialias_mode, theme_font_flags & THEME_FLAG_AA_OFF))      w |= 1;
  if(theme_edge_off(CFG.text_outline_mode,   theme_font_flags & THEME_FLAG_OUTLINE_OFF)) w |= 2;
  return w;
}

int theme_font_edges_stale(void) {
  return theme_font_wanted() != theme_font_applied;
}

/* Resolve the PSRAM address of the menu font, 0 if it cannot be trusted. */
static __attribute__((noinline)) int theme_font_locate(uint32_t *font_addr) {
  /* theme_apply's own scan is local to it and does not run at all when there is
     no theme, so redo it here through the same helper. */
  uint16_t gfxptr[THEME_NSLOTS];
  uint8_t  font_bank = 0;
  uint16_t gi_grad;
  if(!theme_read_gfxptr(gfxptr, &font_bank, &gi_grad)) {
    printf("theme: _GFXPTR_ not found in menu image\n");
    return 0;
  }
  /* The font is in bank $C1 (the menu; $C2 in the tour, whose $C1 is full) but
     gfxptr[SLOT_FONT] only carries the low word, so add the bank byte from the
     _GFXPTR_ table -- that byte is also what tells a menu with the ABI from an old
     one. Don't test gfxptr[SLOT_FONT] != 0 as a guard: the font sits at offset 0,
     so zero is its real address (that test used to skip the remap on every build). */
  if(font_bank < 0xC0 || font_bank > 0xC2) return 0;
  *font_addr = SRAM_MENU_ADDR
             + (((uint32_t)(font_bank - 0xC0)) << 16)
             + gfxptr[SLOT_FONT];
  return (*font_addr + THEME_FONT_LEN <= SRAM_MENU_ADDR + THEME_MENU_SIZE);
}

void theme_font_edges(void) {
  /* Compose the two sources by OR: the toggle only ever removes an edge on top
     of what the theme asked for (see the font remap notes above). */
  uint8_t  wanted = theme_font_wanted();
  uint32_t font_addr;
  int aa_off      = wanted & 1;
  int outline_off = wanted & 2;
  /* Nothing wanted and nothing ever remapped -> the font in PSRAM is still the
     pristine one, so don't even scan for _GFXPTR_. This is the default state
     (both options on "theme", no theme flags), so the no-theme path costs nothing. */
  if(!wanted && !theme_font_orig_ok) { theme_font_applied = 0; return; }
  /* Record the state up front: whatever this call ends up doing (including the
     bail-outs below), the font in PSRAM is the one this menu image was loaded
     with, and that is what a later stale check has to compare against. */
  theme_font_applied = wanted;
  if(!theme_font_locate(&font_addr)) return;
  if(theme_font_orig_ok) {
    /* Rebuild from the pristine copy. This is the whole point of keeping one:
       the remap only clears bits, so bringing an edge back -- or swapping which
       of the two is gone -- is impossible from the remapped font. Also covers
       wanted == 0, where the pass is a plain restore. */
    theme_font_pass(font_addr, SRAM_FONT_ORIG_ADDR, 0, aa_off, outline_off);
  } else {
    /* First remap for this menu image: the font is still untouched, so capture
       it on the way through instead of paying a second pass for it. */
    theme_font_pass(font_addr, font_addr, SRAM_FONT_ORIG_ADDR, aa_off, outline_off);
    theme_font_orig_ok = 1;
  }
}

/* .sfn: a menu font on its own, picked in the browser like a .thm.  Format:
 *     off  size  field
 *     0    8     magic "SD2SFNT1"
 *     8    1     version (=SFN_VERSION)
 *     9    7     reserved
 *     16   32    mask: bit (t & 7) of byte (t >> 3) set = the file brings tile t
 *     48   4096  the 256 tiles, 2bpp x 16 B, in snes/font.a65 order
 * Written over the font of the just-loaded menu image in PSRAM (menu and tour), so it
 * costs no memory of its own.  The mask is what keeps a font drawn against another
 * build from repainting the icons, window borders and control codes: utils/pack_font.py
 * sets only the text tiles unless told otherwise. */
static const char SFN_MAGIC[8] = { 'S','D','2','S','F','N','T','1' };
#define SFN_VERSION   1
#define SFN_HDR_LEN   48
#define SFN_TILE_LEN  16

void theme_font_file(void) {
  const char *path = (const char*)CFG.font_name;
  uint32_t font_addr, len = 0;
  uint8_t hdr[SFN_HDR_LEN];
  const uint8_t *mask = hdr + 16;
  UINT got;
  /* the theme's own font first: it was asked for after any .sfn (picking one turns this off) */
  int embedded = CFG.theme_use_font && CFG.skin_name[0] == '/'
                 && theme_region_open(&file_handle, (const char*)CFG.skin_name, THEME_SLOT_FONT, &len);
  if(!theme_font_locate(&font_addr)) { if(embedded) file_close(); return; }
  if(embedded) {
    mask = hdr;
    if(len < 32 + THEME_FONT_LEN || f_read(&file_handle, hdr, 32, &got) != FR_OK || got != 32) {
      file_close();
      embedded = 0;
      mask = hdr + 16;
    }
  }
  if(!embedded) {
    if(path[0] != '/') return;
    if(!theme_open(path, hdr, sizeof(hdr), SFN_MAGIC, SFN_VERSION)) return;
  }
  /* the whole body up front, like theme_apply: a short file never leaves half a font */
  if(embedded || file_handle.fsize >= SFN_HDR_LEN + THEME_FONT_LEN) {
    /* a tile the mask leaves out is skipped (theme_stream with cap 0 seeks past it) */
    for(int t = 0; t < 256; t++) {
      uint32_t dst = font_addr + (uint32_t)t * SFN_TILE_LEN;
      if((mask[t >> 3] >> (t & 7)) & 1) {
        if(!theme_font_tile(t, dst)) break;
      } else if(!theme_stream(dst, SFN_TILE_LEN, 0)) break;
    }
  }
  file_close();
  /* the font in PSRAM is a new one: theme_font_edges has to capture it as the pristine copy */
  theme_font_orig_ok = 0;
}

static void theme_set_str(uint8_t *dst, const char *name, const char *none) {
  /* strncpy for the zero padding: the whole cfg_t goes to the shared BSRAM,
     tail included (see CK_STR in cfg.c). */
  strncpy((char*)dst, (name && name[0]) ? name : none, sizeof(CFG.skin_name) - 1);
  dst[sizeof(CFG.skin_name) - 1] = 0;   /* every CK_STR field has this length (cfg.c) */
  cfg_save();
}

void font_select(const char *name) {
  CFG.theme_use_font = 0;
  theme_set_str(CFG.font_name, name, "");
}

void theme_clear(int font) {
  if(font) font_select(NULL);
  else theme_select(NULL);
}

static int theme_is_sfn(const char *path) {
  const char *ext = strrchr(path, '.');
  return ext && !strcasecmp(ext + 1, "SFN");
}

/* 1 when theme_font_file would apply the .sfn at `path`: its header and the whole body */
static int theme_sfn_ok(const char *path) {
  uint8_t hdr[SFN_HDR_LEN];
  if(!theme_open(path, hdr, sizeof(hdr), SFN_MAGIC, SFN_VERSION)) return 0;
  int ok = file_handle.fsize >= SFN_HDR_LEN + THEME_FONT_LEN;
  file_close();
  return ok;
}

int theme_pick(const char *name) {
  int sfn = theme_is_sfn(name);
  if(sfn) {
    if(!theme_sfn_ok(name)) return -1;
    font_select(name);
    return 0;
  }
  {
    /* a file theme_apply would refuse (an official firmware's .skin, a truncated or
       damaged .thm) is not stored: the theme in use stays, and nothing is saved */
    uint8_t b[16 + THEME_NREGIONS * 4];
    if(!theme_open_toc(name, b, b + 16)) return -1;
    file_close();
  }
  /* the answers of the box the menu showed (a .sfn never gets one); one for both the
     theme's music and its effects.  theme_select drops the effects cache before anything
     reads it again, and its cfg_save stores these with the path. */
  uint8_t answer = snescmd_readbyte(SNESCMD_MCU_PARAM + 8);
  CFG.theme_use_font = !!(answer & THEME_ANSWER_FONT);
  CFG.theme_use_sound = CFG.theme_use_music = !!(answer & THEME_ANSWER_SOUND);
  theme_select(name);
  return 0;
}

void theme_select(const char *name) {
  theme_set_str(CFG.skin_name, name, THEME_DEFAULT);
  menu_sfx_forget();   /* the cache outlives the reload and would keep the old theme's effects */
}
