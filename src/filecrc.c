/* sd2snes - SD card based universal cartridge for the SNES

   filecrc.c: the size and CRC-32 of card files for a USB host (filecrc.h). */

#include "filecrc.h"
#include "crc32.h"
#include "timer.h"

static uint32_t be32(const uint8_t *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void put_be32(uint8_t *p, uint32_t v) {
  p[0] = v >> 24;
  p[1] = v >> 16;
  p[2] = v >> 8;
  p[3] = v;
}

__attribute__((noinline)) void filecrc_serve(const uint8_t *cmd, uint8_t *resp, FIL *fil, uint8_t *buf, UINT bufsize) {
  tick_t t0 = getticks();
  uint32_t off = be32(cmd + 8);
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
    if(*p == '/' && f_open(fil, p, FA_READ) == FR_OK) {
      uint32_t size = fil->fsize;
      st = off > size || (off && f_lseek(fil, off) != FR_OK) ? FILECRC_READERR : FILECRC_OK;
      while(st == FILECRC_OK && off < size) {
        /* the budget, checked after the first read: this file goes on in the next command (from
           its start, when the time ran out on the files before it) */
        if(reads && getticks() - t0 >= MS_TO_TICKS(FILECRC_BUDGET_MS)) {
          resp[7] = 1;
          put_be32(resp + 8, off);
          put_be32(resp + 12, crc);
          break;
        }
        UINT want = size - off < bufsize ? (UINT)(size - off) : bufsize, got = 0;
        if(f_read(fil, buf, want, &got) != FR_OK || got != want) st = FILECRC_READERR;
        for(UINT i = 0; i < got; i++) crc = crc32_update_inline(crc, buf[i]);
        off += got;
        reads++;
      }
      f_close(fil);                            /* read-only: nothing to flush */
      if(resp[7]) break;
      if(st == FILECRC_OK) {
        put_be32(e + 4, size);
        put_be32(e + 8, crc32_finalize(crc));
      }
    }
    e[0] = st;
    n++;
    p = z + 1;
    off = 0;                                   /* (a resume is the first path's alone) */
    crc = crc32_init();
  }
  resp[6] = n;
}
