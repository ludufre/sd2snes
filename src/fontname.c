/* sd2snes - a card file's or folder's name as the menu's font shows it. See fontname.h. */

#include <stdint.h>
#include "ff.h"
#include "fontname.h"

/* One code point at dst + n: the new length, or -1 when what it spells does not fit before
   the NUL (cap - 1).  *unknown counts the '?' of a character the font has nothing for. */
static int fn_put(uint8_t *dst, int n, int cap, uint32_t cp, int *unknown) {
  uint8_t b[3];
  int k = 1;
  if(cp < 0x80) {
    /* 1 passes: the hidden extension's mark (scan_dir), a terminator to the menu's printer */
    b[0] = cp == 1 ? 1 : cp < 0x20 ? '?' : cp == ';' ? ',' : (uint8_t)cp;
  } else if(cp - 0x300 < 0x70) {
    return n;                           /* a combining mark: the letter it decorates, bare */
  } else {
    k = gameinfo_font_cp(cp, b);
    if(k == 1 && b[0] == '?' && unknown) (*unknown)++;
  }
  if(n + k > cap - 1) return -1;
  for(int i = 0; i < k; i++) dst[n++] = b[i];
  return n;
}

int fontname_cp(uint8_t *dst, int cap, const char *src) {
  int n = 0, m;
  if(cap <= 0) return 0;
  for(const uint8_t *s = (const uint8_t *)src; *s; s++) {
    uint32_t cp = *s;
    if(cp >= 0x80) {
      cp = ff_convert((WCHAR)cp, 1);    /* the code page's byte -> Unicode (0: a hole in it) */
      if(!cp) cp = 0xFFFD;
    }
    if((m = fn_put(dst, n, cap, cp, 0)) < 0) break;
    n = m;
  }
  dst[n] = 0;
  return n;
}

int fontname_lfn(uint8_t *dst, int cap, const uint16_t *lfn, int *changed, int *unknown) {
  int n = 0, m;
  *changed = *unknown = 0;
  if(cap <= 0) return 0;
  for(; *lfn; lfn++) {
    uint32_t cp = *lfn;
    if(cp - 0xD800 < 0x800) {           /* a surrogate: a character past U+FFFF, no glyph */
      if(cp < 0xDC00 && lfn[1] - 0xDC00u < 0x400) lfn++;
      cp = 0xFFFD;
    }
    if(cp >= 0x80 || cp == ';') (*changed)++;
    if((m = fn_put(dst, n, cap, cp, unknown)) < 0) break;
    n = m;
  }
  dst[n] = 0;
  return n;
}

int fontname_plain(const char *src) {
  for(const uint8_t *s = (const uint8_t *)src; *s; s++)
    if(*s >= 0x80 || *s == ';') return 0;
  return 1;
}
