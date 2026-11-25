/* sd2snes - a card file's or folder's name as the menu's font shows it.
 *
 * The name the firmware gets from FatFs, and hands back to it, is in FatFs's code page
 * (CP1252, ffconf.h), or it is the 8.3 short name when the long one holds a character
 * CP1252 does not have.  That byte string IS the path: the menu's working folder, the
 * lists of recent and favorite games, every sidecar's stem.  The menu's font is another
 * code page (snes/utils/build_const.py ACCENTS: 0xE9 there is not 'e' with an acute), so
 * printed as it is a name shows the wrong letters.  These turn a name into the font's codes
 * for DISPLAY only; the path never changes.
 *
 * A character the font has a glyph for gets it; one it has not is spelled with a look-alike
 * or with plain ASCII (gameinfo_font_cp, the Ficha's table: Cyrillic homoglyphs, typography),
 * '?' otherwise.  A combining mark (U+0300..U+036F, a decomposed accent) is dropped: the
 * letter shows bare.  The font has no ';' glyph: it shows as ','.  No CJK: the browser has
 * no glyph cache for arbitrary ideographs, each one is a '?'.
 *
 * Free of firmware headers but ff.h (ff_convert, the code page's table), so the host test
 * (tests/host/run_fontname.sh) builds it with the real FatFs tables. */
#ifndef FONTNAME_H
#define FONTNAME_H

#include <stdint.h>

/* src (FatFs's code page, NUL-terminated) -> dst in the font's codes, at most cap - 1 bytes
   and a NUL; what one character spells is never cut.  A byte 1 (the browser's hidden
   extension, scan_dir) passes as it is.  Returns the length. */
int fontname_cp(uint8_t *dst, int cap, const char *src);

/* lfn (FatFs's UTF-16 long name, NUL-terminated) -> dst, the same rules.  *changed = how many
   characters show as something else than their own byte would (not ASCII, or ';'),
   *unknown = how many of them became '?'.  Returns the length. */
int fontname_lfn(uint8_t *dst, int cap, const uint16_t *lfn, int *changed, int *unknown);

/* 1 when src (FatFs's code page) prints as it is: plain ASCII without ';' */
int fontname_plain(const char *src);

/* The menu font's codes for a code point >= 0x80 (gameinfo.c, the Ficha's table, no CJK):
   1..3 bytes into out, '?' when it has nothing. */
int gameinfo_font_cp(uint32_t cp, uint8_t *out);

#endif
