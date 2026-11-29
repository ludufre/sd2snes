/* Host test of the FDS disk save, the session module fdsdisk.bin (src/modules/fdsdisk/fdsmod.c, REAL, with the
   REAL fds_disco.c), driven the way the firmware drives it: start() from the load, idle() from the game loop,
   ctl(MODULE_CTL_HELD) from prepare_reset.  The api table is a fake: a PSRAM of 1 MB, the card in a host
   directory, a clock the test moves.  A synthetic side (fds_cli.c's shape: no BIOS, no game) is stretched into
   PSRAM as the load leaves it; a "core write" is a different side stretched over it plus the stamp moved.
   Checked: nothing is written while the stamp stays at the load's 0; a moved stamp is written once it stayed
   still FDSMK2_QUIET_MS, not before, as <stem>.srm (header + the side back byte for byte, the .tmp renamed);
   the reset flush writes a newer stamp at once and nothing when there is none; a card that refuses the file is
   retried FDSMK2_TRIES times; a core that stops answering stops the save; and the status block at FDSMK2_DBG
   says each of these to a USB host (magic, sides, stamps, counts, last result and trigger, the save's path). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "module.h"
#include "fdsmk2.h"
#include "fds_disco.h"

extern const module_fns_t fdsmod_fns;

static int fails;
#define CHECK(c, ...) do { if(!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while(0)

/* ---- the fake board ---- */
#define PS_SIZE 0x100000UL
static uint8_t psram[PS_SIZE];
static uint32_t now_ticks;           /* 10 ms each, as the firmware's */
static int core_dead;                /* sram_read_to answers 0 */
static int card_refuses;             /* f_open of a write fails */
static char root[512];               /* the card */
static FILE *open_f;
static FIL fil;
static uint32_t writes_dbg, writes_other;

static uint16_t f_read_to(void *buf, uint32_t addr, uint16_t size) {
  if(core_dead || addr + size > PS_SIZE) return 0;
  memcpy(buf, psram + addr, size);
  return size;
}
static uint16_t f_sram_write(void *buf, uint32_t addr, uint16_t size) {
  if(addr + size > PS_SIZE) { printf("FAIL write past the PSRAM\n"); fails++; return 0; }
  if(addr >= FDSMK2_DBG && addr + size <= FDSMK2_DBG + FDSMK2_DBG_LEN) writes_dbg++;
  else writes_other++;               /* the module writes nothing else of the PSRAM */
  memcpy(psram + addr, buf, size);
  return size;
}
static void host_path(char *o, const char *p) { snprintf(o, 600, "%s%s", root, p); }
static FRESULT f_open_(FIL *fp, const TCHAR *path, BYTE mode) {
  char h[600];
  (void)fp;
  if((mode & FA_WRITE) && card_refuses) return FR_DENIED;
  host_path(h, (const char *)path);
  open_f = fopen(h, (mode & FA_WRITE) ? "wb" : "rb");
  return open_f ? FR_OK : FR_NO_FILE;
}
static FRESULT f_write_(FIL *fp, const void *b, UINT n, UINT *bw) {
  (void)fp;
  *bw = (UINT)fwrite(b, 1, n, open_f);
  return *bw == n ? FR_OK : FR_DISK_ERR;
}
static FRESULT f_close_(FIL *fp) { (void)fp; fclose(open_f); open_f = 0; return FR_OK; }
static FRESULT f_unlink_(const TCHAR *p) { char h[600]; host_path(h, (const char *)p); return remove(h) ? FR_NO_FILE : FR_OK; }
static FRESULT f_rename_(const TCHAR *a, const TCHAR *b) {
  char ha[600], hb[600];
  host_path(ha, (const char *)a); host_path(hb, (const char *)b);
  return rename(ha, hb) ? FR_NO_FILE : FR_OK;
}
/* fileops.c's shape for the fds/ namespace (the real function is run_bucket.sh's): root fds/<BB>/<stem><ext> */
static int path_asset_(char *buf, int len, const char *rootdir, const char *src, const char *ext) {
  const char *leaf = strrchr(src, '/'), *dot;
  int n;
  leaf = leaf ? leaf + 1 : src;
  dot = strrchr(leaf, '.');
  n = snprintf(buf, len, "%sfds/%c%c/%.*s%s", rootdir, leaf[0] & ~0x20, leaf[1] & ~0x20,
               (int)(dot ? dot - leaf : (long)strlen(leaf)), leaf, ext);
  if(n >= len) { buf[0] = 0; return -1; }
  return 0;
}
static FRESULT mkdir_(char *path) {
  char h[600], *s;
  host_path(h, path);
  for(s = h + strlen(root) + 1; (s = strchr(s, '/')); s++) { *s = 0; mkdir(h, 0755); *s = '/'; }
  return FR_OK;
}
static void led_(unsigned int on) { (void)on; }
static uint32_t ticks_(void) { return now_ticks; }

