/* Host test of the REAL src/netblk.c (run_netblk.sh): the parts of the Link Play map and of the caps
   that only exist there -- lp_core_now / linkplay_core (which core files publish which NB_H_LPMAP, the
   probe asked only on the GSU core, $2BB2 closed or kept; map 3 in the mode only, on sa1 and on xc with
   the hook, its FEAT_CMD_UNLOCK, and XCCRC in LPX with NB_ST_XCPEND / NB_ST_XCCRC at the GAME_START;
   NB_CAP3_LPMAP3 with the caps), nb_caps (NB_CAP2_LPGSU: the Mk.III always,
   the Mk.II by fpga_gsulp.bit on the card, looked at with the caps, at every GAME_START and at the
   menu's request of a Link Play room or list, never per command), nb_cap2_pal /
   netblk_pal_refresh / netblk_room_game / netblk_wifi_req (NB_CAP2_PAL: the ROM's region in pair
   mode, the menu's $213F reading otherwise, published before the room's request; and equal to the
   standard the load then gives the game, memory.c load_set_features, for every user setting), and
   LPOLICY's magic (netblk_init and netblk_host_watch zero +0..+1 and never the menu's ack at +10).
   Everything netblk.c calls is a stub below over a 16 MB PSRAM/BSRAM array; the headers it includes
   are the real ones (copied to build/netblk) except the hardware's (shim_netblk/). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"
#include "cfg.h"
#include "memory.h"
#include "smc.h"
#include "sgb.h"
#include "snes.h"
#include "fpga.h"
#include "cic.h"
#include "fpga_spi.h"
#include "fileops.h"
#include "netblk.h"
#include "sdkgate.h"
#include "linkplay.h"
#include "timer.h"
#include "xc.h"

static int fails;
#define CHECK(c) do { if(!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while(0)

/* ---- the PSRAM / BSRAM ---- */
static uint8_t *mem;
void sram_writebyte(uint8_t v, uint32_t a) { mem[a & 0xffffff] = v; }
uint8_t sram_readbyte(uint32_t a) { return mem[a & 0xffffff]; }
void sram_writeshort(uint16_t v, uint32_t a) { memcpy(mem + a, &v, 2); }
uint16_t sram_readshort(uint32_t a) { uint16_t v; memcpy(&v, mem + a, 2); return v; }
void sram_writelong(uint32_t v, uint32_t a) { memcpy(mem + a, &v, 4); }
uint32_t sram_readlong(uint32_t a) { uint32_t v; memcpy(&v, mem + a, 4); return v; }
void sram_writeblock(const void *b, uint32_t a, uint16_t n) { memcpy(mem + a, b, n); }
void sram_readblock(void *b, uint32_t a, uint16_t n) { memcpy(b, mem + a, n); }
void sram_memset(uint32_t a, uint32_t n, uint8_t v) { memset(mem + a, v, n); }
uint32_t calc_sram_crc_raw(uint32_t b, uint32_t n, uint32_t c) { (void)b; (void)n; return c; }
uint8_t current_ips_srm_source[256];
uint32_t sram_crc_romsize;

/* ---- the SNESCMD BRAM: $2BB2 alone is looked at ---- */
static int map_writes; static uint8_t map_cell = 0x0f;
void snescmd_writebyte(uint8_t v, uint16_t a) { if(a == SNESCMD_MAP) { map_writes++; map_cell = v; } }

/* ---- the FPGA ---- */
#define FPGA_FILE_DEF(n) const uint8_t fpga_file_##n[] = "/sd2snes/fpga_" #n ".bit";
FPGA_FILE_DEF(base) FPGA_FILE_DEF(basex) FPGA_FILE_DEF(bsx) FPGA_FILE_DEF(dsp) FPGA_FILE_DEF(dspx)
FPGA_FILE_DEF(st0011) FPGA_FILE_DEF(st0018) FPGA_FILE_DEF(bootleg) FPGA_FILE_DEF(sms) FPGA_FILE_DEF(a26)
FPGA_FILE_DEF(gsu) FPGA_FILE_DEF(gsulp) FPGA_FILE_DEF(sgb) FPGA_FILE_DEF(gbc)
/* cores netblk.c never names: what any other core file is to it */
FPGA_FILE_DEF(sa1) FPGA_FILE_DEF(cx4) FPGA_FILE_DEF(sdd1) FPGA_FILE_DEF(gsu3) FPGA_FILE_DEF(spc7110)
FPGA_FILE_DEF(nes) FPGA_FILE_DEF(xc) FPGA_FILE_DEF(obc1)
const uint8_t *fpga_config;
uint16_t current_features;
static uint8_t probe_answer; static int probes;
uint8_t fpga_read_config(uint8_t g, uint8_t i) {
  probes++;
  return g == LP_PROBE_GROUP && i == LP_PROBE_INDEX ? probe_answer : 0;
}
void fpga_set_features(uint16_t f) { current_features = f; }
uint8_t fpga_msu_volume(void) { return 0; }

