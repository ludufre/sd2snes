/* Power cut during a battery save (.srm): the REAL save_sram_mode / sram_to_file
   (src/memory.c) and file_close_size (src/fileops.c), over the REAL FatFs on a RAM disk,
   reading a fake PSRAM.  See run_srmsave.sh.

   A 32 KB .srm "A" is on the card.  The save of "B" is run once to count its card writes,
   then again for every cut point N (0 .. that count): the card takes N writes and no more,
   like a cartridge losing power after them, and is then mounted afresh, as on the next
   power-on.  The old way (FA_CREATE_ALWAYS) must lose the file -- 0 bytes -- at several
   cut points; the in-place way must always leave 32768 bytes, every sector either A's or
   B's, and never lose a cluster. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "ff.h"
#include "diskio.h"
#include "srm_shim.h"

/* ---- what ff.c expects from the rest of the firmware ---- */
int sd_offload, ff_sd_offload, sd_offload_tgt, newcard, sd_offload_partial;
uint16_t sd_offload_partial_start, sd_offload_partial_end;
volatile enum diskstates disk_state;
DWORD get_fattime(void) { return ((DWORD)(2026 - 1980) << 25) | ((DWORD)11 << 21) | ((DWORD)9 << 16); }
int dirindex_find(const char *path, uint32_t *clust, uint32_t *size) { (void)path; (void)clust; (void)size; return -1; }

/* ---- the RAM disk, with an undo log so every cut point starts from the same card ---- */
static uint8_t *disk;
static size_t disk_size;
static long wr_fail = -1;          /* >= 0: writes the card still takes before the power is gone */
static unsigned long wr_calls;
typedef struct { DWORD sect; uint8_t old[512]; } undo_t;
static undo_t *undo;
static size_t undo_n, undo_cap;

DSTATUS disk_initialize(BYTE d) { (void)d; return 0; }
DSTATUS disk_status(BYTE d) { (void)d; return 0; }
DRESULT disk_read(BYTE d, BYTE *b, DWORD s, UINT c) {
  (void)d;
  if(((size_t)s + c) * 512 > disk_size) return RES_PARERR;
  memcpy(b, disk + (size_t)s * 512, (size_t)c * 512);
  return RES_OK;
}
DRESULT disk_write(BYTE d, const BYTE *b, DWORD s, UINT c) {
  (void)d;
  if(wr_fail == 0) return RES_ERROR;
  if(wr_fail > 0) wr_fail--;
  wr_calls++;
  if(((size_t)s + c) * 512 > disk_size) return RES_PARERR;
  for(UINT i = 0; i < c; i++) {
    if(undo_n == undo_cap) { undo_cap = undo_cap ? undo_cap * 2 : 256; undo = realloc(undo, undo_cap * sizeof(*undo)); }
    undo[undo_n].sect = s + i;
    memcpy(undo[undo_n].old, disk + (size_t)(s + i) * 512, 512);
    undo_n++;
  }
  memcpy(disk + (size_t)s * 512, b, (size_t)c * 512);
  return RES_OK;
}
DRESULT disk_ioctl(BYTE d, BYTE cmd, void *buf) {
  (void)d;
  if(cmd == GET_SECTOR_SIZE) *(WORD *)buf = 512;
  else if(cmd == GET_SECTOR_COUNT) *(DWORD *)buf = (DWORD)(disk_size / 512);
  else if(cmd == GET_BLOCK_SIZE) *(DWORD *)buf = 1;
  return RES_OK;
}
static void undo_all(void) {
  while(undo_n) { undo_n--; memcpy(disk + (size_t)undo[undo_n].sect * 512, undo[undo_n].old, 512); }
}

/* ---- the fake PSRAM and the firmware's file wrappers (src/fileops.c) ---- */
uint8_t *psram;
uint32_t psram_ptr;
void set_mcu_addr(uint32_t addr) { psram_ptr = addr; }
struct host_romprops romprops;
void xc_service(void) {}
BYTE file_buf[512];
FIL file_handle;
FRESULT file_res;
void file_open(const uint8_t *filename, BYTE flags) { file_res = f_open(&file_handle, (const TCHAR *)filename, flags); }
void file_close(void) { file_res = f_close(&file_handle); }
UINT file_write(size_t len) {
  UINT bw;
  file_res = f_write(&file_handle, file_buf, (UINT)len, &bw);
  return bw;
}

/* ---- checks ---- */
static int fails;
#define CHECK(c, ...) do { if(!(c)) { fails++; printf("  FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

