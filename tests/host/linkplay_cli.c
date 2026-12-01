/* Decision test for src/linkplay.h: the Link Play mode a USB host arms with the LPARM block
 * (src/netblk.h).  netblk.c applies these decisions to the cartridge's memory; here they are
 * checked alone, and then together by a driver that is the caller: a game load, the look at
 * the block every pass of the game loop, the ROM's CRC32 summed a slice per pass.
 *
 *   block     what counts as a block, and its flags
 *   key       the identity of a loaded image, and when a known CRC32 may be reused
 *   crc       the sliced sum is the CRC32 of the whole image, for sizes around the slice
 *   size      the bytes summed are the file's, not the power of two the cartridge is mapped with
 *   host      the silence rule, with the clock wrapping
 *   session   armed load, fill request (a slice per turn, a request that moves mid-way, a game
 *             booted over a fill, no RAM), disarm, host gone; an unarmed load changes nothing
 *   save      the shared save (v2): a v1 host's block, the staging and its answers, the KEEP
 *             latched and taken back, the way out that writes the session's RAM only when it
 *             changed, and every way out that must not (no KEEP, a KEEP of the game before)
 *   room      the rooms' contract (LROOM, the room ops' fields) and what SNES_CMD_LINK_GAME
 *             says of a selected file: its class by name, the patch tag of a list entry
 *   map       the Link Play map a GAME_START publishes (NB_H_LPMAP): by core class and by the GSU
 *             core's answer to the probe; FPGA_GSU3 never; the Mk.II's fpga_gsulp only in the mode
 *             and only when the card has it (without it the plain core, whose probe says 0); the
 *             GSU's speed bit fixed in the mode and back at the next load; the PAL bit of CAPS2;
 *             map 3 (in the mode only: sa1, xc with the hook), who of the maps has the $2BB2 register
 *             (the identification block's read path), FEAT_CMD_UNLOCK on map 3 in the mode only, the
 *             shared save refused on the xc core, XCCRC's files and places (xc.h, LPX, CAPS3), map 3's
 *             LPK1 copy away from both cores' memory
 */

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "crc32.h"
#include "linkplay.h"
#include "memmap.h"
#include "xc.h"

static int fails;
#define CHECK(c) do { if(!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while(0)

static void t_block(void) {
  uint8_t b[LPARM_SIZE] = { 'L', 'P', LPARM_VERSION, LP_F_ARM | LP_F_CRC, 0xff, 0, 0, 0 };
  CHECK(lp_flags(b) == (LP_F_ARM | LP_F_CRC));
  b[LP_VER] = LPARM_VERSION + 1;                       /* a later layout only appends */
  CHECK(lp_flags(b) == (LP_F_ARM | LP_F_CRC));
  b[LP_VER] = 0;
  CHECK(lp_flags(b) == 0);
  b[LP_VER] = LPARM_VERSION;
  b[0] = 'l';
  CHECK(lp_flags(b) == 0);
  memset(b, 0, sizeof(b));                             /* what the firmware leaves at boot */
  CHECK(lp_flags(b) == 0);
  memset(b, 0x55, sizeof(b));                          /* what a cleared WRAM-like fill would be */
  CHECK(lp_flags(b) == 0);
  memset(b, 0xff, sizeof(b));
  CHECK(lp_flags(b) == 0);
  CHECK(LP_FILL_DONE == 7 && LPARM_SIZE == 32 && LP_FW_V2 == LP_HOST_V2_END);
  /* v2's flags count only in a block of v2: a host of the first layout never set them */
  uint8_t c[LPARM_SIZE] = { 'L', 'P', 1, 0xff };
  CHECK(lp_flags(c) == (LP_F_ARM | LP_F_CRC));
  c[LP_VER] = 2;
  CHECK(lp_flags(c) == 0xff);
  c[LP_VER] = 3;                                       /* a later one only appends */
  CHECK((lp_flags(c) & (LP_F_SAVE | LP_F_KEEP)) == (LP_F_SAVE | LP_F_KEEP));
  c[LP_KEEP_CRC] = 0x78; c[LP_KEEP_CRC + 1] = 0x56; c[LP_KEEP_CRC + 2] = 0x34; c[LP_KEEP_CRC + 3] = 0x12;
  CHECK(lp_get32(c + LP_KEEP_CRC) == 0x12345678);
  c[LP_KEEP_CRC + 3] = 0xfe;
  CHECK(lp_get32(c + LP_KEEP_CRC) == 0xfe345678);
}

static void t_save_rules(void) {
  /* what is staged: a battery, one RAM, no more than the window */
  CHECK(lp_stageable(0x800, 0x800, 0, 0));
  CHECK(lp_stageable(0x2000, 0x8000, 0, 0));
  CHECK(lp_stageable(LP_SAVE_MAX, LP_SAVE_MAX, 0, 0));
  CHECK(!lp_stageable(0, 0x800, 0, 0));                /* RAM, no battery: nothing a load reads */
  CHECK(!lp_stageable(0x800, 0, 0, 0));
  CHECK(!lp_stageable(0x800, 0x800, 1, 0));            /* Sufami Turbo: two RAMs */
  CHECK(!lp_stageable(LP_SAVE_MAX * 2, LP_SAVE_MAX * 2, 0, 0));
  /* Xeno Crisis: its 32 KB with a battery would fit, but the window is inside its flash image */
  CHECK(!lp_stageable(0x8000, 0x8000, 0, 1));
  CHECK(!lp_stageable(0x800, 0x800, 0, 1) && !lp_stageable(0x2000, 0x2000, 0, 1));
  /* ... and the window is where the xc core's image is: the reason (memmap.h, xc.c) */
  CHECK(SRAM_LP_SAVE_ADDR >= 0x020000 && SRAM_LP_SAVE_ADDR + 0x8000 <= 0xD00000);
  /* the Kirby Super Star of map 3 (sa1, 8 KB of BW-RAM): the save is shared as on any other core */
  CHECK(lp_stageable(0x2000, 0x2000, 0, 0));
  /* a load with no hooks staged (xc): RetroAchievements off in the mode, as ra_snap_reset makes it elsewhere */
  CHECK(lp_unstaged_ra_off(1) == 1 && lp_unstaged_ra_off(LP_F_ARM) == 1);
  CHECK(lp_unstaged_ra_off(0) == 0);
  /* the window to the RAM at a reset: a v2 host's armed request, once */
  uint8_t b[LPARM_SIZE] = { 'L', 'P', 2, LP_F_ARM };
  CHECK(!lp_apply_due(b, 1));                             /* 0 is no request */
  b[LP_APPLY] = 1;
  CHECK(lp_apply_due(b, 1));
  b[LP_APPLY_DONE] = 1;
  CHECK(!lp_apply_due(b, 1));
  b[LP_APPLY] = 2;
  CHECK(lp_apply_due(b, 1));
  CHECK(lp_apply_due(b, 0));                           /* carried out, the KEEP not latched: again */
  b[LP_FLAGS] = LP_F_CRC;                              /* not armed */
  CHECK(!lp_apply_due(b, 1));
  b[LP_FLAGS] = LP_F_ARM;
  b[LP_VER] = 1;                                       /* a v1 host never wrote +12 */
  CHECK(!lp_apply_due(b, 1));
  /* the way out: a latched KEEP, and a RAM the session changed */
  CHECK(lp_keep_due(1, 0x1234, 0x1235));
  CHECK(!lp_keep_due(1, 0x1234, 0x1234));
  CHECK(!lp_keep_due(0, 0x1234, 0x1235));
}