/* ---- the card ---- */
static int gsulp_there, stats;
int file_exists(const char *p) { stats++; return !strcmp(p, (const char *)fpga_file_gsulp) && gsulp_there; }
FRESULT file_res;
static int open_ok = 1, opens;
void file_open(const uint8_t *f, BYTE fl) { (void)f; (void)fl; opens++; file_res = open_ok ? 0 : 4; }
void file_close(void) {}
static uint8_t rom_region;               /* what smc_id finds in the header */
static int ids;
void smc_set_file_span(uint32_t n) { (void)n; }
void smc_id(snes_romprops_t *p, uint32_t o) { (void)o; ids++; memset(p, 0, sizeof(*p)); p->region = rom_region; }

/* ---- the xc core (xc.c) ---- */
uint8_t xc_lp_ready;
static uint32_t xcc_value = 0x0BADC0DEu;         /* what the load summed */
uint8_t xc_crc_get(uint32_t *crc) { *crc = xcc_value; return xc_lp_ready; }
static int hook_watches;
void xc_hook_watch(void) { hook_watches++; }

/* ---- the rest of the cart ---- */
cfg_t CFG;
snes_status_t STS;
snes_romprops_t romprops;
sgb_romprops_t sgb_romprops;
uint32_t sgb_gb_filesize;
static uint8_t menu_feat;
uint8_t menu_cap_feat(void) { return menu_feat; }
static enum cicstates cic_now = CIC_OK; static int cic_looks;
enum cicstates get_cic_state(void) { cic_looks++; return cic_now; }
tick_t host_ticks;
void sleep_ms(unsigned int ms) { (void)ms; }
static unsigned int heard;                      /* usbint_last_heard: the last USB command, 0 = none since boot */
unsigned int usbint_last_heard(void) { return heard; }
int usbint_cmd_pending(void) { return 0; }
int usbint_handler_mem(void) { return 0; }
const char *path_leaf(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }
void radio_init(void) {}
int radio_active(void) { return 0; }
int game_sfx_play(const char *f, int first) { (void)f; (void)first; return 0; }
int menu_music_play(const char *f) { (void)f; return 0; }
void menu_music_lock(int l) { (void)l; }
void menu_music_noloop(int on) { (void)on; }
void menu_music_stop(void) {}
void menu_sfx_silence(void) {}

#define NB(o) (SRAM_NETBLK_ADDR + (o))
static uint8_t caps2(void) { return sram_readbyte(NB(NB_H_CAPS2)); }
static uint8_t last_event(void) {               /* the type of the newest queue entry */
  uint32_t seq = sram_readlong(NB(NB_H_SEQ));
  return sram_readbyte(NB(NB_EVQ) + ((seq - 1) % NB_EV_N) * NB_EV_SIZE);
}

/* a game load as load_rom runs these: the core configured, the map, GAME_START */
static uint8_t game_on(const uint8_t *core, uint8_t combo) {
  fpga_config = core;
  romprops.fpga_conf = core;
  romprops.fpga_features = 0;
  map_cell = 0x0f; map_writes = 0; probes = 0;
  linkplay_load(0);
  linkplay_core(!combo);
  netblk_game((const uint8_t *)"/roms/game.sfc");
  return sram_readbyte(NB(NB_H_LPMAP));
}

