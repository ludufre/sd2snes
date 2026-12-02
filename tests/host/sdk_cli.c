/* sdk_cli.c -- host test of src/sdkgate.h: the game SDK's gate at a load (sdk_decide: the
   descriptor, the core, the Link Play mode and the user's answer), the firmware's part of the
   mailbox header (sdk_fw_header), against sdk_abi.h and the SDK's SPEC (6.1), and the file of the
   user's answers (sdk_consent_*: a line read, looked up, and the file written again with one more
   answer, at most SDK_CONSENT_MAX lines), through the same gets/puts the firmware gives f_gets
   and f_puts. */
#include <stdio.h>
#include <string.h>
#include "sdkgate.h"

static int fails;
#define CHECK(c) do { if(!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while(0)

static void desc(uint8_t *d, const char *magic, uint8_t ver, uint8_t flags, uint8_t r6) {
  memset(d, 0, 16);
  memcpy(d, magic, 4);
  d[4] = ver;
  d[5] = flags;
  d[6] = r6;
  for(int i = 0; i < 8; i++) d[8 + i] = (uint8_t)(0xA0 + i);
}

/* the file: a buffer read line by line (f_gets' contract: at most len - 1 bytes, the line's newline
   kept, NULL at the end) and one written (f_puts') */
typedef struct { const char *p; } rd_t;
static char *t_gets(char *b, int len, void *src) {
  rd_t *r = src;
  int n = 0;
  if(!*r->p) return NULL;
  while(n < len - 1 && *r->p) {
    b[n++] = *r->p;
    if(*r->p++ == '\n') break;
  }
  b[n] = 0;
  return b;
}
static char wbuf[16384];
static int wfail = -1;            /* the put that fails, counted from 0; -1 = none */
static int t_puts(const char *s, void *dst) {
  (void)dst;
  if(wfail == 0) return -1;
  if(wfail > 0) wfail--;
  if(strlen(wbuf) + strlen(s) >= sizeof(wbuf)) return -1;
  strcat(wbuf, s);
  return 0;
}
static int lines(const char *s) {
  int n = 0;
  for(; *s; s++) n += *s == '\n';
  return n;
}
static void idn(uint8_t *id, int k) {     /* k=1: 0110203040506070 */
  for(int i = 0; i < 8; i++) id[i] = (uint8_t)(i ? 0x10 * i : k);
}

