/* The saves screen's cloud lookup (src/cloudidx.c) over a fake PSRAM.  Only the two regions
 * the code may read exist (CLOUDIDX and NETBLK's host area); a read anywhere else, or past the
 * entries the header claims, fails the run.  Every read is counted, so a lookup that walks an
 * index it should only search shows up as a number, not as a slow test. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "memory.h"
#include "netblk.h"
#include "cloudidx.h"

static uint8_t ci[CLOUDIDX_SIZE];
static uint8_t nb[NETBLK_SIZE];
static unsigned reads, fails;
static int nmax = CI_MAX;          /* entries a read may reach (the header's n) */

static uint8_t *at(uint32_t addr, uint16_t size) {
  reads++;
  if(addr >= SRAM_CLOUDIDX_ADDR && addr + size <= SRAM_CLOUDIDX_ADDR + CLOUDIDX_SIZE) {
    uint32_t off = addr - SRAM_CLOUDIDX_ADDR;
    if(off >= CI_HDR_SIZE && off + size > CI_HDR_SIZE + (uint32_t)nmax * CI_ENTRY_SIZE) {
      printf("  FAIL read past the index: +%lu\n", (unsigned long)off);
      exit(1);
    }
    return ci + off;
  }
  if(addr >= SRAM_NETBLK_ADDR + NB_HOST && addr + size <= SRAM_NETBLK_ADDR + NETBLK_SIZE)
    return nb + (addr - SRAM_NETBLK_ADDR);
  printf("  FAIL read outside CLOUDIDX and the host area: $%06lx\n", (unsigned long)addr);
  exit(1);
}
uint8_t sram_readbyte(uint32_t a) { return *at(a, 1); }
uint16_t sram_readshort(uint32_t a) { uint8_t *p = at(a, 2); return p[0] | p[1] << 8; }
uint32_t sram_readlong(uint32_t a) {
  uint8_t *p = at(a, 4);
  return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}
uint16_t sram_readblock(void *buf, uint32_t a, uint16_t n) { memcpy(buf, at(a, n), n); return n; }

static void check(int cond, const char *what) {
  if(!cond) { printf("  FAIL %s\n", what); fails++; }
}

static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static void put16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }

static void host(uint8_t magic_ok, uint8_t flags) {
  memset(nb, 0, sizeof(nb));
  nb[NB_HOST + NB_HS_MAGIC] = magic_ok ? 'H' : 'X';
  nb[NB_HOST + NB_HS_MAGIC + 1] = 'S';
  nb[NB_HOST + NB_HS_FLAGS] = flags;
}
static void header(uint16_t n, uint8_t flags) {
  memset(ci, 0, CI_HDR_SIZE);
  ci[0] = 'C'; ci[1] = 'I'; ci[CI_H_VERSION] = CI_VERSION; ci[CI_H_FLAGS] = flags;
  put16(ci + CI_H_N, n); put16(ci + CI_H_ESIZE, CI_ENTRY_SIZE); put32(ci + CI_H_GEN, 7);
  nmax = n;
}
static void entry(int i, uint32_t h, uint32_t size, uint16_t fdate, uint16_t ftime) {
  uint8_t *e = ci + CI_HDR_SIZE + i * CI_ENTRY_SIZE;
  put32(e + CI_E_H, h); put32(e + CI_E_SIZE, size); put16(e + CI_E_FDATE, fdate); put16(e + CI_E_FTIME, ftime);
}
static int cmp32(const void *a, const void *b) {
  uint32_t x, y;
  memcpy(&x, a, 4); memcpy(&y, b, 4);
  return x < y ? -1 : x > y;
}
static uint8_t cell(const char *path, uint8_t exists, uint32_t size, uint16_t d, uint16_t t) {
  uint8_t partial = 0, stamp[8];
  int n = cloudidx_open(&partial);
  if(n < 0) return 0xff;
  put32(stamp, size); put16(stamp + 4, d); put16(stamp + 6, t);
  return cloudidx_cell(n, partial, path, exists, stamp);
}

#define SMW  "/sd2snes/saves/SU/Super Mario World (USA).srm"
#define D    0x5b63
#define T    0x7a2e