static void t_core(int mk2) {
  const uint8_t *ident_mk2[] = { fpga_file_base, fpga_file_dsp, fpga_file_st0011, fpga_file_st0018, fpga_file_bootleg,
                                 fpga_file_basex, fpga_file_bsx, fpga_file_dspx };
  const uint8_t *ident_mk3[] = { fpga_file_base, fpga_file_dsp, fpga_file_st0011, fpga_file_st0018, fpga_file_bootleg,
                                 fpga_file_sms, fpga_file_a26 };
  const uint8_t *other[] = { fpga_file_cx4, fpga_file_sdd1, fpga_file_gsu3, fpga_file_spc7110,
                             fpga_file_nes, fpga_file_xc, fpga_file_obc1, fpga_file_sgb, fpga_file_gbc,
                             mk2 ? fpga_file_sms : fpga_file_basex, mk2 ? fpga_file_a26 : fpga_file_bsx,
                             mk2 ? fpga_file_gsu3 : fpga_file_gsulp };
  const uint8_t **ident = mk2 ? ident_mk2 : ident_mk3;
  unsigned ni = mk2 ? sizeof(ident_mk2) / sizeof(*ident_mk2) : sizeof(ident_mk3) / sizeof(*ident_mk3);
  for(int pa = 0; pa < 2; pa++) {
    probe_answer = pa ? LP_PROBE_GSU : 0;        /* whatever the probe would say: it is not asked */
    for(unsigned i = 0; i < ni; i++) {
      CHECK(game_on(ident[i], 0) == NB_LPMAP_IDENT);
      CHECK(map_writes == 1 && map_cell == 0 && probes == 0);
      CHECK(game_on(ident[i], 1) == NB_LPMAP_IDENT);   /* a combo cart's game: the base ROM's unlock stays */
      CHECK(map_writes == 0 && map_cell == 0x0f);
    }
    for(unsigned i = 0; i < sizeof(other) / sizeof(*other); i++) {
      CHECK(game_on(other[i], 0) == NB_LPMAP_NONE);
      CHECK(map_writes == 0 && map_cell == 0x0f && probes == 0);
      CHECK(!(romprops.fpga_features & FEAT_CMD_UNLOCK));
    }
    /* map 3 out of the mode: none on sa1; xc only with the hook (which only a load in the mode applies:
       modelled here alone); the cell $1B2 is the game's, never written, and no unlock */
    for(int hook = 0; hook < 2; hook++) {
      xc_lp_ready = hook;
      CHECK(game_on(fpga_file_sa1, 0) == NB_LPMAP_NONE && map_writes == 0 && map_cell == 0x0f && probes == 0);
      CHECK(!(romprops.fpga_features & FEAT_CMD_UNLOCK));
      CHECK(game_on(fpga_file_xc, 0) == (hook ? NB_LPMAP_ROMBLOB : NB_LPMAP_NONE));
      CHECK(map_writes == 0 && map_cell == 0x0f && probes == 0 && !(romprops.fpga_features & FEAT_CMD_UNLOCK));
    }
    xc_lp_ready = 0;
  }
  /* the GSU core: its answer to the probe, the exact one only */
  const uint8_t *gsu[] = { fpga_file_gsu, fpga_file_gsulp };
  for(unsigned i = 0; i < (mk2 ? 2u : 1u); i++) {
    probe_answer = LP_PROBE_GSU;
    CHECK(game_on(gsu[i], 0) == NB_LPMAP_GSU && probes == 1 && map_writes == 1 && map_cell == 0);
    static const uint8_t no[] = { 0, 1, 3, 0xff };
    for(unsigned k = 0; k < sizeof(no); k++) {
      probe_answer = no[k];
      CHECK(game_on(gsu[i], 0) == NB_LPMAP_NONE && probes == 1 && map_writes == 0 && map_cell == 0x0f);
    }
  }
  /* the menu's load never publishes a map: a game after an earlier one starts from NONE */
  probe_answer = LP_PROBE_GSU;
  game_on(fpga_file_gsu, 0);
  linkplay_load(0);
  netblk_game((const uint8_t *)"/roms/x.sfc");    /* (no linkplay_core in between: a load that died) */
  CHECK(sram_readbyte(NB(NB_H_LPMAP)) == NB_LPMAP_NONE);
  /* STATE (+26) and the map (+27) are bytes of their own: the GAME_START's mode change clears the
     menu's NB_ST_LOADING and keeps the map it just wrote; a load that starts keeps the map too */
  probe_answer = LP_PROBE_GSU;
  netblk_loading(1);
  CHECK(sram_readbyte(NB(NB_H_STATE)) == NB_ST_LOADING);
  CHECK(game_on(fpga_file_gsu, 0) == NB_LPMAP_GSU && sram_readbyte(NB(NB_H_STATE)) == 0);
  netblk_loading(1);
  CHECK(sram_readbyte(NB(NB_H_LPMAP)) == NB_LPMAP_GSU && sram_readbyte(NB(NB_H_STATE)) == NB_ST_LOADING);
  netblk_loading(0);
}