static void t_consent(void) {
  uint8_t id[8], id2[8], lid[8], tn, others;
  const char *t;
  char o[SDK_CONSENT_LINE], ttl[24];
  rd_t r;
  static const uint8_t name[21] = "SDK DEMO; \x8a  GAME  ";
  /* the title: printable ASCII, ';' and the rest as '?', the padding dropped */
  CHECK(sdk_title(ttl, name, sizeof(name)) == 17 && !strcmp(ttl, "SDK DEMO? ?  GAME"));
  /* a line */
  CHECK(sdk_consent_parse("0011223344556677 Y Some Game\n", lid, &t, &tn) == 'Y');
  CHECK(lid[0] == 0x00 && lid[3] == 0x33 && lid[7] == 0x77 && tn == 9 && !memcmp(t, "Some Game", 9));
  CHECK(sdk_consent_parse("A0B1C2D3E4F5A6B7 N\r\n", lid, &t, &tn) == 'N' && lid[0] == 0xa0 && lid[7] == 0xb7 && tn == 0);
  CHECK(sdk_consent_parse("a0b1c2d3e4f5a6b7 N", lid, &t, &tn) == 'N');
  CHECK(!sdk_consent_parse("a0b1c2d3e4f5a6b7 X t\n", lid, &t, &tn));
  CHECK(!sdk_consent_parse("a0b1c2d3e4f5a6b7 YES\n", lid, &t, &tn));
  CHECK(!sdk_consent_parse("a0b1c2d3e4f5a6g7 Y t\n", lid, &t, &tn));
  CHECK(!sdk_consent_parse("a0b1c2d3e4f5a6 Y t\n", lid, &t, &tn));
  CHECK(!sdk_consent_parse("", lid, &t, &tn));
  CHECK(!sdk_consent_parse("# a note\n", lid, &t, &tn));
  CHECK(sdk_consent_parse("a0b1c2d3e4f5a6b7 Y 0123456789012345678901234567890123456789\n", lid, &t, &tn) == 'Y'
        && tn == SDK_CONSENT_TITLE);
  idn(id, 1);
  sdk_consent_format(o, id, 'Y', "Demo", 4);
  CHECK(!strcmp(o, "0110203040506070 Y Demo\n"));
  sdk_consent_format(o, id, 'N', "", 0);
  CHECK(!strcmp(o, "0110203040506070 N\n"));
  sdk_consent_format(o, id, 'Y', "a\tb", 3);
  CHECK(!strcmp(o, "0110203040506070 Y a?b\n"));
  /* looked up */
  r.p = "0110203040506070 N Demo\nnot a line\n0210203040506070 Y Other\n";
  idn(id, 1);
  CHECK(sdk_consent_find(t_gets, &r, id, &others) == 'N');
  r.p = "0110203040506070 N Demo\nnot a line\n0210203040506070 Y Other\n";
  idn(id, 3);
  CHECK(sdk_consent_find(t_gets, &r, id, &others) == 0 && others == 2);
  r.p = "";
  CHECK(sdk_consent_find(t_gets, &r, id, &others) == 0 && others == 0);
  /* written: no file, then one more line, junk and a stale line of the same game dropped */
  wbuf[0] = 0;
  idn(id, 1);
  CHECK(!sdk_consent_write(NULL, NULL, t_puts, NULL, 0, id, 'Y', "Demo"));
  CHECK(!strcmp(wbuf, "0110203040506070 Y Demo\n"));
  r.p = "0210203040506070 Y Other\r\ngarbage\n0110203040506070 N Demo\n0410203040506070 n x\n0510203040506070 N";
  wbuf[0] = 0;
  CHECK(!sdk_consent_write(t_gets, &r, t_puts, NULL, 2, id, 'Y', "Demo"));
  CHECK(!strcmp(wbuf, "0210203040506070 Y Other\n0510203040506070 N\n0110203040506070 Y Demo\n"));
  /* full: the oldest goes, at most SDK_CONSENT_MAX lines remain */
  {
    static char big[SDK_CONSENT_MAX * SDK_CONSENT_LINE + 64];
    char *q = big;
    for(int k = 0; k < SDK_CONSENT_MAX + 3; k++) {
      idn(id2, 0x40 + k);
      sdk_consent_format(q, id2, 'Y', "G", 1);
      q += strlen(q);
    }
    r.p = big;
    idn(id, 1);
    CHECK(sdk_consent_find(t_gets, &r, id, &others) == 0 && others == SDK_CONSENT_MAX + 3);
    r.p = big;
    wbuf[0] = 0;
    CHECK(!sdk_consent_write(t_gets, &r, t_puts, NULL, others, id, 'N', "Demo"));
    CHECK(lines(wbuf) == SDK_CONSENT_MAX);
    idn(id2, 0x40 + 4);                                     /* the first four are gone */
    sdk_consent_format(o, id2, 'Y', "G", 1);
    CHECK(!strncmp(wbuf, o, strlen(o)));
    CHECK(strstr(wbuf, "0110203040506070 N Demo\n") == wbuf + strlen(wbuf) - 24);
    /* the scan is bounded, whatever the file holds */
    r.p = big;
    for(q = big; *q; q++) if(*q == ' ') *q = '_';           /* nothing valid */
    CHECK(sdk_consent_find(t_gets, &r, id, &others) == 0 && others == 0);
  }
  /* a put that fails: -1 */
  r.p = "0210203040506070 Y Other\n";
  wbuf[0] = 0;
  wfail = 0;
  CHECK(sdk_consent_write(t_gets, &r, t_puts, NULL, 1, id, 'Y', "Demo") == -1);
  wfail = 1;
  r.p = "0210203040506070 Y Other\n";
  CHECK(sdk_consent_write(t_gets, &r, t_puts, NULL, 1, id, 'Y', "Demo") == -1);
  wfail = -1;
}