static module_api_t api;

/* ---- the disk ---- */
static uint8_t side[FDS_LADO], back[FDS_LADO + FDS_CAB];
static uint8_t stretched[FDS_ESTICADO];

static void make_side(unsigned seed) {
  uint32_t pos = 0, i;
  memset(side, 0, sizeof(side));
  side[pos++] = 1;
  memcpy(side + pos, "*NINTENDO-HVC*", 14);
  for(i = 15; i < 56; i++) side[i] = (uint8_t)(seed + i);
  pos = 56;
  side[pos++] = 2; side[pos++] = 1;
  side[pos] = 3; side[pos + 1] = 0; side[pos + 2] = 0;
  memcpy(side + pos + 3, "SAVEDATA", 8);
  side[pos + 13] = 0; side[pos + 14] = 1; side[pos + 15] = 0;   /* 256 bytes */
  pos += 16;
  side[pos++] = 4;
  for(i = 0; i < 256; i++) side[pos++] = (uint8_t)(seed * 7 + i);
}
typedef struct { const uint8_t *p; uint32_t n; } src_t;
typedef struct { uint8_t *p; uint32_t n, next; } dst_t;
static int rd(void *c, uint32_t o, uint8_t *p, uint32_t n) {
  src_t *s = c; if(o > s->n || n > s->n - o) return 1; memcpy(p, s->p + o, n); return 0;
}
static int wr(void *c, uint32_t o, const uint8_t *p, uint32_t n) {
  dst_t *d = c; if(o != d->next || n > d->n - o) return 1; memcpy(d->p + o, p, n); d->next = o + n; return 0;
}
static int zr(void *c, uint32_t o, uint32_t n) {
  dst_t *d = c; if(o != d->next || n > d->n - o) return 1; memset(d->p + o, 0, n); d->next = o + n; return 0;
}
/* side 0 into PSRAM as the load (card overlay 7) leaves it */
static void stage_side(unsigned seed) {
  static uint8_t buf[512];
  src_t s = { side, FDS_LADO };
  dst_t d = { stretched, sizeof(stretched), 0 };
  fds_io_t io = { rd, &s, wr, zr, &d, buf, sizeof(buf) };
  make_side(seed);
  memset(stretched, 0, sizeof(stretched));
  if(fds_esticar_lado(&io, 0) < 0) { printf("FAIL the test side does not stretch\n"); exit(1); }
  memcpy(psram + FDSMK2_SIDE0, stretched, d.next);
}
static void stamp(uint16_t v) { psram[FDSMK2_STAMP] = (uint8_t)v; psram[FDSMK2_STAMP + 1] = (uint8_t)(v >> 8); }

/* ---- the status block ---- */
static uint8_t dbg(unsigned o) { return psram[FDSMK2_DBG + o]; }
static uint16_t dbg16(unsigned o) { return (uint16_t)(dbg(o) | dbg(o + 1) << 8); }

static const char *SRM = "/sd2snes/saves/fds/HI/Hikari Shinwa (Japan).srm";
static const char *TMP = "/sd2snes/saves/fds/HI/Hikari Shinwa (Japan).tmp";
static long file_size(const char *p) {
  char h[600]; struct stat st; host_path(h, p); return stat(h, &st) ? -1 : (long)st.st_size;
}
static int srm_is(unsigned seed) {
  char h[600];
  FILE *f;
  size_t n;
  host_path(h, SRM);
  if(!(f = fopen(h, "rb"))) return 0;
  n = fread(back, 1, sizeof(back), f);
  fclose(f);
  make_side(seed);
  return n == sizeof(back) && !memcmp(back, "FDS\x1a\x01", 5) && !memcmp(back + FDS_CAB, side, FDS_LADO);
}

static uint32_t state[1044 / 4];
static void idle_for(unsigned ms) {
  unsigned t;
  for(t = 0; t < ms; t += 10) { now_ticks++; fdsmod_fns.idle(state); }
}