/* map 3 in the mode: FEAT_CMD_UNLOCK for the game, before init writes the feature bits; the other
   maps never get it from the mode.  And XCCRC: Xeno Crisis on map 3 has it in LPX from its GAME_START,
   with NB_ST_XCPEND and NB_ST_XCCRC, every load anew; every other game has neither bit and LPX 0 */
#define LPA(o) (SRAM_LPARM_ADDR + (o))
static void lp_arm(uint8_t flags) {
  uint8_t b[8] = { 'L', 'P', 1, flags, 0xff, 0, 0, 0 };
  sram_memset(LPA(0), LPARM_SIZE, 0);
  sram_writeblock(b, LPA(0), sizeof(b));
}
static uint8_t st(void) { return sram_readbyte(NB(NB_H_STATE)); }
static uint32_t lpx(void) { return sram_readlong(SRAM_LPX_ADDR + LPX_XCCRC); }
static void t_map3(void) {
  romprops.romsize_bytes = 0x20000; sram_crc_romsize = 0x20000;
  for(int on = 0; on < 2; on++) {
    lp_arm(on ? LP_F_ARM : 0);
    xc_lp_ready = on;                              /* the hook: a load in the mode only (xc.c) */
    romprops.has_xc = 0;
    CHECK(game_on(fpga_file_sa1, 0) == (on ? NB_LPMAP_ROMBLOB : NB_LPMAP_NONE));
    CHECK(!!(romprops.fpga_features & FEAT_CMD_UNLOCK) == on);
    CHECK(!(st() & (NB_ST_XCPEND | NB_ST_XCCRC)) && lpx() == 0);   /* the Kirby: no second identity */
    romprops.has_xc = 1;
    sram_writelong(0x55555555u, SRAM_LPX_ADDR);   /* what a game before left */
    CHECK(game_on(fpga_file_xc, 0) == (on ? NB_LPMAP_ROMBLOB : NB_LPMAP_NONE));
    CHECK(!!(romprops.fpga_features & FEAT_CMD_UNLOCK) == on);
    CHECK((st() & (NB_ST_XCPEND | NB_ST_XCCRC)) == (on ? NB_ST_XCPEND | NB_ST_XCCRC : 0));
    CHECK(lpx() == (on ? 0x0BADC0DEu : 0));
    CHECK(last_event() == NB_EV_GAME_START);
    xc_lp_ready = 0;                               /* in the mode, but no hook (an old xc_soc.bin): map 0 */
    CHECK(game_on(fpga_file_xc, 0) == NB_LPMAP_NONE && !(romprops.fpga_features & FEAT_CMD_UNLOCK));
    CHECK(!(st() & (NB_ST_XCPEND | NB_ST_XCCRC)) && lpx() == 0);
    romprops.has_xc = 0;
    CHECK(game_on(fpga_file_base, 0) == NB_LPMAP_IDENT && !(romprops.fpga_features & FEAT_CMD_UNLOCK));
    CHECK(!(st() & (NB_ST_XCPEND | NB_ST_XCCRC)) && lpx() == 0);
    probe_answer = LP_PROBE_GSU;
    CHECK(game_on(fpga_file_gsu, 0) == NB_LPMAP_GSU && !(romprops.fpga_features & FEAT_CMD_UNLOCK));
  }
  /* the next load's value; a menu load's STATE goes back to 0 (the bits are the game's) */
  lp_arm(LP_F_ARM);
  romprops.has_xc = 1; xc_lp_ready = 1; xcc_value = 0x12345678u;
  game_on(fpga_file_xc, 0);
  CHECK(lpx() == 0x12345678u && (st() & NB_ST_XCCRC));
  netblk_menu();
  CHECK(!(st() & (NB_ST_XCPEND | NB_ST_XCCRC)));
  /* the caps: NB_CAP3_LPMAP3, _FILEKEY, _SDK, _FILEOFF and _FILELEN at every menu load and SAVE_CFG, the bytes after it 0 */
  sram_writelong(0, NB(NB_H_CAPS3));
  netblk_menu();
  CHECK(sram_readbyte(NB(NB_H_CAPS3)) == (NB_CAP3_LPMAP3 | NB_CAP3_FILEKEY | NB_CAP3_SDK | NB_CAP3_FILEOFF | NB_CAP3_FILELEN) && sram_readbyte(NB(NB_H_CAPS3) + 1) == 0);
  sram_writebyte(0, NB(NB_H_CAPS3));
  netblk_cfg();
  CHECK(sram_readbyte(NB(NB_H_CAPS3)) == (NB_CAP3_LPMAP3 | NB_CAP3_FILEKEY | NB_CAP3_SDK | NB_CAP3_FILEOFF | NB_CAP3_FILELEN));
  game_on(fpga_file_base, 0);
  CHECK(sram_readbyte(NB(NB_H_CAPS3)) == (NB_CAP3_LPMAP3 | NB_CAP3_FILEKEY | NB_CAP3_SDK | NB_CAP3_FILEOFF | NB_CAP3_FILELEN));   /* a game load leaves it */
  /* the game SDK's flags with the GAME_START (NB_H_GFLAGS2): open, asked but closed, not asked */
  sdk_status = IDREG_SDK_OPEN;
  game_on(fpga_file_base, 0);
  CHECK(sram_readbyte(NB(NB_H_GFLAGS2)) == (NB_GF2_SDK | NB_GF2_SDK_ASKED));
  sdk_status = IDREG_SDK_NO_ASK;
  game_on(fpga_file_base, 0);
  CHECK(sram_readbyte(NB(NB_H_GFLAGS2)) == NB_GF2_SDK_ASKED);
  sdk_status = IDREG_SDK_NONE;
  game_on(fpga_file_base, 0);
  CHECK(sram_readbyte(NB(NB_H_GFLAGS2)) == 0);
  romprops.has_xc = 0; xc_lp_ready = 0; xcc_value = 0x0BADC0DEu;
  sram_memset(LPA(0), LPARM_SIZE, 0);
  /* the hook's counters (LPX +4..+7) go with every GAME_START; the game loop's look asks xc.c about the
     hook (xc_hook_watch) only for an xc game in the mode, once per look (~100 ms) */
  sram_writelong(0x01020304u, SRAM_LPX_ADDR + LPX_HOOK_RESET);
  lp_arm(LP_F_ARM);
  romprops.has_xc = 1; xc_lp_ready = 1;
  game_on(fpga_file_xc, 0);
  CHECK(sram_readlong(SRAM_LPX_ADDR + LPX_HOOK_RESET) == 0 && LPX_HOOK_RUN == LPX_HOOK_RESET + 1);
  hook_watches = 0;
  for(int i = 0; i < 40; i++) { host_ticks += 1; heard = host_ticks | 1; linkplay_poll(); }   /* 40 turns, 4 looks */
  CHECK(hook_watches >= 3 && hook_watches <= 5);
  lp_arm(0);
  game_on(fpga_file_xc, 0);                        /* out of the mode */
  hook_watches = 0;
  for(int i = 0; i < 40; i++) { host_ticks += 1; heard = host_ticks | 1; linkplay_poll(); }
  CHECK(hook_watches == 0);
  romprops.has_xc = 0; xc_lp_ready = 0;
  lp_arm(LP_F_ARM);
  game_on(fpga_file_base, 0);
  hook_watches = 0;
  for(int i = 0; i < 40; i++) { host_ticks += 1; heard = host_ticks | 1; linkplay_poll(); }
  CHECK(hook_watches == 0);
  sram_memset(LPA(0), LPARM_SIZE, 0);
  /* boot: LPX is zeroed with LPARM */
  sram_writelong(0x1234u, SRAM_LPX_ADDR);
  netblk_init();
  CHECK(lpx() == 0);
  heard = 0; host_ticks = 0;
}

