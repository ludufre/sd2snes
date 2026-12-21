/* The regions of a .thm, resident: the menu's effects are preloaded from the idle loop, which can
 * run while READDIR is using ptrcache, so this path must never load an overlay (ovl.h). The format
 * is in theme.c, the overlay that reads the rest. */
#include "config.h"
#include <string.h>
#include "uart.h"     /* printf(): see the note in uart.h -- every printf caller includes this */
#include "ff.h"
#include "fileops.h"
#include "cfg.h"
#include "theme.h"
#include "memory.h"
#include "msu1.h"

extern cfg_t CFG;

const char THEME_MAGIC[8] = { 'F','X','T','H','E','M','E','1' };

uint32_t theme_toc_len(const uint8_t *e) {
  return ((uint32_t)e[1] << 16) | ((uint32_t)e[3] << 8) | e[2];
}

/* Leave `f` open at the payload of `slot` in the .thm at `path`. 0 (and closed) when the
   file is not a theme or does not carry that slot. Takes the FIL because the effects
   preload runs on its own while file_handle may be in use. */
int theme_region_open(FIL *f, const char *path, uint8_t slot, uint32_t *len) {
  uint8_t e[16];
  UINT got;
  if(f_open(f, (const TCHAR*)path, FA_READ) != FR_OK) return 0;
  if(f_read(f, e, 16, &got) == FR_OK && got == 16 && !memcmp(e, "FXTHEME1", 8)
     && e[8] && e[8] <= THEME_VERSION && e[9] <= THEME_NREGIONS) {
    uint32_t off = 16 + (uint32_t)e[9] * 4;
    for(uint8_t n = e[9]; n; n--) {
      if(f_read(f, e, 4, &got) != FR_OK || got != 4) break;
      uint32_t l = theme_toc_len(e);
      if(e[0] == slot) {
        if(off + l > f->fsize || f_lseek(f, off) != FR_OK) break;
        *len = l;
        return 1;
      }
      off += l;
    }
  }
  f_close(f);
  return 0;
}

/* What the chosen theme brings, for those who read it at run time. The music (slot 14) and the
   effects (15-18) answer to separate switches: picking a .spc gives up only the theme's music. */
int theme_sound_open(FIL *f, uint8_t slot, uint32_t *len) {
  return (slot == THEME_SLOT_MUSIC ? CFG.theme_use_music : CFG.theme_use_sound)
         && CFG.skin_name[0] == '/'
         && theme_region_open(f, (const char*)CFG.skin_name, slot, len);
}

/* An effect of the chosen theme instead of the .pcm of that name. */
int theme_sfx_open(FIL *f, const char *name, uint32_t *len) {
  static const char *const sfx[4] = { "cursor", "confirm", "back", "error" };
  for(uint8_t i = 0; i < 4; i++) {
    if(strstr(name, sfx[i])) return theme_sound_open(f, THEME_SLOT_SFX + i, len);
  }
  return 0;
}

/* Open `path` into file_handle and read its `n`-byte header, which must start with
   the 8-byte `magic` and carry `ver` right after it. 0 (and the file closed) when
   the file is missing, short or not of that kind; the .thm and the .sfn share it. */
__attribute__((noinline)) int theme_open(const char *path, uint8_t *hdr, UINT n,
                                         const char *magic, uint8_t ver) {
  UINT got;
  file_open((const uint8_t*)path, FA_READ);
  if(!file_res) file_res = f_read(&file_handle, hdr, n, &got);
  if(file_res || got != n || memcmp(hdr, magic, 8) || !hdr[8] || hdr[8] > ver) {
    printf("theme: %s rejected\n", path);
    file_close();
    return 0;
  }
  return 1;
}

/* Open the .thm at `path` and read its header (16 B into `hdr`) and TOC (into `toc`, room
   for THEME_NREGIONS entries): what theme_apply checks before it touches the menu image.
   The number of regions with the file left open, or 0 (file closed) when it is not a theme
   this firmware applies -- magic, version, region count, a short TOC, or a payload that
   runs past the end of the file (a truncated .thm must not leave the menu half-themed). */
__attribute__((noinline)) uint8_t theme_open_toc(const char *path, uint8_t *hdr, uint8_t *toc) {
  UINT got;
  if(!theme_open(path, hdr, 16, THEME_MAGIC, THEME_VERSION)) return 0;
  uint8_t n = hdr[9];
  if(n && n <= THEME_NREGIONS) {
    file_res = f_read(&file_handle, toc, (UINT)n * 4, &got);
    if(!file_res && got == (UINT)n * 4) {
      uint32_t need = 16 + (uint32_t)n * 4;
      for(int r = 0; r < n; r++) need += theme_toc_len(toc + r * 4);
      if(need <= file_handle.fsize) return n;
    }
  }
  file_close();
  return 0;
}

