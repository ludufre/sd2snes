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

   netblk.c: the network block and the WiFi request stamp (the contract is netblk.h).
   Everything lives in BSRAM: the firmware keeps only the event counter and the mode.
*/

#include <string.h>
#include "config.h"
#include "version.h"
#include "cfg.h"
#include "memory.h"
#include "smc.h"
#include "fpga.h"
#include "util.h"
#include "cheat.h"
#include "netblk.h"
#include "timer.h"
#include "uart.h"
#include "usbinterface.h"
#include "radio.h"
#include "msu1.h"
#include "fpga_spi.h"

extern cfg_t CFG;
extern snes_romprops_t romprops;

#define NB(off) (SRAM_NETBLK_ADDR + (off))

static uint32_t nb_seq;
static uint8_t  nb_mode;

/* +0..+23 of a fresh block: mode boot, no flags, seq 0, no CRC */
static const uint8_t nb_hdr[24] = {
  'N', 'B', NETBLK_VERSION, NB_MODE_BOOT, NETBLK_SIZE & 0xff, NETBLK_SIZE >> 8, 0, NB_EV_N,
  0, 0, 0, 0,  0, 0, 0, 0,
  NB_FWVER, 0,  NB_PATH, 0,  NB_LASTSAVE, 0,  NB_HOST & 0xff, NB_HOST >> 8
};

static void nb_str(const char *s, uint32_t off, uint16_t cap) {
  uint16_t n = strlen(s);
  if(n >= cap) n = cap - 1;
  sram_writeblock((void *)s, NB(off), n);
  sram_writebyte(0, NB(off + n));
}

/* What never changes after the boot: the magic, the version, the size, the queue's length, the
   four offsets and the version text.  Written at the boot and again at every menu load: the
   block lives in a bank the console can write, and with these gone (found zeroed once, after a
   menu reload) the host stops seeing a block at all and never writes its area again -- no
   Settings > Link, no internet icon -- until the next power cycle.  The mode byte in between is
   the caller's to set right after (netblk_mode); seq, the game flags and the queue stay. */
static void nb_fixed(void) {
  sram_writeblock((void *)nb_hdr, NB(0), NB_H_GFLAGS);
  sram_writebyte(NB_EV_N, NB(NB_H_EVN));
  sram_writeblock((void *)(nb_hdr + NB_H_VER_OFF), NB(NB_H_VER_OFF), sizeof(nb_hdr) - NB_H_VER_OFF);
  nb_str(CONFIG_VERSION, NB_FWVER, NB_FWVER_LEN);
}

/* Once per firmware boot, the host area and the host's CLOUDIDX included: PSRAM keeps
   them across a short power cycle, and a host's line on System Information (or its
   hardcore request, or its cloud index) would outlive the host. */
void netblk_init(void) {
  nb_seq = 0;
  nb_mode = NB_MODE_BOOT;
  sram_writelong(0, SRAM_CLOUDIDX_ADDR);
  sram_writeshort(0, SRAM_RALIST_ADDR);
  sram_writeshort(0, SRAM_RALOOK_ADDR);
  sram_memset(NB(0), NETBLK_SIZE, 0);
  sram_writeblock((void *)nb_hdr, NB(0), sizeof(nb_hdr));
  nb_fixed();
  sram_memset(SRAM_RA_SFX_ADDR, RA_SFX_SIZE, 0);
  radio_init();
}

/* The entry first, seq last (netblk.h). */
void netblk_event(uint8_t type, uint32_t arg) {
  uint8_t e[NB_EV_SIZE];
  uint32_t n = nb_seq + 1;
  e[0] = type;
  e[1] = nb_mode;
  e[2] = n;
  e[3] = n >> 8;
  memcpy(e + 4, &arg, 4);
  sram_writeblock(e, NB(NB_EVQ) + (nb_seq % NB_EV_N) * NB_EV_SIZE, NB_EV_SIZE);
  nb_seq = n;
  sram_writelong(n, NB(NB_H_SEQ));
}

