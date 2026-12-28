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

   snesamp_tag.c: titles for the music player's list
*/

#include <string.h>
#include "snesamp_tag.h"

#define MAX_FRAMES      (100)

/* Typographic quotes and dashes (also as Windows has them) get their plain
   forms, and so do the characters that programs put into file names for those
   that aren't allowed there. */
char snesamp_latin1(uint32_t c) {
  switch(c) {
    case 0x91: case 0x92: case 0x2018: case 0x2019:
      return '\'';
    case 0x93: case 0x94: case 0x201c: case 0x201d:
      return '"';
    case 0x96: case 0x97: case 0x2013: case 0x2014:
      return '-';
    case 0x85: case 0x2026:
      return '.';
    case 0x2044: case 0x2215: case 0x29f8:
      return '/';
    case 0x29f9:
      return '\\';
  }
  /* full width forms of ASCII */
  if(c > 0xff00 && c < 0xff5f) c -= 0xfee0;
  /* combining accents: only the letter stays. Emoji: one character for the two
     halves in UTF-16, none for joiners and variants. */
  if((c >= 0x300 && c < 0x370) || (c >= 0xd800 && c < 0xdc00)
     || (c >= 0x200b && c < 0x2010) || (c >= 0xfe00 && c < 0xfe10)) return 0;
  return (c >= 0x20 && c < 0x7f) || (c > 0xa0 && c < 0x100) ? c
         : c == 0xa0 ? ' ' : '?';
}

void snesamp_filename_title(char *title, const char *name) {
  const char *dot = strrchr(name, '.');
  unsigned int n = 0;

  while(*name && name != dot && n < SNESAMP_TITLE_LEN - 1) {
    title[n++] = snesamp_latin1((uint8_t)*name++);
  }
  title[n] = 0;
}

/* The text of a frame: encoding (0: Latin-1, 1: UTF-16 with byte order mark,
   2: UTF-16BE, 3: UTF-8), then the string */
static void get_text(char *out, uint8_t const *p, unsigned int len) {
  uint8_t const *end = p + len;
  uint8_t enc = *p++, big = enc == 2;
  unsigned int n = 0;

  if(enc == 1) {
    big = *p++ == 0xfe;
    if(!*p) p++;                /* ff 00 fe, "unsynchronised" */
    p++;
  }
  while(p < end && n < SNESAMP_TITLE_LEN - 1) {
    uint32_t c = *p++;
    if(enc == 1 || enc == 2) {
      if(p == end) break;
      c = big ? c << 8 | *p : c | *p << 8;
      p++;
    } else if(enc == 3 && c >= 0xc0) {
      uint8_t more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : 1;
      c &= 0x3f >> more;
      while(more-- && p < end) c = c << 6 | (*p++ & 0x3f);
    }
    if(!c) break;
    c = snesamp_latin1(c);
    if(c) out[n++] = c;
  }
  while(n && out[n - 1] == ' ') n--;
  out[n] = 0;
}

void snesamp_id3_title(char *title, mp3_io_t const *io) {
  char text[2][SNESAMP_TITLE_LEN];      /* title, artist */
  uint8_t buf[2 * SNESAMP_TITLE_LEN + 4];
  uint32_t pos = 10, end, size;
  uint8_t version, hdr_len, id_len, i, shift;
  unsigned int frames = MAX_FRAMES, len;

  text[0][0] = text[1][0] = 0;
  io->seek(io->ctx, 0);
  if(io->read(io->ctx, buf, 10) < 10 || memcmp(buf, "ID3", 3)) return;
  version = buf[3];
  end = 10 + ((uint32_t)buf[6] << 21 | buf[7] << 14 | buf[8] << 7 | buf[9]);
  id_len = version == 2 ? 3 : 4;
  hdr_len = version == 2 ? 6 : 10;
  /* sizes have 7 bits in a byte since 2.4 */
  shift = version >= 4 ? 7 : 8;
  if(version > 2 && buf[5] & 0x40) {
    /* extended header; 2.3 doesn't count the size itself */
    if(io->read(io->ctx, buf, 4) < 4) return;
    for(i = 0, size = 0; i < 4; i++) size = size << shift | buf[i];
    pos += size + (version == 3 ? 4 : 0);
  }
  while(frames-- && pos < end && !(text[0][0] && text[1][0])) {
    if(io->seek(io->ctx, pos)
       || io->read(io->ctx, buf, hdr_len) < hdr_len || !buf[0]) break;
    for(i = id_len, size = 0; i < 2 * id_len; i++) size = size << shift | buf[i];
    pos += hdr_len;
    if(size > end - pos) break;
    pos += size;
    if(version == 2 ? !memcmp(buf, "TT2", 3) : !memcmp(buf, "TIT2", 4)) i = 0;
    else if(version == 2 ? !memcmp(buf, "TP1", 3) : !memcmp(buf, "TPE1", 4)) i = 1;
    else continue;
    len = size < sizeof(buf) ? size : sizeof(buf);
    if(len < 4) memset(buf, 0, 4);
    if(!len || io->read(io->ctx, buf, len) < len) continue;
    get_text(text[i], buf, len);
  }
  if(!text[0][0]) return;
  strcpy(title, text[0]);
  len = strlen(title);
  if(text[1][0] && len < SNESAMP_TITLE_LEN - 4) {
    strcpy(title + len, " - ");
    strncat(title, text[1], SNESAMP_TITLE_LEN - 4 - len);
  }
}
