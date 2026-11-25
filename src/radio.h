/* sd2snes - SD card based universal cartridge for the SNES
   Copyright (C) 2026 Luan Freitas

   SPDX-License-Identifier: GPL-2.0-only OR MIT

   This file is dual-licensed: you may use it under the terms of the GNU General
   Public License, version 2 only (as the rest of this firmware), or under the MIT
   License below, at your option.  It describes the interface between the cartridge
   and the host on its USB port (addresses and data layouts), so that a host program
   may follow it whatever its own license.

   Permission is hereby granted, free of charge, to any person obtaining a copy
   of this software and associated documentation files (the "Software"), to deal
   in the Software without restriction, including without limitation the rights
   to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
   copies of the Software, and to permit persons to whom the Software is
   furnished to do so, subject to the following conditions:

   The above copyright notice and this permission notice shall be included in all
   copies or substantial portions of the Software.

   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
   IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
   FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
   AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
   LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
   OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
   SOFTWARE.

   radio.h: internet radio in the menu -- the cartridge side of it

   The host on the USB port (the sd2snes+ Link) downloads and decodes the stream; the cartridge
   only plays what the host writes.  The audio travels as PCM, 16 bit signed little-endian,
   44.1 kHz (what the cartridge DAC plays), stereo (4 B a frame) or mono (2 B a frame, L only,
   written twice to the DAC by the FPGA), by USB PUTs (space SNES, i.e. straight into PSRAM) into
   a RING in the ROM area, which the menu leaves idle.  The firmware decodes nothing: it arms the
   ring on the DAC's fetcher (the one the NSF player and the QOA clips use, msu1.c), follows the
   DAC, holds it when the host falls behind and publishes the position.  The FPGA does not change.

   RADIO_BLK.  SRAM_RADIO_ADDR ($FF4400), RADIO_BLK_SIZE (320) B, lockstep with RD_* in
   snes/memmap.i65.  Two writers, by area: the firmware writes +0..+127, the host (VPUT, space
   SNES, bank $FF) +128..+319; the menu only reads it.  All values little-endian.  A "run byte"
   is a byte of the ring: 4 per frame in stereo, 2 in mono.

   FIRMWARE (read it by VGET; republished once per menu-loop pass, ~20 ms, while a session lasts):
     +0    2  'R','D'      magic.  Zeroed at boot (netblk_init) and when the menu starts a session.
     +2    1  RADIO_VERSION
     +3    1  state        RADIO_ST_*
     +4    1  fmt          0 stereo, 1 mono: what the session plays.  Latched when the DAC starts
                           (RADIO_ST_STARTING ends); the host asks for it in RH_FLAGS.
     +5    1  gen          session number, 1..255 (never 0): +1 at every start.  The host echoes it
                           in RH_GEN; the firmware ignores a host header of another session.
     +6    1  caps         RADIO_CAP_*, valid from the start of a session
     +7    1  err          RADIO_ERR_* (with RADIO_ST_ERROR)
     +8    4  base         PSRAM address of the ring (SRAM_ROM_ADDR in the menu, SRAM_BSX_RADIO_ADDR in
                           the Town)
     +12   4  size         the ring's size in run bytes (RADIO_RING), a power of two, so a host
                           counter that wraps at 2^32 still lands on the right offset
     +16   4  played       run bytes the DAC has played since the session began (the position the
                           host throttles on; wraps at 2^32)
     +20   4  level        run bytes written by the host and not yet played (RH_WR - played)
     +24   1  level_pct    level in 1/255 of RADIO_BAR_MS ms of audio (the menu's bar)
     +25   1  hstate       RH_STATE as the firmware last saw it (or RADIO_HS_NOHOST, see below)
     +26   1  sel          RH_SEL, the station playing
     +27   1  count        RH_COUNT, the stations the host has
     +28   2  kbps         RH_KBPS
     +30   1  tseq         the RH_TSEQ the title below was made from
     +31   1  stalls      times the DAC was held because the host fell behind (wraps)
     +32  64  title        the stream's current title, in the MENU's font codes (the host's
                           RH_TITLE, UTF-8, transcoded by the firmware with the Ficha's table,
                           gameinfo_font_cp), NUL-terminated, 63 bytes at most
     +96  32  station      the station's name, the same way, 31 bytes at most
     +128 ..  host area

   A host that must end a session sets RADIO_HF_END in RH_FLAGS (see there) after RH_STATE.

   HOST (write it by VPUT; the audio first, then WR; the title first, then TSEQ):
     +128  4  wr           RH_WR: run bytes written since the session began (wraps at 2^32).  The
                           audio is at base + (n & (size - 1)) for run byte n, and the ring's
                           first RADIO_PAD (2048) bytes are written a second time just past its end
                           (the fetcher reads that far on its way round; a chunk that lands on
                           offsets 0..2047 is written twice).  Whole frames only.  The host keeps
                           (wr - played) <= size - RADIO_GUARD (8192): the DAC reads up to 2 KB
                           ahead of what is audible, and the firmware holds the DAC when the
                           buffer runs dry, never when it is full.
     +132  1  state        RADIO_HS_*
     +133  1  gen          the session this header is for (RD_GEN)
     +134  1  sel          the station being played
     +135  1  count        the stations configured on the host
     +136  2  kbps         the stream's bitrate, informative
     +138  1  tseq         +1 after every change of the title below (0 is a valid value)
     +139  1  flags        RADIO_HF_*
     +140  1  req          RH_REQ: the host asks for a session in the BS-X Town (see THE TOWN), any
                           value but 0.  Zeroed with the block when the firmware opens one.
     +141  1  probe        RH_PROBE, diagnostics: nonzero = every probe*100 ms the firmware restarts the
                           fetcher where the DAC is, to time its prime (RADIO_DIAG).  0 = never (default).
     +144 48  station      UTF-8, NUL-terminated
     +192 128 title        UTF-8 (the stream's ICY title), NUL-terminated
   The firmware reads RH_WR (and the header around it) about every 10 ms while a session lasts,
   the title only when RH_TSEQ moved (twice, and again later if it moved meanwhile).

   SESSION.
     start   the menu writes WIFI_OP_RADIO_START in WIFI_BLK (payload +0: the station, 0xFF = the
             one the host used last) and sends SNES_CMD_RADIO with MCU_PARAM+0 = RADIO_OP_START.
             The firmware zeroes RADIO_BLK, fills +0..+31 (state RADIO_ST_STARTING, a new gen),
             claims the DAC and the ring, and only then queues NB_EV_WIFI_REQ for the host (so
             the host sees the block ready).  The host answers the request as any other (OK at
             once), sets RH_STATE, echoes gen, and starts writing.
     play    the DAC starts when RADIO_LEAD_MS of audio is in the ring (RADIO_ST_PLAYING).
     stall   less than ~23 ms ahead of the DAC: the firmware holds the DAC (RADIO_ST_STALLED, the
             stall counter moves) until RADIO_RESUME_MS are in the ring again.  No clicks.
     stop    the menu writes WIFI_OP_RADIO_STOP and sends SNES_CMD_RADIO with RADIO_OP_STOP, or
             a console reset / game launch ends the DAC.  The firmware releases the DAC and
             writes RADIO_ST_IDLE; a host that sees IDLE (or a new gen) stops writing.  Another
             start while one runs is a stop and a start (a new gen).
     host silent   the firmware shows RADIO_HS_NOHOST in hstate when, RADIO_NOHOST_MS after the
             start, the host has not echoed the gen, or when, with nothing to play (starting or
             held), RH_WR has not moved for RADIO_NOHOST_MS.

   THE TOWN (SoundLink).  While the BS-X base unit (mapper 3) runs, nothing on the console starts a
   session: the HOST does, when the broadcast it plays says SoundLink is on the air.  It writes RH_REQ
   (VPUT, nonzero); the firmware looks at it every ~260 ms of the game loop (radio_town_poll) and opens
   a session as the menu's start does, without the menu's claim nor a WIFI_BLK request: the block
   zeroed (RH_REQ with it), a new gen, RADIO_ST_STARTING, RD_CAPS | RADIO_CAP_TOWN, the ring at
   SRAM_BSX_RADIO_ADDR (the ROM area belongs to the game).  The host waits for RH_REQ to read 0 with
   RADIO_ST_STARTING and then opens it as any session.  The DAC plays at the MSU-1 volume register as the
   menu left it (no FPGA reconfiguration between the menu and the Town on a Mk.III; the SNES alone
   writes that register): 0 there = RADIO_ST_ERROR with RADIO_ERR_MUTE at once, nothing would be heard.
   A request while a Town session runs is a stop and a start (a host that restarted).  It ends as any
   session: RADIO_HF_END (the host: SoundLink is off the air, the Town left the broadcast), a console
   reset (the FPGA's fetcher is reset with the console), a game load.  The game loop pumps the DAC at
   every turn (radio_game_service) and holds it around long SD operations (msu_dac_hold).  The radio
   DOES NOT touch the Town's audio: the BIOS mixes its own music with the DAC; silencing it is the
   broadcast's job (the Town Status).

   RADIO_DIAG (SRAM_RADIO_DIAG_ADDR, $FF4540, 64 B, firmware only; the host reads it by VGET).  The DAC's
   fetcher (sfxdma.v) reads the ring from PSRAM at the lowest priority; in the menu only in SNES bus cycles
   that are not ROM accesses, in a game (the mk3 base core and the mk2 BS-X core) also in the slot at the end
   of every cycle that the MCU uses.  With the non-ROM cycles only, a game that idles on ROM (the BS-X BIOS,
   a program running from the pack) starved it, and the DAC replayed stale halves of its 2 KB buffer (the
   "half speed" sound) while the firmware, which follows the DAC by its clock, could not see it.  What it can see: after every (re)start the DAC is held until the fetcher primed the whole buffer
   (1024 reads mono, 2048 stereo = 11.6 ms of audio at the DAC's pace) and flips its first half 5.8 ms
   after.  RG_PRIME_US is that prime, so 1161000 / prime_us is the fetcher's pace in % of what the DAC
   needs (< 100 = it cannot keep up).  Republished every ~250 ms while a session lasts.
     +0    2  'R','G'      magic        +2  1  RADIO_DIAG_VERSION    +3  1  gen (RD_GEN)
     +4    2  kicks        fetcher (re)starts this session (the lead, every lap of the ring, probes)
     +6    2  samples      primes timed (the look at the DAC before the first flip was < 5.8 ms earlier)
     +8    2  prime_us     the last one, us (0xFFFF none yet)
     +10   2  gap_us       ... its uncertainty: the time between the two looks around that flip
     +12   2  prime_min_us        +14  2  prime_max_us
     +16   2  gap_max_us   the longest time between two looks at the DAC while it played (the game loop's
                           worst turn: a PUT holds it)
     +18   2  probes       RH_PROBE restarts done
     +20   1  fmt          0 stereo, 1 mono
     +21   1  snap_seq     +1 at every snapshot below (Town sessions only, ~1 s)
     +22   4  $4200 $420B $420C $420D   as the game last wrote them (the FPGA's context mirror, $F90700)
     +26  32  dma[8][4]    per DMA channel: $43x0 (DMAP), $43x1 (BBAD), $43x4 (A1B / HDMA table bank),
                           $43x6 (DAS high), as last written ($F90800)
     +58   1  late         refills the fetcher finished after the DAC had already entered their half
                           (FPGA_CMD_SFX_STATUS bits 7:3, wraps at 32; always 0 on a core without the
                           counter): the host diffs it to see stale halves the DAC replayed
     +59   5  reserved (0)

   WIFI_OP_RADIO_START / WIFI_OP_RADIO_STOP (netblk.h) are answered with the usual WIFI_BLK
   answer, status OK, or FAIL for a start the host cannot do; what the host is doing is in RH_STATE.
   A host announces the feature with NB_HS_F_RADIO in its area, the firmware with NB_CAP_RADIO in
   NETBLK +24; the menu shows its Radio row when both are there.  WIFI_OP_RADIO_LIST (netblk.h, a
   host with LR_HC_RADIOLIST) gives the menu the stations' names, a page at a time, while a session
   plays: the index WIFI_OP_RADIO_START takes is a place in that list, and a start picked from it says
   the list's generation (WQ_REQ_RD_LMARK / WQ_REQ_RD_LGEN): a list that changed is refused, not played.
*/