static void t_key(void) {
  uint32_t a = lp_image_key((const uint8_t *)"/games/A.sfc", 0x80000);
  CHECK(a != 0);
  CHECK(a == lp_image_key((const uint8_t *)"/games/A.sfc", 0x80000));
  CHECK(a != lp_image_key((const uint8_t *)"/games/B.sfc", 0x80000));
  CHECK(a != lp_image_key((const uint8_t *)"/games/A.sfc", 0x100000));
  CHECK(lp_image_key((const uint8_t *)"", 0) != 0);
  /* a finished sum of the same file stands; an unfinished one, another file, a patch do not */
  CHECK(lp_crc_reuse(a, 0x80000, a, 0x80000, 0));
  CHECK(!lp_crc_reuse(a, 0x7ffff, a, 0x80000, 0));
  CHECK(!lp_crc_reuse(a, 0x80000, a, 0x80000, 1));
  CHECK(!lp_crc_reuse(0, 0x80000, a, 0x80000, 0));
  CHECK(!lp_crc_reuse(a, 0x80000, lp_image_key((const uint8_t *)"/games/B.sfc", 0x80000), 0x80000, 0));
}

static uint32_t crc_whole(const uint8_t *p, uint32_t n) {
  uint32_t c = crc32_init();
  while(n--) c = crc32_update(c, *p++);
  return crc32_finalize(c);
}

/* the sum as linkplay_poll makes it: returns the passes it took */
static uint32_t crc_sliced(const uint8_t *p, uint32_t size, uint32_t *out) {
  uint32_t off = 0, crc = crc32_init(), passes = 0;
  while(off < size) {
    uint32_t n = lp_crc_slice(size, off);
    CHECK(n && n <= LP_CRC_SLICE && off + n <= size);
    for(uint32_t i = 0; i < n; i++) crc = crc32_update(crc, p[off + i]);
    off += n;
    passes++;
  }
  *out = crc32_finalize(crc);
  return passes;
}

static void t_crc(void) {
  static const uint32_t sizes[] = { 0, 1, LP_CRC_SLICE - 1, LP_CRC_SLICE, LP_CRC_SLICE + 1,
                                    3 * LP_CRC_SLICE, 0x8000, 0x80000, 0x80000 + 77 };
  uint8_t *img = malloc(0x80000 + 77);
  uint32_t x = 12345;
  for(uint32_t i = 0; i < 0x80000 + 77; i++) { x = x * 1664525u + 1013904223u; img[i] = x >> 24; }
  for(unsigned i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
    uint32_t got, passes = crc_sliced(img, sizes[i], &got);
    CHECK(got == crc_whole(img, sizes[i]));
    CHECK(passes == (sizes[i] + LP_CRC_SLICE - 1) / LP_CRC_SLICE);
  }
  CHECK(crc_whole((const uint8_t *)"123456789", 9) == 0xcbf43926u);   /* the CRC-32 the catalogs use */
  free(img);
}

/* A game whose file is not a power of two (2.5 MB: a 20 Mbit cartridge) is mapped with the next
   one, and the PSRAM past its image holds what earlier loads left: the sum stops at the file's
   end.  Summed over the mapped size it is another value on every console. */
static void t_size(void) {
  enum { FILE_BYTES = 0x28000, MAPPED = 0x40000 };          /* the same 5/8, 16 times smaller */
  uint8_t *psram = malloc(MAPPED);
  uint32_t x = 99, got, want, size;
  for(uint32_t i = 0; i < MAPPED; i++) { x = x * 1664525u + 1013904223u; psram[i] = x >> 24; }
  want = crc_whole(psram, FILE_BYTES);
  size = lp_image_size(FILE_BYTES, MAPPED);
  CHECK(size == FILE_BYTES);
  crc_sliced(psram, size, &got);
  CHECK(got == want);
  for(uint32_t i = FILE_BYTES; i < MAPPED; i++) psram[i] ^= 0x5a;   /* another console's leftovers */
  crc_sliced(psram, size, &got);
  CHECK(got == want);
  crc_sliced(psram, MAPPED, &got);
  CHECK(got != want);                                       /* what the mapped size would sum */
  CHECK(lp_image_size(MAPPED, MAPPED) == MAPPED);           /* a power-of-two file: all of it */
  CHECK(lp_image_size(0x200200 - 0x200, 0x200000) == 0x200000);
  CHECK(lp_image_size(0, MAPPED) == MAPPED);                /* no size known: what is mapped */
  CHECK(lp_image_size(MAPPED + 1, MAPPED) == MAPPED);       /* a file of several images (a combo) */
  CHECK(lp_image_key((const uint8_t *)"/a.sfc", FILE_BYTES) != lp_image_key((const uint8_t *)"/a.sfc", MAPPED));
  free(psram);
}

static void t_host(void) {
  CHECK(lp_host_gone(0, 5000, 1000));                  /* never heard since boot */
  CHECK(!lp_host_gone(4001, 5000, 1000));
  CHECK(lp_host_gone(4000, 5000, 1000));
  CHECK(!lp_host_gone(5001, 5000, 1000));              /* the stamp a tick ahead of the clock */
  CHECK(!lp_host_gone(0xfffffff1u, 0x00000010u, 1000));   /* the clock wrapped */
  CHECK(lp_host_gone(0xfffffff1u, 0x00000400u, 1000));
  CHECK(lp_must_leave(LP_F_ARM, 1));
  CHECK(lp_must_leave(0, 0));
  CHECK(lp_must_leave(LP_F_CRC, 0));
  CHECK(!lp_must_leave(LP_F_ARM, 0));
  CHECK(!lp_must_leave(LP_F_ARM | LP_F_CRC, 0));
}

/* ---- the caller: netblk.c's linkplay_load / linkplay_poll and the save sites, over a model ---- */

#define RAM (3 * LP_CRC_SLICE + 100)   /* a fill of more than one slice, the last one short */
#define SILENT 1000
static struct {
  uint8_t  lparm[LPARM_SIZE];
  uint8_t  ram[RAM];            /* the cart's battery RAM */
  uint8_t  card[RAM];           /* the user's save file */
  uint32_t ramsize;             /* romprops.ramsize_bytes: RAM, or 0 for a game without any */
  int      card_writes;
  uint8_t  hook_cfg, hook;      /* EnableIngameHook, and what the game got */
  uint8_t  on;                  /* linkplay_on */
  uint32_t heard, now;
  uint32_t fill_left;           /* netblk.c's lp.fill_* */
  uint8_t  fill_req, fill_val;
  uint8_t  stage[RAM];          /* SRAM_LP_SAVE_ADDR */
  uint8_t  has_file, card_err;  /* the card has the save file; reading it fails */
  uint8_t  keep, save, applied; /* netblk.c's lp.keep / lp.save / lp.applied */
  uint32_t keep_crc;
  uint8_t  xc;                  /* romprops.has_xc: Xeno Crisis, map 3 on the xc core */
  uint8_t  rp[64];              /* the soft CPU's RAM (xc.c XC_RAM_ADDR), a sample of it */
  int      soft_restarts;       /* xc_session_reset: xc_hold + xc_run */
} m;

