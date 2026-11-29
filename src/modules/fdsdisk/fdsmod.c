/* sd2snes - FDS (Famicom Disk System) on the Mk.II: the disk save while the game runs, the card module fdsdisk.bin
   (SPDX-License-Identifier: GPL-2.0-only)
   Creditos: base sd2snes (ikari / mrehkopf); base brasileira e firmware sd2snes v1.11.2-br (ludufre); referencia tecnica: NESdev wiki; AndinhoNFS / STorm.
   Projeto: AndinhoNFS - STorm FDS (GPL-2.0-only)

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; version 2 of the License only.

   A SESSION module (../../module.h): the load of a .fds (fds_load_prg, card overlay 7) opens it once the sides are
   in PSRAM; both game loops call idle(); prepare_reset calls ctl(MODULE_CTL_HELD) with the SNES held; the next
   load_rom drops it.  stop() does nothing on purpose: by then the FPGA may already hold another core.
   See ../../fdsmk2.h for the PSRAM map and the stamp.

   idle(): the "dirty disk" stamp the core keeps in PSRAM is read every FDSMK2_PERIOD_MS; a new value that stayed
   the same for FDSMK2_QUIET_MS is saved: every side, PSRAM -> <stem>.tmp (fds_disco.c takes the gaps and CRCs out
   again and checks each block's CRC first) -> rename to <stem>.srm.  Every PSRAM read is bounded (api->sram_read_to):
   a core that stopped answering turns the save off until the next load, never wedges the game loop.
   The status block (fdsmk2.h, FDSMK2_DBG) tells a USB host what the save did, the Mk.II having no serial console: it
   is written only with the SNES held or right after a read the core answered.
   No globals and no library: the state is fdsmod_t in the scratch FRAME, the card and the PSRAM come through the api
   table. */

#include "module.h"
#include "fdsmk2.h"
#include "fds_disco.h"

#ifndef MODULE_HOST_LINKED
/* The image links without any library: fds_disco.c's calls of the C library land here. */
void *memset(void *d, int c, unsigned n);
int memcmp(const void *a, const void *b, unsigned n);
void *memset(void *d, int c, unsigned n)
{
  uint8_t *o = d;
  while(n--) *o++ = (uint8_t)c;
  return d;
}
int memcmp(const void *a, const void *b, unsigned n)
{
  const uint8_t *x = a, *y = b;
  for(; n; n--, x++, y++) if(*x != *y) return *x - *y;
  return 0;
}
#endif

#define FDS_SAVE_DIR  "/sd2snes/saves/"   /* == SAVE_BASEDIR (memory.h) */
#define FDS_TICK_MS   10                  /* the firmware's tick (api->ticks) */
#define FDS_T(ms)     ((ms) / FDS_TICK_MS)
/* the last save's result, in the status block (fdsmk2.h, FDSMK2_DBG +16) */
#define FDS_R_OK      1
#define FDS_R_PROBE   2
#define FDS_R_OPEN    3
#define FDS_R_WRITE   4
#define FDS_R_RENAME  5

typedef struct {
  const module_api_t *api;
  uint32_t next, since;               /* ticks: the next stamp read; when the stamp last moved */
  uint32_t src;                       /* PSRAM address of the side being read back */
  uint16_t seen, saved;               /* last stamp read / last stamp written to the card */
  uint8_t  sides;                     /* 1..4, 0 = no save (bad block, name too long) */
  uint8_t  tries, dead, err;
  uint16_t reads;                     /* stamp reads that answered (FDSMK2_DBG) */
  uint8_t  nok, nfail, res, trig, nctl;   /* saves written / failed, the last one's result and trigger, flushes */
  char     sav[256];                  /* /sd2snes/saves/fds/<BB>/<stem>.srm ("" = no save) */
  uint8_t  buf[512];                  /* fds_disco.c's working buffer; the .tmp name at the rename */
} fdsmod_t;

int  fdsmod_start(void *st, const module_api_t *api, const char *path);
void fdsmod_ctl(void *st, uint32_t param);
void fdsmod_idle(void *st);
void fdsmod_stop(void *st);

static unsigned fd_len(const char *s)
{
  unsigned n = 0;
  while(s[n]) n++;
  return n;
}

/* the 4-byte extension at the end of the save's name, swapped in place (.srm <-> .tmp) */
static void fd_ext(char *e, const char *x)
{
  e[1] = x[1]; e[2] = x[2]; e[3] = x[3];
}

