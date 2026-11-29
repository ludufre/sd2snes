/* Host test of src/fds_disco.c, the FDS disk side "stretch" (card overlay 7, at load) and its way back (the session
   module fdsdisk.bin, the disk save).  Built twice by run_fds.sh: with the caller's functions through fds_io_t (the
   module) and with -DFDS_IO_FIXED, the same three called by name (the overlay: no indirect call there).
   The sides are synthetic (NESdev "FDS disk format": block 1 "*NINTENDO-HVC*", block 2 file count, pairs of 3/4), so
   no BIOS or game is needed.  Checked: round trip byte for byte at several buffer sizes, the stretched layout (leading
   gap, $80 marks, CRC-16/KERMIT), a side that only fits with a smaller gap, one that does not fit, a trailing
   block 5, a corrupt block refused before the file count is read and tolerated after it (a rewritten disk), and
   the input checks of pass 1. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fds_disco.h"

static uint8_t side[FDS_LADO], wide[FDS_ESTICADO], back[FDS_LADO];
static int fails;

#define CHECK(c, ...) do { if(!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while(0)

/* the source and the destination, as the firmware's file / PSRAM / card functions */
typedef struct { const uint8_t *p; uint32_t n; } src_t;
typedef struct { uint8_t *p; uint32_t n, next; } dst_t;

static int rd(void *ctx, uint32_t ofs, uint8_t *p, uint32_t n) {
  src_t *s = ctx;
  if(ofs > s->n || n > s->n - ofs) return 1;
  memcpy(p, s->p + ofs, n);
  return 0;
}
static int wr(void *ctx, uint32_t ofs, const uint8_t *p, uint32_t n) {
  dst_t *d = ctx;
  if(ofs != d->next || n > d->n - ofs) return 1;   /* the contract: in order, without holes */
  memcpy(d->p + ofs, p, n);
  d->next = ofs + n;
  return 0;
}
static int zr(void *ctx, uint32_t ofs, uint32_t n) {
  dst_t *d = ctx;
  if(ofs != d->next || n > d->n - ofs) return 1;
  memset(d->p + ofs, 0, n);
  d->next = ofs + n;
  return 0;
}
int fds_io_ler(void *ctx, uint32_t ofs, uint8_t *p, uint32_t n) { return rd(ctx, ofs, p, n); }
int fds_io_gravar(void *ctx, uint32_t ofs, const uint8_t *p, uint32_t n) { return wr(ctx, ofs, p, n); }
int fds_io_zerar(void *ctx, uint32_t ofs, uint32_t n) { return zr(ctx, ofs, n); }

/* a side with `files` files of `size` bytes each, then optionally a block 5 of 18 bytes */
static void make_side(unsigned files, unsigned size, int block5, unsigned seed) {
  uint32_t pos = 0, i, f;
  memset(side, 0, sizeof(side));
  side[pos++] = 1;
  memcpy(side + pos, "*NINTENDO-HVC*", 14);
  for(i = 15; i < 56; i++) side[i] = (uint8_t)(seed + i);
  pos = 56;
  side[pos++] = 2; side[pos++] = (uint8_t)files;
  for(f = 0; f < files; f++) {
    side[pos] = 3; side[pos + 1] = (uint8_t)f; side[pos + 2] = (uint8_t)f;
    memcpy(side + pos + 3, "FILENAME", 8);
    side[pos + 13] = (uint8_t)size; side[pos + 14] = (uint8_t)(size >> 8); side[pos + 15] = 0;
    pos += 16;
    side[pos++] = 4;
    for(i = 0; i < size; i++) side[pos++] = (uint8_t)(seed * 7 + f * 31 + i * 13 + 1);
  }
  if(block5) { side[pos++] = 5; for(i = 0; i < 17; i++) side[pos++] = (uint8_t)(0xDB + i); }
}

static int stretch(uint32_t tam, uint32_t *gap) {
  static uint8_t buf[4096];
  src_t s = { side, FDS_LADO };
  dst_t d = { wide, FDS_ESTICADO, 0 };
  fds_io_t io = { rd, &s, wr, zr, &d, buf, tam };
  int r = fds_esticar_lado(&io, gap);
  if(r > 0) CHECK(d.next == FDS_ESTICADO, "stretch wrote %u bytes", (unsigned)d.next);
  return r;
}

static int shrink(uint32_t tam) {
  static uint8_t buf[4096];
  src_t s = { wide, FDS_ESTICADO };
  dst_t d = { back, FDS_LADO, 0 };
  fds_io_t io = { rd, &s, wr, 0, &d, buf, tam };   /* the module passes no zerar(): the buffer path */
  int r = fds_desesticar_lado(&io);
  if(r > 0) CHECK(d.next == FDS_LADO, "shrink wrote %u bytes", (unsigned)d.next);
  return r;
}