void netblk_mode(uint8_t mode, uint8_t type, uint32_t arg) {
  nb_mode = mode;
  sram_writebyte(mode, NB(NB_H_MODE));
  netblk_event(type, arg);
}

uint8_t netblk_current_mode(void) {
  return nb_mode;
}

void netblk_set_flag(uint8_t flag) {
  sram_writebyte(sram_readbyte(NB(NB_H_GFLAGS)) | flag, NB(NB_H_GFLAGS));
}

/* A game is running: path, flags and (no) CRC, then the mode and the event. */
void netblk_game(const uint8_t *path) {
  uint8_t f = 0;
  nb_str((const char *)path, NB_PATH, NB_PATH_LEN);
  if(current_ips_srm_source[0]) f |= NB_GF_PATCHED;
#ifdef CONFIG_RA_SNAP
  if(CFG.enable_ingame_hook || ra_hook_forced) f |= NB_GF_HOOK;
#else
  if(CFG.enable_ingame_hook) f |= NB_GF_HOOK;
#endif
  if(romprops.fpga_conf && romprops.fpga_conf != FPGA_BASE && romprops.fpga_conf != FPGA_DSP)
    f |= NB_GF_NOWRAM;
#ifdef CONFIG_RA_SNAP
  if(ra_hardcore) f |= NB_GF_HARDCORE;
  if(ra_off) f |= NB_GF_RA_OFF;
#endif
  sram_writebyte(f, NB(NB_H_GFLAGS));
  sram_writelong(0, NB(NB_H_CRC));
  sram_writeshort(0, SRAM_RALIST_ADDR);   /* the list of the game before (netblk.h, RALIST) */
  netblk_ra_sfx_game();
  netblk_mode(NB_MODE_GAME, NB_EV_GAME_START, f);
}

/* The caps (netblk.h, CAPS): from the menu image loaded last and the settings.  Every menu
   load and every SAVE_CFG. */
static void nb_caps(void) {
  /* The unlock sound (RA_SFX below) plays at the MSU-1 volume register, which only the SNES
     writes: the menu's NMI sets it to full every frame, but only while FEAT_MSU1 is on, which
     used to wait for the first menu sound -- with the menu sounds off, a game then started with
     the register at 0 (its value after a configuration of the FPGA) and the sound was mute.  The
     menu has no use for the bit otherwise; every game load takes it away (menu_sfx_shutdown). */
  if(CFG.ra_sound && !(current_features & FEAT_MSU1))
    fpga_set_features(current_features | FEAT_MSU1);
  sram_writebyte(NB_CAP_RADIO | NB_CAP_RADIO_TOWN | NB_CAP_RA_SFX | NB_CAP_RA_LIST
#ifdef CONFIG_RA_SNAP
                 | (menu_cap_feat() & MENU_CAP_FEAT_RA ? NB_CAP_RA_CFG : 0)
#endif
                 | (CFG.link_clock ? 0 : NB_CAP_CLOCK_MANUAL)
                 , NB(NB_H_CAPS));
}

/* Every menu load, right before the menu loop: the caps from the image just loaded, then
   the mode and the event. */
void netblk_menu(void) {
  nb_fixed();
  nb_caps();
  netblk_mode(NB_MODE_MENU, NB_EV_MENU_READY, 0);
}

/* SNES_CMD_SAVE_CFG wrote config.yml: a setting the host follows may have changed. */
void netblk_cfg(void) {
  nb_caps();
  netblk_event(NB_EV_CFG_CHANGED, 0);
}

/* The host area outlives its host (netblk.h, HOST AREA): an sd2snes+ Link unplugged or hung
   leaves 'H','S' behind, and with it the statusbar's internet icon, Settings > Link and the
   host's line on System Information.  A host that is there talks to the cart all the time (the
   Link reads NETBLK every half second in the menu, and its INFO every few seconds), so with an
   area in place and no command for NB_HOST_SILENT_MS the area goes, as at boot.  Not before
   the first command since boot (no host to judge), and one look per silence.  Menu loop. */