static void wifi_req(uint8_t op, uint8_t kind) {
  sram_writebyte(op, SRAM_WIFI_ADDR + WQ_OP);
  sram_writebyte(kind, SRAM_WIFI_ADDR + WQ_REQ_RM_KIND);
  netblk_wifi_req();
}

static void t_lpgsu(int mk2) {
  for(int there = 0; there < 2; there++) {
    uint8_t want = !mk2 || there ? NB_CAP2_LPGSU : 0;
    gsulp_there = there; stats = 0;
    netblk_menu();
    CHECK((caps2() & NB_CAP2_LPGSU) == want);
    CHECK(caps2() & NB_CAP2_LPMAP);
    CHECK(stats == (mk2 ? 1 : 0));               /* one look per menu load, on the Mk.II only */
    netblk_cfg();
    CHECK(stats == (mk2 ? 2 : 0));               /* ... and per SAVE_CFG */
    stats = 0;
    for(int k = 0; k < 50; k++) netblk_pal_refresh();   /* every menu command: no card access */
    wifi_req(WIFI_OP_ROOM_SET, WQ_RM_KIND_GBLINK);      /* a cable room, any other request: none */
    wifi_req(WIFI_OP_ROOM_STATUS, WQ_RM_KIND_LINKPLAY);
    CHECK(stats == 0);
    wifi_req(WIFI_OP_ROOM_SET, WQ_RM_KIND_LINKPLAY);    /* a Link Play room: one look (Mk.II) */
    CHECK(stats == (mk2 ? 1 : 0));
    CHECK((caps2() & NB_CAP2_LPGSU) == want);
    wifi_req(WIFI_OP_LP_GAMES, 0);                       /* the Link Play list: one look (Mk.II) */
    CHECK(stats == (mk2 ? 2 : 0));
    CHECK((caps2() & NB_CAP2_LPGSU) == want);
  }

  /* the file comes or goes while the menu runs (a host's PUT/MV, the file manager): the bit follows
     at the menu's Link Play request, before its event, and the other CAPS2 bits stay */
  for(int there = 0; there < 2; there++) {
    static const uint8_t ops[] = { WIFI_OP_ROOM_SET, WIFI_OP_LP_GAMES };
    for(unsigned k = 0; k < sizeof(ops); k++) {
      gsulp_there = !there;
      netblk_menu();
      uint8_t before = caps2();
      gsulp_there = there;
      for(int c = 0; c < 10; c++) netblk_pal_refresh();   /* the menu's commands in between: still the old */
      CHECK(caps2() == before);
      wifi_req(ops[k], WQ_RM_KIND_LINKPLAY);
      CHECK(last_event() == NB_EV_WIFI_REQ);
      CHECK((caps2() & NB_CAP2_LPGSU) == (!mk2 || there ? NB_CAP2_LPGSU : 0));
      CHECK((caps2() & ~NB_CAP2_LPGSU) == (before & ~NB_CAP2_LPGSU));
    }
  }

  /* ... and at the next game's GAME_START (the load chose the core by its own look: load_chip_core),
     the mode Link Play's load of a GSU game included -- the session after it is not refused */
  for(int there = 0; there < 2; there++) {
    gsulp_there = !there;
    netblk_menu();
    uint8_t before = caps2();
    gsulp_there = there;
    probe_answer = LP_PROBE_GSU;
    stats = 0;
    game_on(mk2 && there ? fpga_file_gsulp : fpga_file_gsu, 0);
    CHECK(stats == (mk2 ? 1 : 0));
    CHECK(last_event() == NB_EV_GAME_START);
    CHECK((caps2() & NB_CAP2_LPGSU) == (!mk2 || there ? NB_CAP2_LPGSU : 0));
    CHECK((caps2() & ~NB_CAP2_LPGSU) == (before & ~NB_CAP2_LPGSU));
    /* in the game, a request (the in-game menu's) does not look at the card */
    stats = 0;
    wifi_req(WIFI_OP_LP_GAMES, 0);
    wifi_req(WIFI_OP_ROOM_SET, WQ_RM_KIND_LINKPLAY);
    CHECK(stats == 0);
  }
  gsulp_there = 0;
}

