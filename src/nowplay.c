#include <string.h>
#include "config.h"
#include "memory.h"
#include "snes.h"
#include "netblk.h"
#include "pcmplay.h"
#include "bgaudio.h"
#include "timer.h"
#include "modules/nsfplay/nsfmod.h"
#include "nowplay.h"

#define NP_PCM_ADDR (SRAM_NOWPLAY_ADDR + NOWPLAY_SIZE)

static uint8_t np_spc, np_seq, np_init;
static uint32_t np_sum;
static tick_t np_look;

static void np_text(uint8_t *dst, const uint8_t *src, int n)
{
  int i;
  for(i = 0; i < n && i < NP_TEXT_LEN - 1 && src[i]; i++) dst[i] = src[i];
}

void nowplay_cmd(uint8_t cmd)
{
  switch(cmd) {
    case SNES_CMD_LOADSPC:
      np_spc = 1;
      break;
    case SNES_CMD_LOAD_MENU_SPC:
      if(!bgaudio_active()) np_spc = 0;
      break;
    case SNES_CMD_SET_MENU_SPC:
    case SNES_CMD_CLR_MENU_SPC:
    case SNES_CMD_PLAY_PCM:
    case SNES_CMD_MOD_OPEN:
    case SNES_CMD_RADIO:
    case SNES_CMD_LOAD_ONBOARDING:
    case SNES_CMD_MEMTEST:
      np_spc = 0;
      break;
  }
}

void nowplay_pcm(const uint8_t *path)
{
  uint8_t b[2 * NP_TEXT_LEN];
  const uint8_t *leaf = (const uint8_t *)strrchr((const char *)path, '/'), *dir = path, *dot;
  memset(b, 0, sizeof(b));
  if(leaf) {
    const uint8_t *p;
    for(p = leaf - 1; p > path && *p != '/'; p--);
    dir = *p == '/' ? p + 1 : p;
    np_text(b + NP_TEXT_LEN, dir, leaf - dir);
    leaf++;
  } else {
    leaf = path;
  }
  dot = (const uint8_t *)strrchr((const char *)leaf, '.');
  np_text(b, leaf, dot ? dot - leaf : NP_TEXT_LEN);
  sram_writeblock(b, NP_PCM_ADDR, sizeof(b));
}

void nowplay_game(void)
{
  np_spc = 0;
  np_init = 0;
}

static __attribute__((noinline)) void np_publish(void)
{
  uint8_t b[NOWPLAY_SIZE], t[96];
  uint32_t sum = 0;
  int i;
  memset(b, 0, sizeof(b));
  sram_readblock(t, SRAM_PCMPLAY_ADDR, 4);
  if(t[0] == PCMPLAY_MAGIC0 && t[1] == PCMPLAY_MAGIC1
     && (t[3] == PCMPLAY_STATE_PLAYING || t[3] == PCMPLAY_STATE_PAUSED)) {
    b[NP_KIND] = NP_K_PCM;
    sram_readblock(b + NP_TITLE, NP_PCM_ADDR, NP_TEXT_LEN);
    sram_readblock(b + NP_SUB, NP_PCM_ADDR + NP_TEXT_LEN, NP_TEXT_LEN);
  } else {
    sram_readblock(t, SRAM_NSFPLAY_ADDR, 80);
    if(t[0] == NSFPLAY_MAGIC0 && t[1] == NSFPLAY_MAGIC1
       && (t[3] == NSFPLAY_STATE_PLAYING || t[3] == NSFPLAY_STATE_PAUSED)) {
      b[NP_KIND] = NP_K_NSF;
      np_text(b + NP_TITLE, t + 16, 32);
      np_text(b + NP_SUB, t + 48, 32);
    } else if(np_spc && snescmd_readbyte(SNESCMD_BGM_STATE) == 1) {
      b[NP_KIND] = NP_K_SPC;
      sram_readblock(t, SRAM_SPC_HEADER_ADDR + 0x23, 1);
      if(t[0] == 0x1a) {
        sram_readblock(t, SRAM_SPC_HEADER_ADDR + 0x2e, 64);
        np_text(b + NP_TITLE, t, 32);
        np_text(b + NP_SUB, t + 32, 32);
      }
    }
  }
  b[NP_TITLE + NP_TEXT_LEN - 1] = 0;
  b[NP_SUB + NP_TEXT_LEN - 1] = 0;
  for(i = NP_KIND; i < NOWPLAY_SIZE; i++) {
    if(i == NP_SEQ) continue;
    sum = sum * 31 + b[i];
  }
  if(np_init && sum == np_sum) return;
  np_init = 1;
  np_sum = sum;
  b[NP_O_VERSION] = NOWPLAY_VERSION;
  b[NP_SEQ] = ++np_seq;
  sram_writeblock(b + 2, SRAM_NOWPLAY_ADDR + 2, NOWPLAY_SIZE - 2);
  b[0] = NP_MAGIC0;
  b[1] = NP_MAGIC1;
  sram_writeblock(b, SRAM_NOWPLAY_ADDR, 2);
}

void nowplay_idle(void)
{
  tick_t now = getticks();
  if(np_init && now - np_look < MS_TO_TICKS(500)) return;
  np_look = now;
  np_publish();
}
