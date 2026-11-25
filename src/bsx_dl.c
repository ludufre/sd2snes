/* BS-X over-the-air program download -- MCU bridge.  See bsx_dl.h for the protocol.
 *
 * SAFETY: every path here is bounded and fail-safe (mirrors load_cover / gameinfo).
 * It runs inside the in-game command loop, which also services USB-serial, so a hang
 * would wedge USB and deafen the firmware to reset commands.  The only loops are the
 * fixed-size sram_readblock/writeblock; the FPGA SPI helpers are single transactions.
 * No allocation, no unbounded search, no waiting on the SNES. */

#include "config.h"      /* defines CONFIG_MCU_H, required by memory.h */
#include "bsx_dl.h"
#include "memory.h"
#include "fpga_spi.h"

uint8_t bsx_dl_flags;

void bsx_dl_service(void) {
  static uint8_t last_seq = 0;
  static uint8_t active = 0;
  static uint8_t ack = 0;            /* last descriptor seq applied */
  static uint16_t applied = 0;       /* its frame count */
  uint8_t hdr[BSX_DL_MBOX_BYTES];

  /* read the descriptor mailbox (fixed 13 bytes -- bounded) */
  sram_readblock(hdr, SRAM_BSX_DL_MBOX_ADDR, sizeof(hdr));

  if (hdr[0] != 'B' || hdr[1] != 'X' || hdr[2] != 'D' || hdr[3] != 'L') {
    if (active) {
      /* the host vanished (magic wiped or a hard host death after a power-cycle of the
         tool): DISARM the FPGA receiver ourselves.  Leaving bs_dl_arm set keeps the
         tuned channel hijacked (bsx.v suppresses the stream-0 page while armed and the
         carousel keeps re-serving the stale fragment) until a console power-cycle. */
      fpga_bs_dl_set(0, 0, 0, 0);
      active = 0;
    }
    ack = 0;
    applied = 0;
  } else {
    if (!active) {
      /* first sight of a download this session -> force the current descriptor to
         apply (seq != last_seq) */
      active = 1;
      last_seq = (uint8_t)(hdr[4] - 1);
    }
    uint8_t seq = hdr[4];
    if (seq != last_seq) {
      last_seq = seq;
      uint8_t  ctl    = hdr[5];
      uint16_t chan   = (uint16_t)hdr[6] | ((uint16_t)hdr[7] << 8);
      uint32_t base   = (uint32_t)hdr[8] | ((uint32_t)hdr[9] << 8)
                                         | ((uint32_t)hdr[10] << 16);
      uint16_t frames = (uint16_t)hdr[11] | ((uint16_t)hdr[12] << 8);
      fpga_bs_dl_set(ctl, chan, base, frames);                /* FPGA_CMD_BSXDLSET */
      ack = seq;
      applied = frames;
    }
  }

  /* publish the status every pass, armed or not: the host needs the tuned channel to
     know what the Town asked for before it arms anything (layout in bsx_dl.h) */
  uint8_t f[BSX_DL_FPGA_BYTES];
  fpga_bs_dl_status(f);                      /* FPGA_CMD_BSXDLSEQ */
  bsx_dl_flags = f[3] & BS_DL_ST_F_MASK;
  uint8_t st[BSX_DL_STATUS_BYTES] = {
    'B', 'X', 'D', 'S',
    (uint8_t)(f[0] & 0x03),                  /* +4  dl_seq */
    ack,                                     /* +5  ack */
    f[1], (uint8_t)(f[2] & 0x03),            /* +6  tuned channel (LE) */
    bsx_dl_flags,                            /* +8  flags */
    f[4], f[5], f[6], f[7], f[8],            /* +9  probe (mk3 only, zeros on the mk2) */
    (uint8_t)(applied & 0xff), (uint8_t)(applied >> 8),  /* +14 applied frames */
    f[9],                                    /* +16 fragment loads */
    0                                        /* +17 reserved */
  };
  sram_writeblock(st, SRAM_BSX_DL_STATUS_ADDR, sizeof(st));
}