/* SNES_CMD_LINK_GAME as menucmd.c runs it: link_game_from's answer in LROOM, then netblk_room_game */
static void link_game(uint8_t res, uint8_t cls, uint8_t region) {
  uint8_t g[3] = { res, cls, 0 };
  sram_writeblock(g, SRAM_LROOM_ADDR + LR_G_RES, 3);
  rom_region = region;
  netblk_room_game((const uint8_t *)"/roms/game.sfc");
}

/* the video standard the load gives the game (memory.c load_set_features, cic_pair) over the user's
   VideoModeGame `user`, after linkplay_load's LP_MODE_CFG; 1 = 50 Hz */
static uint8_t game_hz50(uint8_t pair, uint8_t user, uint8_t region, uint8_t console_pal) {
  struct { uint8_t enable_ingame_hook, enable_autosave, enable_autosave_msu1, gsu_speed, vidmode_game; } c =
    { 1, 1, 1, 1, user };
  LP_MODE_CFG(&c);
  if(!pair) return console_pal;
  return c.vidmode_game == VIDMODE_AUTO ? region : c.vidmode_game == VIDMODE_50;
}

static void t_pal(void) {
  netblk_init();
  /* without pair mode: the console's own, from a menu that reports it */
  cic_now = CIC_OK;
  menu_feat = MENU_CAP_FEAT_VIDEO; STS.is_pal = 0x10;
  netblk_menu();
  CHECK(caps2() & NB_CAP2_PAL);
  STS.is_pal = 0;                                 /* the next command's status_save_from_menu */
  netblk_pal_refresh();
  CHECK(!(caps2() & NB_CAP2_PAL));
  STS.is_pal = 0x10;
  netblk_pal_refresh();
  CHECK(caps2() & NB_CAP2_PAL);
  { uint8_t before = caps2(); STS.is_pal = 0; netblk_pal_refresh(); CHECK(caps2() == (before & ~NB_CAP2_PAL)); }   /* the other bits stay */
  menu_feat = 0; STS.is_pal = 0x10;               /* an older menu: 0 whatever the byte */
  netblk_pal_refresh();
  CHECK(!(caps2() & NB_CAP2_PAL));
  menu_feat = MENU_CAP_FEAT_VIDEO;

  /* a room's game without pair mode: the ROM's region counts for nothing */
  ids = opens = 0;
  STS.is_pal = 0;
  link_game(LR_G_OK, LR_CLASS_SNES, 1);
  CHECK(ids == 1 && opens == 1);
  CHECK(!(caps2() & NB_CAP2_PAL));
  cic_now = CIC_SCIC;                             /* a SuperCIC not in pair mode (STM.pairmode = 1 there) */
  link_game(LR_G_OK, LR_CLASS_SNES, 1);
  CHECK(!(caps2() & NB_CAP2_PAL));

  /* pair mode: the ROM's region, whatever the menu read */
  cic_now = CIC_PAIR;
  STS.is_pal = 0;
  link_game(LR_G_OK, LR_CLASS_SNES, 1);
  CHECK(caps2() & NB_CAP2_PAL);
  STS.is_pal = 0x10;
  link_game(LR_G_OK, LR_CLASS_SNES, 0);
  CHECK(!(caps2() & NB_CAP2_PAL));
  for(int k = 0; k < 10; k++) netblk_pal_refresh();   /* the menu's next commands keep it */
  CHECK(!(caps2() & NB_CAP2_PAL));
  /* ... a failed command, a Game Boy file, a file that does not open: no region, the menu's reading */
  ids = 0;
  link_game(LR_G_FAIL, LR_CLASS_SNES, 0);
  CHECK(ids == 0 && (caps2() & NB_CAP2_PAL));
  link_game(LR_G_OK, LR_CLASS_GB, 0);
  CHECK(ids == 0 && (caps2() & NB_CAP2_PAL));
  open_ok = 0;
  link_game(LR_G_OK, LR_CLASS_SNES, 0);
  CHECK(ids == 0 && (caps2() & NB_CAP2_PAL));
  open_ok = 1;

  /* the room's request: before its event, and a Link Play room looks at the CIC again */
  link_game(LR_G_OK, LR_CLASS_SNES, 1);
  CHECK(caps2() & NB_CAP2_PAL);
  cic_looks = 0;
  sram_writebyte(WIFI_OP_ROOM_SET, SRAM_WIFI_ADDR + WQ_OP);
  sram_writebyte(WQ_RM_KIND_GBLINK, SRAM_WIFI_ADDR + WQ_REQ_RM_KIND);
  netblk_wifi_req();
  CHECK(cic_looks == 0 && last_event() == NB_EV_WIFI_REQ);
  cic_now = CIC_OK;                               /* pair mode gone (Settings) before the request */
  sram_writebyte(WQ_RM_KIND_LINKPLAY, SRAM_WIFI_ADDR + WQ_REQ_RM_KIND);
  STS.is_pal = 0;
  netblk_wifi_req();
  CHECK(cic_looks == 1 && !(caps2() & NB_CAP2_PAL) && last_event() == NB_EV_WIFI_REQ);
  cic_now = CIC_PAIR;
  netblk_wifi_req();
  CHECK(cic_looks == 2 && (caps2() & NB_CAP2_PAL));
  sram_writebyte(WIFI_OP_ROOM_STATUS + 0, SRAM_WIFI_ADDR + WQ_OP);   /* (= GBL_STATUS) */
  netblk_wifi_req();
  CHECK(cic_looks == 2);

  /* the boot forgets the ROM (the last one was of region 1, the CIC in pair mode) */
  netblk_init();
  cic_now = CIC_PAIR; STS.is_pal = 0;
  netblk_menu();
  CHECK(!(caps2() & NB_CAP2_PAL));                /* no ROM known: the menu's reading */

  /* in a game the menu's bit stays as the room saw it */
  game_on(fpga_file_base, 0);
  STS.is_pal = 0x10;
  { uint8_t before = caps2(); netblk_pal_refresh(); CHECK(caps2() == before && !(before & NB_CAP2_PAL)); }

  /* what was published before the request is what the game gets, for every user setting */
  for(int pair = 0; pair < 2; pair++)
    for(uint8_t user = VIDMODE_60; user <= VIDMODE_AUTO; user++)
      for(uint8_t region = 0; region < 2; region++)
        for(uint8_t con = 0; con < 2; con++) {
          netblk_init();
          cic_now = pair ? CIC_PAIR : CIC_OK;
          STS.is_pal = con ? 0x10 : 0;
          netblk_menu();
          link_game(LR_G_OK, LR_CLASS_SNES, region);
          sram_writebyte(WIFI_OP_ROOM_SET, SRAM_WIFI_ADDR + WQ_OP);
          sram_writebyte(WQ_RM_KIND_LINKPLAY, SRAM_WIFI_ADDR + WQ_REQ_RM_KIND);
          netblk_wifi_req();
          CHECK(!!(caps2() & NB_CAP2_PAL) == game_hz50(pair, user, region, con));
        }
}

