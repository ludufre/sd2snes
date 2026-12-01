/* Conformance test for the theme/font check of src/theme.c (run_themechk.sh).
 * The extracted functions read through file_open/f_read/file_close on file_handle; here those
 * are stdio over real files written under build/themechk/.  argv = real .thm files that must pass. */
#include <strings.h>
#include "config.h"
#include "ff.h"

FIL     file_handle;
FRESULT file_res;
static int open_files;

static void file_open(const uint8_t *name, BYTE flags) {
  (void)flags;
  memset(&file_handle, 0, sizeof(file_handle));
  file_handle.fp = fopen((const char *)name, "rb");
  if(!file_handle.fp) { file_res = FR_NO_FILE; return; }
  fseek(file_handle.fp, 0, SEEK_END);
  file_handle.fsize = (DWORD)ftell(file_handle.fp);
  fseek(file_handle.fp, 0, SEEK_SET);
  open_files++;
  file_res = FR_OK;
}
static void file_close(void) {
  if(file_handle.fp) { fclose(file_handle.fp); file_handle.fp = NULL; open_files--; }
  file_res = FR_OK;
}
FRESULT f_read(FIL *fp, void *buff, UINT btr, UINT *br) {
  if(!fp->fp) { *br = 0; return FR_INT_ERR; }
  *br = (UINT)fread(buff, 1, btr, fp->fp);
  fp->fptr += *br;
  return FR_OK;
}

#include "themechk_under_test.c"

static int fails;
#define CHECK(c, ...) do { if(!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

#define DIR_T "build/themechk/"

/* a .thm: version, n regions of the given lengths (slot = index + 1), payload cut by `cut` bytes */
static void mk_thm(const char *name, const char *magic, uint8_t ver, int n, const uint32_t *len, int cut, int toc_cut) {
  FILE *f = fopen(name, "wb");
  uint8_t h[16] = { 0 };
  memcpy(h, magic, 8);
  h[8] = ver; h[9] = (uint8_t)n; h[10] = 1;
  fwrite(h, 1, 16, f);
  long payload = 0;
  for(int r = 0; r < n; r++) {
    uint8_t e[4] = { (uint8_t)(r + 1), (uint8_t)(len[r] >> 16), (uint8_t)len[r], (uint8_t)(len[r] >> 8) };
    if(r == n - 1 && toc_cut) { fwrite(e, 1, 4 - toc_cut, f); fclose(f); return; }
    fwrite(e, 1, 4, f);
    payload += len[r];
  }
  for(long i = 0; i < payload - cut; i++) fputc(i & 0xff, f);
  fclose(f);
}
static void mk_sfn(const char *name, const char *magic, uint8_t ver, long body) {
  FILE *f = fopen(name, "wb");
  uint8_t h[SFN_HDR_LEN] = { 0 };
  memcpy(h, magic, 8);
  h[8] = ver;
  fwrite(h, 1, sizeof(h), f);
  for(long i = 0; i < body; i++) fputc(0, f);
  fclose(f);
}

/* what theme_pick decides: 1 = stored, 0 = refused */
static int pick_ok(const char *path) {
  uint8_t b[16 + THEME_NREGIONS * 4];
  int ok;
  if(theme_is_sfn(path)) ok = theme_sfn_ok(path);
  else { ok = theme_open_toc(path, b, b + 16) != 0; if(ok) file_close(); }
  CHECK(open_files == 0, "%s: a file was left open", path);
  return ok;
}

