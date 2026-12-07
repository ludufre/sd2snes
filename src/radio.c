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

   radio.c: internet radio, the cartridge side (the contract is radio.h).  The host writes PCM
   into a ring of the ROM area; this file arms the ring on the DAC's fetcher (msu1.c), reads the
   host's write position, publishes the DAC's position and the stream's title.  Nothing here waits.
*/

#include <string.h>
#include "config.h"
#include "memory.h"
#include "msu1.h"
#include "netblk.h"
#include "radio.h"
#include "gameinfo.h"
#include "timer.h"
#include "fpga_spi.h"
#include "smc.h"
#include "bgaudio.h"
#include "usbinterface.h"

extern snes_romprops_t romprops;

_Static_assert(RADIO_PAD == MSU_DAC_BUFSIZE, "the ring's pad is what the fetcher reads past its end (msu1.c MENUQOA_PAD)");
_Static_assert(RADIO_RING + RADIO_PAD == SRAM_BSX_RADIO_SIZE, "the Town's ring region (memmap.h) is the ring and its pad");

#define RB(off) (SRAM_RADIO_ADDR + (off))
#define RG(off) (SRAM_RADIO_DIAG_ADDR + (off))
/* the FPGA's context mirror of the CPU's registers (ctx.v: $4200-$420D and $43x0-$43xA at
   $F90700 + A[8:0]), written in game mode by every core that has the context engine */
#define CTX_CPUREG(reg) (0xF90700UL + ((reg) & 0x1FF))

static uint8_t  rd_on;          /* a session holds the DAC */
static uint8_t  rd_town;        /* ... and it is a Town one (RH_REQ, radio_town_poll): no menu claim */
static uint32_t rd_base;        /* the ring's PSRAM address */
static tick_t   rd_idle_t;      /* the game loop's last radio_idle */
static uint32_t rd_pump_cyc;    /* the game loop's last pump */
static uint8_t  rd_gen;
static uint8_t  rd_bad;         /* RADIO_ERR_*: the session cannot play, the DAC is never started */
static uint8_t  rd_lost;        /* the host answered once and then went quiet (RADIO_HS_NOHOST)*/
static tick_t   rd_wr_t;        /* the tick RH_WR last moved (or the DAC last had audio) */
static uint8_t  rd_end;         /* the host set RADIO_HF_END */
static uint8_t  rd_seen;        /* the host's header of this session has been read */
static uint8_t  rd_stalls;
static uint8_t  rd_was_held;
static uint8_t  rd_tseq_done;   /* the RH_TSEQ the published title was made from */
static uint8_t  rd_tseq_have;   /* ... and rd_tseq_done holds one */
static tick_t   rd_t0;          /* the session's start */
static tick_t   rd_feed_t;      /* the tick of the last radio_feed */
static uint32_t rd_wr_prev;     /* ... to tell when it moves */
static uint32_t rd_wr;          /* the host's RH_WR at the last feed */
static uint8_t  rd_h[14];       /* the host's header (RH_WR..RH_PROBE) at the last feed */
static tick_t   rd_diag_t;      /* RADIO_DIAG's last publication */
static tick_t   rd_snap_t;      /* ... and of its snapshot of the game's CPU registers */
static tick_t   rd_probe_t;     /* the last RH_PROBE restart */
static uint8_t  rd_snap[4 + 32];
static uint8_t  rd_snap_seq;
static uint8_t  rd_bg;          /* the menu left the session playing behind it (BGA_OP_RADIO) */

#define RADIO_BG_SILENT_MS  30000

/* UTF-8 -> the menu's font codes (the Ficha's table, gameinfo_font_cp), at most cap-1 bytes
   and NUL-terminated.  Controls become spaces; the font has no ';' glyph. */
