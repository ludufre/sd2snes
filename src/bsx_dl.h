#ifndef BSX_DL_H
#define BSX_DL_H

#include <stdint.h>

/* BS-X over-the-air program download -- MCU <-> host (USB "satellite") bridge.
 *
 * The FPGA receiver (verilog/sd2snes_base/bsx.v, BSX_RX: the base core, and on the mk2 the
 * bsx variant, fpga_bsx, which load_base_core picks for every BS-X cart) serves the Town's
 * $218A/$218B/$218C queue/prefix/data stream from a ring in PSRAM.  The MCU is a thin,
 * BOUNDED bridge: it relays a descriptor from a PSRAM mailbox to the FPGA (opcode
 * FPGA_CMD_BSXDLSET, 0xdc) and publishes the FPGA drain notify and the channel the Town
 * tuned (FPGA_CMD_BSXDLSEQ, 0xf8) back to the host.  All the heavy lifting (the stream FSM, the 22-byte framing) is in
 * hardware; the program bytes are written into the ring by the host over USB (PUT
 * space=SNES) and read by the FPGA directly.
 *
 * Memory map (memmap.h, all inside the 1MB BS_PACK_ADDR region 0x900000-0x9FFFFF):
 *   SRAM_BSX_PAGE_ADDR       0x900000-0x97FFFF  broadcast page window (bs_page: Dir/Town/ChMap)
 *   SRAM_BSX_DL_RING_ADDR    0x980000-0x99FFFF  the download RING [128KB]: two slots, fragment
 *                                                data at +0 / +0x10000, the $218B prefix table at
 *                                                +0x8100 (and +0x18100 for slot B with ctl bit2)
 *   SRAM_BSX_DL_MBOX_ADDR    0x9A0000           descriptor mailbox  (host -> MCU)   13 bytes
 *   SRAM_BSX_DL_STATUS_ADDR  0x9A0010           status mailbox      (MCU -> host)   18 bytes
 *   0x9A0022-0x9FFFFF        free
 *
 * Descriptor: 'B' 'X' 'D' 'L' | seq | ctl | chan_lo chan_hi |
 *             base_lo base_mid base_hi | frames_lo frames_hi
 *   seq    - host bumps it on every new descriptor; the MCU applies on change.
 *   ctl    - BS_DL_CTL_ARM | BS_DL_CTL_STAGE | BS_DL_CTL_PTSLOT (apply when seq changes).
 *   chan   - the program's data-channel LCI (the page the Town tunes to download).
 *   base   - ring offset (0..0x1FFFF) of the staged fragment.
 *   frames - 22-byte frames in the fragment (a 32KB SatellaWave data group = 1490).
 *
 * Status: 'B' 'X' 'D' 'S' | dl_seq | ack | tuned_lo tuned_hi | flags | probe[5] |
 *         frames_lo frames_hi | loads | ext
 *   +4  dl_seq - the FPGA's drain notify: bumps (mod 4) when the Town fully consumed the
 *                loaded fragment and none is staged behind it ("send the next one").
 *   +5  ack    - echo of the last descriptor seq the MCU applied (0 with no descriptor).
 *   +6  tuned  - the channel (LCI, little-endian, 10 bits: the receiver decodes 0x000-0x3FF)
 *                the Town has tuned stream 0 to ($2188/$2189), live, armed or not: what
 *                the host should serve next (the Directory first, then a program channel).
 *   +8  flags  - bit0 = the Town is tuned to the armed channel (the receiver is serving),
 *                bit1 = the receiver is armed, bit2 = a staged fragment waits to be loaded,
 *                bit3 = the ring slot of the loaded fragment (base bit 16: 0 = +0, 1 = +0x10000),
 *                bit7 = the core counts loads (+16) and takes ctl bit2; bits 6-4 zero.  An older
 *                core (or firmware) leaves bits 7-2 zero.
 *   +9  probe  - the FPGA's debug probe, mk3 only (zeros on the mk2): served-prefix
 *                checksum (LE), CTX target bits 23:8 (LE), {Packet-Start prefixes, loads}.
 *   +14 frames - the frame count of the last applied descriptor (LE).
 *   +16 loads  - bumps (mod 256) each time the receiver loads a staged fragment into its serve
 *                queue: the slot that was pending is now the one served and the other is free,
 *                so a host that sees it stages the next fragment right away (with bit7 only).
 *   +17 ext    - bit7 = bit 7 of $2197 (the receiver's audio output off), bits 6-0 zero.  An older
 *                core (or firmware) leaves it zero.
 * Published on every pass while a BS-X cart runs, with or without a descriptor.
 *
 * Staying one fragment ahead (bit7 set): the receiver holds ONE staged fragment besides the one
 * it serves and goes from one to the next without a gap.  The host stages into the slot that is
 * not bit3 and writes that fragment's prefix table at slot + 0x8100 with ctl bit2 (a single
 * table at ring+0x8100 would move the streaming fragment's Packet-End whenever the two frame
 * counts differ).  Never stage while bit2 is set (the pending one would be replaced).  A host
 * that answers only dl_seq, with the single table, works as before (one behind: the receiver
 * re-serves the drained fragment until the next one is staged).
 *
 * Lifecycle: the host MUST wipe the "BXDL" magic (4 zero bytes at the descriptor) at session
 * START (pausing >50ms so this bridge sees the magic absent and resets its active/last_seq
 * state) AND at session END, so a descriptor left by a crashed/interrupted run cannot
 * re-arm the FPGA receiver.  The firmware also wipes it on every BS-X cart load.  The
 * channel-match guard in bsx.v (bs_dl_armed needs bs_page0 == bs_dl_chan) keeps a stale
 * arm dormant in the meantime, so this is defense-in-depth, not a correctness crutch.
 */

#define BS_DL_CTL_ARM      0x01
#define BS_DL_CTL_STAGE    0x02
#define BS_DL_CTL_PTSLOT   0x04   /* the staged fragment's prefix table is at its slot + 0x8100 */

/* status +8 */
#define BS_DL_ST_F_ONCHAN  0x01
#define BS_DL_ST_F_ARMED   0x02
#define BS_DL_ST_F_PEND    0x04
#define BS_DL_ST_F_SLOTB   0x08
#define BS_DL_ST_F_AHEAD   0x80
#define BS_DL_ST_F_MASK    0x8f

/* Poll the descriptor mailbox, bridge a new descriptor to the FPGA, and publish the
 * status (drain notify, tuned channel, flags).  BOUNDED + fail-safe: a handful of SPI/PSRAM transactions; returns
 * immediately when no "BXDL" magic is present.  Call once per game-loop tick while a
 * BS-X cart runs (gate: romprops.mapper_id == 3).  NEVER hangs the MCU. */
void bsx_dl_service(void);

/* The status flags (+8) of the last bsx_dl_service pass.  BS_DL_ST_F_ONCHAN = the Town is
 * tuned to the armed channel: it is receiving, or (dest 2/3) erasing and writing the program
 * into its Memory Pack, which it does before it leaves the channel.  The pack autosave
 * (snes_main_loop) keeps off the PSRAM and the card meanwhile.  Meaningful only while the
 * Town runs (mapper 3): bsx_dl_service does not run otherwise. */
extern uint8_t bsx_dl_flags;
#define bsx_dl_receiving() (bsx_dl_flags & BS_DL_ST_F_ONCHAN)

#endif
