/* sd2snes - SD card based universal cartridge for the SNES
   Copyright (C) 2026 Luan Freitas
   SPDX-License-Identifier: GPL-2.0-only

   sdkgate.h: the game SDK's gate at a load (sdk_abi.h), header-only (memory.c is its one user)
   -- the decision, the mailbox header and the lines of the user's answers (SDK_CONSENT_FILE).
   No firmware includes: the host test (tests/host/run_sdk.sh) compiles it straight from src/. */
#ifndef SDKGATE_H
#define SDKGATE_H

#include <stdint.h>
#include <string.h>
#include "sdk_abi.h"

/* The identification block's +5 (IDREG_SDK_*) for a game carrying the "SD2SNES" mark: `desc` =
   the 16 bytes at $xxA0, `map_ok` = a SNES game on a core of the Link Play map 1, `linkplay` =
   loaded in that mode, `stored` = the answer this load goes with (SDK_ACCESS_*). */
static inline uint8_t sdk_decide(const uint8_t *desc, uint8_t map_ok, uint8_t linkplay, uint8_t stored) {
  if(memcmp(desc, SDK_DESC_MAGIC, 4)) return IDREG_SDK_NONE;
  if(desc[4] != SDK_DESC_VERSION || desc[5] != SDK_DESC_F_MAILBOX || desc[6] || desc[7])
    return IDREG_SDK_DENIED;
  if(linkplay) return IDREG_SDK_BUSY;
  if(!map_ok) return IDREG_SDK_NO_MAP;
  if(stored == SDK_ACCESS_DENY) return IDREG_SDK_DENIED;
  if(stored == SDK_ACCESS_DECLINE) return IDREG_SDK_DECLINED;
  if(stored == SDK_ACCESS_ALLOW) return IDREG_SDK_OPEN;
  return IDREG_SDK_NO_ASK;
}

/* The firmware's SDK_MB_FW_BYTES of the mailbox header, from the descriptor. */
static inline void sdk_fw_header(uint8_t *h, const uint8_t *desc, uint8_t stored) {
  static const uint8_t sdk_hdr_tpl[16] = {
    'L', 'K', 'M', 'B', SDK_MB_VERSION, 0, SDK_MB_NSLOTS, 1,
    (uint8_t)SDK_MB_REQOFF, SDK_MB_REQOFF >> 8, (uint8_t)SDK_MB_RSPOFF, SDK_MB_RSPOFF >> 8,
    (uint8_t)SDK_MB_BULKOFF, SDK_MB_BULKOFF >> 8, (uint8_t)SDK_MB_BULKSIZE, SDK_MB_BULKSIZE >> 8 };
  memset(h, 0, SDK_MB_FW_BYTES);
  memcpy(h, sdk_hdr_tpl, sizeof(sdk_hdr_tpl));
  if(stored == SDK_ACCESS_ALLOW) h[5] = SDK_MB_F_STORED;
  memcpy(h + 16, desc + SDK_DESC_APPID, 8);
}

/* The ROM header's title (`name`, n bytes) as the question's box and a line of the file show it:
   printable ASCII (anything else, and ';', which the menu's font has no glyph for, become '?'),
   the padding spaces dropped, NUL-terminated in out[n + 1].  Returns its length. */
static inline uint8_t sdk_title(char *out, const uint8_t *name, uint8_t n) {
  uint8_t len = 0;
  for(uint8_t i = 0; i < n; i++) {
    uint8_t ch = name[i];
    out[i] = ch < 0x20 || ch > 0x7e || ch == ';' ? '?' : (char)ch;
    if(ch != ' ' && ch) len = i + 1;
  }
  out[len] = 0;
  return len;
}

/* THE USER'S ANSWER (sdk_abi.h): the file is read and written one line at a time through these,
   f_gets / f_puts on the card, a buffer in the host test.  gets: NULL at the end; puts: 0 = written. */
typedef char *(*sdk_gets_t)(char *buf, int len, void *src);
typedef int (*sdk_puts_t)(const char *s, void *dst);
#define SDK_CONSENT_SCAN    (4 * SDK_CONSENT_MAX)   /* lines read at most, whatever the file holds */