static void rd_font(const uint8_t *src, unsigned sl, uint8_t *dst, unsigned cap) {
  unsigned i = 0, o = 0;
  while(i < sl && src[i] && o + 3 < cap) {
    uint32_t cp = src[i++];
    if(cp >= 0xC2) {
      unsigned n = cp >= 0xF0 ? 3 : cp >= 0xE0 ? 2 : 1;
      cp &= cp >= 0xF0 ? 0x07 : cp >= 0xE0 ? 0x0F : 0x1F;
      while(n-- && i < sl && (src[i] & 0xC0) == 0x80) cp = cp << 6 | (src[i++] & 0x3F);
    } else if(cp >= 0x80) {
      cp = '?';                           /* a stray continuation byte, or an overlong lead */
    }
    if(cp < 0x20 || cp == 0x7F) dst[o++] = ' ';
    else if(cp == ';') dst[o++] = ',';
    else if(cp < 0x80) dst[o++] = cp;
    else o += gameinfo_font_cp(cp, dst + o);
  }
  dst[o] = 0;
}

void radio_init(void) {
  rd_on = 0;
  sram_writeblock((void *)"\0\0", RB(RD_MAGIC), 2);
}

int radio_active(void) {
  return rd_on;
}

static void rd_teardown(void) {
  if(rd_on) {
    menu_music_stop();
    if(!rd_town) menu_music_lock(0);
    rd_on = rd_town = 0;
  }
  if(sram_readbyte(RB(RD_MAGIC)) == 'R') sram_writebyte(RADIO_ST_IDLE, RB(RD_STATE));
}

void radio_shutdown(void) {
  if(rd_on) {
    if(!rd_town) menu_music_lock(0);
    rd_on = rd_town = 0;
    sram_writebyte(RADIO_ST_IDLE, RB(RD_STATE));
  }
}

static void put32(uint8_t *p, uint32_t v) {
  memcpy(p, &v, 4);                    /* little-endian on every target */
}

/* The firmware's part of the block (+0..+31), all of it at once. */
static void rd_publish(uint8_t state) {
  uint8_t b[32], st = 0;
  uint32_t level = rd_on ? menu_music_ext_level(&st) : 0, ms;
  uint8_t fmt = rd_on ? menu_music_ext_fmt(rd_seen && (rd_h[RH_FLAGS - RH_WR] & RADIO_HF_MONO)) : 0;
  memset(b, 0, sizeof(b));
  b[RD_MAGIC] = 'R'; b[RD_MAGIC + 1] = 'D';
  b[RD_VERSION] = RADIO_VERSION;
  b[RD_STATE] = state;
  b[RD_FMT] = fmt;
  b[RD_GEN] = rd_gen;
  b[RD_CAPS] = ((fpga_sfx_status() & FPGA_SFX_ST_MONO) ? RADIO_CAP_MONO : 0) | (rd_town ? RADIO_CAP_TOWN : 0);
  b[RD_ERR] = rd_bad;
  put32(b + RD_BASE, rd_base);
  put32(b + RD_SIZE, RADIO_RING);
  put32(b + RD_PLAYED, rd_wr - level);
  put32(b + RD_LEVEL, level);
  ms = (level << fmt) / (176400UL / 1000);
  b[RD_LEVEL_PCT] = ms >= RADIO_BAR_MS ? 255 : ms * 255 / RADIO_BAR_MS;
  b[RD_HSTATE] = rd_lost ? RADIO_HS_NOHOST
                 : rd_seen ? rd_h[RH_STATE - RH_WR]
                 : (getticks() - rd_t0 > MS_TO_TICKS(RADIO_NOHOST_MS) ? RADIO_HS_NOHOST : RADIO_HS_NONE);
  if(rd_seen) {                        /* the host's header counts only when it is this session's */
    b[RD_SEL] = rd_h[RH_SEL - RH_WR];
    b[RD_COUNT] = rd_h[RH_COUNT - RH_WR];
    b[RD_KBPS] = rd_h[RH_KBPS - RH_WR]; b[RD_KBPS + 1] = rd_h[RH_KBPS - RH_WR + 1];
  }
  b[RD_TSEQ] = rd_tseq_done;
  b[RD_STALLS] = rd_stalls;
  sram_writeblock(b, RB(0), sizeof(b));
}