int main(void) {
  /* the contract's vectors (netblk.h) */
  check(cloudidx_hash(SMW) == 0x27ba9b32, "hash of the .srm vector");
  check(cloudidx_hash("/SD2SNES/SAVES/SU/SUPER MARIO WORLD (USA).SRM") == 0x27ba9b32, "hash folds a..z");
  check(cloudidx_hash("/sd2snes/states/SU/Super Mario World (USA)02.state") == 0x4ec1ec1f, "hash of the .state vector");
  check(cloudidx_hash("/sd2snes/saves/sgb/TE/Tetris.03.srm") == 0xb9e91d49, "hash of the slot 3 vector");
  check(cloudidx_hash("/sd2snes/saves/PO/Pok\xe9mon.srm") == 0x08404023, "hash of the CP1252 vector");
  check(cloudidx_hash("/sd2snes/saves/PO/Pok\xc9mon.srm") != 0x08404023, "hash does not fold CP1252");

  /* validity: a paired host and a well-formed header, nothing less */
  uint8_t p;
  host(1, NB_HS_F_PAIRED); header(0, 0);
  check(cloudidx_open(&p) == 0, "empty index from a paired host is valid");
  host(0, NB_HS_F_PAIRED);
  check(cloudidx_open(&p) < 0, "no host area: no index");
  host(1, NB_HS_F_WIFI);
  check(cloudidx_open(&p) < 0, "host not paired: no index");
  host(1, NB_HS_F_PAIRED);
  ci[1] = 'X';
  check(cloudidx_open(&p) < 0, "bad magic");
  header(0, 0); ci[CI_H_VERSION] = 2;
  check(cloudidx_open(&p) < 0, "another version");
  header(0, 0); put16(ci + CI_H_ESIZE, 16);
  check(cloudidx_open(&p) < 0, "another entry size");
  header(CI_MAX + 1, 0);
  check(cloudidx_open(&p) < 0, "n above the maximum");
  header(0xffff, 0);
  check(cloudidx_open(&p) < 0, "n of 65535");
  header(CI_MAX, CI_F_PARTIAL);
  check(cloudidx_open(&p) == CI_MAX && p == CI_F_PARTIAL, "n at the maximum, partial");

  /* empty index */
  header(0, 0);
  check(cell(SMW, 1, 8192, D, T) == SAVES_CLOUD_NO, "empty: a save is not in the cloud");
  check(cell(SMW, 0, 0, 0, 0) == SAVES_CLOUD_NONE, "empty: no save, nothing to say");

  /* one entry */
  header(1, 0); entry(0, 0x27ba9b32, 8192, D, T);
  check(cell(SMW, 1, 8192, D, T) == SAVES_CLOUD_OK, "1 entry: same size and date");
  check(cell("/SD2SNES/saves/su/super mario world (usa).SRM", 1, 8192, D, T) == SAVES_CLOUD_OK, "1 entry: case folded");
  check(cell(SMW, 1, 8192, D, T + 1) == SAVES_CLOUD_PEND, "1 entry: other time");
  check(cell(SMW, 1, 8192, D + 1, T) == SAVES_CLOUD_PEND, "1 entry: other date");
  check(cell(SMW, 1, 2048, D, T) == SAVES_CLOUD_PEND, "1 entry: other size");
  check(cell(SMW, 0, 0, 0, 0) == SAVES_CLOUD_ONLY, "1 entry: only in the cloud");
  check(cell("/sd2snes/saves/SU/Super Mario World (USA).02.srm", 1, 8192, D, T) == SAVES_CLOUD_NO, "1 entry: another slot");
  check(cell("/sd2snes/saves/SU/Super Mario World (USA).02.srm", 0, 0, 0, 0) == SAVES_CLOUD_NONE, "1 entry: another slot, empty");

  /* a hash shared by two files: size and date decide, whichever comes first */
  header(3, 0);
  entry(0, 0x27ba9b32, 32768, D, T);
  entry(1, 0x27ba9b32, 8192, D, T);
  entry(2, 0x27ba9b33, 8192, D, T);
  check(cell(SMW, 1, 8192, D, T) == SAVES_CLOUD_OK, "collision: the second one matches");
  check(cell(SMW, 1, 32768, D, T) == SAVES_CLOUD_OK, "collision: the first one matches");
  check(cell(SMW, 1, 4096, D, T) == SAVES_CLOUD_PEND, "collision: neither matches");

  /* partial: absent proves nothing; present still counts */
  header(1, CI_F_PARTIAL); entry(0, 0x27ba9b32, 8192, D, T);
  check(cell(SMW, 1, 8192, D, T) == SAVES_CLOUD_OK, "partial: listed");
  check(cell("/sd2snes/saves/ZE/Zelda.srm", 1, 8192, D, T) == SAVES_CLOUD_NONE, "partial: not listed says nothing");

  /* the host is paired but has no list of the cloud (CI_F_UNAVAIL, with CI_F_PARTIAL and n = 0):
     every cell is "unknown", with or without a file, and no entry is read */
  header(0, CI_F_PARTIAL | CI_F_UNAVAIL);
  check(cloudidx_open(&p) == 0 && (p & CI_F_UNAVAIL), "unavailable: a valid index of 0 entries");
  reads = 0;
  check(cell(SMW, 1, 8192, D, T) == SAVES_CLOUD_UNKNOWN, "unavailable: a save is unknown");
  check(cell(SMW, 0, 0, 0, 0) == SAVES_CLOUD_UNKNOWN, "unavailable: an empty slot is unknown");
  check(reads <= 2 * (2 + 2), "unavailable: only the headers are read");
  /* what a firmware that predates the flag makes of that header (it keeps only CI_F_PARTIAL):
     nothing to say, never "not in the cloud" */
  header(0, CI_F_PARTIAL);
  check(cell(SMW, 1, 8192, D, T) == SAVES_CLOUD_NONE, "older firmware: partial and empty says nothing");

  /* a full sorted index: the binary search finds the first, the last and one in the middle */
  srand(1234);
  static uint32_t hs[CI_MAX];
  for(int i = 0; i < CI_MAX; i++) hs[i] = ((uint32_t)rand() << 16) ^ (uint32_t)rand();
  hs[0] = 0x27ba9b32;
  hs[1] = 0x4ec1ec1f;
  hs[2] = 0xb9e91d49;
  qsort(hs, CI_MAX, 4, cmp32);
  header(CI_MAX, 0);
  for(int i = 0; i < CI_MAX; i++) entry(i, hs[i], 1000 + i, D, T);
  const char *paths[] = { SMW, "/sd2snes/states/SU/Super Mario World (USA)02.state",
                          "/sd2snes/saves/sgb/TE/Tetris.03.srm" };
  for(int k = 0; k < 3; k++) {
    uint32_t h = cloudidx_hash(paths[k]);
    int i = 0;
    while(hs[i] != h) i++;
    reads = 0;
    check(cell(paths[k], 1, 1000 + i, D, T) == SAVES_CLOUD_OK, "full index: found");
    check(reads <= 2 + 2 + 16 + 8, "full index: a bounded number of reads");
  }
  header(CI_MAX, 0);
  for(int i = 0; i < CI_MAX; i++) entry(i, i == 0 ? 0 : 0xffffffffu, 1, D, T);
  entry(0, 0x00000001, 1, D, T);
  check(cell(SMW, 1, 1, D, T) == SAVES_CLOUD_NO, "full index: absent");

  /* hostile: every entry the same hash (the scan stops), and an unsorted index (terminates) */
  header(CI_MAX, 0);
  for(int i = 0; i < CI_MAX; i++) entry(i, 0x27ba9b32, 1, D, T);
  reads = 0;
  check(cell(SMW, 1, 8192, D, T) == SAVES_CLOUD_PEND, "all one hash: an upload to come");
  check(reads <= 2 + 2 + 16 + 8, "all one hash: the scan is bounded");
  header(CI_MAX, 0);
  for(int i = 0; i < CI_MAX; i++) entry(i, ((uint32_t)rand() << 16) ^ (uint32_t)rand(), 1, D, T);
  reads = 0;
  uint8_t c = cell(SMW, 1, 8192, D, T);
  check(c == SAVES_CLOUD_NO || c == SAVES_CLOUD_PEND || c == SAVES_CLOUD_OK, "unsorted: an answer");
  check(reads <= 2 + 2 + 16 + 8, "unsorted: bounded");

  printf("cloudidx: %s\n", fails ? "FAIL" : "OK");
  return fails ? 1 : 0;
}