/* the first block after the leading gap: $80, then block 1, then its CRC */
static void check_layout(void) {
  uint16_t crc;
  uint32_t i;
  for(i = 0; i < FDS_LACUNA_INI; i++) if(wide[i]) break;
  CHECK(i == FDS_LACUNA_INI, "leading gap broken at %u", (unsigned)i);
  CHECK(wide[FDS_LACUNA_INI] == FDS_MARCA, "no $80 mark at the end of the gap");
  CHECK(!memcmp(wide + FDS_LACUNA_INI + 1, side, 56), "block 1 not copied after the mark");
  crc = fds_crc(wide + FDS_LACUNA_INI, 57, 0);
  CHECK(wide[FDS_LACUNA_INI + 57] == (uint8_t)crc && wide[FDS_LACUNA_INI + 58] == (uint8_t)(crc >> 8),
        "block 1 CRC");
}

int main(void) {
  static const uint32_t tams[] = { FDS_BUF_MIN, 100, 512, 4096 };
  uint32_t gap, t;
  int r, n;
  /* CRC-16/KERMIT of "123456789" */
  CHECK(fds_crc((const uint8_t *)"123456789", 9, 0) == 0x2189, "KERMIT check value %04x",
        fds_crc((const uint8_t *)"123456789", 9, 0));

  for(t = 0; t < sizeof(tams) / sizeof(tams[0]); t++) {
    make_side(5, 1000, 0, t + 1);
    n = stretch(tams[t], &gap);
    CHECK(n == 2 + 10, "blocks %d (buffer %u)", n, (unsigned)tams[t]);
    CHECK(gap == FDS_LACUNA_TIP, "gap %u", (unsigned)gap);
    check_layout();
    r = shrink(tams[t]);
    CHECK(r == n, "shrink blocks %d", r);
    CHECK(!memcmp(side, back, FDS_LADO), "round trip differs (buffer %u)", (unsigned)tams[t]);
  }
  /* a full side: 63,000 bytes of files, only fits with a smaller gap */
  make_side(63, 1000, 0, 9);
  n = stretch(512, &gap);
  CHECK(n == 2 + 126 && gap < FDS_LACUNA_TIP && gap >= FDS_LACUNA_MIN, "full side: %d blocks, gap %u", n, (unsigned)gap);
  CHECK(shrink(512) == n && !memcmp(side, back, FDS_LADO), "full side round trip");
  /* 255 files of 200 bytes fit the side (55,393 bytes) but not the stretched side, even at the minimum gap */
  make_side(255, 200, 0, 3);
  CHECK(stretch(512, &gap) == FDS_E_NAO_CABE, "side that does not fit");
  /* a trailing block 5 comes back byte for byte */
  make_side(3, 200, 1, 4);
  n = stretch(512, &gap);
  CHECK(n == 2 + 6 + 1, "block 5: %d blocks", n);
  CHECK(shrink(512) == n && !memcmp(side, back, FDS_LADO), "block 5 round trip");
  /* a corrupt data byte: refused while files of the count are still to come, the side ends there after them */
  make_side(3, 200, 0, 5);
  stretch(512, &gap);
  /* inside the first file's data: gap, block 1 (59), gap, block 2 (5), gap, block 3 (19), gap, $80 $04 data */
  wide[FDS_LACUNA_INI + 59 + 5 + 19 + 4 * FDS_LACUNA_TIP + 10] ^= 0x40;
  CHECK(shrink(512) == FDS_E_CRC, "corrupt block before the count");
  make_side(2, 200, 0, 6);
  side[56 + 1] = 1;                            /* block 2 counts one file: the second pair is a leftover */
  stretch(512, &gap);
  {
    uint32_t last = FDS_ESTICADO - 1;
    while(!wide[last]) last--;
    wide[last - 10] ^= 0x01;                   /* inside the leftover's data */
  }
  r = shrink(512);
  /* blocks 1, 2, the counted pair, and the leftover's header (its CRC is good); its data block ends the side */
  CHECK(r == 2 + 2 + 1, "rewritten disk: the leftover ends the side (%d)", r);
  /* pass 1 input checks */
  make_side(1, 10, 0, 7); side[1] = 'X';
  CHECK(stretch(512, &gap) == FDS_E_BLOCO1, "block 1 magic");
  make_side(1, 10, 0, 7); side[56] = 9;
  CHECK(stretch(512, &gap) == FDS_E_BLOCO2, "block 2");
  make_side(1, 10, 0, 7);
  CHECK(stretch(FDS_BUF_MIN - 1, &gap) == FDS_E_IO, "buffer below the minimum");
  {
    /* pass 1 alone (gravar = NULL): the firmware's check before it accepts a load writes nothing */
    static uint8_t buf[512];
    src_t s = { side, FDS_LADO };
    fds_io_t io = { rd, &s, 0, 0, 0, buf, sizeof(buf) };
    memset(wide, 0xEE, sizeof(wide));
    CHECK(fds_esticar_lado(&io, &gap) == 2 + 2 && wide[0] == 0xEE, "check-only pass");
  }
#ifdef FDS_IO_FIXED
  printf("fds_disco (FDS_IO_FIXED): %s\n", fails ? "FAILED" : "ok");
#else
  printf("fds_disco (fds_io_t): %s\n", fails ? "FAILED" : "ok");
#endif
  return fails != 0;
}
