/* The Super Game Boy BIOS check (src/sgbbios.c, REAL) over a scripted card (run_sysinfo.sh): each
   read of a file (file_crc32) answers what the case lists for it, in order, and f_stat answers
   the file's identity.  A known CRC is "ok"; a file that is not there is "missing"; "mismatch"
   only for a CRC outside the table that two whole reads agree on.  A read that failed part way,
   or one the next read does not repeat, is read again: one bad read of a good BIOS is not a
   verdict.  The verdict is kept with the files' identity: asked again with the same files it
   reads nothing; another file, another version or another card reads again; a verdict no read
   confirmed is not kept.  Exit 0 = every case passed. */
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "ff.h"
#include "cfg.h"
#include "sgb.h"

char SGBFW[30], SGBSR[30];
cfg_t CFG;

/* what the reads of the two files answer: {ret, crc} per read; ret 0 = it does not open */
typedef struct { uint8_t ret; uint32_t crc; } rd_t;
static rd_t boot_rd[4], snes_rd[4];
static int n_boot, n_snes;
static char last_path[2][32];
/* the two files' identity; present 0 = f_stat says no file */
static int present[2] = { 1, 1 };
static DWORD clust[2] = { 100, 200 };
static DWORD fsize[2] = { 256, 524288 };
static WORD fdate[2] = { 0x5a21, 0x5a21 }, ftime[2] = { 0x6000, 0x6000 };
static WORD vol = 1;
static int fails;

uint8_t file_crc32(const uint8_t *path, uint32_t *crc_out) {
  int snes = strstr((const char *)path, "_snes.bin") != NULL;
  int *n = snes ? &n_snes : &n_boot;
  rd_t r = (snes ? snes_rd : boot_rd)[*n < 4 ? *n : 3];
  snprintf(last_path[snes], sizeof(last_path[snes]), "%s", (const char *)path);
  (*n)++;
  if (r.ret) *crc_out = r.crc;
  return r.ret;
}

FRESULT f_stat(const TCHAR *path, FILINFO *fno) {
  int snes = strstr(path, "_snes.bin") != NULL;
  if (!present[snes]) return 4;      /* FR_NO_FILE */
  if (fno->lfname) {                 /* f_stat would write a long name through a wild pointer */
    printf("FAIL f_stat with lfname set\n");
    fails++;
  }
  fno->fsize = fsize[snes];
  fno->fdate = fdate[snes];
  fno->ftime = ftime[snes];
  fno->fclust = clust[snes];
  return FR_OK;
}

WORD ff_vol_id(void) { return vol; }

static void run(const char *name, uint8_t ver, rd_t b0, rd_t b1, rd_t s0, rd_t s1, rd_t s2,
                uint8_t want, int want_boot, int want_snes) {
  CFG.sgb_bios_version = ver;
  boot_rd[0] = b0; boot_rd[1] = b1; boot_rd[2] = b1; boot_rd[3] = b1;
  snes_rd[0] = s0; snes_rd[1] = s1; snes_rd[2] = s2; snes_rd[3] = s2;
  n_boot = n_snes = 0;
  last_path[0][0] = last_path[1][0] = 0;
  uint8_t got = sgb_bios_state();
  char wb[32], ws[32];
  snprintf(wb, sizeof(wb), "/sd2snes/sgb%u_boot.bin", (unsigned)ver);
  snprintf(ws, sizeof(ws), "/sd2snes/sgb%u_snes.bin", (unsigned)ver);
  int ok = got == want && n_boot == want_boot && n_snes == want_snes
        && (!want_boot || !strcmp(last_path[0], wb)) && (!want_snes || !strcmp(last_path[1], ws));
  if (!ok) {
    printf("FAIL %s: state %u (want %u), reads %d/%d (want %d/%d), paths '%s' '%s'\n", name, (unsigned)got,
           (unsigned)want, n_boot, n_snes, want_boot, want_snes, last_path[0], last_path[1]);
    fails++;
  }
}

/* new files (another first cluster): no verdict kept for them */
static void fresh(void) { clust[0] += 2; clust[1] += 2; }

#define OK1(c)  ((rd_t){ 1, (c) })
#define HALF(c) ((rd_t){ 2, (c) })
#define NONE    ((rd_t){ 0, 0 })