void netblk_host_watch(void) {
  static tick_t judged;
  tick_t t = usbint_last_heard();
  /* signed: the stamp is the tick | 1, up to a tick ahead of getticks() */
  if(!t || t == judged || usbint_cmd_pending() || (int)(getticks() - t) < MS_TO_TICKS(NB_HOST_SILENT_MS)) return;
  judged = t;
  if(sram_readshort(NB(NB_HOST + NB_HS_MAGIC)) != ('H' | 'S' << 8)) return;
  sram_memset(NB(NB_HOST), NB_HOST_LEN, 0);
  printf("netblk: the USB host went quiet, its area cleared\n");
}

void netblk_saved(uint8_t kind, uint8_t slot, const char *path) {
  nb_str(path_leaf(path), NB_LASTSAVE, NB_LASTSAVE_LEN);
  netblk_event(NB_EV_SAVE_WRITTEN, kind | (uint32_t)slot << 8);
}

/* SNES_CMD_WIFI_*: the menu's request is in WIFI_BLK; number it for the host.  The
   answered seq is set one behind first: after a power-on the block holds whatever the
   PSRAM held, and an answered seq that happened to equal the new seq would read as the
   answer.  The USB host is served from this same loop, so no answer lands in between. */
void netblk_wifi_req(void) {
  uint8_t s = sram_readbyte(SRAM_WIFI_ADDR + WQ_SEQ) + 1;
  sram_writebyte(s - 1, SRAM_WIFI_ADDR + WQ_ANS_SEQ);
  sram_writebyte(s, SRAM_WIFI_ADDR + WQ_SEQ);
  netblk_event(NB_EV_WIFI_REQ, sram_readbyte(SRAM_WIFI_ADDR + WQ_OP) | (uint32_t)s << 8);
}

/* BS-X (netblk.h): a host with NB_HS_F_BSX writes the Town's page window while the cart loads.
   Bounded by NB_BSX_WAIT_MS; only memory commands are served meanwhile (usbint_handler_mem). */
void netblk_bsx_wait(void) {
  static uint8_t load;
  uint8_t hs[NB_HS_FLAGS + 1];
  sram_readblock(hs, NB(NB_HOST), sizeof(hs));
  if(hs[NB_HS_MAGIC] != 'H' || hs[NB_HS_MAGIC + 1] != 'S' || !(hs[NB_HS_FLAGS] & NB_HS_F_BSX)) return;
  if(!++load) load = 1;
  netblk_event(NB_EV_BSX_LOAD, load);
  tick_t t0 = getticks();
  while(sram_readbyte(NB(NB_HOST + NB_HS_BSX_ACK)) != load) {
    if(getticks() - t0 > MS_TO_TICKS(NB_BSX_WAIT_MS)) {
      printf("BS-X: no page from the host (load %u)\n", load);
      return;
    }
    if(!usbint_handler_mem()) sleep_ms(1);
  }
  printf("BS-X: host page in %u ms (load %u)\n", (unsigned)((getticks() - t0) * 10), load);
}

/* ---- the RetroAchievements unlock sound (netblk.h, RA_SFX) ---- */

#define RS(off) (SRAM_RA_SFX_ADDR + (off))
static const char ra_sfx_file[] = "/sd2snes/sfx_achievement.pcm";
static uint8_t rs_tried;    /* the sound was looked for in this game: its PSRAM copy is there (or known absent) */
static uint8_t rs_fired;    /* ... and played: a console reset may have cut it in the middle */
static tick_t  rs_t;        /* the last look at RS_REQ */

/* Every game start (netblk_game): what the host asked before the game is not played. */
void netblk_ra_sfx_game(void) {
  uint8_t b[2];
  b[0] = sram_readbyte(RS(RS_REQ));
  b[1] = RS_R_NONE;
  sram_writeblock(b, RS(RS_DONE), 2);
  rs_tried = rs_fired = 0;
}