static void put16(uint8_t *p, uint16_t v) {
  memcpy(p, &v, 2);
}

/* RADIO_DIAG (radio.h): the fetcher's prime timing every ~250 ms; in the Town, once a second, what the
   game last wrote to the CPU's DMA and memory-speed registers.  Only reads of the FPGA's mirror: the
   firmware's own PSRAM traffic is part of what is measured, so it is kept small. */
static void rd_diag(void) {
  menu_music_diag_t d;
  uint8_t b[RADIO_DIAG_SIZE], t[16];
  tick_t now = getticks();
  unsigned ch;
  if(now - rd_diag_t < MS_TO_TICKS(250)) return;
  rd_diag_t = now;
  if(rd_town && now - rd_snap_t >= MS_TO_TICKS(1000)) {
    rd_snap_t = now;
    sram_readblock(t, CTX_CPUREG(0x4200), 14);
    rd_snap[0] = t[0x0]; rd_snap[1] = t[0xB]; rd_snap[2] = t[0xC]; rd_snap[3] = t[0xD];
    for(ch = 0; ch < 8; ch++) {
      sram_readblock(t, CTX_CPUREG(0x4300 + ch * 16), 7);
      rd_snap[4 + ch * 4] = t[0]; rd_snap[5 + ch * 4] = t[1];
      rd_snap[6 + ch * 4] = t[4]; rd_snap[7 + ch * 4] = t[6];
    }
    rd_snap_seq++;
  }
  menu_music_diag(&d);
  memset(b, 0, sizeof(b));
  b[RG_MAGIC] = 'R'; b[RG_MAGIC + 1] = 'G';
  b[RG_VERSION] = RADIO_DIAG_VERSION;
  b[RG_GEN] = rd_gen;
  put16(b + RG_KICKS, d.kicks);
  put16(b + RG_SAMPLES, d.samples);
  put16(b + RG_PRIME_US, d.prime_us);
  put16(b + RG_GAP_US, d.gap_us);
  put16(b + RG_PRIME_MIN_US, d.prime_min_us);
  put16(b + RG_PRIME_MAX_US, d.prime_max_us);
  put16(b + RG_GAP_MAX_US, d.gap_max_us);
  put16(b + RG_PROBES, d.probes);
  b[RG_FMT] = d.fmt;
  b[RG_SNAP_SEQ] = rd_snap_seq;
  memcpy(b + RG_CPUREG, rd_snap, sizeof(rd_snap));
  b[RG_LATE] = fpga_sfx_status() >> 3;
  sram_writeblock(b, RG(0), sizeof(b));
}

/* RH_PROBE: the host asks for a timed restart of the fetcher every probe*100 ms (diagnostics). */
static void rd_probe(void) {
  uint8_t p = rd_seen ? rd_h[RH_PROBE - RH_WR] : 0;
  if(!p || getticks() - rd_probe_t < MS_TO_TICKS(100UL * p)) return;
  if(menu_music_probe()) rd_probe_t = getticks();
}

/* Called by the DAC's pump loop (msu1.c menu_music_work), a few times a tick: the host's count of
   bytes written, once per tick, goes to the pump.  The mono request is latched here before the DAC
   starts. */
void radio_feed(void) {
  tick_t now = getticks();
  if(now == rd_feed_t) return;
  rd_feed_t = now;
  sram_readblock(rd_h, RB(RH_WR), sizeof(rd_h));
  if(rd_h[RH_GEN - RH_WR] != rd_gen) return;        /* the previous session's header, or none yet */
  rd_seen = 1;
  memcpy(&rd_wr, rd_h, 4);
  if(rd_h[RH_FLAGS - RH_WR] & RADIO_HF_END) { rd_end = 1; return; }
  if(menu_music_ext_fmt(rd_h[RH_FLAGS - RH_WR] & RADIO_HF_MONO) == 0
     && (rd_h[RH_FLAGS - RH_WR] & RADIO_HF_MONO))
    rd_bad = RADIO_ERR_MONO;                         /* asked for mono, cannot: the ring would play at half speed */
  if(!rd_bad) menu_music_ext_feed(rd_wr);
  if(rd_wr != rd_wr_prev) { rd_wr_prev = rd_wr; rd_wr_t = now; rd_lost = 0; }
}

