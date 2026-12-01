/* Conformance test for the USB server's file CRC (src/filecrc.c, opcode CRC of usbinterface.c): the REAL
   filecrc.c over the REAL FatFs (src/ff.c + src/ccsbcs.c) on a RAM disk formatted by f_mkfs, with the REAL
   crc32.c.  A host loop drives it the way a USB host does (send the paths, resume a file where the answer
   stopped) and checks every size and CRC-32 against a bitwise reference: files of every size around the
   sector and the cluster, a long name, a folder, a missing file, a list longer than one command, a name
   the block cuts, resume offsets past the end, a clock that runs out after every read.  The command and
   the response are exactly 512 bytes on the heap, so a read or a write past either is ASan's.
   KEY MODE (FILECRC_MODE_KEY, romidx_fmt.h THE QUICK KEY): nine fixed vectors shared with the index's other
   writers (their sizes and keys as numbers, computed elsewhere with zlib, not recomputed here), then every size
   around 64 KB / 128 KB / 192 KB, copier headers, .nes / .fds with and without their magic and an .sfrom
   container against a bitwise reference of the rule; a key is never split, however short the time.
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

/* memory.c's sfrom_span, the same rule (the Manager's sfromSpan): the test's own copy, since memory.c is not
   built here; what is checked is that filecrc.c hashes the span it is given */