/* The file of unlock sound n (CFG.ra_sound's 1..4): 1 = the file as it is, 2..4 = with that digit
   before ".pcm".  out: sizeof(ra_sfx_file) + 1 bytes. */
static void rs_name(char *out, uint8_t n) {
  char *p = out + sizeof(ra_sfx_file) - 5;
  memcpy(out, ra_sfx_file, sizeof(ra_sfx_file) - 5);
  if(n > 1) *p++ = '0' + n;
  memcpy(p, ra_sfx_file + sizeof(ra_sfx_file) - 5, 5);
}

/* Settings' preview (the menu's SFX mailbox, snes.c): unlock sound n, 1..4, once.  Played as a
   clip's sound is, from the card through the menu loop's DAC pump (menu_music_play, no loop), not
   by the effect fetcher: the menu's own effects go through the fetcher and stay out while a
   clip's sound plays, so neither the confirm blip nor the cursor can cut the preview or share
   the fetcher with it.  msu1.h declares these.  1 = it plays. */
static char rs_pv_name[sizeof(ra_sfx_file) + 1];
int ra_sfx_preview(uint8_t n) {
  rs_name(rs_pv_name, n);
  if(menu_music_play(rs_pv_name) != 0xA0) return 0;
  menu_music_noloop(1);   /* (after the play, which starts every clip as a looping one) */
  menu_music_lock(1);     /* the DAC is ours: the game info screen's idle check leaves it alone */
  return 1;
}

void ra_sfx_preview_end(void) {
  menu_music_lock(0);
  menu_music_stop();
  menu_music_noloop(0);
}

/* The rules of netblk.h, in their order.  The fetcher (sfxdma.v) is in the base core alone, in
   each of its builds (fpga_base, and the Mk.II's fpga_basex / fpga_bsx); a game on a chip core or
   another console's has none.  The sound lives in the menu's effect window, which no ROM of the
   base core reaches (memmap.h): a larger one would be overwritten, and is told apart all the same. */
static uint8_t rs_play(void) {
  int first;
  if(!CFG.ra_sound) return RS_R_OFF;
  if(romprops.has_msu1) return RS_R_MSU1;
  if(radio_active()) return RS_R_RADIO;
  if((romprops.fpga_conf && romprops.fpga_conf != FPGA_BASE)
     || romprops.romsize_bytes > SRAM_MENU_SFX_ADDR) return RS_R_CORE;
  if(!fpga_msu_volume()) return RS_R_MUTE;
  first = !rs_tried;
  rs_tried = 1;
  {
    char name[sizeof(ra_sfx_file) + 1];
    rs_name(name, CFG.ra_sound);
    if(!game_sfx_play(name, first)) return RS_R_NOFILE;
  }
  rs_fired = 1;
  return RS_R_PLAYED;
}

/* Both game loops, at every turn: a look at RS_REQ every ~100 ms, the answer written at once.
   The MSU-1 loop only answers (rs_play's second rule): one call each, so the two cannot drift. */
void netblk_ra_sfx_poll(void) {
  uint8_t b[RS_DONE + 1], a[2];
  if(getticks() - rs_t < MS_TO_TICKS(100)) return;
  rs_t = getticks();
  sram_readblock(b, RS(0), sizeof(b));
  if(b[RS_REQ] == b[RS_DONE]) return;
  a[0] = b[RS_REQ];                    /* RS_DONE */
  a[1] = rs_play();                    /* RS_RES */
  sram_writeblock(a, RS(RS_DONE), 2);
  printf("RA sound: request %u -> %u\n", a[0], a[1]);
}

/* The console's reset line moved: the fetcher is reset with the console (sfxdma.v) and a sound
   cut in the middle would leave the DAC looping its 2 KB.  A fetch of nothing drains it to
   silence (menu_sfx_silence, the menu's own way out of the same thing). */
void netblk_ra_sfx_reset(void) {
  if(rs_fired) {
    rs_fired = 0;
    menu_sfx_silence();
  }
}