int main(void) {
  const uint32_t B2 = 0x53d0dd63, S2 = 0xcb176e45, B1 = 0xec8a83b9, S1 = 0x8a4a174f;
  fresh(); run("sgb2 dumps", 2, OK1(B2), OK1(B2), OK1(S2), OK1(S2), OK1(S2), SGB_BIOS_OK, 1, 1);
  fresh(); run("sgb1 dumps", 1, OK1(B1), OK1(B1), OK1(S1), OK1(S1), OK1(S1), SGB_BIOS_OK, 1, 1);
  fresh(); run("SameBoy 1.0 boot ROMs", 2, OK1(0x3ad83b6e), NONE, OK1(S2), NONE, NONE, SGB_BIOS_OK, 1, 1);
  fresh(); run("SameBoy 1.0 sgb1 boot ROM", 1, OK1(0x4c866029), NONE, OK1(0x27a03c98), NONE, NONE, SGB_BIOS_OK, 1, 1);
  fresh(); run("a read that failed part way", 2, OK1(B2), NONE, HALF(0x1111), OK1(S2), NONE, SGB_BIOS_OK, 1, 2);
  fresh(); run("a misread the next read does not repeat", 2, OK1(B2), NONE, OK1(0x2222), OK1(S2), NONE,
               SGB_BIOS_OK, 1, 2);
  fresh(); run("a boot ROM misread once", 2, OK1(0x3333), OK1(B2), OK1(S2), NONE, NONE, SGB_BIOS_OK, 2, 1);
  fresh(); run("an unknown dump, read the same twice", 2, OK1(B2), NONE, OK1(0x4444), OK1(0x4444), NONE,
               SGB_BIOS_MISMATCH, 1, 2);
  fresh(); run("three reads that never agree", 2, OK1(B2), NONE, OK1(0x5555), OK1(0x6666), OK1(0x7777),
               SGB_BIOS_MISMATCH, 1, 3);
  fresh(); run("failed reads only", 2, OK1(B2), NONE, HALF(1), HALF(2), HALF(3), SGB_BIOS_MISMATCH, 1, 3);
  fresh(); run("an unknown boot ROM and a good BIOS", 2, OK1(0x8888), OK1(0x8888), OK1(S2), NONE, NONE,
               SGB_BIOS_MISMATCH, 2, 1);
  fresh(); run("a boot ROM that stops opening: the BIOS is not read", 2, NONE, NONE, OK1(S2), NONE, NONE,
               SGB_BIOS_MISSING, 1, 0);

  /* files not there: told by f_stat, nothing read */
  fresh(); present[1] = 0;
  run("no BIOS", 2, OK1(B2), NONE, OK1(S2), NONE, NONE, SGB_BIOS_MISSING, 0, 0);
  present[1] = 1; present[0] = 0;
  run("no boot ROM", 2, OK1(B2), NONE, OK1(S2), NONE, NONE, SGB_BIOS_MISSING, 0, 0);
  present[0] = 1;

  /* the verdict kept with the files' identity */
  fresh();
  run("ok, the first time", 2, OK1(B2), NONE, OK1(S2), NONE, NONE, SGB_BIOS_OK, 1, 1);
  run("ok, asked again: nothing read", 2, NONE, NONE, NONE, NONE, NONE, SGB_BIOS_OK, 0, 0);
  clust[1] += 2;                       /* sgb2_snes.bin replaced (over USB, say) */
  run("another BIOS file: read again", 2, OK1(B2), NONE, OK1(0x4444), OK1(0x4444), NONE,
      SGB_BIOS_MISMATCH, 1, 2);
  run("a confirmed mismatch, asked again: kept", 2, NONE, NONE, NONE, NONE, NONE, SGB_BIOS_MISMATCH, 0, 0);
  run("the other version: read again", 1, OK1(B1), NONE, OK1(S1), NONE, NONE, SGB_BIOS_OK, 1, 1);
  run("the version back: its files read again", 2, OK1(B2), NONE, OK1(S2), NONE, NONE, SGB_BIOS_OK, 1, 1);
  vol++;                               /* the card mounted again (swapped) */
  run("another mount: read again", 2, OK1(B2), NONE, OK1(S2), NONE, NONE, SGB_BIOS_OK, 1, 1);
  fresh();
  run("reads that failed: shown", 2, OK1(B2), NONE, HALF(1), HALF(2), HALF(3), SGB_BIOS_MISMATCH, 1, 3);
  run("... and not kept: read again", 2, OK1(B2), NONE, OK1(S2), NONE, NONE, SGB_BIOS_OK, 1, 1);
  run("then kept", 2, NONE, NONE, NONE, NONE, NONE, SGB_BIOS_OK, 0, 0);
  fresh();
  run("reads that never agree: shown", 2, OK1(B2), NONE, OK1(0x5555), OK1(0x6666), OK1(0x7777),
      SGB_BIOS_MISMATCH, 1, 3);
  run("... and not kept", 2, OK1(B2), NONE, OK1(S2), NONE, NONE, SGB_BIOS_OK, 1, 1);
  fresh();
  run("a file there that does not open: missing", 2, OK1(B2), NONE, NONE, NONE, NONE, SGB_BIOS_MISSING, 1, 1);
  run("... and not kept", 2, OK1(B2), NONE, OK1(S2), NONE, NONE, SGB_BIOS_OK, 1, 1);

  /* any one field of either file, moved by one, two or four: read again (none is lost in the
     key's low bits, where the verdict sits) */
  for (int f = 0; f < 2; f++) {
    for (int field = 0; field < 4; field++) {
      for (int d = 1; d <= 4; d <<= 1) {
        fresh();
        run("a kept ok", 2, OK1(B2), NONE, OK1(S2), NONE, NONE, SGB_BIOS_OK, 1, 1);
        if (field == 0) fsize[f] += d;
        else if (field == 1) fdate[f] += d;
        else if (field == 2) ftime[f] += d;
        else clust[f] += d;
        char name[64];
        snprintf(name, sizeof(name), "file %d field %d moved by %d: read again", f, field, d);
        run(name, 2, OK1(B2), NONE, OK1(S2), NONE, NONE, SGB_BIOS_OK, 1, 1);
      }
    }
  }
  printf(fails ? "sgbbios: %d FAILED\n" : "sgbbios: ok\n", fails);
  return fails ? 1 : 0;
}
