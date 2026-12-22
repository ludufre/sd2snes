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
#include "sgb.h"
#include "snes.h"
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
#include "crc32.h"
#include "cic.h"
#include "fileops.h"
#include "loadctx.h"
#include "gameopt.h"
#include "linkplay.h"
#include "sdkgate.h"
#include "xc.h"        /* xc_lp_ready, xc_crc_get: Xeno Crisis on map 3 */

extern cfg_t CFG;
extern snes_romprops_t romprops;
extern uint32_t sram_crc_romsize;
extern snes_status_t STS;

/* the game's video mode in the Link Play mode is VIDMODE_AUTO, the ROM's region (linkplay.h) */
_Static_assert(LP_VIDMODE_GAME == VIDMODE_AUTO, "LP_VIDMODE_GAME is cfg.h's VIDMODE_AUTO");

#define NB(off) (SRAM_NETBLK_ADDR + (off))
#define LP(off) (SRAM_LPARM_ADDR + (off))

static uint32_t nb_seq;
static uint8_t  nb_mode;

/* Link Play (netblk.h, LPARM; the rules are linkplay.h's) */
uint8_t linkplay_on;
static uint8_t lp_map;                /* NB_LPMAP_* of the core the last game load configured (linkplay_core) */
static uint8_t lp_room_region = LP_REGION_NONE;   /* the region of LR_PATH's SNES ROM (netblk_room_game) */
static uint8_t lp_pair;               /* the SuperCIC was in pair mode at the last look (lp_pair_look) */
static struct {
  uint32_t key;                       /* the image the two below are of (lp_image_key), 0 = none */
  uint32_t off;                       /* its bytes summed so far */
  uint32_t crc;                       /* the running value; its CRC32 once all of them are */
  tick_t   t;                         /* the last look at the block */
  uint32_t fill_left;                 /* bytes of the host's fill request still to write, 0 = none */
  uint8_t  want;                      /* LP_F_CRC at that look */
  uint8_t  fill_req, fill_val;        /* the LP_FILL_REQ being served, and its LP_FILL */
  uint8_t  save;                      /* the load's block asked for its save staged (LP_F_SAVE) */
  uint8_t  applied;                   /* an LP_APPLY was carried out in this load: only then a KEEP is latched */
  uint8_t  backup;                    /* LP_F_BACKUP latched with it: answered LP_BK_OWN */
  uint8_t  keep;                      /* LP_F_KEEP latched: the RAM goes to the card at the end, */
  uint32_t keep_crc;                  /* ... if its CRC32 is no longer this one (LP_KEEP_CRC) */
} lp;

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
   hardcore request, its cloud index, its policy) would outlive the host. */