int main(int argc, char **argv) {
  static const uint32_t l3[3] = { 64, 19, 512 };
  static const uint32_t big[2] = { 64, 0x10000 + 300 };   /* bits 16-23 of the length in the TOC's reserved byte */
  static const uint32_t z[1] = { 0 };
  uint32_t l21[21], l22[22];
  for(int i = 0; i < 22; i++) { if(i < 21) l21[i] = 8; l22[i] = 8; }

  mk_thm(DIR_T "ok1.thm", "FXTHEME1", 1, 3, l3, 0, 0);       CHECK(pick_ok(DIR_T "ok1.thm"), "valid v1 refused");
  mk_thm(DIR_T "ok2.thm", "FXTHEME1", 2, 3, l3, 0, 0);       CHECK(pick_ok(DIR_T "ok2.thm"), "valid v2 refused");
  mk_thm(DIR_T "big.thm", "FXTHEME1", 2, 2, big, 0, 0);      CHECK(pick_ok(DIR_T "big.thm"), "24-bit region length refused");
  mk_thm(DIR_T "bigcut.thm", "FXTHEME1", 2, 2, big, 1, 0);   CHECK(!pick_ok(DIR_T "bigcut.thm"), "24-bit region, 1 byte short, stored");
  mk_thm(DIR_T "zero.thm", "FXTHEME1", 1, 1, z, 0, 0);       CHECK(pick_ok(DIR_T "zero.thm"), "an empty region refused");
  mk_thm(DIR_T "n21.thm", "FXTHEME1", 2, 21, l21, 0, 0);     CHECK(pick_ok(DIR_T "n21.thm"), "21 regions refused");
  mk_thm(DIR_T "n22.thm", "FXTHEME1", 2, 22, l22, 0, 0);     CHECK(!pick_ok(DIR_T "n22.thm"), "22 regions stored");
  mk_thm(DIR_T "n0.thm", "FXTHEME1", 1, 0, l3, 0, 0);        CHECK(!pick_ok(DIR_T "n0.thm"), "0 regions stored");
  mk_thm(DIR_T "v3.thm", "FXTHEME1", 3, 3, l3, 0, 0);        CHECK(!pick_ok(DIR_T "v3.thm"), "version 3 stored");
  mk_thm(DIR_T "v0.thm", "FXTHEME1", 0, 3, l3, 0, 0);        CHECK(!pick_ok(DIR_T "v0.thm"), "version 0 stored");
  mk_thm(DIR_T "magic.thm", "FXTHEME2", 1, 3, l3, 0, 0);     CHECK(!pick_ok(DIR_T "magic.thm"), "wrong magic stored");
  mk_thm(DIR_T "cut.thm", "FXTHEME1", 1, 3, l3, 1, 0);       CHECK(!pick_ok(DIR_T "cut.thm"), "payload 1 byte short stored");
  mk_thm(DIR_T "toc.thm", "FXTHEME1", 1, 3, l3, 0, 2);       CHECK(!pick_ok(DIR_T "toc.thm"), "short TOC stored");
  /* an official firmware's skin: chunks "SNS" + version + ID + u32 size, no file header */
  { FILE *f = fopen(DIR_T "official.skin", "wb");
    fwrite("SNS\x01" "CGEN\x00\x02\x00\x00", 1, 12, f);
    for(int i = 0; i < 512; i++) fputc(i, f);
    fclose(f); }
  CHECK(!pick_ok(DIR_T "official.skin"), "an official .skin stored");
  CHECK(!pick_ok(DIR_T "missing.thm"), "a missing file stored");
  { FILE *f = fopen(DIR_T "short.thm", "wb"); fwrite("FXTHEME1\x01", 1, 9, f); fclose(f); }
  CHECK(!pick_ok(DIR_T "short.thm"), "a 9-byte file stored");

  mk_sfn(DIR_T "ok.sfn", "SD2SFNT1", 1, THEME_FONT_LEN);       CHECK(pick_ok(DIR_T "ok.sfn"), "valid .sfn refused");
  mk_sfn(DIR_T "OK2.SFN", "SD2SFNT1", 1, THEME_FONT_LEN);      CHECK(pick_ok(DIR_T "OK2.SFN"), "valid .SFN (upper case) refused");
  mk_sfn(DIR_T "cut.sfn", "SD2SFNT1", 1, THEME_FONT_LEN - 1);  CHECK(!pick_ok(DIR_T "cut.sfn"), ".sfn 1 byte short stored");
  mk_sfn(DIR_T "magic.sfn", "SD2SFNT2", 1, THEME_FONT_LEN);    CHECK(!pick_ok(DIR_T "magic.sfn"), ".sfn wrong magic stored");
  mk_sfn(DIR_T "v2.sfn", "SD2SFNT1", 2, THEME_FONT_LEN);       CHECK(!pick_ok(DIR_T "v2.sfn"), ".sfn version 2 stored");
  /* a theme named .sfn is checked as a font */
  { FILE *a = fopen(DIR_T "ok1.thm", "rb"), *b = fopen(DIR_T "thm.sfn", "wb"); int c; while((c = fgetc(a)) != EOF) fputc(c, b); fclose(a); fclose(b); }
  CHECK(!pick_ok(DIR_T "thm.sfn"), "a theme named .sfn stored as a font");

  int shipped = 0;
  for(int i = 1; i < argc; i++, shipped++) CHECK(pick_ok(argv[i]), "%s refused", argv[i]);
  printf("real .thm files checked: %d\n", shipped);
  if(fails) { printf("themechk: %d failure(s)\n", fails); return 1; }
  printf("themechk: all cases passed\n");
  return 0;
}