/* The title and the station of the host, in the menu's codes, when the host moved RH_TSEQ.  The
   sequence is read before and after: a title the host was writing meanwhile is taken next pass. */
static void rd_title(void) {
  uint8_t tseq = rd_h[RH_TSEQ - RH_WR];
  uint8_t host[RH_TITLE_LEN], out[RD_TITLE_LEN];
  if(!rd_seen || (rd_tseq_have && tseq == rd_tseq_done)) return;
  sram_readblock(host, RB(RH_STATION), RH_STATION_LEN);
  rd_font(host, RH_STATION_LEN, out, RD_STATION_LEN);
  sram_writeblock(out, RB(RD_STATION), RD_STATION_LEN);
  sram_readblock(host, RB(RH_TITLE), RH_TITLE_LEN);
  rd_font(host, RH_TITLE_LEN, out, RD_TITLE_LEN);
  sram_writeblock(out, RB(RD_TITLE), RD_TITLE_LEN);
  if(sram_readbyte(RB(RH_TSEQ)) == tseq) { rd_tseq_done = tseq; rd_tseq_have = 1; }
}

/* Once per menu-loop pass while a session lasts: the block, and the end of a session some one
   else ended (a console reset takes the DAC). */
void radio_idle(void) {
  uint8_t st = 0, state;
  if(!rd_on) return;
  menu_music_ext_level(&st);
  if(!(st & 4)) {                      /* the ring is no longer the DAC's */
    rd_teardown();
    return;
  }
  radio_feed();
  rd_title();
  if(!(st & 1) || (st & 2)) {          /* nothing to play: a host whose count stopped for RADIO_NOHOST_MS is gone */
    if(rd_seen && getticks() - rd_wr_t > MS_TO_TICKS(RADIO_NOHOST_MS)) rd_lost = 1;
  } else {
    rd_wr_t = getticks();
  }
  if(rd_bg && getticks() - (rd_seen ? rd_wr_t : rd_t0) > MS_TO_TICKS(RADIO_BG_SILENT_MS))
    rd_end = 1;
  if(rd_end) {                         /* the host ended it: as a B on the menu */
    rd_publish(RADIO_ST_IDLE);
    rd_teardown();
    return;
  }
  if(rd_bad) state = RADIO_ST_ERROR;
  else if(!(st & 1)) state = RADIO_ST_STARTING;
  else if(st & 2) state = RADIO_ST_STALLED;
  else state = RADIO_ST_PLAYING;
  if((st & 2) && !rd_was_held) rd_stalls++;
  rd_was_held = (st & 2) ? 1 : 0;
  rd_publish(state);
  if(rd_bad) rd_teardown(), sram_writebyte(RADIO_ST_ERROR, RB(RD_STATE));
  else {
    rd_diag();
    if(state == RADIO_ST_PLAYING) rd_probe();
  }
}

/* What a start does in the menu and in the Town alike: a new gen, the block and the counters zeroed,
   the ring armed on the DAC's fetcher (held until the lead is in). */
static void rd_open(uint32_t base, int town) {
  rd_teardown();
  if(!++rd_gen) rd_gen = 1;
  sram_memset(RB(0), RADIO_BLK_SIZE, 0);
  memset(rd_h, 0, sizeof(rd_h));
  rd_lost = rd_end = rd_seen = rd_bad = rd_stalls = rd_was_held = rd_tseq_have = rd_tseq_done = rd_bg = 0;
  rd_wr = rd_wr_prev = 0;
  rd_t0 = getticks();
  rd_feed_t = rd_t0 - 1;
  rd_wr_t = rd_t0;
  rd_base = base;
  rd_town = town;
  rd_idle_t = rd_t0;
  rd_diag_t = rd_t0 - MS_TO_TICKS(250);
  rd_snap_t = rd_t0 - MS_TO_TICKS(1000);
  rd_probe_t = rd_t0;
  memset(rd_snap, 0, sizeof(rd_snap));
  sram_memset(RG(0), RADIO_DIAG_SIZE, 0);
  menu_music_stop();                   /* an FMV soundtrack of the info screen, if one is up */
  if(!town) menu_music_lock(1);
  menu_music_play_ext(base, RADIO_RING, RADIO_LEAD_MS, RADIO_RESUME_MS, town);
  rd_on = 1;
}