static uint32_t rd32le(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
uint8_t sfrom_span(FIL *fp, uint32_t *rom_offset, uint32_t *rom_size) {
  uint8_t hdr[0x50], foot[5];
  UINT br;
  uint32_t phys = fp->fsize, size = 0;
  if(f_lseek(fp, 0) != FR_OK || f_read(fp, hdr, sizeof(hdr), &br) != FR_OK || br < 0x30) return 0;
  if(rd32le(hdr) != 0x00000100) return 0;
  uint32_t declared = rd32le(hdr + 4), offset = rd32le(hdr + 8), footer = rd32le(hdr + 0x14);
  if(offset >= phys || (declared && declared > phys)) return 0;
  if(footer && footer < phys && footer + 5 <= phys) {
    if(f_lseek(fp, footer) != FR_OK || f_read(fp, foot, 5, &br) != FR_OK || br != 5) return 0;
    size = rd32le(foot + 1);
  }
  if(!size && br >= 0x35) size = rd32le(hdr + 0x31);
  if(!size || offset + size > phys) return 0;
  *rom_offset = offset;
  *rom_size = size;
  return 1;
}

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

  /* ---- KEY MODE ---- */
  {
    /* the shared vectors: byte i of the FILE = (i*7 + 3 + (i>>8)*11 + (i>>16)*101) & 0xFF; v9 = "NES" $1A,
       12 zeros, the generator over 40960 bytes */
    static const struct { const char *path; uint32_t size, body, key; } V[] = {
      {"/k/v1.sfc", 0, 0, 0x00000000u},          {"/k/v2.sfc", 1000, 1000, 0x915dd253u},
      {"/k/v3.sfc", 65536, 65536, 0x12f624b1u},  {"/k/v4.sfc", 100000, 100000, 0x12f624b1u},
      {"/k/v5.sfc", 131072, 131072, 0x12f624b1u}, {"/k/v6.sfc", 150000, 150000, 0xfd51f051u},
      {"/k/v7.sfc", 1048576, 1048576, 0x857a7ba8u}, {"/k/v8.smc", 262656, 262144, 0x600afbc9u},
      {"/k/v9.nes", 40976, 40960, 0xe10bc707u},
    };
    const int NV = sizeof(V) / sizeof(V[0]);
    f_mkdir("/k");
    for(int v = 0; v < NV; v++) {
      FIL fh;
      UINT bw;
      uint8_t *d = malloc(V[v].size + 1);
      uint32_t from = v == 8 ? 16 : 0;
      if(from) { memset(d, 0, 16); memcpy(d, "NES\x1a", 4); }
      for(uint32_t i = 0; i < V[v].size - from; i++) d[from + i] = (uint8_t)(i * 7 + 3 + (i >> 8) * 11 + (i >> 16) * 101);
      if(f_open(&fh, V[v].path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK
         || (V[v].size && (f_write(&fh, d, V[v].size, &bw) != FR_OK || bw != V[v].size))) { printf("cannot make %s\n", V[v].path); return 1; }
      f_close(&fh);
      free(d);
    }
    unsigned ksteps[] = {0, 1000};
    for(unsigned si = 0; si < 2; si++) {
      host_tick_step = ksteps[si];
      int i = 0, kc = 0;
      while(i < NV) {
        uint8_t cmd[512] = "USBA", resp[512];
        cmd[4] = 0x10;
        cmd[FILECRC_C_MODE] = FILECRC_MODE_KEY;
        put_be32(cmd + 8, 0x1234);                  /* ignored in key mode */
        put_be32(cmd + 12, 0xdeadbeef);
        size_t pos = 256;
        for(int k = i; k < NV; k++) { strcpy((char *)cmd + pos, V[k].path); pos += strlen(V[k].path) + 1; }
        serve(cmd, resp);
        kc++;
        CHECK(!resp[5] && resp[6] >= 1 && resp[7] == 0, "key: done %u more %u err %u", resp[6], resp[7], resp[5]);
        if(!resp[6] || resp[7]) break;
        for(int j = 0; j < resp[6]; j++) {
          const uint8_t *e = resp + 16 + 12 * j;
          int v = i + j;
          uint8_t hdr = v == 7 ? FILECRC_HDR_COPIER : v == 8 ? FILECRC_HDR_16 : FILECRC_HDR_NONE;
          CHECK(e[0] == FILECRC_OK && e[FILECRC_R_MODE] == FILECRC_MODE_KEY && e[FILECRC_R_HDR] == hdr && !e[3]
                && be32(e + 4) == V[v].body && be32(e + 8) == V[v].key,
                "key step %u: %s: st %u mode %u hdr %u body %u key %08x, want %u %08x", ksteps[si], V[v].path, e[0], e[1], e[2],
                be32(e + 4), be32(e + 8), V[v].body, V[v].key);
        }
        CHECK(be32(resp + 8) == 0 && be32(resp + 12) == 0, "key mode: no resume offset");
        i += resp[6];
      }
      CHECK(i == NV, "key step %u: %d of %d", ksteps[si], i, NV);
      if(ksteps[si] == 1000) CHECK(kc == NV, "out of time at once: one key a command, never split: %d commands", kc);
      if(ksteps[si] == 0) CHECK(kc == 1, "never out of time: one command: %d", kc);
    }

    /* a bitwise reference of the rule over every size around the edges */
    static const uint32_t sizes[] = {
      1, 511, 512, 513, 1023, 1024, 1536, 65535, 65536, 65537, 66048, 131071, 131072, 131073, 131584, 131585,
      196607, 196608, 196609, 197120, 262144, 262656, 3u << 20,
    };
    const char *exts[] = {"sfc", "nes", "fds", "gb", "sfrom"};
    host_tick_step = 1;
    int nk = 0;
    for(unsigned x = 0; x < sizeof(exts) / sizeof(exts[0]); x++)
      for(unsigned z = 0; z < sizeof(sizes) / sizeof(sizes[0]); z++)
        for(int magic = 0; magic < 2; magic++) {
          uint32_t size = sizes[z];
          if(magic && (x == 0 || x == 3)) continue;           /* (only .nes / .fds / .sfrom have one) */
          if(x == 4 && magic && size < 0x50 + 1) continue;
          char path[64];
          snprintf(path, sizeof(path), "/k/r%u_%u_%d.%s", x, size, magic, exts[x]);
          uint8_t *d = malloc(size);
          for(uint32_t i = 0; i < size; i++) d[i] = (uint8_t)((i * 2654435761u) >> 13 ^ i >> 17 ^ z);
          uint32_t boff = 0, blen = size;
          uint8_t hdr = FILECRC_HDR_NONE;
          if(magic && x < 3 && size >= 16) {
            memcpy(d, x == 1 ? "NES\x1a" : "FDS\x1a", 4);
            boff = 16, hdr = FILECRC_HDR_16;
          } else if(magic && x == 4) {
            /* an .sfrom: magic, the image at 0x50 to 16 bytes before the end, its size inline at 0x31 */
            memset(d, 0, 0x50);
            d[1] = 1;
            d[8] = 0x50;
            uint32_t il = size - 0x50 - (size > 0x50 + 16 ? 16 : 0);
            d[0x31] = il, d[0x32] = il >> 8, d[0x33] = il >> 16, d[0x34] = il >> 24;
            boff = 0x50, blen = il, hdr = FILECRC_HDR_SFROM;
          }
          if(hdr == FILECRC_HDR_NONE && (size & 1023) == 512) boff = 512, hdr = FILECRC_HDR_COPIER;
          if(hdr != FILECRC_HDR_SFROM) blen = size - boff;
          FIL fh;
          UINT bw;
          if(f_open(&fh, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK || f_write(&fh, d, size, &bw) != FR_OK || bw != size) {
            printf("cannot make %s\n", path);
            return 1;
          }
          f_close(&fh);
          /* the reference: the body's [0, 64K) and [128K, 192K), bitwise */
          uint32_t c = 0xffffffffu;
          for(uint32_t i = 0; i < blen; i++) {
            if(i >= 65536 && i < 131072) continue;
            if(i >= 196608) break;
            c ^= d[boff + i];
            for(int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
          }
          c = ~c;
          uint8_t cmd[512] = "USBA", resp[512];
          cmd[4] = 0x10;
          cmd[FILECRC_C_MODE] = FILECRC_MODE_KEY;
          strcpy((char *)cmd + 256, path);
          serve(cmd, resp);
          const uint8_t *e = resp + 16;
          CHECK(resp[6] == 1 && !resp[7] && e[0] == FILECRC_OK && e[1] == FILECRC_MODE_KEY && e[2] == hdr
                && be32(e + 4) == blen && be32(e + 8) == c,
                "key %s: st %u hdr %u body %u key %08x, want hdr %u body %u key %08x", path, e[0], e[2], be32(e + 4), be32(e + 8),
                hdr, blen, c);
          f_unlink(path);
          free(d);
          nk++;
        }
    printf("key mode: %d vectors, %d reference sizes\n", NV, nk);

    /* a missing path and a folder in key mode: NOFILE, with the mode byte; a mode the cart does not know = file mode */
    uint8_t cmd[512] = "USBA", resp[512];
    cmd[4] = 0x10;
    cmd[FILECRC_C_MODE] = FILECRC_MODE_KEY;
    strcpy((char *)cmd + 256, "/k/none.sfc");
    strcpy((char *)cmd + 256 + 12, "/k");
    strcpy((char *)cmd + 256 + 15, "/k/v8.smc");
    host_tick_step = 0;
    serve(cmd, resp);
    CHECK(resp[6] == 3 && resp[16] == FILECRC_NOFILE && resp[17] == FILECRC_MODE_KEY && resp[28] == FILECRC_NOFILE
          && resp[40] == FILECRC_OK && be32(resp + 44) == 262144, "key: missing / folder / file: %u %u %u", resp[16], resp[28], resp[40]);
    cmd[FILECRC_C_MODE] = 7;
    serve(cmd, resp);
    CHECK(resp[6] == 3 && resp[41] == 0 && be32(resp + 44) == 262656, "an unknown mode: the whole file, as ever: %u", be32(resp + 44));
  }

  if(fails) { printf("%d check(s) failed\n", fails); return 1; }
  printf("filecrc: all passed\n");
  return 0;
}