/* LPOLICY (netblk.h): the firmware zeroes its magic where it zeroes the host area, at boot and
   when the host goes quiet in the menu, and leaves the rest -- the menu's ack (+10) above all. */
static void lpol_put(void) {
  uint8_t b[LPOLICY_SIZE];
  memset(b, 0x5a, sizeof(b));
  b[LPOL_O_MAGIC] = LPOL_MAGIC0; b[LPOL_O_MAGIC + 1] = LPOL_MAGIC1;
  b[LPOL_O_VERSION] = LPOL_VERSION; b[LPOL_O_ACTION] = LPOL_A_NOTICE;
  b[LPOL_O_ACK] = 0x34; b[LPOL_O_ACK + 1] = 0x12;
  sram_writeblock(b, SRAM_LPOLICY_ADDR, sizeof(b));
}
static int lpol_rest_kept(void) {               /* +2..+255 as lpol_put left them */
  uint8_t b[LPOLICY_SIZE];
  sram_readblock(b, SRAM_LPOLICY_ADDR, sizeof(b));
  if(b[LPOL_O_VERSION] != LPOL_VERSION || b[LPOL_O_ACTION] != LPOL_A_NOTICE) return 0;
  if(b[LPOL_O_ACK] != 0x34 || b[LPOL_O_ACK + 1] != 0x12) return 0;
  for(int i = LPOL_O_ACK + 2; i < LPOLICY_SIZE; i++) if(b[i] != 0x5a) return 0;
  return b[LPOL_O_ACTION + 1] == 0x5a;
}
static void t_lpolicy(void) {
  uint8_t hs[] = { 'H', 'S', NB_HS_VERSION };
  lpol_put();
  netblk_init();
  CHECK(sram_readshort(SRAM_LPOLICY_ADDR) == 0);
  CHECK(lpol_rest_kept());
  CHECK(sram_readshort(SRAM_LPOLICY_ADDR + LPOL_O_ACK) == 0x1234);
  /* a host that talks: the block stays */
  lpol_put();
  sram_writeblock(hs, NB(NB_HOST + NB_HS_MAGIC), sizeof(hs));
  host_ticks = 1000; heard = 999;
  netblk_host_watch();
  CHECK(sram_readshort(SRAM_LPOLICY_ADDR) == (LPOL_MAGIC0 | LPOL_MAGIC1 << 8));
  /* ... and goes quiet: the magic goes with the host area, the ack stays */
  host_ticks = heard + MS_TO_TICKS(NB_HOST_SILENT_MS) + 1;
  netblk_host_watch();
  CHECK(sram_readshort(NB(NB_HOST + NB_HS_MAGIC)) == 0);
  CHECK(sram_readshort(SRAM_LPOLICY_ADDR) == 0);
  CHECK(lpol_rest_kept());
  heard = 0; host_ticks = 0;
}

int main(void) {
#ifdef CONFIG_MK2
  int mk2 = 1;
#else
  int mk2 = 0;
#endif
  mem = calloc(1, 0x1000000);
  if(!mem) return 2;
  netblk_init();
  t_core(mk2);
  t_map3();
  t_lpgsu(mk2);
  t_pal();
  t_lpolicy();
  if(fails) { printf("netblk %s: %d check(s) failed\n", mk2 ? "mk2" : "mk3", fails); return 1; }
  printf("netblk %s: all ok\n", mk2 ? "mk2" : "mk3");
  return 0;
}