void radio_start(void) {
  rd_open(SRAM_ROM_ADDR, 0);
  rd_publish(RADIO_ST_STARTING);
  netblk_wifi_req();                   /* the menu's request in WIFI_BLK goes to the host now */
}

/* ---- the BS-X Town (radio.h, THE TOWN) ---- */

/* The game loop's ~260 ms gate, mapper 3 only: the host's request opens a session (a request during
   one is a host that restarted: a new session).  Nothing in an MSU-1 game: its own loop owns the DAC. */
void radio_town_poll(void) {
  if(romprops.has_msu1 || (rd_on && !rd_town)) return;
  if(!sram_readbyte(RB(RH_REQ))) return;
  rd_open(SRAM_BSX_RADIO_ADDR, 1);     /* zeroes the block: RH_REQ too, the host's sign it was taken */
  if(!fpga_msu_volume()) {             /* no reconfiguration since the menu, which set it: 0 = never set */
    rd_bad = RADIO_ERR_MUTE;
    rd_publish(RADIO_ST_ERROR);
    rd_teardown();
    sram_writebyte(RADIO_ST_ERROR, RB(RD_STATE));
    return;
  }
  rd_publish(RADIO_ST_STARTING);
}

/* Every turn of the game loop: the menu loop's pump (menu_sfx_pump + menu_music_work, which reads the
   host's count once a tick), at most every ~0.5 ms -- the pump counts the DAC's half-buffers by the
   cycle counter, a turn missing some loses nothing -- and the block once per ~20 ms, as the menu loop
   does.  The USB PUTs of the audio are served by the game loop's own usbint_handler. */
void radio_game_service(void) {
  uint32_t cyc;
  if(!rd_on) return;
  cyc = getcycles();
  if(cyc - rd_pump_cyc < CONFIG_CPU_FREQUENCY / 2000) return;
  rd_pump_cyc = cyc;
  menu_sfx_pump();
  menu_music_work();
  if(getticks() - rd_idle_t >= MS_TO_TICKS(20)) {
    rd_idle_t = getticks();
    radio_idle();
  }
}

/* The console's reset line moved: the FPGA's fetcher is reset with the console (sfxdma.v), a Town
   session ends (the host sees RADIO_ST_IDLE and asks again if it still wants one). */
void radio_game_reset(void) {
  if(rd_on && rd_town) rd_teardown();
}

void radio_stop(void) {
  rd_teardown();
  netblk_wifi_req();
}

void radio_menu_pump(void) {
  if(rd_on && !rd_town && usbint_handler_mem()) radio_feed();
}

#define RADIO_QUIET_MS      100
void radio_drain(void) {
  tick_t t0 = getticks(), last = t0;
  while(getticks() - last < MS_TO_TICKS(RADIO_QUIET_MS) && getticks() - t0 < MS_TO_TICKS(1000))
    if(usbint_handler_mem()) last = getticks();
    else sleep_ms(1);
}

void radio_background(void) {
  if(rd_on && !rd_town) rd_bg = 1;
}

/* A player of the browser takes the DAC from a menu session (bgaudio_gate): the stop the menu's B
   sends, request for the host included. */
void radio_stop_host(void) {
  if(!rd_on || rd_town) return;
  sram_writebyte(WIFI_OP_RADIO_STOP, SRAM_WIFI_ADDR + WQ_OP);
  radio_stop();
  radio_drain();
}