#ifndef RADIO_H
#define RADIO_H

#include <stddef.h>
#include <stdint.h>

#define RADIO_VERSION       1
#define RADIO_BLK_SIZE      320

#define RD_MAGIC            0
#define RD_VERSION          2
#define RD_STATE            3
#define RD_FMT              4
#define RD_GEN              5
#define RD_CAPS             6
#define RD_ERR              7
#define RD_BASE             8
#define RD_SIZE             12
#define RD_PLAYED           16
#define RD_LEVEL            20
#define RD_LEVEL_PCT        24
#define RD_HSTATE           25
#define RD_SEL              26
#define RD_COUNT            27
#define RD_KBPS             28
#define RD_TSEQ             30
#define RD_STALLS           31
#define RD_TITLE            32
#define RD_TITLE_LEN        64
#define RD_STATION          96
#define RD_STATION_LEN      32
#define RD_HOST             128          /* the host's area */
#define RH_WR               128
#define RH_STATE            132
#define RH_GEN              133
#define RH_SEL              134
#define RH_COUNT            135
#define RH_KBPS             136
#define RH_TSEQ             138
#define RH_FLAGS            139
#define RH_REQ              140
#define RH_PROBE            141
#define RH_STATION          144
#define RH_STATION_LEN      48
#define RH_TITLE            192
#define RH_TITLE_LEN        128