#define SRM_SIZE   32768u
#define SAVE_ADDR  0xE00000u      /* SRAM_SAVE_ADDR's neighbourhood; any PSRAM address will do */
#define DIR        "/sd2snes/saves/SU"
#define SRM        DIR "/Super Mario World (USA).srm"
static uint8_t pat_a(uint32_t i) { return (uint8_t)(i * 7 + 0x11 + (i >> 9)); }
static uint8_t pat_b(uint32_t i) { return (uint8_t)((i * 13 + 0x5B) ^ (i >> 9) ^ 0xA5); }

static FATFS fs;
static void remount(void) {
  f_mount(NULL, "/", 0);
  memset(&fs, 0, sizeof(fs));
  memset(&file_handle, 0, sizeof(file_handle));
  if(f_mount(&fs, "/", 1) != FR_OK) { fprintf(stderr, "mount failed\n"); exit(1); }
}
static DWORD nfree(void) {
  DWORD n;
  FATFS *f;
  fs.free_clust = 0xFFFFFFFF;     /* count the FAT, do not trust FSINFO */
  if(f_getfree("/", &n, &f) != FR_OK) { fprintf(stderr, "getfree failed\n"); exit(1); }
  return n;
}
static void put_a(uint32_t size) {
  FIL f;
  UINT bw;
  uint8_t b[512];
  f_mkdir("/sd2snes"); f_mkdir("/sd2snes/saves"); f_mkdir(DIR);
  if(f_open(&f, SRM, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) { fprintf(stderr, "setup: create\n"); exit(1); }
  for(uint32_t o = 0; o < size; o += 512) {
    for(int i = 0; i < 512; i++) b[i] = pat_a(o + i);
    if(f_write(&f, b, 512, &bw) != FR_OK || bw != 512) { fprintf(stderr, "setup: write\n"); exit(1); }
  }
  f_close(&f);
}

/* what the card holds: -1 = no file; else the size, with *ab_only = every sector A or B,
   *nb = sectors of B */
static long inspect(int *ab_only, int *nb) {
  FILINFO fi = { 0 };
  FIL f;
  UINT br;
  uint8_t b[512];
  *ab_only = 1; *nb = 0;
  if(f_stat(SRM, &fi) != FR_OK) return -1;
  if(f_open(&f, SRM, FA_READ) != FR_OK) return -1;
  for(uint32_t o = 0; o < fi.fsize; o += 512) {
    if(f_read(&f, b, 512, &br) != FR_OK || br != (fi.fsize - o < 512 ? fi.fsize - o : 512)) { *ab_only = 0; break; }
    int isa = 1, isb = 1;
    for(UINT i = 0; i < br; i++) { if(b[i] != pat_a(o + i)) isa = 0; if(b[i] != pat_b(o + i)) isb = 0; }
    if(isb) (*nb)++;
    else if(!isa) *ab_only = 0;
  }
  f_close(&f);
  return (long)fi.fsize;
}

/* one save of B; returns save_sram_mode's result */
static int save_b(uint8_t mode) {
  return save_sram_mode((uint8_t *)SRM, SRM_SIZE, SAVE_ADDR, mode);
}

/* the sweep over every cut point, the card starting with a SRM_SIZE "A" */
static void sweep(const char *geom, uint8_t mode) {
  const char *name = mode == SAVE_NEW ? "FA_CREATE_ALWAYS" : "in place";
  undo_n = 0; remount();
  DWORD free0 = nfree();
  wr_calls = 0; wr_fail = -1;
  CHECK(save_b(mode), "%s %s: the save without a cut failed (%d)", geom, name, file_res);
  unsigned long total = wr_calls;
  remount();
  { int ab, nb; long sz = inspect(&ab, &nb);
    CHECK(sz == SRM_SIZE && ab && nb == (int)(SRM_SIZE / 512), "%s %s: uncut save is not B (size %ld, %d B sectors)", geom, name, sz, nb); }
  undo_all();

  unsigned zero = 0, lost = 0, bad = 0, mixed = 0;
  for(unsigned long n = 0; n <= total; n++) {
    remount();
    wr_fail = (long)n;
    save_b(mode);
    wr_fail = -1;
    remount();                    /* the next power-on */
    int ab, nb;
    long sz = inspect(&ab, &nb);
    DWORD fr = nfree();
    if(sz <= 0) zero++;
    if(fr != free0) lost++;
    if(sz != SRM_SIZE || !ab) bad++;
    else if(nb && nb != (int)(SRM_SIZE / 512)) mixed++;
    if(mode == SAVE_INPLACE) {
      CHECK(sz == SRM_SIZE, "%s %s: cut after %lu of %lu writes left %ld bytes", geom, name, n, total, sz);
      CHECK(sz != SRM_SIZE || ab, "%s %s: cut after %lu writes left a sector that is neither A nor B", geom, name, n);
      CHECK(fr == free0, "%s %s: cut after %lu writes lost %ld clusters", geom, name, n, (long)free0 - (long)fr);
    }
    undo_all();
  }
  printf("  %-6s %-17s %3lu writes: %u of %lu cut points leave 0 bytes or no file, %u lose clusters, %u not a whole save, %u mix A and B\n",
         geom, name, total, zero, total + 1, lost, bad, mixed);
  if(mode == SAVE_NEW)
    CHECK(zero >= 2, "%s: the old FA_CREATE_ALWAYS save was expected to lose the file at several cut points (%u)", geom, zero);
}

/* in place over a file that is not SRM_SIZE: missing, empty (what the old bug left), longer */
static void sizes(const char *geom) {
  int ab, nb;
  long sz;
  DWORD f0;

  undo_n = 0; remount();
  f_unlink(SRM);
  CHECK(save_b(SAVE_INPLACE), "%s: in place, missing file: save failed", geom);
  remount(); sz = inspect(&ab, &nb);
  CHECK(sz == SRM_SIZE && nb == (int)(SRM_SIZE / 512), "%s: in place, missing file: %ld bytes, %d B sectors", geom, sz, nb);
  undo_all();

  remount();
  { FIL f; f_open(&f, SRM, FA_CREATE_ALWAYS | FA_WRITE); f_close(&f); }
  f0 = nfree();
  CHECK(save_b(SAVE_INPLACE), "%s: in place, 0-byte file: save failed", geom);
  remount(); sz = inspect(&ab, &nb);
  CHECK(sz == SRM_SIZE && nb == (int)(SRM_SIZE / 512), "%s: in place, 0-byte file: %ld bytes, %d B sectors", geom, sz, nb);
  CHECK(nfree() < f0, "%s: in place, 0-byte file: no clusters taken", geom);
  undo_all();

  remount();
  f_unlink(SRM);
  put_a(2 * SRM_SIZE);
  f0 = nfree();
  CHECK(save_b(SAVE_INPLACE), "%s: in place, 64 KB file: save failed", geom);
  remount(); sz = inspect(&ab, &nb);
  CHECK(sz == SRM_SIZE && nb == (int)(SRM_SIZE / 512), "%s: in place, 64 KB file: %ld bytes, %d B sectors (want it cut to 32 KB)", geom, sz, nb);
  CHECK(nfree() > f0, "%s: in place, 64 KB file: the tail's clusters were not freed", geom);
  undo_all();

  /* same size: the start cluster stays (written in its own clusters) */
  remount();
  { FILINFO a = { 0 }, b = { 0 };
    f_stat(SRM, &a);
    CHECK(save_b(SAVE_INPLACE), "%s: in place, same size: save failed", geom);
    remount();
    f_stat(SRM, &b);
    CHECK(a.fclust == b.fclust, "%s: in place moved the file (cluster %lu -> %lu)", geom, (unsigned long)a.fclust, (unsigned long)b.fclust); }
  undo_all();
}

static void geometry(const char *geom, size_t mb, UINT au) {
  disk_size = mb << 20;
  disk = calloc(1, disk_size);
  memset(&fs, 0, sizeof(fs));
  f_mount(&fs, "/", 0);
  if(f_mkfs("/", 1, au) != FR_OK) { fprintf(stderr, "mkfs %s failed\n", geom); exit(1); }
  remount();
  put_a(SRM_SIZE);
  remount();
  undo_n = 0;
  printf("== %s (%s)\n", geom, fs.fs_type == FS_FAT32 ? "FAT32" : fs.fs_type == FS_FAT16 ? "FAT16" : "FAT12");
  sweep(geom, SAVE_NEW);
  sweep(geom, SAVE_INPLACE);
  sizes(geom);
  f_mount(NULL, "/", 0);
  free(disk);
}

int main(void) {
  psram = calloc(1, 0x1000000);
  for(uint32_t i = 0; i < SRM_SIZE; i++) psram[SAVE_ADDR + i] = pat_b(i);
  for(uint32_t o = 0; o < SRM_SIZE; o += 512) {         /* every sector tells A from B */
    int same = 1;
    for(int i = 0; i < 512; i++) if(pat_a(o + i) != pat_b(o + i)) same = 0;
    if(same) { fprintf(stderr, "patterns A and B agree on sector %u\n", o / 512); return 2; }
  }
  geometry("1K", 80, 1024);      /* FAT32, 32 clusters of chain per save */
  geometry("32K", 128, 32768);   /* FAT16, the save is one cluster (32 KB, as on most cards) */
  geometry("4K", 300, 4096);     /* FAT32, 8 clusters */
  free(undo);
  free(psram);
  if(fails) { printf("srmsave: %d FAILED\n", fails); return 1; }
  printf("srmsave: all checks passed\n");
  return 0;
}