void netblk_init(void) {
  nb_seq = 0;
  nb_mode = NB_MODE_BOOT;
  sram_writelong(0, SRAM_CLOUDIDX_ADDR);
  sram_writeshort(0, SRAM_RALIST_ADDR);
  sram_writeshort(0, SRAM_RALOOK_ADDR);
  sram_memset(NB(0), NETBLK_SIZE, 0);
  sram_writeblock((void *)nb_hdr, NB(0), sizeof(nb_hdr));
  nb_fixed();
  /* LPARM, RA_SFX and the free bytes between them */
  sram_memset(SRAM_LPARM_ADDR, SRAM_RA_SFX_ADDR + RA_SFX_SIZE - SRAM_LPARM_ADDR, 0);
  _Static_assert(SRAM_LROOM_ADDR + LROOM_SIZE == SRAM_LPFP_ADDR, "one memset clears LROOM and LPFP");
  sram_memset(SRAM_LROOM_ADDR, LROOM_SIZE + LPFP_SIZE, 0);   /* the rooms block, whole, and the host's fingerprints (netblk.h) */
  sram_writeshort(0, SRAM_LPOLICY_ADDR);   /* the host's policy: its magic only, the menu's ack (+10) stays */
  sram_memset(SRAM_LFRIEND_ADDR, LFRIEND_SIZE, 0);
  lp_room_region = LP_REGION_NONE;    /* with LR_PATH */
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

/* the mode, STATE (`st`: every mode change rewrites the byte, NB_ST_LOADING going), the event */
static void nb_mode_st(uint8_t mode, uint8_t st, uint8_t type, uint32_t arg) {
  nb_mode = mode;
  sram_writebyte(st, NB(NB_H_STATE));
  sram_writebyte(mode, NB(NB_H_MODE));
  netblk_event(type, arg);
}

void netblk_mode(uint8_t mode, uint8_t type, uint32_t arg) {
  nb_mode_st(mode, 0, type, arg);
}

/* NB_ST_LOADING (netblk.h, STATE): set by the menu loop when a game load starts, cleared by the
   next mode change or by the menu loop when the load was refused. */
void netblk_loading(uint8_t on) {
  sram_writebyte(on ? NB_ST_LOADING : 0, NB(NB_H_STATE));
}

uint8_t netblk_current_mode(void) {
  return nb_mode;
}

void netblk_set_flag(uint8_t flag) {
  sram_writebyte(sram_readbyte(NB(NB_H_GFLAGS)) | flag, NB(NB_H_GFLAGS));
}

extern sgb_romprops_t sgb_romprops;

/* The bytes of the running game's ROM image (linkplay.h): load_rom leaves the file's size
   without the copier header in sram_crc_romsize. */
static uint32_t lp_size(void) {
  /* a Game Boy game: its ROM is the file at PSRAM 0, what load_rom sized is the SNES BIOS */
  if(sgb_romprops.has_sgb) return sgb_gb_filesize;
  return lp_image_size(sram_crc_romsize, romprops.romsize_bytes);
}

/* NB_CAP2_LPGSU (netblk.h, CAPS2), linkplay.h lp_cap2_gsu: the Mk.III's fpga_gsu.bi3 has the map in
   its release; the Mk.II's GSU core has it only in fpga_gsulp.bit, so there the bit says that file is
   on the card.  Looked at with the other caps (a menu load, a SAVE_CFG) and by nb_gsu_refresh, never
   per turn. */
static uint8_t nb_cap2_gsu(void) {
#ifdef CONFIG_MK2
  return lp_cap2_gsu(1, file_exists((const char*)FPGA_GSULP));
#else
  return lp_cap2_gsu(0, 0);
#endif
}

/* NB_CAP2_LPGSU looked at again (the Mk.II's; the Mk.III's never moves): fpga_gsulp.bit comes and goes
   while the menu runs (a USB host's PUT and MV, the file manager), and with only the menu load's look
   the bit stayed 0 until the menu loaded again, while load_chip_core, which looks at the file at the
   load, already ran the game on it -- the host refused that session for a core without the map
   (WQ_RM_R_CARTFW).  So the bit is looked at again where a host judges it: every GAME_START, and the
   menu's request of a Link Play room or of the Link Play list (netblk_wifi_req), before their events. */
static void nb_gsu_refresh(void) {
#ifdef CONFIG_MK2
  uint8_t c2 = sram_readbyte(NB(NB_H_CAPS2));
  sram_writebyte((c2 & ~NB_CAP2_LPGSU) | nb_cap2_gsu(), NB(NB_H_CAPS2));
#endif
}

/* the game SDK's decision of the last load (sdkgate.h; written by memory.c idreg_open) */
uint8_t sdk_status;

/* A game is running: path, flags and the CRC when it is the image of before, then the mode and
   the event. */
void netblk_game(const uint8_t *path) {
  uint8_t f = 0;
  uint32_t size = lp_size();
  uint32_t key = lp_image_key(path, size);
  if(lp_crc_reuse(lp.key, lp.off, key, size, current_ips_srm_source[0] != 0)) {
    f = NB_GF_CRC;
  } else {
    lp.key = current_ips_srm_source[0] ? 0 : key;
    lp.off = 0;
    lp.crc = crc32_init();
  }
  lp.fill_left = 0;   /* a fill the game before left half done is not this game's */
  if(linkplay_on) f |= NB_GF_LINKPLAY;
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
  /* the SGB and GBC cores of both boards; not the MSU-1 build of the Mk.II SGB core
     (fpga_sgb_msu, another file), which has no register path: its 0x80FFxx is plain PSRAM */
  if(sgb_romprops.has_sgb && (romprops.fpga_conf == FPGA_SGB || romprops.fpga_conf == FPGA_GBC))
    f |= NB_GF_GBCORE;
  sram_writebyte(f, NB(NB_H_GFLAGS));
  /* the game SDK (sdk_abi.h): its mailbox open, or asked for (memory.c idreg_open) */
  sram_writebyte(sdk_status == IDREG_SDK_OPEN ? NB_GF2_SDK | NB_GF2_SDK_ASKED
                 : sdk_status ? NB_GF2_SDK_ASKED : 0, NB(NB_H_GFLAGS2));
  sram_writebyte(lp_map, NB(NB_H_LPMAP));   /* the map of this game's core (netblk.h, THE MAP) */
  sram_writelong(f & NB_GF_CRC ? lp.crc : 0, NB(NB_H_CRC));
  /* XCCRC (netblk.h, LPX): Xeno Crisis on map 3, summed by its load (xc.c); with its two STATE bits,
     before the event */
  {
    uint32_t x = 0;
    uint8_t st = romprops.has_xc && lp_map == NB_LPMAP_ROMBLOB && xc_crc_get(&x) ? NB_ST_XCPEND | NB_ST_XCCRC : 0;
    sram_writelong(st ? x : 0, SRAM_LPX_ADDR + LPX_XCCRC);
    sram_writelong(0, SRAM_LPX_ADDR + LPX_HOOK_RESET);   /* and the hook's counters (+4..+7) */
    sram_writeshort(0, SRAM_RALIST_ADDR);   /* the list of the game before (netblk.h, RALIST) */
    netblk_ra_sfx_game();
    nb_gsu_refresh();   /* the core this load chose by its own look at the card (load_chip_core) */
    nb_mode_st(NB_MODE_GAME, st, NB_EV_GAME_START, f);
  }
}

/* Is the SuperCIC in pair mode now: the test a game load makes before it sets the video mode
   (load_set_features: get_cic_state() == CIC_PAIR; STM.pairmode is 1 also for a SuperCIC that is
   not in pair mode, CIC_SCIC, whose console runs at its own standard).  About 10 ms of sampling:
   only where a room's game is chosen or a Link Play room asked for. */
static void lp_pair_look(void) {
  lp_pair = get_cic_state() == CIC_PAIR;
}

/* NB_CAP2_PAL (linkplay.h lp_cap2_pal): the video standard the game of a session will run at -- in
   pair mode the region of the room's ROM, otherwise the console's own as the menu read it at its boot
   (ST_IS_PAL, in STS since the menu's last command). */
static uint8_t nb_cap2_pal(void) {
  return lp_cap2_pal(lp_pair, lp_room_region, menu_cap_feat() & MENU_CAP_FEAT_VIDEO, STS.is_pal);
}

/* NB_CAP2_PAL rewritten when what it is made of moved, in the menu (netblk.h, CAPS2): after every
   command of the menu (status_save_from_menu read STS again: a menu that just booted wrote ST_IS_PAL
   with its first command), when a room's game is chosen, and before every SNES_CMD_WIFI_* event. */
void netblk_pal_refresh(void) {
  uint8_t c2;
  if(nb_mode != NB_MODE_MENU) return;
  c2 = sram_readbyte(NB(NB_H_CAPS2));
  if((c2 & NB_CAP2_PAL) != nb_cap2_pal()) sram_writebyte(c2 ^ NB_CAP2_PAL, NB(NB_H_CAPS2));
}

/* SNES_CMD_LINK_GAME, after link_game_from (card overlay 2) wrote LR_PATH = `path`: the region of
   that ROM, as the load that the host's USB BOOT makes of it will find it (smc_id on the file, the
   way gameopt_classify asks it in the menu; card overlay 5), and the CIC's state.  A file that is not
   a SNES ROM, or a failed command: no region.  NB_CAP2_PAL then says what that game will run at.
   With `ask` (a room's Create or Join, LR_G_ASK; never the cloud patches' screen), the files that
   load would be refused for (link_game_check, card overlay 5), decided on the inputs the load has:
   the game's own options (its <stem>.yml, gameopt_apply as load_rom does it before identifying the
   game: GbcMode routes a Game Boy file) over the globals for the identification and the check, and
   the globals back after it.  One missing makes the answer LR_G_MISSING, with the file named where
   a refused load's popup reads it. */
void netblk_room_game(const uint8_t *path, uint8_t ask) {
  uint8_t g[LR_G_CLASS - LR_G_RES + 1];
  snes_romprops_t p;
  const snes_romprops_t *pp = NULL;
  lp_room_region = LP_REGION_NONE;
  sram_readblock(g, SRAM_LROOM_ADDR + LR_G_RES, sizeof(g));
  ask = ask && g[0] == LR_G_OK;
  if(ask) gameopt_apply(game_sidecar_src((uint8_t *)path));   /* before the ROM is open: it reads through file_handle */
  if(g[0] == LR_G_OK && g[LR_G_CLASS - LR_G_RES] == LR_CLASS_SNES) {
    file_open((uint8_t *)path, FA_READ);
    if(!file_res) {
      smc_set_file_span(0);
      smc_id(&p, 0);
      lp_room_region = p.region;
      pp = &p;
    }
    file_close();
    file_res = 0;
  }
  if(ask) {
    if(link_game_check((uint8_t *)path, pp, g[LR_G_CLASS - LR_G_RES]))
      sram_writebyte(LR_G_MISSING, SRAM_LROOM_ADDR + LR_G_RES);
    gameopt_restore();
  }
  lp_pair_look();
  netblk_pal_refresh();
}

static uint8_t menu_cap_feat2(void) {
  uint8_t caps[3];
  sram_readblock(caps, SRAM_MENU_ADDR + MENU_ADDR_SYSINFO_CAPS, sizeof(caps));
  return caps[0] == MENU_CAP_MAGIC0 && caps[1] == MENU_CAP_MAGIC1 && caps[2] >= MENU_CAP_VER_FEAT2
         ? sram_readbyte(SRAM_MENU_ADDR + MENU_ADDR_FEAT2) : 0;
}

/* The caps (netblk.h, CAPS): from the menu image loaded last and the settings.  Every menu
   load and every SAVE_CFG. */
static void nb_caps(void) {
  uint8_t f2 = menu_cap_feat2() & (MENU_CAP_FEAT2_FRIENDS | MENU_CAP_FEAT2_MATCH);
  /* The unlock sound (RA_SFX below) plays at the MSU-1 volume register, which only the SNES
     writes: the menu's NMI sets it to full every frame, but only while FEAT_MSU1 is on, which
     used to wait for the first menu sound -- with the menu sounds off, a game then started with
     the register at 0 (its value after a configuration of the FPGA) and the sound was mute.  The
     menu has no use for the bit otherwise; every game load takes it away (menu_sfx_shutdown). */
  if((CFG.ra_sound || f2) && !(current_features & FEAT_MSU1))
    fpga_set_features(current_features | FEAT_MSU1);
  sram_writeshort(NB_CAP_RADIO | NB_CAP_RADIO_TOWN | NB_CAP_RA_SFX | NB_CAP_RA_LIST | NB_CAP_LINKPLAY | NB_CAP_ROOM
#ifdef CONFIG_RA_SNAP
                  | (menu_cap_feat() & MENU_CAP_FEAT_RA ? NB_CAP_RA_CFG : 0)
#endif
                  | (CFG.link_clock ? 0 : NB_CAP_CLOCK_MANUAL)
                  | (NB_CAP2_LPSAVE | NB_CAP2_FILECRC | NB_CAP2_LPMAP | NB_CAP2_RIXPARTS | nb_cap2_gsu()) << 8   /* +25, CAPS2 */
                  | (menu_cap_feat() & MENU_CAP_FEAT_FWCHAN ? NB_CAP2_FWCHAN << 8 : 0)
                  | (menu_cap_feat() & MENU_CAP_FEAT_FONTTXT ? NB_CAP2_FONTTXT << 8 : 0)
                  | nb_cap2_pal() << 8
                  , NB(NB_H_CAPS));
  _Static_assert(NB_CAP3_FRIENDS == MENU_CAP_FEAT2_FRIENDS << 6 && NB_CAP3_MATCH == MENU_CAP_FEAT2_MATCH << 6,
                 "CAPS3's two top bits are the menu's FEAT2 bits 0 and 1");
  sram_writebyte(NB_CAP3_LPMAP3 | NB_CAP3_FILEKEY | NB_CAP3_SDK | NB_CAP3_FILEOFF | NB_CAP3_FILELEN | NB_CAP3_LGPATH
                 | f2 << 6,
                 NB(NB_H_CAPS3));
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
  sram_memset(LP(0), LPARM_SIZE, 0);   /* its Link Play block too: the next game loads as any other */
  sram_memset(SRAM_LROOM_ADDR, LR_HOST_LEN, 0);   /* and its part of the rooms block: no room without it */
  sram_writeshort(0, SRAM_LPFP_ADDR);   /* and its fingerprints: another host may come, with another list */
  sram_writeshort(0, SRAM_LPOLICY_ADDR);   /* and its policy (the magic: the menu's ack stays) */
  sram_writeshort(0, SRAM_LFRIEND_ADDR);
  if(sram_readshort(NB(NB_HOST + NB_HS_MAGIC)) != ('H' | 'S' << 8)) return;
  sram_memset(NB(NB_HOST), NB_HOST_LEN, 0);
  printf("netblk: the USB host went quiet, its area cleared\n");
}

/* The Game Boy link port's hold bit (0xFF79 bit 0 on the core's register path) belongs to the USB
   host: one that went away with the bit set would leave a transfer the game started waiting for
   good.  Cleared here, the core ends that transfer by itself, as with no cable.  Game loop only,
   and only where the game flag says the register path exists (NB_GF_GBCORE): anywhere else the
   address is plain memory.  One look per silence, as netblk_host_watch. */
void netblk_gblink_watch(void) {
  static tick_t judged;
  tick_t t = usbint_last_heard();
  if(!t || t == judged || usbint_cmd_pending() || (int)(getticks() - t) < MS_TO_TICKS(NB_HOST_SILENT_MS)) return;
  judged = t;
  if(sram_readbyte(NB(NB_H_GFLAGS)) & NB_GF_GBCORE) sram_writebyte(0, 0x80FF79L);
}

void netblk_saved(uint8_t kind, uint8_t slot, const char *path) {
  nb_str(path_leaf(path), NB_LASTSAVE, NB_LASTSAVE_LEN);
  netblk_event(NB_EV_SAVE_WRITTEN, kind | (uint32_t)slot << 8);
}

/* ---- Link Play (netblk.h, LPARM) ---- */

/* load_rom, at every load, right after the game's own options went over CFG's globals
   (gameopt_apply): the fields LP_MODE_CFG sets are among those, so the next load's gameopt_restore
   puts the globals back and config.yml never sees the mode.  The hook goes first of all: on most
   chip cores the host's service lives in the cells of its code.  The autosave's scans stop
   with their setting; what else could write the card asks linkplay_on. */
__attribute__((noinline)) void linkplay_load(uint8_t is_menu) {
  uint8_t b[LPARM_SIZE], f;
  sram_readblock(b, LP(0), sizeof(b));
  f = lp_flags(b);
  linkplay_on = !is_menu && (f & LP_F_ARM);
  lp.save = linkplay_on && (f & LP_F_SAVE);
  lp.keep = lp.applied = 0;           /* a KEEP is a session's, never the next game's */
  lp_map = NB_LPMAP_NONE;             /* until linkplay_core knows this load's core */
  if(linkplay_on) {
    LP_MODE_CFG(&CFG);                /* the hook, the autosaves, the GSU's speed bit (linkplay.h) */
    linkplay_staged(LP_SV_NONE, 0, 0);   /* this load's own answer, before its game runs */
    /* a KEEP or an LP_APPLY in the block now is a session's before this load (a host that armed it
       anew wrote them as 0): gone, so neither reaches this game */
    sram_memset(LP(LP_KEEP_CRC), LP_HOST_V2_END - LP_KEEP_CRC, 0);
    if(f & LP_F_KEEP) sram_writebyte(b[LP_FLAGS] & ~LP_F_KEEP, LP(LP_FLAGS));
  }
}

/* The class of the core the FPGA holds, for the map (linkplay.h, LP_CORE_*): the cores whose $2BB2
   opens the windows on PSRAM at their own address, the GSU core, and the cores whose BRAM a game
   reaches with FEAT_CMD_UNLOCK (map 3: sa1, and xc when this load applied the soft CPU's hook --
   without it nothing would arm the game's gate, xc.c).  fpga_bootleg is the base core's
   source with BOOTLEG (verilog/sd2snes_bootleg): the same $2BB2 register and IS_PATCH windows, and its
   protection unit's windows all stand back for IS_PATCH (bootleg.v, ~is_patch). */
static uint8_t lp_core_now(void) {
  const uint8_t *c = fpga_config;
  if(c == FPGA_BASE || c == FPGA_DSP || c == FPGA_ST0011 || c == FPGA_ST0018 || c == FPGA_BOOTLEG
#ifdef CONFIG_MK2
     || c == FPGA_BASEX || c == FPGA_BSX || c == FPGA_DSPX   /* the Mk.II's sms and atari cores have no map */
#else
     || c == FPGA_SMS || c == FPGA_A26
#endif
    ) return LP_CORE_IDENT;
#ifdef CONFIG_MK2
  if(c == FPGA_GSU || c == FPGA_GSULP) return LP_CORE_GSU;
#else
  if(c == FPGA_GSU) return LP_CORE_GSU;
#endif
  /* map 3 only where a session can run on it: sa1 in the mode (out of it the map would say the game
     can be installed on, and a host that judges by NB_H_LPMAP would try), xc with the hook (the mode
     only, xc.c) */
  if((c == FPGA_SA1 && linkplay_on) || (c == FPGA_XC && xc_lp_ready)) return LP_CORE_ROMBLOB;
  return LP_CORE_OTHER;
}

/* load_rom, at every game load, once the game's core is configured and before the console runs it
   (netblk.h, "Link Play", THE MAP): the map that netblk_game publishes in NB_H_LPMAP -- the GSU core
   asked by the probe -- and, on a core with the $2BB2 register and with `close`, $2BB2 closed (a
   session before may have left it open).  load_rom passes `close` = 0 for a combo cart's game, which
   runs under the unlock its base ROM wrote.  On map 3, in the mode, the game gets FEAT_CMD_UNLOCK
   (linkplay.h lp_map_unlock), before init writes the feature bits. */
void linkplay_core(uint8_t close) {
  uint8_t core = lp_core_now();
  lp_map = lp_map_kind(core, core == LP_CORE_GSU ? fpga_read_config(LP_PROBE_GROUP, LP_PROBE_INDEX) : 0);
  if(close && lp_map_has_reg(lp_map)) snescmd_writebyte(0, SNESCMD_MAP);
  if(lp_map_unlock(lp_map, linkplay_on)) romprops.fpga_features |= FEAT_CMD_UNLOCK;
}

/* The map linkplay_core found for this load (NB_LPMAP_*): the identification block's read path. */
uint8_t linkplay_map(void) {
  return lp_map;
}

/* The firmware's bytes of the block (v2), all at once: what the load did of LP_F_SAVE; the KEEP
   and the last LP_APPLY cleared.  A host of the first layout never reads past +7. */
void linkplay_staged(uint8_t res, uint32_t len, uint32_t crc) {
  uint8_t a[LPARM_SIZE - LP_FW_V2];
  memset(a, 0, sizeof(a));
  a[LP_SV_RES - LP_FW_V2] = res;
  memcpy(a + (LP_SV_LEN - LP_FW_V2), &len, 4);
  memcpy(a + (LP_SV_CRC - LP_FW_V2), &crc, 4);
  sram_writeblock(a, LP(LP_FW_V2), sizeof(a));
}

uint8_t linkplay_stage_wanted(void) {
  return lp.save;
}

/* snes_reset_held, the console held: the window its host filled (or the console's own staged
   save) becomes the save RAM before the program starts again, so nothing the game did before
   the reset is in it (netblk.h, LP_APPLY).  The copy is checked by reading the RAM back. */
void linkplay_reset(void) {
  uint8_t b[LPARM_SIZE], buf[128];
  uint32_t n = romprops.ramsize_bytes, crc;
  if(!linkplay_on) return;
  sram_readblock(b, LP(0), sizeof(b));
  if(!lp_apply_due(b, lp.keep)) return;
  if(!lp_stageable(romprops.sramsize_bytes, n, romprops.has_sufami, romprops.has_xc)) n = 0;
  for(uint32_t at = 0; at < n; at += sizeof(buf)) {
    uint16_t k = n - at < sizeof(buf) ? n - at : sizeof(buf);
    sram_readblock(buf, SRAM_LP_SAVE_ADDR + at, k);
    sram_writeblock(buf, SRAM_SAVE_ADDR + at, k);
  }
  crc = crc32_finalize(calc_sram_crc_raw(SRAM_SAVE_ADDR, n, crc32_init()));
  sram_writelong(crc, LP(LP_APPLY_CRC));
  sram_writebyte(b[LP_APPLY], LP(LP_APPLY_DONE));
  lp.applied = n != 0;
}

/* prepare_reset, a game in the mode, the console held: the session's RAM goes to the game's Link
   Play save (the load's live slot, SRM_SLOT_LP) when the host latched a KEEP and the session
   changed the RAM since (netblk.h).  No other file is touched: to a host that asked for
   LP_F_BACKUP that is LP_BK_OWN. */
uint8_t linkplay_keep_due(void) {
  uint32_t n = romprops.ramsize_bytes;
  if(!romprops.sramsize_bytes || !lp.keep
     || !lp_keep_due(lp.keep, lp.keep_crc, crc32_finalize(calc_sram_crc_raw(SRAM_SAVE_ADDR, n, crc32_init()))))
    return 0;
  if(lp.backup) sram_writebyte(LP_BK_OWN, LP(LP_BACKUP));
  return 1;
}

/* The cart's RAM as the mode's games start with it, at the load, instead of the save file:
   whole, with the console in reset.  What the host asks for while the game runs goes a slice
   per turn instead (lp_fill_slice). */
void linkplay_fill(void) {
  sram_memset(SRAM_SAVE_ADDR, romprops.ramsize_bytes, sram_readbyte(LP(LP_FILL)));
}

/* The next slice of the fill the host asked for, from the end down; with the last one (or with
   no RAM at all), its answer.  A slice as long as the CRC32's: a fill of the whole RAM in one
   turn (256 KB is about a third of a second) would hold the USB host and an MSU-1 track's
   DAC, whose buffer lasts 11.6 ms, for all of it. */
static void lp_fill_slice(void) {
  uint32_t n = lp_slice(lp.fill_left);
  lp.fill_left -= n;
  sram_memset(SRAM_SAVE_ADDR + lp.fill_left, n, lp.fill_val);
  if(!lp.fill_left) sram_writebyte(lp.fill_req, LP(LP_FILL_DONE));
}

/* Both game loops, at every turn; 1 = the game is to be left for the menu (netblk.h).  A slice
   of the ROM's CRC32 while a host wants it and one of the fill it asked for, then, about every
   100 ms, a look at the block. */
uint8_t linkplay_poll(void) {
  uint8_t b[LPARM_SIZE], f, gone;
  uint32_t size = lp_size();
  if(lp.fill_left) lp_fill_slice();
  if(lp.want && lp.off < size) {
    uint32_t n = lp_crc_slice(size, lp.off);
    lp.crc = calc_sram_crc_raw(SRAM_ROM_ADDR + lp.off, n, lp.crc);
    if((lp.off += n) >= size) {
      lp.crc = crc32_finalize(lp.crc);
      sram_writelong(lp.crc, NB(NB_H_CRC));
      netblk_set_flag(NB_GF_CRC);
    }
  }
  if(getticks() - lp.t < MS_TO_TICKS(100)) return 0;
  lp.t = getticks();
  if(linkplay_on && romprops.has_xc) xc_hook_watch();   /* map 3's hook still in the image (LPX_HOOK_RUN) */
  sram_readblock(b, LP(0), sizeof(b));
  f = lp_flags(b);
  lp.want = f & LP_F_CRC;
  if(!linkplay_on) return 0;
  gone = lp_host_gone(usbint_last_heard(), lp.t, MS_TO_TICKS(NB_HOST_SILENT_MS));
  if(lp_must_leave(f, gone)) {
    if(gone) sram_memset(LP(0), LPARM_SIZE, 0);
    return 1;
  }
  /* a request that moved: (again) from the top, with its byte; the answer only once it is all */
  if(lp_fill_start(b, lp.fill_left, lp.fill_req)) {
    lp.fill_req = b[LP_FILL_REQ];
    lp.fill_val = b[LP_FILL];
    lp.fill_left = romprops.ramsize_bytes;
    lp_fill_slice();
  }
  /* the end's save (LP_F_KEEP): latched from an armed block once this load's RAM came from the window
     (LP_APPLY), kept as it is when the block is not armed */
  lp.keep = (f & LP_F_KEEP) && lp.applied;
  lp.backup = (f & LP_F_BACKUP) != 0;
  lp.keep_crc = lp_get32(b + LP_KEEP_CRC);
  sram_writebyte(lp.keep, LP(LP_KEEP_ON));
  return 0;
}

/* SNES_CMD_WIFI_*: the menu's request is in WIFI_BLK; number it for the host.  The
   answered seq is set one behind first: after a power-on the block holds whatever the
   PSRAM held, and an answered seq that happened to equal the new seq would read as the
   answer.  The USB host is served from this same loop, so no answer lands in between. */
void netblk_wifi_req(void) {
  uint8_t s = sram_readbyte(SRAM_WIFI_ADDR + WQ_SEQ) + 1;
  uint8_t op = sram_readbyte(SRAM_WIFI_ADDR + WQ_OP);
  /* NB_CAP2_PAL as the game of the room will run (a room compares it): before the event; a Link Play
     room asked for looks at the CIC again, and with the Link Play list at the GSU core's file
     (nb_gsu_refresh: the host leaves out of both what CAPS2 says this cart cannot run) */
  if(nb_mode == NB_MODE_MENU) {
    if((op == WIFI_OP_ROOM_SET && sram_readbyte(SRAM_WIFI_ADDR + WQ_REQ_RM_KIND) == WQ_RM_KIND_LINKPLAY)
       || op == WIFI_OP_FR_LIST || op == WIFI_OP_MM_ROOMS || op == WIFI_OP_MM_ME) {
      lp_pair_look();
      nb_gsu_refresh();
    }
    if(op == WIFI_OP_LP_GAMES) nb_gsu_refresh();
  }
  netblk_pal_refresh();
  sram_writebyte(s - 1, SRAM_WIFI_ADDR + WQ_ANS_SEQ);
  sram_writebyte(s, SRAM_WIFI_ADDR + WQ_SEQ);
  netblk_event(NB_EV_WIFI_REQ, op | (uint32_t)s << 8);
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

const char *const menu_sfx_files[5] = {
  "/sd2snes/sfx_cursor.pcm", "/sd2snes/sfx_confirm.pcm",
  "/sd2snes/sfx_back.pcm",   "/sd2snes/sfx_error.pcm",
  "/sd2snes/sfx_invite.pcm"
};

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
static int rs_lock_on(void) {
  uint8_t i, n;
  for(i = 0; i < 10; i++) {
    n = CFG.lock_code[i >> 1];
    n = i & 1 ? n & 15 : n >> 4;
    if(!n) break;
    if(n > 12) return 0;
  }
  return i >= 4;
}

static uint8_t rs_play(uint8_t kind) {
  int first;
  /* Link Play: the effect window is the shared save's (memmap.h, SRAM_LP_SAVE_ADDR).  The unlock sound
     has its setting; the menu's effects (an invitation) are silenced by the parental lock alone. */
  if(linkplay_on || (kind ? rs_lock_on() : !CFG.ra_sound)) return RS_R_OFF;
  if(kind > RS_K_LAST) return RS_R_KIND;
  if(romprops.has_msu1) return RS_R_MSU1;
  if(radio_active()) return RS_R_RADIO;
  if((romprops.fpga_conf && romprops.fpga_conf != FPGA_BASE)
     || romprops.romsize_bytes > SRAM_MENU_SFX_ADDR) return RS_R_CORE;
  if(!fpga_msu_volume()) return RS_R_MUTE;
  first = !rs_tried;
  rs_tried = 1;
  {
    char name[sizeof(ra_sfx_file) + 1];
    const char *f = name;
    if(kind == RS_K_INVITE && game_sfx_play(menu_sfx_files[MENU_SFX_INVITE], first)) goto played;
    if(kind) f = menu_sfx_files[kind - 1];
    else rs_name(name, CFG.ra_sound);
    if(!game_sfx_play(f, first && kind != RS_K_INVITE)) return RS_R_NOFILE;
  }
played:
  rs_fired = 1;
  return RS_R_PLAYED;
}

/* Both game loops, at every turn: a look at RS_REQ every ~100 ms, the answer written at once.
   The MSU-1 loop only answers (rs_play's second rule): one call each, so the two cannot drift. */
void netblk_ra_sfx_poll(void) {
  uint8_t b[RS_DONE + 1], a[2];
  _Static_assert(RS_REQ == 0 && RS_KIND == 1 && RS_DONE == 2, "one read takes the request, its kind and the answer");
  if(getticks() - rs_t < MS_TO_TICKS(100)) return;
  rs_t = getticks();
  sram_readblock(b, RS(0), sizeof(b));
  if(b[RS_REQ] == b[RS_DONE]) return;
  a[0] = b[RS_REQ];                    /* RS_DONE */
  a[1] = rs_play(b[RS_KIND]);          /* RS_RES */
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