#define RADIO_ST_IDLE       0
#define RADIO_ST_STARTING   1            /* armed, the DAC not started: the buffer is filling */
#define RADIO_ST_PLAYING    2
#define RADIO_ST_STALLED    3            /* the DAC held: the host is behind */
#define RADIO_ST_ERROR      4            /* RD_ERR says why; the session is over */

#define RADIO_ERR_NONE      0
#define RADIO_ERR_MONO      1            /* the host asked for mono and this core cannot play it */
#define RADIO_ERR_MUTE      2            /* a Town session: the MSU-1 volume register is 0, nothing would be heard */

#define RADIO_CAP_MONO      0x01         /* the base core plays the mono body (FPGA_SFX_ST_MONO) */
#define RADIO_CAP_TOWN      0x02         /* the session is a Town one (RH_REQ), not the menu's */

#define RADIO_HS_NONE       0            /* the host has not said anything yet */
#define RADIO_HS_CONNECTING 1            /* resolving, connecting, waiting for the stream's header */
#define RADIO_HS_BUFFERING  2            /* connected, decoding, the buffer not yet at the lead */
#define RADIO_HS_STREAMING  3
#define RADIO_HS_NONET      4            /* no network / the connection dropped: it retries */
#define RADIO_HS_BAD        5            /* the station cannot be played (bad URL, not an MP3 stream) */
#define RADIO_HS_NOSTATIONS 6            /* the host has no station configured */
#define RADIO_HS_NOHOST     7            /* firmware only: the host never answered this session */