static void put32(uint8_t *p, uint32_t v) {
  p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

static uint32_t crc_whole(const uint8_t *p, uint32_t n);

static void load(int is_menu) {
  uint8_t f = lp_flags(m.lparm);
  m.on = !is_menu && (f & LP_F_ARM);                    /* linkplay_load */
  m.save = m.on && (f & LP_F_SAVE);
  m.keep = m.applied = 0;
  if(m.on) {
    memset(m.lparm + LP_FW_V2, 0, LPARM_SIZE - LP_FW_V2);
    memset(m.lparm + LP_KEEP_CRC, 0, LP_HOST_V2_END - LP_KEEP_CRC);   /* a session's before this load */
    if(f & LP_F_KEEP) m.lparm[LP_FLAGS] &= (uint8_t)~LP_F_KEEP;
  }
  m.hook = is_menu ? 0 : (m.on ? 0 : m.hook_cfg);
  m.fill_left = 0;                                      /* netblk_game */
  if(is_menu) return;
  if(!m.on) { memcpy(m.ram, m.card, m.ramsize); return; }
  /* migrate_and_load_srm in the mode: the fill, and the save staged (linkplay_stage) */
  memset(m.ram, m.lparm[LP_FILL], m.ramsize);
  if(!m.ramsize) return;                                /* no battery: not called at all */
  uint8_t res = LP_SV_NONE;
  uint32_t crc = 0;
  if(m.save && !lp_stageable(m.ramsize, m.ramsize, 0, m.xc)) res = LP_SV_NOSAVE;
  else if(m.save) {
    memset(m.stage, 0xff, m.ramsize);
    if(m.has_file && !m.card_err) memcpy(m.stage, m.card, m.ramsize);
    res = m.card_err ? LP_SV_ERROR : m.has_file ? LP_SV_STAGED : LP_SV_NOFILE;
    crc = crc_whole(m.stage, m.ramsize);
  }
  m.lparm[LP_SV_RES] = res;                             /* linkplay_staged */
  put32(m.lparm + LP_SV_LEN, m.ramsize);
  put32(m.lparm + LP_SV_CRC, crc);
}

static void save(void) {                                /* save_srm */
  if(m.on) return;
  memcpy(m.card, m.ram, m.ramsize);
  m.has_file = 1;
  m.card_writes++;
}

/* snes_reset_held: on the xc core in the mode, xc_session_reset (the soft CPU held, the save area
   to LP_FILL, its RAM zeroed, released), then linkplay_reset */
static void reset(void) {
  uint32_t n = m.ramsize;
  if(m.on && m.xc) {
    memset(m.ram, m.lparm[LP_FILL], m.ramsize);       /* linkplay_fill */
    memset(m.rp, 0, sizeof(m.rp));                    /* xc_ram_clear */
    m.soft_restarts++;
  }
  if(!m.on || !lp_apply_due(m.lparm, m.keep)) return;
  if(!lp_stageable(m.ramsize, m.ramsize, 0, m.xc)) n = 0;
  memcpy(m.ram, m.stage, n);
  put32(m.lparm + LP_APPLY_CRC, crc_whole(m.ram, n));
  m.lparm[LP_APPLY_DONE] = m.lparm[LP_APPLY];
  m.applied = n != 0;
}

/* prepare_reset: the way out of a game, with its one save site */
static void leave(void) {
  uint8_t lp = m.on;
  if(lp && m.ramsize && lp_keep_due(m.keep, m.keep_crc, crc_whole(m.ram, m.ramsize))) m.on = 0;
  if(m.ramsize) save();
  m.on = lp;
}

static void fill_slice(void) {                          /* lp_fill_slice */
  uint32_t n = lp_slice(m.fill_left);
  CHECK(n <= LP_CRC_SLICE && n <= m.fill_left);
  m.fill_left -= n;
  memset(m.ram + m.fill_left, m.fill_val, n);
  if(!m.fill_left) m.lparm[LP_FILL_DONE] = m.fill_req;
}

static int poll(void) {                                 /* linkplay_poll: a turn and a look */
  if(m.fill_left) fill_slice();
  uint8_t f = lp_flags(m.lparm);
  if(!m.on) return 0;
  uint8_t gone = lp_host_gone(m.heard, m.now, SILENT);
  if(lp_must_leave(f, gone)) {
    if(gone) memset(m.lparm, 0, LPARM_SIZE);
    return 1;
  }
  if(lp_fill_start(m.lparm, m.fill_left, m.fill_req)) {
    m.fill_req = m.lparm[LP_FILL_REQ];
    m.fill_val = m.lparm[LP_FILL];
    m.fill_left = m.ramsize;
    fill_slice();
  }
  m.keep = (f & LP_F_KEEP) && m.applied;
  m.keep_crc = lp_get32(m.lparm + LP_KEEP_CRC);
  m.lparm[LP_KEEP_ON] = m.keep;
  return 0;
}

/* turns until the host's fill request is answered; 0 = never within `max` */
static int poll_until_filled(int max) {
  for(int i = 1; i <= max; i++) {
    CHECK(poll() == 0);
    if(m.lparm[LP_FILL_DONE] == m.lparm[LP_FILL_REQ]) return i;
  }
  return 0;
}

static int all(const uint8_t *p, uint8_t v, uint32_t n) {
  while(n--) if(*p++ != v) return 0;
  return 1;
}

static void host_arm(uint8_t fill) {
  static const uint8_t b[LPARM_SIZE] = { 'L', 'P', 1, LP_F_ARM | LP_F_CRC };   /* a host of the first layout */
  uint8_t done = m.lparm[LP_FILL_DONE];
  memcpy(m.lparm, b, LPARM_SIZE);
  m.lparm[LP_FILL] = fill;
  m.lparm[LP_FILL_DONE] = done;
  m.heard = m.now | 1;
}

static void t_session(void) {
  uint8_t user[RAM];
  memset(&m, 0, sizeof(m));
  for(int i = 0; i < RAM; i++) user[i] = m.card[i] = (uint8_t)(i * 7 + 3);
  m.hook_cfg = 1;
  m.ramsize = RAM;
  m.now = 100;

  /* no block: a game loads as ever, and its saves reach the card */
  load(0);
  CHECK(!m.on && m.hook == 1 && !memcmp(m.ram, user, RAM));
  CHECK(poll() == 0);
  m.ram[5] ^= 0xff;
  save();
  CHECK(m.card_writes == 1 && m.card[5] == (uint8_t)(user[5] ^ 0xff));
  memcpy(user, m.card, RAM);

  /* armed: the hook is off, the RAM is the fill, and nothing the game writes is saved */
  host_arm(0xff);
  load(0);
  CHECK(m.on && m.hook == 0);
  for(int i = 0; i < RAM; i++) CHECK(m.ram[i] == 0xff);
  m.ram[9] = 0x12;
  save();
  m.heard = ++m.now | 1;
  CHECK(poll() == 0);
  CHECK(m.card_writes == 1 && !memcmp(m.card, user, RAM));

  /* a fill request: the RAM is the fill again, a slice per turn, answered once it is all */
  m.lparm[LP_FILL] = 0x00;
  m.lparm[LP_FILL_REQ]++;
  CHECK(poll_until_filled(10) == (RAM + LP_CRC_SLICE - 1) / LP_CRC_SLICE);
  CHECK(all(m.ram, 0x00, RAM));
  m.ram[9] = 0x34;
  CHECK(poll() == 0 && m.ram[9] == 0x34);

  /* a request that moves in the middle of a fill: over again with its byte, only it answered */
  m.lparm[LP_FILL] = 0x11;
  m.lparm[LP_FILL_REQ]++;
  CHECK(poll() == 0 && m.fill_left && m.lparm[LP_FILL_DONE] != m.lparm[LP_FILL_REQ]);
  m.lparm[LP_FILL] = 0x22;
  m.lparm[LP_FILL_REQ]++;
  {
    uint8_t first = m.lparm[LP_FILL_REQ] - 1;
    int n = 0;
    for(; n < 10 && m.lparm[LP_FILL_DONE] != m.lparm[LP_FILL_REQ]; n++) {
      CHECK(poll() == 0);
      CHECK(m.lparm[LP_FILL_DONE] != first);
    }
    CHECK(n == (RAM + LP_CRC_SLICE - 1) / LP_CRC_SLICE);
  }
  CHECK(all(m.ram, 0x22, RAM));

  /* the host clears the flag: the game is left, the block stays the host's, nothing saved */
  m.lparm[LP_FLAGS] = 0;
  CHECK(poll() == 1);
  CHECK(m.lparm[0] == 'L');
  save();                                               /* the way out's save site */
  load(1);
  CHECK(!m.on && m.card_writes == 1 && !memcmp(m.card, user, RAM));

  /* armed again, then the host goes quiet: left, and the block is gone with it */
  host_arm(0xff);
  load(0);
  CHECK(m.on);
  m.now += SILENT - 1;
  CHECK(poll() == 0);
  m.now += 2;
  CHECK(poll() == 1);
  CHECK(lp_flags(m.lparm) == 0 && m.lparm[0] == 0);
  save();
  load(1);
  CHECK(m.card_writes == 1 && !memcmp(m.card, user, RAM));

  /* and the next game is a normal one again: the user's save, the hook, a real save */
  load(0);
  CHECK(!m.on && m.hook == 1 && !memcmp(m.ram, user, RAM));
  save();
  CHECK(m.card_writes == 2);

  /* a fill left half done by a game the host booted another over: the new game's load filled
     its RAM, nothing of the old request reaches it, and the request is served again from the top */
  host_arm(0x00);
  load(0);
  m.heard = ++m.now | 1;
  m.lparm[LP_FILL] = 0x33;
  m.lparm[LP_FILL_REQ]++;
  CHECK(poll() == 0 && m.fill_left);
  m.lparm[LP_FILL] = 0x44;                              /* the next load's fill */
  load(0);
  CHECK(!m.fill_left && all(m.ram, 0x44, RAM));
  CHECK(poll_until_filled(10) && all(m.ram, 0x44, RAM));

  /* a game without save RAM: the request is answered at the first look */
  m.ramsize = 0;
  load(0);
  m.lparm[LP_FILL_REQ]++;
  CHECK(poll_until_filled(1) == 1 && !m.fill_left);
}

/* A v2 host: the mode, the CRC and the save staged; nothing of the KEEP yet. */
static void host_arm2(void) {
  static const uint8_t b[LP_FILL_DONE] = { 'L', 'P', LPARM_VERSION, LP_F_ARM | LP_F_CRC | LP_F_SAVE, 0xff };
  memcpy(m.lparm, b, sizeof(b));                        /* the host's 7 bytes, as playmode.c writes them */
  memset(m.lparm + LP_KEEP_CRC, 0, 4);
  m.heard = m.now | 1;
}

/* the session's start on a console: the image in its window (the host's PUT, or what the
   console staged itself), LP_APPLY, the reset that applies it, the check; then, with the
   session running, the KEEP with the image's CRC32, and a look */
static void host_keep(const uint8_t *image) {
  memcpy(m.stage, image, m.ramsize);
  m.lparm[LP_APPLY] = (uint8_t)(m.lparm[LP_APPLY_DONE] + 1) ? (uint8_t)(m.lparm[LP_APPLY_DONE] + 1) : 1;
  m.ram[0] ^= 0xa5;                                     /* what the game did to its RAM before the reset */
  reset();
  CHECK(m.lparm[LP_APPLY_DONE] == m.lparm[LP_APPLY] && !memcmp(m.ram, image, m.ramsize));
  CHECK(lp_get32(m.lparm + LP_APPLY_CRC) == crc_whole(image, m.ramsize));
  reset();                                              /* a second reset before the KEEP: the window again */
  CHECK(!memcmp(m.ram, image, m.ramsize));
  put32(m.lparm + LP_KEEP_CRC, crc_whole(image, m.ramsize));
  m.lparm[LP_FLAGS] |= LP_F_KEEP;
  m.heard = ++m.now | 1;
  CHECK(poll() == 0 && m.lparm[LP_KEEP_ON] == 1);
  m.ram[1] ^= 0x10;                                     /* the session runs; a reset now keeps its RAM */
  reset();
  CHECK(m.ram[1] == (uint8_t)(image[1] ^ 0x10));
  m.ram[1] ^= 0x10;
}

static void t_save(void) {
  uint8_t user[RAM], other[RAM], image[RAM];
  memset(&m, 0, sizeof(m));
  for(int i = 0; i < RAM; i++) {
    user[i] = m.card[i] = (uint8_t)(i * 7 + 3);
    other[i] = (uint8_t)(i * 5 + 1);
  }
  m.has_file = 1;
  m.ramsize = RAM;
  m.now = 100;

  /* a v1 host (the first layout): no staging, the fw's bytes say nothing, nothing written at the end */
  host_arm(0xff);
  m.lparm[LP_FLAGS] |= LP_F_SAVE | LP_F_KEEP;           /* bits a v1 host never sets: not taken */
  load(0);
  CHECK(m.on && !m.save && m.lparm[LP_SV_RES] == LP_SV_NONE && lp_get32(m.lparm + LP_SV_LEN) == RAM);
  m.heard = ++m.now | 1;
  CHECK(poll() == 0 && !m.keep && m.lparm[LP_KEEP_ON] == 0);
  m.ram[3] ^= 1;
  leave();
  CHECK(m.card_writes == 0 && !memcmp(m.card, user, RAM));

  /* v2, the master's card has a save: staged as is, its CRC32; the RAM is still the fill */
  host_arm2();
  load(0);
  CHECK(m.on && m.lparm[LP_SV_RES] == LP_SV_STAGED && !memcmp(m.stage, user, RAM));
  CHECK(lp_get32(m.lparm + LP_SV_CRC) == crc_whole(user, RAM) && lp_get32(m.lparm + LP_SV_LEN) == RAM);
  CHECK(all(m.ram, 0xff, RAM));
  /* no KEEP yet: a way out writes nothing, whatever the game did */
  m.heard = ++m.now | 1;
  CHECK(poll() == 0 && m.lparm[LP_KEEP_ON] == 0);
  m.ram[1] = 0x42;
  leave();
  CHECK(m.card_writes == 0 && !memcmp(m.card, user, RAM));

  /* the session: the host's image in, KEEP; an end with the RAM as it began writes nothing */
  load(0);
  memcpy(image, m.stage, RAM);
  host_keep(image);
  leave();
  CHECK(m.card_writes == 0);
  /* ... and one the game saved in writes the session's RAM, whichever way it ends */
  load(0);
  CHECK(m.lparm[LP_KEEP_ON] == 0 && !m.keep);           /* every load clears the latch */
  host_keep(image);
  m.ram[100] ^= 0x5a;
  memcpy(other, m.ram, RAM);
  m.lparm[LP_FLAGS] = 0;                                /* the host ends the session */
  CHECK(poll() == 1 && m.keep);                         /* the latch outlives the block */
  leave();
  CHECK(m.card_writes == 1 && !memcmp(m.card, other, RAM));
  memcpy(user, m.card, RAM);

  /* the host goes quiet in a session that saved: left, the block gone, the save written */
  host_arm2();
  load(0);
  host_keep(m.stage);
  m.ram[7] ^= 0x33;
  memcpy(other, m.ram, RAM);
  m.now += SILENT + 1;
  CHECK(poll() == 1 && m.lparm[0] == 0 && m.keep);
  leave();
  CHECK(m.card_writes == 2 && !memcmp(m.card, other, RAM));
  memcpy(user, m.card, RAM);

  /* a KEEP taken back (an armed block without it): nothing written */
  host_arm2();
  load(0);
  host_keep(m.stage);
  m.ram[9] ^= 0x11;
  m.lparm[LP_FLAGS] &= (uint8_t)~LP_F_KEEP;
  m.heard = ++m.now | 1;
  CHECK(poll() == 0 && !m.keep && m.lparm[LP_KEEP_ON] == 0);
  leave();
  CHECK(m.card_writes == 2 && !memcmp(m.card, user, RAM));

  /* the guest's console: its own save staged too (unused), the master's image in, the end writes it */
  load(1);
  host_arm2();
  for(int i = 0; i < RAM; i++) image[i] = (uint8_t)(i * 11 + 9);   /* the master's save */
  load(0);
  CHECK(m.lparm[LP_SV_RES] == LP_SV_STAGED && !memcmp(m.stage, user, RAM));
  host_keep(image);
  m.ram[0] ^= 0x80;
  memcpy(other, m.ram, RAM);
  leave();
  CHECK(m.card_writes == 3 && !memcmp(m.card, other, RAM));

  /* no save file: the window is the fresh RAM; a card that fails is never taken for that */
  m.has_file = 0;
  host_arm2();
  load(0);
  CHECK(m.lparm[LP_SV_RES] == LP_SV_NOFILE && all(m.stage, 0xff, RAM));
  CHECK(lp_get32(m.lparm + LP_SV_CRC) == crc_whole(m.stage, RAM));
  m.has_file = 1;
  m.card_err = 1;
  load(0);
  CHECK(m.lparm[LP_SV_RES] == LP_SV_ERROR);
  m.card_err = 0;

  /* a normal game after the mode: its own save, saved as ever (the latch of before is not its) */
  host_keep(m.stage);
  memset(m.lparm, 0, LPARM_SIZE);
  load(0);
  CHECK(!m.on && !m.keep && !memcmp(m.ram, m.card, RAM));
  m.ram[2] ^= 1;
  leave();
  CHECK(m.card_writes == 4 && m.card[2] == m.ram[2]);

  /* a block left from a session before (its host started over and never cleared it): the next load
     takes neither its LP_APPLY nor its KEEP, and the game's own changes are not written */
  host_arm2();
  m.lparm[LP_APPLY] = 7;
  m.lparm[LP_FLAGS] |= LP_F_KEEP;
  put32(m.lparm + LP_KEEP_CRC, 0x1234);
  load(0);
  CHECK(m.lparm[LP_APPLY] == 0 && lp_get32(m.lparm + LP_KEEP_CRC) == 0 && !(m.lparm[LP_FLAGS] & LP_F_KEEP));
  CHECK(!lp_apply_due(m.lparm, 0));
  m.lparm[LP_FLAGS] |= LP_F_KEEP;                       /* ... and a KEEP with no LP_APPLY in this load is not latched */
  m.heard = ++m.now | 1;
  CHECK(poll() == 0 && !m.keep && m.lparm[LP_KEEP_ON] == 0);
  m.ram[4] ^= 0x99;
  {
    int w = m.card_writes;
    leave();
    CHECK(m.card_writes == w);
  }

  /* a game without a battery in the mode: nothing staged, nothing to keep */
  m.ramsize = 0;
  host_arm2();
  load(0);
  CHECK(m.lparm[LP_SV_RES] == LP_SV_NONE && lp_get32(m.lparm + LP_SV_LEN) == 0);

  /* Xeno Crisis (the xc core, map 3): a v2 host that asks for the save gets NOSAVE and the window --
     the soft CPU's flash there -- is never written; an LP_APPLY copies nothing and latches no KEEP;
     every session reset restarts the soft CPU from the fill and a zeroed RAM, whatever the game and
     the RAM held; nothing reaches the card */
  m.ramsize = RAM; m.xc = 1; m.has_file = 1; m.soft_restarts = 0;
  memset(m.stage, 0xa5, RAM);
  memset(m.rp, 0x77, sizeof(m.rp));                     /* the power-on contents */
  host_arm2();
  {
    int w = m.card_writes;
    load(0);
    CHECK(m.on && m.lparm[LP_SV_RES] == LP_SV_NOSAVE && lp_get32(m.lparm + LP_SV_LEN) == RAM);
    CHECK(all(m.stage, 0xa5, RAM) && all(m.ram, 0xff, RAM));
    m.ram[5] = 0x12; m.rp[9] = 0x34;                    /* the game saved, and its RAM moved */
    m.lparm[LP_APPLY] = 1;
    reset();
    CHECK(m.soft_restarts == 1 && all(m.ram, 0xff, RAM) && all(m.rp, 0, sizeof(m.rp)));
    CHECK(m.lparm[LP_APPLY_DONE] == 1 && !m.applied && all(m.stage, 0xa5, RAM));
    CHECK(lp_get32(m.lparm + LP_APPLY_CRC) == crc_whole(m.ram, 0));
    m.lparm[LP_FILL] = 0x00;                            /* another fill byte: the next reset's */
    m.ram[0] = 0x99;
    reset();
    CHECK(m.soft_restarts == 2 && all(m.ram, 0x00, RAM));
    put32(m.lparm + LP_KEEP_CRC, crc_whole(m.ram, RAM));
    m.lparm[LP_FLAGS] |= LP_F_KEEP;                     /* a host that latches anyway */
    m.heard = ++m.now | 1;
    CHECK(poll() == 0 && !m.keep && m.lparm[LP_KEEP_ON] == 0);
    m.ram[3] ^= 0x44;
    leave();
    CHECK(m.card_writes == w);
    /* out of the mode the xc core's reset is the console's alone, as before */
    memset(m.lparm, 0, LPARM_SIZE);
    load(0);
    m.rp[1] = 0x56;
    reset();
    CHECK(m.soft_restarts == 2 && m.rp[1] == 0x56);
  }
  m.xc = 0;
}

/* The layout is pinned by netblk.h's own _Static_asserts (this file does not compile when a
   field moves into another); here the numbers two other parties are built against. */
static void t_room(void) {
  char e[64];
  CHECK(WIFI_OP_ROOM_STATUS == 24 && WIFI_OP_ROOM_SET == 25 && WIFI_OP_LP_GAMES == 26);
  CHECK(WQ_REQ_RM_KIND == 10 && WQ_REQ_RM_POLICY == 11 && WQ_REQ_RM_CRC == 12 && WQ_REQ_RM_FLAGS == 21);
  CHECK(WQ_REQ_RM_FLAGS < WQ_REQ_PASS);
  CHECK(WQ_A_RM_KIND == 65 && WQ_A_RM_PHASE == 66 && WQ_A_RM_PATH == 67 && WQ_A_RM_RTT == 68);
  CHECK(WQ_A_RM_DELAY == 70 && WQ_A_RM_SEAT == 71 && WQ_A_RM_EXPIRES == 72 && WQ_A_RM_POLICY == 74);
  CHECK(WQ_A_RM_KINDS == 75 && WQ_A_RM_PEERHW == 184);
  CHECK(WQ_RM_KINDS_GBLINK == 1 << WQ_RM_KIND_GBLINK && WQ_RM_KINDS_LINKPLAY == 1 << WQ_RM_KIND_LINKPLAY);
  CHECK(WQ_RM_ST_STARTING == 5 && WQ_RM_ST_ENDED == 6);
  CHECK(WQ_RM_R_BUSY == 15 && WQ_RM_R_STOP == 31 && WQ_RM_R_DAMAGED == 32 && WQ_RM_R_SAVE == 33 && WQ_RM_R_NOROM == 34 && WQ_RM_R_LAST == 37 && WQ_RM_R_UNKNOWN == 255);
  CHECK(WQ_RM_RF_PATH == 0x01 && WQ_RM_RF_BYCRC == 0x02 && WIFI_OP_ROMIDX == 39 && WQ_A_LPG_CARD == 51 && WQ_LPGF_CARD == 0x02);
  CHECK(WQ_GBLF_PAIRED == 0x01 && WQ_GBLF_NOGAME == 0x02 && LR_F_NOGAME == 0x02);
  CHECK(NB_CAP_ROOM == 0x40);
  CHECK((NB_CAP_ROOM & (NB_CAP_RA_CFG | NB_CAP_RADIO | NB_CAP_RADIO_TOWN | NB_CAP_RA_SFX | NB_CAP_RA_LIST
                        | NB_CAP_LINKPLAY | NB_CAP_CLOCK_MANUAL)) == 0);
  CHECK(LROOM_SIZE == 448 && LR_HOST_LEN == 96 && LR_SEEN == 96 && LR_POLICY == 97);
  CHECK(LR_GEN == 4 && LR_KIND == 5 && LR_STATE == 7 && LR_FLAGS == 11 && LR_CODE == 20 && LR_PEER == 27);
  CHECK(LR_PEERHW == 60 && LR_RES_GEN == 80 && LR_RES_KIND == 84);
  CHECK(LR_G_RES == 104 && LR_G_CLASS == 105 && LR_G_FLAGS == 106 && LR_PATH == 128);
  CHECK(LR_PATH + LR_PATH_LEN == 384 && LR_G_RES + LR_G_LEN == LR_PATH);

  CHECK(lr_class("/games/Racer (USA).sfc") == LR_CLASS_SNES);
  CHECK(lr_class("/games/Racer.SMC") == LR_CLASS_SNES);
  CHECK(lr_class("/a/b.Swc") == LR_CLASS_SNES);
  CHECK(lr_class("/a/b.fig") == LR_CLASS_SNES);
  CHECK(lr_class("/gb/Blocks.gb") == LR_CLASS_GB);
  CHECK(lr_class("/gb/Blocks.GBC") == LR_CLASS_GB);
  CHECK(lr_class("/gb/Blocks.gbcx") == LR_CLASS_OTHER);
  CHECK(lr_class("/gb/Blocks.g") == LR_CLASS_OTHER);
  CHECK(lr_class("/gb/Blocks.sgb") == LR_CLASS_OTHER);
  CHECK(lr_class("/x/Game.nes") == LR_CLASS_OTHER);
  CHECK(lr_class("/x/Game.sms") == LR_CLASS_OTHER);
  CHECK(lr_class("/x/Game.a26") == LR_CLASS_OTHER);
  CHECK(lr_class("/x/Game.st") == LR_CLASS_OTHER);
  CHECK(lr_class("/x/Game.bs") == LR_CLASS_OTHER);
  CHECK(lr_class("/x/Game.sfrom") == LR_CLASS_OTHER);
  CHECK(lr_class("/x/Game.sfc.bak") == LR_CLASS_OTHER);      /* the last dot */
  CHECK(lr_class("/x/Game.bak.sfc") == LR_CLASS_SNES);
  CHECK(lr_class("/games.sfc/Folder") == LR_CLASS_OTHER);     /* a dot in a folder's name is not one */
  CHECK(lr_class("/games.gb/Game.sfc") == LR_CLASS_SNES);
  CHECK(lr_class("/x/Game") == LR_CLASS_OTHER);
  CHECK(lr_class("/x/Game.") == LR_CLASS_OTHER);
  CHECK(lr_class("") == LR_CLASS_OTHER);
  CHECK(lr_class("/") == LR_CLASS_OTHER);

  /* SNES_CMD_LINK_FP's answer and the host's fingerprints (netblk.h, "Rooms") */
  CHECK(LR_FP_RES == 107 && LR_FP_CLASS == 108 && LR_FP_HDRS == 109 && LR_FP_SIZE == 110 && LR_FP_BYTES == 114);
  CHECK(LR_FP_RES + LR_FP_LEN == 126 && LR_FP_RES + LR_FP_LEN <= LR_PATH);
  CHECK(LPFP_SIZE == 256 && LF_MAX == 31 && LF_HDR_LEN + LF_MAX * LF_ENT == LPFP_SIZE);
  CHECK(LF_HDR_OFF(LF_HDR_LOROM) == 0x7FDC && LF_HDR_OFF(LF_HDR_HIROM) == 0xFFDC && LF_HDR_OFF(LF_HDR_EXHIROM) == 0x40FFDC);
  CHECK(lr_fp_skip(0x80000) == 0 && lr_fp_skip(0x80200) == 512 && lr_fp_skip(0x280000) == 0 && lr_fp_skip(0x280200) == 512);
  CHECK(lr_fp_skip(512) == 512 && lr_fp_skip(0x80100) == 0 && lr_fp_skip(0x80300) == 0);   /* only size % 1024 == 512 */
  CHECK(lr_fp_at(0x80000, LF_HDR_LOROM) == 0x7FDC && lr_fp_at(0x80200, LF_HDR_LOROM) == 0x81DC);
  CHECK(lr_fp_at(0x80000, LF_HDR_HIROM) == 0xFFDC && lr_fp_at(0x80200, LF_HDR_HIROM) == 0x101DC);
  CHECK(lr_fp_at(0x400000, LF_HDR_EXHIROM) == 0);                /* a 4 MB file has no ExHiROM header */
  CHECK(lr_fp_at(0x600000, LF_HDR_EXHIROM) == 0x40FFDC && lr_fp_at(0x600200, LF_HDR_EXHIROM) == 0x4101DC);
  CHECK(lr_fp_at(0xFFE0, LF_HDR_HIROM) == 0xFFDC && lr_fp_at(0xFFDF, LF_HDR_HIROM) == 0);   /* the 4 bytes fit, or not */
  CHECK(lr_fp_at(0x8000, LF_HDR_HIROM) == 0 && lr_fp_at(0, LF_HDR_LOROM) == 0);

  strcpy(e, "/games/Racer.sfc\tRacer hack.bps");
  CHECK(lr_entry_cut(e) == LR_GF_PATCH && !strcmp(e, "/games/Racer.sfc"));
  CHECK(lr_class(e) == LR_CLASS_SNES);
  strcpy(e, "/games/Racer.sfc");
  CHECK(lr_entry_cut(e) == 0 && !strcmp(e, "/games/Racer.sfc"));
  e[0] = 0;
  CHECK(lr_entry_cut(e) == 0 && !e[0]);
}

/* ---- the map (netblk.h, "Link Play", THE MAP) ---- */

/* the core classes netblk.c's lp_core_now sorts the core files into, by name; sa1 is map 3 only in
   the mode (`lp_on`), xc only when the load applied the soft CPU's hook (`xc_hook`, xc.c xc_lp_ready,
   which only a load in the mode does) */
static uint8_t xc_hook, lp_on;
static uint8_t core_class(const char *file) {
  static const char *ident[] = { "base", "basex", "bsx", "dsp", "dspx", "st0011", "st0018", "sms", "a26", "bootleg" };
  for(unsigned i = 0; i < sizeof(ident) / sizeof(ident[0]); i++) if(!strcmp(file, ident[i])) return LP_CORE_IDENT;
  if(!strcmp(file, "gsu") || !strcmp(file, "gsulp")) return LP_CORE_GSU;
  if((!strcmp(file, "sa1") && lp_on) || (!strcmp(file, "xc") && xc_hook)) return LP_CORE_ROMBLOB;
  return LP_CORE_OTHER;
}

/* a model of the cart's FPGA: which file it was configured with, what its probe answers */
static struct { const char *file; uint8_t has_map; uint8_t bram_map; } fpga;
static uint8_t probe(uint8_t group, uint8_t index) {     /* FPGA_CMD_CONFIG_READ */
  if(group == LP_PROBE_GROUP && index == LP_PROBE_INDEX) return fpga.has_map ? LP_PROBE_GSU : 0;
  return 0;                                              /* a group the core does not know */
}

/* load_chip_core + linkplay_core: the core a GSU game gets (fpga_gsulp on the Mk.II, in the mode, when
   the card has it) and the map it publishes.  A model: run_netblk.sh runs the real linkplay_core. */
static uint8_t gsu_load(uint8_t mk2, uint8_t on, uint8_t gsulp_there, uint8_t gsu_has_map) {
  fpga.file = (mk2 && on && gsulp_there) ? "gsulp" : "gsu";
  fpga.has_map = !strcmp(fpga.file, "gsulp") || gsu_has_map;
  fpga.bram_map = 0x0f;                                  /* what a session before left */
  uint8_t core = core_class(fpga.file);
  uint8_t map = lp_map_kind(core, core == LP_CORE_GSU ? probe(LP_PROBE_GROUP, LP_PROBE_INDEX) : 0);
  if(map != NB_LPMAP_NONE) fpga.bram_map = 0;           /* snescmd_writebyte(0, SNESCMD_MAP) */
  return map;
}

struct mini_cfg { uint8_t enable_ingame_hook, enable_autosave, enable_autosave_msu1, gsu_speed, vidmode_game, other; };

static void t_map(void) {
  /* the contract's numbers */
  CHECK(NB_H_STATE == 26 && NB_H_LPMAP == 27 && NB_H_LPMAP == NB_H_STATE + 1);
  CHECK(NB_LPMAP_NONE == 0 && NB_LPMAP_IDENT == 1 && NB_LPMAP_GSU == 2 && NB_LPMAP_ROMBLOB == 3);
  CHECK(LP_CORE_OTHER == 0 && LP_CORE_IDENT == 1 && LP_CORE_GSU == 2 && LP_CORE_ROMBLOB == 3);
  CHECK(NB_H_CAPS3 == 28 && NB_H_CAPS3 + 4 == NB_EVQ && NB_CAP3_LPMAP3 == 0x01);   /* a reserved byte */
  CHECK(NB_ST_XCCRC == 0x02 && NB_ST_XCPEND == 0x04 && !((NB_ST_XCCRC | NB_ST_XCPEND) & NB_ST_LOADING));
  CHECK(SRAM_LPX_ADDR == 0xFF43E0L && LPX_XCCRC == 0 && LPX_SIZE == 8);
  CHECK(SRAM_LPX_ADDR >= SRAM_LPARM_ADDR + LPARM_SIZE && SRAM_LPX_ADDR + LPX_SIZE <= SRAM_RA_SFX_ADDR);
  /* map 3's LPK1 copy: above the xc core's image and its SRAM chip's window, above any sa1 BW-RAM */
  CHECK(SRAM_LP_KEEP3_ADDR == 0xEAD000L && SRAM_LP_KEEP3_ADDR >= 0xD28000L);
  CHECK((SRAM_LP_KEEP3_ADDR >> 19) != (0xE00000L >> 19) && SRAM_LP_KEEP3_ADDR >= SRAM_SAVE_ADDR + 0x80000L);
  CHECK(NB_CAP2_LPMAP == 0x10 && NB_CAP2_LPGSU == 0x20 && NB_CAP2_PAL == 0x40);
  CHECK(!(NB_CAP2_LPMAP & (NB_CAP2_LPSAVE | NB_CAP2_FWCHAN | NB_CAP2_FILECRC | NB_CAP2_FONTTXT | NB_CAP2_LPGSU | NB_CAP2_PAL)));
  CHECK(!(NB_CAP2_LPGSU & NB_CAP2_PAL));
  CHECK(WQ_RM_R_CARTFW == 35 && WQ_RM_R_VIDEO == 36 && WQ_RM_R_POLICY == 37 && WQ_RM_R_LAST == 37);
  CHECK(WQ_RM_R_NOROM + 1 == WQ_RM_R_CARTFW && WQ_RM_R_LAST < WQ_RM_R_UNKNOWN);
  CHECK(LP_PROBE_GROUP == 'L' && LP_PROBE_INDEX == 0 && LP_PROBE_GSU == 0x02);
  CHECK(SRAM_LP_WIN_GSU_ADDR == 0xE80000L && SRAM_LP_WIN_GSU_BIAS == 0x080000L);

  /* by core class: the identity cores whatever the probe would say, never one without the map */
  static const char *ident[] = { "base", "basex", "bsx", "dsp", "dspx", "st0011", "st0018", "sms", "a26", "bootleg" };
  static const char *other[] = { "cx4", "sdd1", "obc1", "spc7110", "sgb", "gbc", "nes", "atari", "xc",
                                 "col20", "gsu3" };
  for(unsigned i = 0; i < sizeof(ident) / sizeof(ident[0]); i++) {
    CHECK(lp_map_kind(core_class(ident[i]), 0) == NB_LPMAP_IDENT);
    CHECK(lp_map_kind(core_class(ident[i]), LP_PROBE_GSU) == NB_LPMAP_IDENT);
  }
  for(unsigned i = 0; i < sizeof(other) / sizeof(other[0]); i++) {
    CHECK(lp_map_kind(core_class(other[i]), 0) == NB_LPMAP_NONE);
    CHECK(lp_map_kind(core_class(other[i]), LP_PROBE_GSU) == NB_LPMAP_NONE);   /* never asked; a stray value changes nothing */
  }
  CHECK(core_class("gsu3") == LP_CORE_OTHER);            /* FPGA_GSU3: the FX3 core is always 0 */
  /* map 3: the sa1 core in the mode, the xc core with the hook; the probe never counts */
  for(int pa = 0; pa < 2; pa++) {
    uint8_t pr = pa ? LP_PROBE_GSU : 0;
    xc_hook = 0; lp_on = 0;
    CHECK(lp_map_kind(core_class("sa1"), pr) == NB_LPMAP_NONE);   /* out of the mode: nothing to install on */
    lp_on = 1;
    CHECK(lp_map_kind(core_class("sa1"), pr) == NB_LPMAP_ROMBLOB);
    CHECK(lp_map_kind(core_class("xc"), pr) == NB_LPMAP_NONE);
    xc_hook = 1;
    CHECK(lp_map_kind(core_class("xc"), pr) == NB_LPMAP_ROMBLOB);
    CHECK(lp_map_kind(core_class("cx4"), pr) == NB_LPMAP_NONE && lp_map_kind(core_class("sdd1"), pr) == NB_LPMAP_NONE);
    xc_hook = 0; lp_on = 0;
  }
  /* the $2BB2 register: maps 1 and 2 only (the identification block's read path and linkplay_core's
     $2BB2 = 0); map 3 and no map open the BRAM with FEAT_CMD_UNLOCK, never by the cell */
  CHECK(lp_map_has_reg(NB_LPMAP_IDENT) && lp_map_has_reg(NB_LPMAP_GSU));
  CHECK(!lp_map_has_reg(NB_LPMAP_NONE) && !lp_map_has_reg(NB_LPMAP_ROMBLOB) && !lp_map_has_reg(4) && !lp_map_has_reg(0xff));
  /* FEAT_CMD_UNLOCK from the mode: map 3, in the mode, only */
  CHECK(lp_map_unlock(NB_LPMAP_ROMBLOB, 1));
  CHECK(!lp_map_unlock(NB_LPMAP_ROMBLOB, 0));
  CHECK(!lp_map_unlock(NB_LPMAP_NONE, 1) && !lp_map_unlock(NB_LPMAP_IDENT, 1) && !lp_map_unlock(NB_LPMAP_GSU, 1));
  /* the xc core's hook table and XCCRC's two files (xc.h): the dump's image without its save area
     (0xFF8000), xc_soc.bin's two parts as the load puts them at PSRAM 0xD20000 */
  CHECK(XC_LPHK_MAGIC == 0x4B48504Cu && XC_LPHK_MAX == 8);
  CHECK(XC_CRC_DUMP == 0xD00000u && XC_CRC_DUMP <= 0xFF8000u && XC_CRC_DUMP % 8 == 0 && XC_CRC_DUMP / 8 % 512 == 0);
  CHECK(XC_CRC_SOC_OFF == 0x200u && XC_CRC_SOC == 0x8000u);
  {
    /* XCCRC is the zlib CRC32 of the two parts one after the other: what a tool computes from the files
       (a model of xc.c xc_identity, the dump's part continued, never restarted) */
    static uint8_t dump[0x1000], soc[0x300];
    for(unsigned k = 0; k < sizeof(dump); k++) dump[k] = (uint8_t)(k * 13 + 5);
    for(unsigned k = 0; k < sizeof(soc); k++) soc[k] = (uint8_t)(k * 7 + 1);
    uint32_t c = crc32_init();
    for(unsigned k = 0; k < sizeof(dump); k++) c = crc32_update(c, dump[k]);
    uint32_t kept = c;                                  /* what the load remembers of the dump */
    for(unsigned k = 0; k < sizeof(soc); k++) c = crc32_update(c, soc[k]);
    uint32_t again = kept;
    for(unsigned k = 0; k < sizeof(soc); k++) again = crc32_update(again, soc[k]);
    uint8_t both[sizeof(dump) + sizeof(soc)];
    memcpy(both, dump, sizeof(dump)); memcpy(both + sizeof(dump), soc, sizeof(soc));
    CHECK(crc32_finalize(c) == crc_whole(both, sizeof(both)) && again == c);
  }

  /* the Mk.III: fpga_gsu with the map, in the mode or not */
  CHECK(gsu_load(0, 1, 0, 1) == NB_LPMAP_GSU && !strcmp(fpga.file, "gsu") && fpga.bram_map == 0);
  CHECK(gsu_load(0, 0, 0, 1) == NB_LPMAP_GSU);
  CHECK(gsu_load(0, 1, 1, 1) == NB_LPMAP_GSU && !strcmp(fpga.file, "gsu"));   /* no variant on the Mk.III */
  /* an older fpga_gsu on the card: 0, and $2BB2 is not touched (a core without the register) */
  CHECK(gsu_load(0, 1, 0, 0) == NB_LPMAP_NONE && fpga.bram_map == 0x0f);
  /* the Mk.II, step 2: fpga_gsulp in the mode when the card has it */
  CHECK(gsu_load(1, 1, 1, 0) == NB_LPMAP_GSU && !strcmp(fpga.file, "gsulp") && fpga.bram_map == 0);
  CHECK(gsu_load(1, 0, 1, 0) == NB_LPMAP_NONE && !strcmp(fpga.file, "gsu"));  /* out of the mode: the plain core */
  /* ... and without it the plain fpga_gsu, whose probe says 0: a refusal (WQ_RM_R_CARTFW), no black screen */
  CHECK(gsu_load(1, 1, 0, 0) == NB_LPMAP_NONE && !strcmp(fpga.file, "gsu"));
  /* the Mk.II, step 1: fpga_gsu itself has the map, no variant on the card */
  CHECK(gsu_load(1, 1, 0, 1) == NB_LPMAP_GSU && !strcmp(fpga.file, "gsu"));
  /* NB_CAP2_LPGSU: the Mk.III always; the Mk.II only with fpga_gsulp.bit on the card */
  CHECK(lp_cap2_gsu(0, 0) == NB_CAP2_LPGSU && lp_cap2_gsu(0, 1) == NB_CAP2_LPGSU);
  CHECK(lp_cap2_gsu(1, 0) == 0 && lp_cap2_gsu(1, 1) == NB_CAP2_LPGSU);

  /* the GSU's speed bit: 0 in the mode, over the game's own option; the user's again at the next load
     (gameopt_restore puts every field back: run_gameopt.sh checks it over the real gameopt.c) */
  struct mini_cfg glob = { 1, 1, 1, 1, 0 /* VIDMODE_60 */, 7 }, c = glob;
  LP_MODE_CFG(&c);
  CHECK(c.enable_ingame_hook == 0 && c.enable_autosave == 0 && c.enable_autosave_msu1 == 0 && c.gsu_speed == 0);
  CHECK(c.vidmode_game == LP_VIDMODE_GAME && LP_VIDMODE_GAME == 2);   /* VIDMODE_AUTO: the ROM's region */
  CHECK(c.other == 7);                                   /* nothing else */
  /* (the next load's globals back: run_gameopt.sh, over the real gameopt_restore) */

  /* NB_CAP2_PAL without pair mode: the console's own, only from a menu that reports it */
  CHECK(lp_cap2_pal(0, LP_REGION_NONE, 1, 0x10) == NB_CAP2_PAL);
  CHECK(lp_cap2_pal(0, LP_REGION_NONE, 1, 0) == 0);
  CHECK(lp_cap2_pal(0, LP_REGION_NONE, 0, 0x10) == 0);   /* an older menu: whatever the byte holds */
  CHECK(lp_cap2_pal(0, LP_REGION_NONE, 0, 0x55) == 0);
  CHECK(lp_cap2_pal(0, 1, 1, 0) == 0 && lp_cap2_pal(0, 0, 1, 0x10) == NB_CAP2_PAL);   /* the ROM's region does not count */
  /* ... with pair mode: the ROM's region, whatever the menu read or reports */
  CHECK(lp_cap2_pal(1, 1, 0, 0) == NB_CAP2_PAL && lp_cap2_pal(1, 1, 1, 0) == NB_CAP2_PAL);
  CHECK(lp_cap2_pal(1, 0, 1, 0x10) == 0 && lp_cap2_pal(1, 0, 0, 0x10) == 0);
  /* ... and no ROM known yet: the menu's reading */
  CHECK(lp_cap2_pal(1, LP_REGION_NONE, 1, 0x10) == NB_CAP2_PAL && lp_cap2_pal(1, LP_REGION_NONE, 1, 0) == 0);
}

int main(void) {
  t_map();
  t_room();
  t_block();
  t_key();
  t_crc();
  t_size();
  t_host();
  t_session();
  t_save_rules();
  t_save();
  if(fails) { printf("linkplay: %d FAILED\n", fails); return 1; }
  printf("linkplay: all ok\n");
  return 0;
}
