/* Decision test for src/bserase.h: which part of a slotted BS Memory Pack an erase fills.
 *
 * Blocks 0-14 are always that block alone (snes.c doesn't even ask the core).  Block 15
 * (status 0xF) asks FPGA_CMD_BSERASEINFO: a core that answers 0xB5 with the same seq
 * tells a chip erase (whole pack) from block 15 (that block alone); anything else --
 * an older core (A5 A5, the FPGA_CMD_TEST echo) or a seq that moved -- keeps the old
 * rule: whole pack.
 */

#include <stdio.h>
#include <stdint.h>
#include "bserase.h"

static int fails;

static void expect(const char *what, uint8_t blk, uint8_t b1, uint8_t b2, uint8_t seq,
                   uint32_t want_off, uint32_t want_len) {
  int8_t all = (blk == 0xF) ? bs_erase_all_of(b1, b2, seq) : 0;
  uint32_t off = 0xDEADBEEF, len = 0xDEADBEEF;
  bs_erase_span(blk, all, &off, &len);
  if(off != want_off || len != want_len) {
    printf("  FAIL %s (blk=%x b1=%02x b2=%02x seq=%u): off=%06lx len=%06lx, want %06lx/%06lx\n",
           what, blk, b1, b2, seq, (unsigned long)off, (unsigned long)len,
           (unsigned long)want_off, (unsigned long)want_len);
    fails++;
  }
}

int main(void) {
  const uint32_t BLK = 0x10000, PACK = 0x100000;
  uint8_t seq, blk;

  for(seq = 0; seq < 4; seq++) {
    for(blk = 0; blk < 15; blk++) {
      /* whatever the core would answer, blocks 0-14 are never a chip erase */
      expect("block 0-14", blk, 0xB5, 0x04 | seq, seq, (uint32_t)blk << 16, BLK);
      expect("block 0-14, old core", blk, 0xA5, 0xA5, seq, (uint32_t)blk << 16, BLK);
    }
    expect("block 15, new core", 0xF, 0xB5, seq, seq, 0xF0000, BLK);
    expect("block 15, new core, junk high bits", 0xF, 0xB5, 0xF8 | seq, seq, 0xF0000, BLK);
    expect("chip erase, new core", 0xF, 0xB5, 0x04 | seq, seq, 0, PACK);
    expect("0xF, old core (A5 A5)", 0xF, 0xA5, 0xA5, seq, 0, PACK);
    expect("0xF, no answer (00 00)", 0xF, 0x00, 0x00, seq, 0, PACK);
    expect("0xF, no answer (FF FF)", 0xF, 0xFF, 0xFF, seq, 0, PACK);
    expect("block 15, seq moved", 0xF, 0xB5, (seq + 1) & 3, seq, 0, PACK);
    expect("chip erase, seq moved", 0xF, 0xB5, 0x04 | ((seq + 3) & 3), seq, 0, PACK);
  }

  /* the raw answer, apart from the span */
  if(bs_erase_all_of(0xA5, 0xA5, 1) != -1) { printf("  FAIL all_of: A5 A5 must be -1\n"); fails++; }
  if(bs_erase_all_of(0xB5, 0x06, 2) != 1)  { printf("  FAIL all_of: B5 06 seq 2 must be 1\n"); fails++; }
  if(bs_erase_all_of(0xB5, 0x02, 2) != 0)  { printf("  FAIL all_of: B5 02 seq 2 must be 0\n"); fails++; }
  if(bs_erase_all_of(0xB5, 0x06, 1) != -1) { printf("  FAIL all_of: B5 06 seq 1 must be -1\n"); fails++; }

  if(fails) { printf("bserase: %d FAIL\n", fails); return 1; }
  printf("bserase: PASS\n");
  return 0;
}