#define RADIO_HF_MONO       0x01         /* RH_FLAGS: play this session in mono */
#define RADIO_HF_END        0x02         /* RH_FLAGS: the host ends the session (stopped from its page, a network
                                            error it gave up on, a stream it cannot play).  Written by the host
                                            together with the RADIO_HS_* that says why; the firmware, at its
                                            next look, ends the session as a B on the menu does (releases the
                                            DAC and its claim, RADIO_ST_IDLE, RD_HSTATE kept) and the screen
                                            closes with a popup naming that reason.  Cleared only by the next
                                            session (the firmware zeroes the block at a start). */

#define RADIO_OP_STOP       0            /* SNES_CMD_RADIO, MCU_PARAM+0 */
#define RADIO_OP_START      1
#define RADIO_STOP_RELOAD   1            /* MCU_PARAM+1 of RADIO_OP_STOP: also reload the menu (see radio_audio, link.a65) */

#define RADIO_RING          0x200000UL   /* run bytes: 11.9 s stereo, 23.8 s mono */
#define RADIO_PAD           2048         /* the ring's head again, past its end */
#define RADIO_GUARD         8192
#define RADIO_LEAD_MS       1000         /* audio in the ring before the DAC starts */
#define RADIO_RESUME_MS     500          /* ... and before it starts again after a stall */
#define RADIO_BAR_MS        2000         /* RD_LEVEL_PCT = 255: this much audio in the ring */
#define RADIO_NOHOST_MS     10000

#define RADIO_DIAG_VERSION  1
#define RADIO_DIAG_SIZE     64
#define RG_MAGIC            0
#define RG_VERSION          2
#define RG_GEN              3
#define RG_KICKS            4
#define RG_SAMPLES          6
#define RG_PRIME_US         8
#define RG_GAP_US           10
#define RG_PRIME_MIN_US     12
#define RG_PRIME_MAX_US     14
#define RG_GAP_MAX_US       16
#define RG_PROBES           18
#define RG_FMT              20
#define RG_SNAP_SEQ         21
#define RG_CPUREG           22           /* $4200, $420B, $420C, $420D */
#define RG_DMA              26           /* [8][4]: $43x0, $43x1, $43x4, $43x6 */
#define RG_LATE             58           /* late refills, mod 32 (FPGA_CMD_SFX_STATUS >> 3) */
#define RG_PRIME_NOMINAL_US 11610        /* the prime at exactly the DAC's pace (2048 DAC bytes / 176400 B/s) */