int theme_font_tile(int t, uint32_t dst) {
  uint8_t tile[16], any = 0;
  UINT got;
  if(f_read(&file_handle, tile, sizeof(tile), &got) != FR_OK || got != sizeof(tile)) return 0;
  for(unsigned i = 0; i < sizeof(tile); i++) any |= tile[i];
  if(any || !((t >= 2 && t <= 15) || (t | 1) == 31 || (t >= 160 && t <= 176) || t >= 241))
    sram_writeblock(tile, dst, sizeof(tile));
  return 1;
}

uint8_t theme_pv;

void theme_pv_init(void) {
  sram_writeshort(0, SRAM_THEMEPV_ADDR + TPV_MAGIC);
  sram_writebyte(0, SRAM_THEMEPV_ADDR + TPV_STATE);
  sram_writebyte(0, SRAM_THEMEPV_ADDR + TPV_REOPEN);
}

static void theme_pv_xchg(uint8_t *mine, uint32_t at, uint16_t len) {
  uint8_t b[16];
  while(len) {
    uint16_t n = len < sizeof(b) ? len : sizeof(b);
    sram_readblock(b, at, n);
    sram_writeblock(mine, at, n);
    memcpy(mine, b, n);
    mine += n;
    at += n;
    len -= n;
  }
}

void theme_pv_swap(void) {
  if(!theme_pv) return;
  theme_pv_xchg(CFG.skin_name, SRAM_THEMEPV_ADDR + TPV_SAVED, sizeof(CFG.skin_name));
  theme_pv_xchg(&CFG.theme_use_font, SRAM_THEMEPV_ADDR + TPV_SAVED_FLAGS, 3);
  sram_writebyte('T', SRAM_THEMEPV_ADDR + TPV_MAGIC);
  sram_writebyte('P', SRAM_THEMEPV_ADDR + TPV_MAGIC + 1);
  sram_writebyte(TPV_ASK, SRAM_THEMEPV_ADDR + TPV_STATE);
}

int theme_pv_cmd(uint8_t op) {
  if(op == TPV_OP_PREVIEW) {
    char *path = (char *)file_lfn;
    uint8_t b[16 + THEME_NREGIONS * 4];
    sram_readblock(path, SRAM_THEMEPV_ADDR + TPV_PATH, sizeof(CFG.skin_name));
    path[sizeof(CFG.skin_name) - 1] = 0;
    if(path[0] != '/' || !theme_open_toc(path, b, b + 16)) {
      sram_writebyte(TPV_REFUSED, SRAM_THEMEPV_ADDR + TPV_STATE);
      return -1;
    }
    file_close();
    if(!theme_pv) {
      sram_writeblock(CFG.skin_name, SRAM_THEMEPV_ADDR + TPV_SAVED, sizeof(CFG.skin_name));
      sram_writeblock(&CFG.theme_use_font, SRAM_THEMEPV_ADDR + TPV_SAVED_FLAGS, 3);
    }
    uint8_t answer = sram_readbyte(SRAM_THEMEPV_ADDR + TPV_ANSWERS);
    CFG.theme_use_font = !!(answer & THEME_ANSWER_FONT);
    CFG.theme_use_sound = CFG.theme_use_music = !!(answer & THEME_ANSWER_SOUND);
    strncpy((char *)CFG.skin_name, path, sizeof(CFG.skin_name) - 1);
    CFG.skin_name[sizeof(CFG.skin_name) - 1] = 0;
    menu_sfx_forget();
    theme_pv = 1;
    return 1;
  }
  if(!theme_pv || (op != TPV_OP_KEEP && op != TPV_OP_REVERT)) return 0;
  theme_pv = 0;
  sram_writebyte(0, SRAM_THEMEPV_ADDR + TPV_STATE);
  if(op == TPV_OP_KEEP) {
    cfg_save();
    cfg_load_to_menu();
    return 0;
  }
  sram_readblock(CFG.skin_name, SRAM_THEMEPV_ADDR + TPV_SAVED, sizeof(CFG.skin_name));
  sram_readblock(&CFG.theme_use_font, SRAM_THEMEPV_ADDR + TPV_SAVED_FLAGS, 3);
  menu_sfx_forget();
  return 1;
}