int main(void) {
  char cmd[600];
  snprintf(root, sizeof(root), "build/fdsmod_card");
  snprintf(cmd, sizeof(cmd), "rm -rf %s && mkdir -p %s/_fds", root, root);
  if(system(cmd)) return 1;
  api.sram_read_to = f_read_to; api.sram_write = f_sram_write;
  api.f_open = f_open_; api.f_write = f_write_; api.f_close = f_close_; api.f_unlink = f_unlink_;
  api.f_rename = f_rename_; api.path_asset = path_asset_; api.path_asset_mkdir = mkdir_;
  api.led = led_; api.ticks = ticks_; api.file = &fil;

  /* the load: one side, the stamp zeroed, the status block zeroed (fds_load_prg), then start() */
  psram[FDSMK2_CFG_ADDR + FDSMK2_CFG_SIDES] = 1;
  stage_side(1);
  stamp(0);
  memset(psram + FDSMK2_DBG, 0, FDSMK2_DBG_LEN);
  CHECK(fdsmod_fns.start(state, &api, "/_fds/Hikari Shinwa (Japan).fds") == 1, "start refused");
  CHECK(!memcmp(psram + FDSMK2_DBG, "FDSM\x01\x01", 6), "status block after start");
  CHECK(!strcmp((const char *)psram + FDSMK2_DBG + 20, SRM), "the path in the block: %s", (char *)psram + FDSMK2_DBG + 20);
  CHECK(dbg(6) == 1 && dbg16(12) == 0, "flags %u reads %u at start", dbg(6), dbg16(12));

  /* the game runs, nothing written to the disk: no file, the block counts the reads */
  idle_for(3000);
  CHECK(file_size(SRM) < 0, "a save with the stamp still 0");
  CHECK(dbg16(12) >= 5 && dbg(14) == 0 && dbg(16) == 0, "reads %u saves %u res %u", dbg16(12), dbg(14), dbg(16));

  /* the core writes the disk: side changed, stamp moved.  Not before FDSMK2_QUIET_MS still */
  stage_side(2);
  stamp(0x0101);
  idle_for(1000);
  CHECK(file_size(SRM) < 0, "saved before the stamp stayed still %u ms", FDSMK2_QUIET_MS);
  idle_for(1000);
  CHECK(srm_is(2), "the save is not the side the core wrote");
  CHECK(file_size(TMP) < 0, "the .tmp is left");
  CHECK(dbg(14) == 1 && dbg(16) == 1 && dbg(17) == 1 && dbg16(8) == 0x0101 && dbg16(10) == 0x0101,
        "block after the save: ok %u res %u trig %u seen %04x saved %04x", dbg(14), dbg(16), dbg(17), dbg16(8), dbg16(10));
  idle_for(3000);
  CHECK(dbg(14) == 1, "the same stamp written again (%u)", dbg(14));

  /* the reset flush: nothing new = nothing written; a newer stamp = written at once */
  fdsmod_fns.ctl(state, MODULE_CTL_HELD);
  CHECK(dbg(14) == 1 && dbg(18) == 1, "flush with nothing new: saves %u flushes %u", dbg(14), dbg(18));
  stage_side(3);
  stamp(0x0202);
  fdsmod_fns.ctl(state, MODULE_CTL_HELD);
  CHECK(srm_is(3) && dbg(14) == 2 && dbg(17) == 2 && dbg16(10) == 0x0202,
        "flush of a new stamp: saves %u trig %u saved %04x", dbg(14), dbg(17), dbg16(10));

  /* a card that refuses the file: FDSMK2_TRIES tries, the old save untouched, result 3 */
  card_refuses = 1;
  stage_side(4);
  stamp(0x0303);
  idle_for(10000);
  CHECK(dbg(15) == FDSMK2_TRIES && dbg(16) == 3 && dbg(7) == FDSMK2_TRIES && srm_is(3),
        "refused card: failed %u res %u tries %u", dbg(15), dbg(16), dbg(7));
  card_refuses = 0;

  /* a core that stops answering: the save stops, the block stops counting (no write to a dead core) */
  {
    uint16_t r = dbg16(12);
    uint32_t w = writes_dbg;
    core_dead = 1;
    idle_for(3000);
    CHECK(dbg16(12) == r && writes_dbg == w, "the block moved with the core dead");
    core_dead = 0;
    stamp(0x0404);
    idle_for(3000);
    CHECK(dbg16(12) == r, "the save came back after the core stopped answering");
  }
  CHECK(writes_other == 0, "%u PSRAM writes outside the status block", writes_other);

  /* a load with no side count (no player block): no save, said in the block */
  memset(state, 0x55, sizeof(state));
  psram[FDSMK2_CFG_ADDR + FDSMK2_CFG_SIDES] = 0;
  memset(psram + FDSMK2_DBG, 0, FDSMK2_DBG_LEN);
  CHECK(fdsmod_fns.start(state, &api, "/_fds/Hikari Shinwa (Japan).fds") == 0, "start with no sides");
  CHECK(!memcmp(psram + FDSMK2_DBG, "FDSM\x01\x00", 6) && dbg(20) == 0, "block with no sides");

  printf("%s: fdsmod (disk save module) %d failure(s)\n", fails ? "FAIL" : "PASS", fails);
  return fails != 0;
}