typedef struct __attribute__((__packed__)) _radio_blk {
  uint8_t  magic[2];
  uint8_t  version;
  uint8_t  state;
  uint8_t  fmt;
  uint8_t  gen;
  uint8_t  caps;
  uint8_t  err;
  uint32_t base;
  uint32_t size;
  uint32_t played;
  uint32_t level;
  uint8_t  level_pct;
  uint8_t  hstate;
  uint8_t  sel;
  uint8_t  count;
  uint16_t kbps;
  uint8_t  tseq;
  uint8_t  stalls;
  uint8_t  title[RD_TITLE_LEN];
  uint8_t  station[RD_STATION_LEN];
  uint32_t h_wr;
  uint8_t  h_state;
  uint8_t  h_gen;
  uint8_t  h_sel;
  uint8_t  h_count;
  uint16_t h_kbps;
  uint8_t  h_tseq;
  uint8_t  h_flags;
  uint8_t  h_req;
  uint8_t  h_probe;
  uint8_t  h_pad[2];
  uint8_t  h_station[RH_STATION_LEN];
  uint8_t  h_title[RH_TITLE_LEN];
} radio_blk_t;

_Static_assert(offsetof(radio_blk_t, base)      == RD_BASE,      "RD_BASE");
_Static_assert(offsetof(radio_blk_t, played)    == RD_PLAYED,    "RD_PLAYED");
_Static_assert(offsetof(radio_blk_t, level_pct) == RD_LEVEL_PCT, "RD_LEVEL_PCT");
_Static_assert(offsetof(radio_blk_t, kbps)      == RD_KBPS,      "RD_KBPS");
_Static_assert(offsetof(radio_blk_t, stalls)    == RD_STALLS,    "RD_STALLS");
_Static_assert(offsetof(radio_blk_t, title)     == RD_TITLE,     "RD_TITLE");
_Static_assert(offsetof(radio_blk_t, station)   == RD_STATION,   "RD_STATION");
_Static_assert(offsetof(radio_blk_t, h_wr)      == RH_WR,        "RH_WR");
_Static_assert(offsetof(radio_blk_t, h_state)   == RH_STATE,     "RH_STATE");
_Static_assert(offsetof(radio_blk_t, h_tseq)    == RH_TSEQ,      "RH_TSEQ");
_Static_assert(offsetof(radio_blk_t, h_flags)   == RH_FLAGS,     "RH_FLAGS");
_Static_assert(offsetof(radio_blk_t, h_probe)   == RH_PROBE,     "RH_PROBE");
_Static_assert(offsetof(radio_blk_t, h_req)     == RH_REQ,       "RH_REQ");
_Static_assert(offsetof(radio_blk_t, h_station) == RH_STATION,   "RH_STATION");
_Static_assert(offsetof(radio_blk_t, h_title)   == RH_TITLE,     "RH_TITLE");
_Static_assert(sizeof(radio_blk_t)              == RADIO_BLK_SIZE, "RADIO_BLK_SIZE");
_Static_assert((RADIO_RING & (RADIO_RING - 1)) == 0, "the ring is a power of two");

void radio_init(void);                  /* once per boot (netblk_init): the block's magic off */
void radio_start(void);                 /* SNES_CMD_RADIO, RADIO_OP_START */
void radio_stop(void);                  /* SNES_CMD_RADIO, RADIO_OP_STOP */
int  radio_active(void);                /* a session is on the DAC */
void radio_shutdown(void);              /* the DAC was taken away (reset, game load): drop the session */
void radio_idle(void);                  /* once per menu-loop pass: publish, follow the DAC's end */
void radio_feed(void);                  /* from menu_music_work: the host's WR to the DAC's pump */
void radio_town_poll(void);             /* BS-X Town, every ~260 ms of the game loop: the host's RH_REQ */
void radio_game_service(void);          /* every turn of the game loop: the DAC's pump and the block */
void radio_game_reset(void);            /* the console's reset line moved: a Town session ends */

#endif