/* fds_disco.c's source: the stretched side in PSRAM, bounded */
static int fd_read(void *ctx, uint32_t ofs, uint8_t *p, uint32_t n)
{
  fdsmod_t *m = ctx;
  if(m->api->sram_read_to(p, m->src + ofs, (uint16_t)n) != n) { m->err = 1; return 1; }
  return 0;
}

/* fds_disco.c's destination: the .tmp, written in order without holes */
static int fd_write(void *ctx, uint32_t ofs, const uint8_t *p, uint32_t n)
{
  fdsmod_t *m = ctx;
  UINT put;
  (void)ofs;
  return m->api->f_write(m->api->file, p, n, &put) != FR_OK || put != n;
}

/* the stamp, read twice the same (a read during a write burst of the core is retried on the next pass) */
static int fd_stamp(fdsmod_t *m, uint16_t *v)
{
  uint8_t a[2], b[2];
  if(m->api->sram_read_to(a, FDSMK2_STAMP, 2) != 2 || m->api->sram_read_to(b, FDSMK2_STAMP, 2) != 2) {
    m->err = 1;
    return 0;
  }
  if(a[0] != b[0] || a[1] != b[1]) return 0;
  *v = (uint16_t)a[0] | ((uint16_t)a[1] << 8);
  return 1;
}