int main(void) {
  uint8_t d[16], h[SDK_MB_FW_BYTES];
  desc(d, "LKSD", 1, 1, 0);
  /* the stored answer decides on map 1, out of the Link Play mode */
  CHECK(sdk_decide(d, 1, 0, SDK_ACCESS_ALLOW) == IDREG_SDK_OPEN);
  CHECK(sdk_decide(d, 1, 0, SDK_ACCESS_DENY) == IDREG_SDK_DENIED);
  CHECK(sdk_decide(d, 1, 0, SDK_ACCESS_NONE) == IDREG_SDK_NO_ASK);
  CHECK(sdk_decide(d, 1, 0, SDK_ACCESS_DECLINE) == IDREG_SDK_DECLINED);   /* "Don't allow", this load */
  CHECK(sdk_decide(d, 1, 0, 7) == IDREG_SDK_NO_ASK);
  /* the core and the mode come first: a stored "allow" opens nothing there */
  CHECK(sdk_decide(d, 0, 0, SDK_ACCESS_ALLOW) == IDREG_SDK_NO_MAP);
  CHECK(sdk_decide(d, 1, 1, SDK_ACCESS_ALLOW) == IDREG_SDK_BUSY);
  CHECK(sdk_decide(d, 0, 1, SDK_ACCESS_ALLOW) == IDREG_SDK_BUSY);
  /* no descriptor: nothing asked */
  desc(d, "LKSE", 1, 1, 0);
  CHECK(sdk_decide(d, 1, 0, SDK_ACCESS_ALLOW) == IDREG_SDK_NONE);
  memset(d, 0, 16);
  CHECK(sdk_decide(d, 1, 0, SDK_ACCESS_ALLOW) == IDREG_SDK_NONE);
  /* a descriptor this firmware does not know: refused, never opened */
  desc(d, "LKSD", 2, 1, 0);
  CHECK(sdk_decide(d, 1, 0, SDK_ACCESS_ALLOW) == IDREG_SDK_DENIED);
  desc(d, "LKSD", 1, 0, 0);
  CHECK(sdk_decide(d, 1, 0, SDK_ACCESS_ALLOW) == IDREG_SDK_DENIED);
  desc(d, "LKSD", 1, 3, 0);
  CHECK(sdk_decide(d, 1, 0, SDK_ACCESS_ALLOW) == IDREG_SDK_DENIED);
  desc(d, "LKSD", 1, 1, 9);
  CHECK(sdk_decide(d, 1, 0, SDK_ACCESS_ALLOW) == IDREG_SDK_DENIED);
  /* the header (SPEC 6.1) */
  desc(d, "LKSD", 1, 1, 0);
  memset(h, 0x55, sizeof(h));
  sdk_fw_header(h, d, SDK_ACCESS_ALLOW);
  {
    static const uint8_t want[SDK_MB_FW_BYTES] = {
      'L', 'K', 'M', 'B', 1, 1, 16, 1, 0x00, 0x01, 0x00, 0x11, 0x00, 0x40, 0x00, 0xC0,
      0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0, 0, 0, 0, 0, 0, 0, 0 };
    CHECK(!memcmp(h, want, sizeof(want)));
  }
  sdk_fw_header(h, d, SDK_ACCESS_NONE);
  CHECK(h[5] == 0);
  /* the window never gives the game $2BB2 itself (bit 0) nor $F0-$FF (bits 5-4) */
  CHECK((SDK_MAP_BITS & 0x31) == 0 && (SDK_MAP_BITS & 0x0E) == 0x0E);
  CHECK(SDK_MB_NSLOTS && !(SDK_MB_NSLOTS & (SDK_MB_NSLOTS - 1)) && 256 % SDK_MB_NSLOTS == 0);
  CHECK(SDK_MB_REQOFF + SDK_MB_NSLOTS * SDK_SLOT_SIZE <= SDK_MB_RSPOFF);
  CHECK(SDK_MB_RSPOFF + SDK_MB_NSLOTS * SDK_SLOT_SIZE <= SDK_MB_BULKOFF);
  CHECK(SDK_MB_BULKOFF + SDK_MB_BULKSIZE == 0x10000);
  t_consent();
  printf(fails ? "FAIL sdk (%d)\n" : "PASS sdk\n", fails);
  return fails != 0;
}