static inline int sdk_hexdigit(char c) {
  if(c >= '0' && c <= '9') return c - '0';
  c |= 0x20;
  return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* One line of the file: 'Y' or 'N', with its app_id in id[8] and its title (*t, *tn characters,
   not NUL-terminated); 0 for a line that is not one (it is dropped at the next write). */
static inline char sdk_consent_parse(const char *s, uint8_t *id, const char **t, uint8_t *tn) {
  const char *p;
  uint8_t n = 0;
  for(int i = 0; i < 16; i++) {
    int v = sdk_hexdigit(s[i]);
    if(v < 0) return 0;
    id[i >> 1] = i & 1 ? (uint8_t)(id[i >> 1] | v) : (uint8_t)(v << 4);
  }
  if(s[16] != ' ' || (s[17] != 'Y' && s[17] != 'N')) return 0;
  p = s + 18;
  if(*p == ' ') p++;
  else if(*p && *p != '\n' && *p != '\r') return 0;
  while(p[n] && p[n] != '\n' && p[n] != '\r' && n < SDK_CONSENT_TITLE) n++;
  *t = p;
  *tn = n;
  return s[17];
}

/* A line as the file keeps it, newline included, NUL-terminated (SDK_CONSENT_LINE bytes at most). */
static inline void sdk_consent_format(char *o, const uint8_t *id, char a, const char *t, uint8_t tn) {
  static const char hx[] = "0123456789abcdef";
  char *q = o;
  for(int i = 0; i < 8; i++) {
    *q++ = hx[id[i] >> 4];
    *q++ = hx[id[i] & 15];
  }
  *q++ = ' ';
  *q++ = a;
  if(tn > SDK_CONSENT_TITLE) tn = SDK_CONSENT_TITLE;
  if(tn) *q++ = ' ';
  for(uint8_t i = 0; i < tn; i++) *q++ = t[i] >= 0x20 && t[i] <= 0x7e ? t[i] : '?';
  *q++ = '\n';
  *q = 0;
}

/* The answer stored for `id`: 'Y', 'N', or 0 for none; *others = the valid lines of other games. */
static inline char sdk_consent_find(sdk_gets_t get, void *src, const uint8_t *id, uint8_t *others) {
  char line[SDK_CONSENT_LINE];
  uint8_t lid[8], tn;
  const char *t;
  *others = 0;
  for(unsigned n = 0; n < SDK_CONSENT_SCAN && get(line, sizeof(line), src); n++) {
    char a = sdk_consent_parse(line, lid, &t, &tn);
    if(!a) continue;
    if(!memcmp(lid, id, 8)) return a;
    if(*others < 255) (*others)++;
  }
  return 0;
}

/* The file again (get = NULL: there was none) with `id`'s answer `a` and `title` appended last:
   the other games' lines as they were (in the file's form), the oldest ones dropped so that at most
   SDK_CONSENT_MAX remain (`others` = what sdk_consent_find counted), lines that are not ones and
   any old line of `id` dropped.  0, or -1 when a put failed. */
static inline int sdk_consent_write(sdk_gets_t get, void *src, sdk_puts_t put, void *dst, uint8_t others,
                                    const uint8_t *id, char a, const char *title) {
  char line[SDK_CONSENT_LINE], out[SDK_CONSENT_LINE];
  uint8_t lid[8], tn;
  const char *t;
  unsigned skip = others >= SDK_CONSENT_MAX ? others - (SDK_CONSENT_MAX - 1) : 0;
  for(unsigned n = 0; get && n < SDK_CONSENT_SCAN && get(line, sizeof(line), src); n++) {
    char la = sdk_consent_parse(line, lid, &t, &tn);
    if(!la || !memcmp(lid, id, 8)) continue;
    if(skip) { skip--; continue; }
    sdk_consent_format(out, lid, la, t, tn);
    if(put(out, dst)) return -1;
  }
  sdk_consent_format(out, id, a, title, (uint8_t)strlen(title));
  return put(out, dst) ? -1 : 0;
}

/* The decision of the last game load (0 for the menu): written by memory.c idreg_open, kept in netblk.c */
extern uint8_t sdk_status;

#endif
