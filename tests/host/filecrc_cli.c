/* Conformance test for the USB server's file CRC (src/filecrc.c, opcode CRC of usbinterface.c): the REAL
   filecrc.c over the REAL FatFs (src/ff.c + src/ccsbcs.c) on a RAM disk formatted by f_mkfs, with the REAL
   crc32.c.  A host loop drives it the way a USB host does (send the paths, resume a file where the answer
   stopped) and checks every size and CRC-32 against a bitwise reference: files of every size around the
   sector and the cluster, a long name, a folder, a missing file, a list longer than one command, a name
   the block cuts, resume offsets past the end, a clock that runs out after every read.  The command and
   the response are exactly 512 bytes on the heap, so a read or a write past either is ASan's.
   See run_filecrc.sh. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "ff.h"
#include "diskio.h"
#include "filecrc.h"
#include "timer.h"

/* ---- what ff.c expects from the rest of the firmware ---- */
int sd_offload, ff_sd_offload, sd_offload_tgt, newcard, sd_offload_partial;
uint16_t sd_offload_partial_start, sd_offload_partial_end;
volatile enum diskstates disk_state;
DWORD get_fattime(void) { return ((DWORD)(2026 - 1980) << 25) | ((DWORD)11 << 21) | ((DWORD)16 << 16); }
int dirindex_find(const char *path, uint32_t *clust, uint32_t *size) { (void)path; (void)clust; (void)size; return -1; }

tick_t host_ticks;
unsigned host_tick_step;

/* ---- the RAM disk ---- */
#define DISK_SECTORS 32768u   /* 16 MB */
static uint8_t *disk;
static uint32_t disk_reads;   /* sectors read */
DSTATUS disk_initialize(BYTE d) { (void)d; return 0; }
DSTATUS disk_status(BYTE d) { (void)d; return 0; }
DRESULT disk_read(BYTE d, BYTE *b, DWORD s, UINT c) {
  (void)d;
  if((size_t)s + c > DISK_SECTORS) return RES_PARERR;
  memcpy(b, disk + (size_t)s * 512, (size_t)c * 512);
  disk_reads += c;
  return RES_OK;
}
DRESULT disk_write(BYTE d, const BYTE *b, DWORD s, UINT c) {
  (void)d;
  if((size_t)s + c > DISK_SECTORS) return RES_PARERR;
  memcpy(disk + (size_t)s * 512, b, (size_t)c * 512);
  return RES_OK;
}
DRESULT disk_ioctl(BYTE d, BYTE cmd, void *buf) {
  (void)d;
  if(cmd == GET_SECTOR_SIZE) *(WORD *)buf = 512;
  else if(cmd == GET_SECTOR_COUNT) *(DWORD *)buf = DISK_SECTORS;
  else if(cmd == GET_BLOCK_SIZE) *(DWORD *)buf = 1;
  return RES_OK;
}

static int fails;
#define CHECK(c, ...) do { if(!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