/* every side, PSRAM -> <stem>.tmp -> <stem>.sav.  1 = written */
static int fd_save(fdsmod_t *m)
{
  const module_api_t *api = m->api;
  unsigned n = fd_len(m->sav), i;
  char *ext = m->sav + n - 4;
  uint8_t hdr[FDS_CAB], k;
  int ok = 1;
  UINT put;
  fds_io_t io;
  m->err = 0;
  m->res = FDS_R_PROBE;
  if(api->sram_read_to(hdr, FDSMK2_SIDE0, 1) != 1) { m->err = 1; return 0; }   /* probe before a file is touched */
  m->res = FDS_R_OPEN;
  fd_ext(ext, FDSMK2_TMP_EXT);                                                 /* <stem>.tmp */
  if(api->path_asset_mkdir(m->sav) != FR_OK
     || api->f_open(api->file, (const TCHAR *)m->sav, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) {
    fd_ext(ext, FDSMK2_SAVE_EXT);
    return 0;
  }
  api->led(1);
  for(i = 0; i < FDS_CAB; i++) hdr[i] = 0;
  hdr[0] = 'F'; hdr[1] = 'D'; hdr[2] = 'S'; hdr[3] = 0x1A; hdr[4] = m->sides;
  if(api->f_write(api->file, hdr, FDS_CAB, &put) != FR_OK || put != FDS_CAB) ok = 0;
  io.ler = fd_read; io.ctx_ler = m; io.gravar = fd_write; io.zerar = 0; io.ctx_gravar = m;
  io.buf = m->buf; io.tam = sizeof(m->buf);
  for(k = 0; ok && k < m->sides; k++) {
    m->src = FDSMK2_SIDE0 + (uint32_t)k * FDSMK2_SIDE_STEP;
    if(fds_desesticar_lado(&io) < 0) ok = 0;
  }
  if(api->f_close(api->file) != FR_OK) ok = 0;
  /* both names at once for the rename: the .tmp's into the (now free) working buffer */
  for(i = 0; i <= n; i++) m->buf[i] = (uint8_t)m->sav[i];
  fd_ext(ext, FDSMK2_SAVE_EXT);
  m->res = ok ? FDS_R_RENAME : FDS_R_WRITE;
  if(ok) {
    api->f_unlink((const TCHAR *)m->sav);
    ok = api->f_rename((const TCHAR *)m->buf, (const TCHAR *)m->sav) == FR_OK;
  }
  if(ok) m->res = FDS_R_OK;
  if(!ok) api->f_unlink((const TCHAR *)m->buf);
  api->led(0);
  return ok;
}

/* the status block (fdsmk2.h, FDSMK2_DBG): only right after the core answered a read, or with the SNES held */
static void fd_pub(fdsmod_t *m)
{
  uint8_t b[20];
  unsigned i;
  for(i = 0; i < sizeof(b); i++) b[i] = 0;
  b[0] = 'F'; b[1] = 'D'; b[2] = 'S'; b[3] = 'M'; b[4] = 1;
  b[5] = m->sides;
  b[6] = 1 | (m->dead ? 2 : 0) | (m->err ? 4 : 0);
  b[7] = m->tries;
  b[8] = (uint8_t)m->seen; b[9] = (uint8_t)(m->seen >> 8);
  b[10] = (uint8_t)m->saved; b[11] = (uint8_t)(m->saved >> 8);
  b[12] = (uint8_t)m->reads; b[13] = (uint8_t)(m->reads >> 8);
  b[14] = m->nok; b[15] = m->nfail; b[16] = m->res; b[17] = m->trig; b[18] = m->nctl;
  m->api->sram_write(b, FDSMK2_DBG, sizeof(b));
}

/* a save and its line in the status block */
static int fd_save_by(fdsmod_t *m, uint8_t trig)
{
  int ok = fd_save(m);
  m->trig = trig;
  if(ok) m->nok++;
  else m->nfail++;
  return ok;
}

int fdsmod_start(void *vst, const module_api_t *api, const char *path)
{
  fdsmod_t *m = vst;
  uint8_t s = 0;
  m->api = api;
  m->seen = m->saved = 0;             /* the load zeroed the stamp */
  m->tries = m->dead = m->err = 0;
  m->reads = 0;
  m->nok = m->nfail = m->res = m->trig = m->nctl = 0;
  m->sav[0] = 0;
  /* the first stamp read one period in, not at once: on the Mk.III the game loop starts while the NES renderer
     still DMAs its CHR windows from PSRAM, and an MCU access on the bus then corrupts tiles (nes.c, the NDBG gate);
     the BIOS takes seconds to write a disk anyway */
  m->since = api->ticks();
  m->next = m->since + FDS_T(FDSMK2_PERIOD_MS);
  /* the side count fds_load_prg put in the player block; the SNES is still held */
  if(!api->sram_read_to || api->sram_read_to(&s, FDSMK2_CFG_ADDR + FDSMK2_CFG_SIDES, 1) != 1
     || s == 0 || s > FDSMK2_MAX_SIDES
     || api->path_asset(m->sav, sizeof(m->sav), FDS_SAVE_DIR, path, FDSMK2_SAVE_EXT) < 0)
    s = 0;
  if(!s) m->sav[0] = 0;
  m->sides = s;
  /* the status block, with the save's path (the SNES is held: the load) */
  if(api->sram_write) {
    unsigned i;
    for(i = 0; i < 64; i++) m->buf[i] = 0;
    for(i = 0; i < 63 && m->sav[i]; i++) m->buf[i] = (uint8_t)m->sav[i];
    api->sram_write(m->buf, FDSMK2_DBG + 20, 64);
    fd_pub(m);
  }
  return s != 0;
}

void fdsmod_idle(void *vst)
{
  fdsmod_t *m = vst;
  uint32_t now;
  uint16_t v;
  if(!m->sides || m->dead) return;
  now = m->api->ticks();
  if((int32_t)(now - m->next) < 0) return;
  m->next = now + FDS_T(FDSMK2_PERIOD_MS);
  if(!fd_stamp(m, &v)) {
    if(m->err) m->dead = 1;           /* the FPGA stopped answering: no save until the next load */
    return;
  }
  m->reads++;
  if(v != m->seen) { m->seen = v; m->since = now; m->tries = 0; }
  else if(v != m->saved && m->tries < FDSMK2_TRIES
          && (int32_t)(now - m->since) >= (int32_t)FDS_T(FDSMK2_QUIET_MS)) {
    if(fd_save_by(m, 1)) m->saved = v;
    else {
      if(m->err) m->dead = 1;
      m->tries++;
      m->since = now;
    }
  }
  if(!m->dead) fd_pub(m);             /* the core answered just now */
}

/* MODULE_CTL_HELD, from prepare_reset with the SNES held: write now if the stamp moved since the last save */
void fdsmod_ctl(void *vst, uint32_t param)
{
  fdsmod_t *m = vst;
  uint16_t v;
  if(param != MODULE_CTL_HELD || !m->sides) return;
  m->err = 0;
  m->nctl++;
  if(!fd_stamp(m, &v)) return;
  if(v != m->saved && fd_save_by(m, 2)) m->saved = m->seen = v;
  fd_pub(m);                          /* the SNES is held and the core answered */
}

void fdsmod_stop(void *st)
{
  (void)st;
}

MODULE_DEFINE(fdsmod, fdsmod_t)
