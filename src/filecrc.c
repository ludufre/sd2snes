/* sd2snes - SD card based universal cartridge for the SNES

   filecrc.c: the size and CRC-32 of card files for a USB host (filecrc.h). */

#include <stddef.h>
#include <string.h>
#include "filecrc.h"
#include "crc32.h"
#include "timer.h"
#include "romidx_fmt.h"   /* THE QUICK KEY: RIX_KEY_SPAN, RIX_KEY_AT2 */

uint8_t sfrom_span(FIL *fp, uint32_t *rom_offset, uint32_t *rom_size);   /* memory.c */

static uint32_t be32(const uint8_t *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void put_be32(uint8_t *p, uint32_t v) {
  p[0] = v >> 24;
  p[1] = v >> 16;
  p[2] = v >> 8;
  p[3] = v;
}

static uint32_t resume_key;
static uint32_t resume_fil[(offsetof(FIL, buf) + 3) / 4];

void filecrc_forget(void) {
  resume_key = 0;
}

static uint32_t path_key(const char *p) {
  uint32_t h = 2166136261u;
  while(*p) h = (h ^ (uint8_t)*p++) * 16777619u;
  return h | 1;
}

static int open_at(FIL *fil, const char *p, int resume) {
  uint32_t k = path_key(p);
  if(resume && k == resume_key) {
    memcpy(fil, resume_fil, sizeof(resume_fil));
    fil->dsect = 0;
    if(fil->fs && fil->fs->fs_type && fil->fs->id == fil->id) return 1;
  }
  if(f_open(fil, p, FA_READ) != FR_OK) return 0;
  memcpy(resume_fil, fil, sizeof(resume_fil));
  resume_key = k;
  return 1;
}

__attribute__((noinline)) int rom_body_span(FIL *fil, const char *path, uint32_t *off, uint32_t *len) {
  const char *dot = strrchr(path, '.');
  uint32_t o = 0, l = fil->fsize, m = 0;
  int h = FILECRC_HDR_NONE;
  UINT got;
  if(dot && !strcasecmp(dot + 1, "sfrom") && sfrom_span(fil, &o, &l)) h = FILECRC_HDR_SFROM;
  else {                                       /* (sfrom_span writes o, l only when it says yes) */
    /* the 16-byte header goes by extension + magic: "NES" $1A (iNES), "FDS" $1A (fwNES) */
    uint32_t want = !dot ? 0 : !strcasecmp(dot + 1, "nes") ? 0x1a53454eu : !strcasecmp(dot + 1, "fds") ? 0x1a534446u : 0;
    if(want && f_read(fil, &m, 4, &got) == FR_OK && got == 4 && m == want) h = FILECRC_HDR_16, o = 16;
    else if((l & 1023) == 512) h = FILECRC_HDR_COPIER, o = 512;
    l -= o;
  }
  *off = o;
  *len = l;
  return f_lseek(fil, o) == FR_OK ? h : -1;
}

__attribute__((noinline)) void filecrc_serve(const uint8_t *cmd, uint8_t *resp, FIL *fil, uint8_t *buf, UINT bufsize) {
  tick_t t0 = getticks();
  uint8_t key = cmd[FILECRC_C_MODE] == FILECRC_MODE_KEY;
  uint32_t off = key ? 0 : be32(cmd + 8);
  uint32_t crc = off ? be32(cmd + 12) : crc32_init();
  const char *p = (const char *)cmd + 256, *end = (const char *)cmd + 512;
  int n = 0, reads = 0;
  while(n < FILECRC_MAX) {
    const char *z = p;
    while(z < end && *z) z++;
    if(z == p || z == end) break;              /* an empty name, or one the block cuts: the list ends */
    /* the budget, before a path is opened: an f_open that searches a large folder costs time
       without a read, and the rest of the list is the next command's */
    if(n && getticks() - t0 >= MS_TO_TICKS(FILECRC_BUDGET_MS)) break;
    uint8_t *e = resp + 16 + 12 * n;
    uint8_t st = FILECRC_NOFILE;
    /* absolute paths only: a relative one would go by FatFs' current directory */
    if(*p == '/' && open_at(fil, p, !key && !n && off)) {
      uint32_t size = fil->fsize, stop = size, gap;      /* file mode: from off to the end */
      if(key) {
        /* the quick key: the body's [0, 64K) and [128K, 192K), each cut at the body's end; off and
           stop are file positions, gap the one where the reads jump 64 KB ahead */
        int h = rom_body_span(fil, p, &off, &size);
        e[FILECRC_R_HDR] = h < 0 ? 0 : h;
        st = h < 0 ? FILECRC_READERR : FILECRC_OK;
        stop = off + (size > RIX_KEY_AT2 ? (size < RIX_KEY_AT2 + RIX_KEY_SPAN ? size : RIX_KEY_AT2 + RIX_KEY_SPAN)
                                         : size < RIX_KEY_SPAN ? size : RIX_KEY_SPAN);
      } else st = off > size || (off && f_lseek(fil, off) != FR_OK) ? FILECRC_READERR : FILECRC_OK;
      gap = key && size > RIX_KEY_AT2 ? off + RIX_KEY_SPAN : stop;  /* (== stop: no jump) */
      while(st == FILECRC_OK && off < stop) {
        /* the budget, checked after the first read: this file goes on in the next command (from
           its start, when the time ran out on the files before it).  A key is never split. */
        if(!key && reads && getticks() - t0 >= MS_TO_TICKS(FILECRC_BUDGET_MS)) {
          resp[7] = 1;
          put_be32(resp + 8, off);
          put_be32(resp + 12, crc);
          memcpy(resume_fil, fil, sizeof(resume_fil));
          break;
        }
        if(off == gap) {
          off += RIX_KEY_AT2 - RIX_KEY_SPAN;
          if(f_lseek(fil, off) != FR_OK) st = FILECRC_READERR;
          continue;
        }
        uint32_t lim = off < gap ? gap : stop;
        UINT want = lim - off < bufsize ? (UINT)(lim - off) : bufsize, got = 0;
        if(f_read(fil, buf, want, &got) != FR_OK || got != want) st = FILECRC_READERR;
        for(UINT i = 0; i < got; i++) crc = crc32_update_inline(crc, buf[i]);
        off += got;
        reads++;
      }
      f_close(fil);                            /* read-only: nothing to flush */
      if(resp[7]) break;
      if(st == FILECRC_OK) {
        put_be32(e + 4, size);                 /* (key mode: the body's) */
        put_be32(e + 8, crc32_finalize(crc));
      }
    }
    e[0] = st;
    e[FILECRC_R_MODE] = key;
    n++;
    p = z + 1;
    off = 0;                                   /* (a resume is the first path's alone) */
    crc = crc32_init();
  }
  resp[6] = n;
}
