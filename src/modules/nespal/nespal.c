/* sd2snes - NES on the Mk.II: the palette chosen on the console, the card module nespal.bin
   (SPDX-License-Identifier: GPL-2.0-only)
   Projeto: AndinhoNFS - STormNes (GPL-2.0-only)

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; version 2 of the License only.

   A SESSION module (../../module.h): the load of a .nes on the Mk.II (nes_load_prg's veneer, ovl/stub3.c) opens it
   once PRG, CHR and the player's config block are in PSRAM, the SNES still held; both game loops call idle();
   prepare_reset calls ctl(MODULE_CTL_HELD) with the SNES held; the next load_rom drops it.  stop() does nothing: by
   then the FPGA may already hold another core.  See ../../nespal.h for the file, the headers and the config byte.

   No globals and no library: the state is nespal_t in the scratch FRAME, the card and the PSRAM come through the api
   table.  Every PSRAM read is bounded (api->sram_read_to); the one write (the config byte) only follows a read the
   core answered. */

#include "module.h"
#include "nespal.h"

#define NP_TICK_MS  10                      /* the firmware's tick (api->ticks) */
#define NP_T(ms)    ((ms) / NP_TICK_MS)

typedef struct {
  const module_api_t *api;
  uint32_t next;                            /* ticks: the next look at the headers */
  uint8_t  saved;                           /* the palette in NESPAL_FILE (NESPAL_DEFAULT while nothing is saved) */
  uint8_t  dead;                            /* the core stopped answering: nothing more until the next load */
} nespal_t;

int  nespal_start(void *st, const module_api_t *api, const char *path);
void nespal_ctl(void *st, uint32_t param);
void nespal_idle(void *st);
void nespal_stop(void *st);

/* the palette in the frame buffer headers: 0..2 when every valid header (word 0 = 0x014E, byte 24 = 0xA4 + palette)
   agrees, 0xFF otherwise (no core of ours wrote them, or the palette is changing right now); dead on a read the
   core did not answer */
static uint8_t np_core(nespal_t *m)
{
  uint8_t h[NESPAL_HDR_LEN], i, p = 0xFF;
  uint32_t a;
  for(i = 0; i < 4; i++) {
    a = i < 3 ? NESPAL_FB0 + i * NESPAL_FB_STEP : NESPAL_FB3;
    if(m->api->sram_read_to(h, a, NESPAL_HDR_LEN) != NESPAL_HDR_LEN) { m->dead = 1; return 0xFF; }
    if(h[0] != 0x4E || h[1] != 0x01 || (h[24] & 0xFC) != NESPAL_HDR_TAG || (h[24] & 3) >= NESPAL_COUNT) continue;
    if(p != 0xFF && p != (h[24] & 3)) return 0xFF;
    p = h[24] & 3;
  }
  return p;
}

/* the saved palette, 0xFF when there is none (no file is the normal first run) */
static uint8_t np_file(nespal_t *m)
{
  const module_api_t *api = m->api;
  uint8_t b[4] = { 0, 0, 0, 0xFF };
  UINT got = 0;
  if(api->f_open(api->file, (const TCHAR *)NESPAL_FILE, FA_READ) == FR_OK) {
    if(api->f_read(api->file, b, sizeof(b), &got) != FR_OK || got != sizeof(b)) b[3] = 0xFF;
    api->f_close(api->file);
  }
  return (b[0] == NESPAL_MAGIC0 && b[1] == NESPAL_MAGIC1 && b[2] == NESPAL_MAGIC2 && b[3] < NESPAL_COUNT) ? b[3] : 0xFF;
}

/* the file, written in place (FA_OPEN_ALWAYS: a cut in the middle leaves the old 4 bytes or a short file, never an
   empty entry that a CREATE would have made first), and the config byte, so a reset of the player keeps it */
static void np_save(nespal_t *m, uint8_t p)
{
  const module_api_t *api = m->api;
  uint8_t b[4] = { NESPAL_MAGIC0, NESPAL_MAGIC1, NESPAL_MAGIC2, p };
  UINT put;
  if(api->f_open(api->file, (const TCHAR *)NESPAL_FILE, FA_OPEN_ALWAYS | FA_WRITE) == FR_OK) {
    if(api->f_write(api->file, b, sizeof(b), &put) == FR_OK && put == sizeof(b)) m->saved = p;
    api->f_close(api->file);
  }
  b[0] = NESPAL_CFG_ON | p;
  api->sram_write(b, NESPAL_CFG, 1);
}

/* one look: save when the core shows a palette other than the saved one */
static void np_look(nespal_t *m)
{
  uint8_t p = np_core(m);
  if(!m->dead && p < NESPAL_COUNT && p != m->saved) np_save(m, p);
}

int nespal_start(void *vst, const module_api_t *api, const char *path)
{
  nespal_t *m = vst;
  uint8_t p, c;
  (void)path;
  m->api = api;
  m->dead = 0;
  m->next = api->ticks() + NP_T(NESPAL_PERIOD_MS);
  if(!api->sram_read_to) { m->dead = 1; return 0; }
  p = np_file(m);
  m->saved = p < NESPAL_COUNT ? p : NESPAL_DEFAULT;   /* nothing saved: RGB, and the card is written only if the player leaves it */
  /* the headers the last session of the core left (PSRAM survives the trip through the menu): a newer choice is
     saved now; the SNES is held, so nothing changes them under this read */
  c = np_core(m);
  if(m->dead) return 0;
  if(c < NESPAL_COUNT && c != m->saved) np_save(m, c);
  else {
    uint8_t b = NESPAL_CFG_ON | m->saved;
    api->sram_write(&b, NESPAL_CFG, 1);
  }
  return 1;
}

void nespal_idle(void *vst)
{
  nespal_t *m = vst;
  uint32_t now;
  if(m->dead) return;
  now = m->api->ticks();
  if((int32_t)(now - m->next) < 0) return;
  m->next = now + NP_T(NESPAL_PERIOD_MS);
  np_look(m);
}

/* MODULE_CTL_HELD, from prepare_reset with the SNES held: a choice made just before the reset is kept */
void nespal_ctl(void *vst, uint32_t param)
{
  nespal_t *m = vst;
  if(param != MODULE_CTL_HELD || m->dead) return;
  np_look(m);
}

void nespal_stop(void *st)
{
  (void)st;
}

MODULE_DEFINE(nespal, nespal_t)