static uint32_t ref_crc(const uint8_t *p, size_t n) {
  uint32_t c = 0xffffffffu;
  for(size_t i = 0; i < n; i++) {
    c ^= p[i];
    for(int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
  }
  return ~c;
}
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void put_be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

typedef struct { const char *path; uint32_t size; uint8_t *data; } tfile_t;

static void make_file(tfile_t *f, unsigned seed) {
  FIL fh;
  UINT bw;
  f->data = malloc(f->size ? f->size : 1);
  for(uint32_t i = 0; i < f->size; i++) f->data[i] = (uint8_t)((i * 131u + seed * 7u + (i >> 9)) ^ (i >> 3));
  if(f_open(&fh, f->path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) { printf("cannot make %s\n", f->path); exit(1); }
  if(f->size && (f_write(&fh, f->data, f->size, &bw) != FR_OK || bw != f->size)) { printf("cannot write %s\n", f->path); exit(1); }
  f_close(&fh);
}

static FIL srv_fil;
static uint8_t srv_buf[512];
static int cmds;

/* one command: cmd/resp exactly 512 bytes on the heap */
static void serve(const uint8_t *cmd512, uint8_t *resp512) {
  uint8_t *cmd = malloc(512), *resp = malloc(512);
  memcpy(cmd, cmd512, 512);
  memset(resp, 0, 512);
  filecrc_serve(cmd, resp, &srv_fil, srv_buf, sizeof(srv_buf));
  memcpy(resp512, resp, 512);
  free(cmd);
  free(resp);
  cmds++;
}

typedef struct { uint8_t st; uint32_t size, crc; } res_t;

/* the host's loop: paths[0..n) packed as they fit, a file resumed where an answer stopped. Returns 0. */
static int run(const char *const *paths, int n, res_t *out) {
  uint8_t cmd[512], resp[512];
  uint32_t off = 0, reg = 0;
  int guard = 0;
  for(int i = 0; i < n;) {
    memset(cmd, 0, 512);
    memcpy(cmd, "USBA", 4);
    cmd[4] = 0x10;
    put_be32(cmd + 8, off);
    put_be32(cmd + 12, reg);
    size_t pos = 256;
    int k = 0;
    for(; i + k < n && k < FILECRC_MAX; k++) {
      size_t l = strlen(paths[i + k]);
      if(pos + l + 1 > 512) break;
      memcpy(cmd + pos, paths[i + k], l + 1);
      pos += l + 1;
    }
    serve(cmd, resp);
    int done = resp[6], more = resp[7];
    CHECK(done <= k && !(more && done == k) && more <= 1, "an answer past the command: done %d of %d, more %d", done, k, more);
    uint32_t noff = be32(resp + 8);
    CHECK(done || (more && noff > off), "no progress at path %d (offset %u)", i, off);
    if(!(done || (more && noff > off)) || ++guard > 200000) return -1;
    for(int j = 0; j < done; j++) {
      const uint8_t *e = resp + 16 + 12 * j;
      out[i + j] = (res_t){ e[0], be32(e + 4), be32(e + 8) };
      CHECK(!e[1] && !e[2] && !e[3], "reserved bytes");
    }
    for(int j = done; j < FILECRC_MAX && !more; j++) CHECK(resp[16 + 12 * j] == 0, "an entry past the answer");
    CHECK(be32(resp + 252) == 0 && !resp[5], "no size, no error");
    i += done;
    off = more ? noff : 0;
    reg = more ? be32(resp + 12) : 0;
  }
  return 0;
}

int main(void) {
  FATFS fs;
  disk = calloc(DISK_SECTORS, 512);
  if(f_mount(&fs, "", 0) != FR_OK || f_mkfs("", 1, 1024) != FR_OK || f_mount(&fs, "", 1) != FR_OK) {
    printf("no file system on the RAM disk\n");
    return 1;
  }
  f_mkdir("/sd2snes");
  f_mkdir("/sd2snes/lang");
  f_mkdir("/sd2snes/a folder");
  static tfile_t F[] = {
    {"/sd2snes/empty.bin", 0, 0}, {"/sd2snes/one.bin", 1, 0}, {"/sd2snes/s511.bin", 511, 0},
    {"/sd2snes/s512.bin", 512, 0}, {"/sd2snes/s513.bin", 513, 0}, {"/sd2snes/c1024.bin", 1024, 0},
    {"/sd2snes/c1025.bin", 1025, 0}, {"/sd2snes/fpga_base.bi3", 368011, 0},
    {"/sd2snes/lang/ja.bin", 7000, 0}, {"/sd2snes/m3nu.bin", 262144, 0},
    {"/sd2snes/a file with a rather long name to take the room of the block.bin", 4097, 0},
    {"/sd2snes/big.bin", 3u << 20, 0},
  };
  const int NF = sizeof(F) / sizeof(F[0]);
  for(int i = 0; i < NF; i++) make_file(&F[i], (unsigned)i);

  const char *paths[64];
  res_t r[64];
  int n = 0;
  for(int i = 0; i < NF; i++) paths[n++] = F[i].path;
  paths[n++] = "/sd2snes/missing.bin";
  paths[n++] = "/sd2snes/a folder";
  paths[n++] = "/sd2snes/no/such/dir/x.bin";
  paths[n++] = "/sd2snes/bad<name>.bin";
  paths[n++] = "sd2snes/one.bin";              /* relative: refused, though the file is there */
  for(int i = 0; i < NF; i++) paths[n++] = F[i].path;   /* again: a list over several commands */

  unsigned steps[] = {0, 1, 3, 1000};   /* never out of time; out after ~10, ~3 reads; after every read */
  for(unsigned si = 0; si < sizeof(steps) / sizeof(steps[0]); si++) {
    host_tick_step = steps[si];
    cmds = 0;
    disk_reads = 0;
    memset(r, 0xee, sizeof(r));
    CHECK(run(paths, n, r) == 0, "step %u: the run ended", steps[si]);
    for(int i = 0; i < n; i++) {
      int fi = i < NF ? i : i >= NF + 5 ? i - NF - 5 : -1;
      if(fi >= 0) {
        CHECK(r[i].st == FILECRC_OK && r[i].size == F[fi].size && r[i].crc == ref_crc(F[fi].data, F[fi].size),
              "step %u: %s: st %u size %u crc %08x, want %u %08x", steps[si], paths[i], r[i].st, r[i].size, r[i].crc,
              F[fi].size, ref_crc(F[fi].data, F[fi].size));
      } else {
        CHECK(r[i].st == FILECRC_NOFILE && r[i].size == 0 && r[i].crc == 0, "step %u: %s: st %u", steps[si], paths[i], r[i].st);
      }
    }
    printf("step %u: %d commands, %u sectors read\n", steps[si], cmds, disk_reads);
    if(steps[si] == 1000) CHECK(cmds > (3 << 20) / 512, "one read a command: %d", cmds);
    if(steps[si] == 0) CHECK(cmds <= 4, "never out of time: the list packed in a few commands: %d", cmds);
  }

  /* a resume past the file's end (the file shrank between two commands): READERR, and the list goes on */
  {
    uint8_t cmd[512] = "USBA", resp[512];
    cmd[4] = 0x10;
    put_be32(cmd + 8, 600);
    put_be32(cmd + 12, 0x12345678);
    strcpy((char *)cmd + 256, "/sd2snes/s513.bin");
    strcpy((char *)cmd + 256 + 18, "/sd2snes/one.bin");
    host_tick_step = 0;
    serve(cmd, resp);
    CHECK(resp[6] == 2 && resp[16] == FILECRC_READERR && resp[28] == FILECRC_OK && be32(resp + 32) == 1,
          "past the end: done %u, st %u / %u", resp[6], resp[16], resp[28]);
    /* exactly at the end: the register as it came, finalized */
    put_be32(cmd + 8, 513);
    serve(cmd, resp);
    CHECK(resp[6] == 2 && resp[16] == FILECRC_OK && be32(resp + 24) == (0x12345678u ^ 0xffffffffu),
          "at the end: st %u crc %08x", resp[16], be32(resp + 24));
  }

  /* a name the block cuts (no NUL before [511]), an empty list, the 16-path cap */
  {
    uint8_t cmd[512] = "USBA", resp[512];
    cmd[4] = 0x10;
    host_tick_step = 0;
    strcpy((char *)cmd + 256, "/sd2snes/one.bin");
    memset(cmd + 256 + 17, 'x', 512 - 256 - 17);   /* the next name runs to the end of the block */
    serve(cmd, resp);
    CHECK(resp[6] == 1 && resp[7] == 0 && resp[16] == FILECRC_OK, "a cut name ends the list: done %u", resp[6]);
    memset(cmd + 256, 0, 256);
    serve(cmd, resp);
    CHECK(resp[6] == 0 && resp[7] == 0, "an empty list");
    size_t pos = 256;
    for(int i = 0; i < 20; i++) { strcpy((char *)cmd + pos, "/e"); pos += 3; }   /* 20 short (missing) names */
    serve(cmd, resp);
    CHECK(resp[6] == FILECRC_MAX && resp[7] == 0, "at most %d: %u", FILECRC_MAX, resp[6]);
    host_tick_step = 1000;   /* the time out at once: opens that read nothing still stop the command */
    serve(cmd, resp);
    CHECK(resp[6] == 1 && resp[7] == 0, "out of time between opens: %u", resp[6]);
    host_tick_step = 0;
    memset(cmd + 256, 'y', 256);   /* one name of 256 bytes without its NUL */
    serve(cmd, resp);
    CHECK(resp[6] == 0, "a name that fills the block without its NUL: %u", resp[6]);
    memset(cmd + 256, 0, 256);
    memset(cmd + 256, 'z', 255);   /* 255 + NUL at [511]: taken (and not there) */
    serve(cmd, resp);
    CHECK(resp[6] == 1 && resp[16] == FILECRC_NOFILE, "a name ending at [511]: %u", resp[6]);
  }

  if(fails) { printf("%d check(s) failed\n", fails); return 1; }
  printf("filecrc: all passed\n");
  return 0;
}
