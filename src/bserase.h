/* sd2snes - BS Memory Pack (slotted .mpk) flash erase span
 *
 * The pack is 1MB = 16 blocks of 64KB, so the erased block from the status word
 * (FPGA_CMD_GETSTATUS, 0..15) can't tell block 15 from a chip erase: both read 0xF.
 * Cores that can tell answer FPGA_CMD_BSERASEINFO with BS_ERASE_SIG and {all, seq};
 * a core without it leaves the FPGA_CMD_TEST echo (0xA5 0xA5).  Dependency-free, so
 * tests/host/run_bserase.sh compiles it as is.
 */

#ifndef BSERASE_H
#define BSERASE_H

#include <stdint.h>

#define BS_ERASE_SIG        (0xB5)
#define BS_ERASE_BLOCK_SIZE (0x10000UL)
#define BS_ERASE_PACK_SIZE  (0x100000UL)

/* 1 = the last erase was a chip erase, 0 = a block erase, -1 = can't tell (no
   signature, or the erase seq moved since the status word was read). */
static inline int8_t bs_erase_all_of(uint8_t b1, uint8_t b2, uint8_t seq) {
  if(b1 != BS_ERASE_SIG || (b2 & 3) != seq) return -1;
  return (b2 >> 2) & 1;
}

/* Pack-relative range to fill with 0xFF.  `all` only matters for block 15; -1 keeps
   the old rule there (whole pack). */
static inline void bs_erase_span(uint8_t blk, int8_t all, uint32_t *off, uint32_t *len) {
  blk &= 0xF;
  if(blk == 0xF && all) {
    *off = 0;
    *len = BS_ERASE_PACK_SIZE;
  } else {
    *off = (uint32_t)blk << 16;
    *len = BS_ERASE_BLOCK_SIZE;
  }
}

#endif
