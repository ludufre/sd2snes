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

   netblk.h: the network block -- what a host on the USB port (the network board) reads to
   follow the cartridge without asking it anything, and the menu's request queue to that host

   NETBLK.  SRAM_NETBLK_ADDR ($FF41C0), NETBLK_SIZE (512) B, lockstep with NB_* in
   snes/memmap.i65.  The host reads it with VGET (space SNES, the BSRAM bank $FF).  The
   firmware is the only writer of +0..+447; +448..+511 is the HOST's (VPUT) and the firmware
   only zeroes it, once per boot (netblk_init).  All values little-endian.

     +0    2  'N','B'                    magic                                   firmware
     +2    1  NETBLK_VERSION (2)         layout below                            firmware
     +3    1  mode                       NB_MODE_*                               firmware
     +4    2  NETBLK_SIZE                the block's size                        firmware
     +6    1  game flags                 NB_GF_* of the game running (mode 2)    firmware
     +7    1  NB_EV_N (8)                entries in the event queue              firmware
     +8    4  seq                        events since the firmware booted        firmware
     +12   4  ROM CRC32                  valid only with NB_GF_CRC               firmware
     +16   2  offset of the firmware version text (NUL-terminated) = 160         firmware
     +18   2  offset of the game path = 192                                      firmware
     +20   2  offset of the last save's file name = 96                           firmware
     +22   2  offset of the host area = 448                                      firmware
     +24   1  caps                       NB_CAP_* (v2), rewritten at every menu load  firmware
     +25   7  reserved, 0
     +32  64  event queue: NB_EV_N entries of 8 B                                firmware
     +96  64  last save written: the file's name (leaf), NUL-terminated          firmware
     +160 32  firmware version (CONFIG_VERSION), NUL-terminated                  firmware
     +192 256 game path as loaded (the ROM; a patch is NB_GF_PATCHED), NUL-term. firmware
     +448 64  HOST AREA (NB_HS_*, offsets inside the area):                      host
              +0   2  'H','S'     the host is there
              +2   1  NB_HS_VERSION (1), the layout of this area
              +3   1  flags       NB_HS_F_*
              +4   1  counter     the host adds one at every write of the area
              +5  10  the host's version text, NUL-terminated ("0.4.3")
              +15 32  the paired user's name, UTF-8, NUL-terminated, cut at a character
                      boundary; empty when not paired
              +47 16  the host's IP address as text, NUL-terminated (the station's, or the
                      setup access point's with NB_HS_F_AP); empty when it has none
              +63  1  BS-X ack: the number of the last NB_EV_BSX_LOAD the host answered
                      (see "BS-X" below); 0 = none.  Read only with NB_HS_F_BSX.
     The host writes the whole area in one VPUT: when it finds the cartridge, whenever one of
     the fields changes and at least every 60 s (the counter moves, so a reader that keeps
     looking can tell a live host from a stale area).  The firmware reads it to show the
     host's line on the System Information screen (sysinfo.c) and, with CONFIG_RA_SNAP
     (cheat.c), at every game load for NB_HS_F_RA / NB_HS_F_HC (the RetroAchievements mode of
     that game, see "RetroAchievements" below).  PSRAM keeps its contents across a short
     power cycle, so the firmware zeroes
     the area once per boot, before the first menu load, and the host rewrites it as soon as
     it sees the cartridge: a game launched before that runs without the host's requests.
     A host that is gone (cable pulled, host hung) cannot clear its area, so the firmware
     does: in the menu, with 'H','S' there and no USB command at all for NB_HOST_SILENT_MS
     (a host that is there polls the cartridge far more often), it zeroes the area as at
     boot (netblk_host_watch).  Never before the first command since boot.  A host that is
     only slow gets its area back the same way it got it first: it looks at +448 with the
     rest of the block and writes the area again when the magic is gone.

   AN EVENT ENTRY (8 B): +0 type NB_EV_*, +1 the mode when it happened, +2 u16 the low 16
   bits of seq right after it (so a reader can tell a fresh entry from one the queue already
   overwrote), +4 u32 arg.  Event number s (0-based, s = seq before it) goes to entry
   s % NB_EV_N, and seq is written after the entry: the newest is entry (seq - 1) % NB_EV_N.
   The firmware also serves the USB host from its main loop, the same context that writes
   the block, so a VGET never sees half of an update.  A reader that falls more than NB_EV_N
   events behind has lost the oldest ones (seq says how many).

   WHEN (one call each, after the thing happened and only when it worked):
     boot of the firmware   whole block rewritten (host area zeroed), mode NB_MODE_BOOT,
                            seq 0                                                      main.c
     NB_EV_MENU_READY       every menu load, right before the menu loop; mode menu     main.c
     NB_EV_GAME_START       a game is running (menu launch, autoboot, USB BOOT); path,
                            flags and CRC first, then mode game; arg = the game flags  main.c
     NB_EV_GAME_EXIT        leaving the game (prepare_reset, after its saves); mode boot
     NB_EV_SAVE_WRITTEN     a save reached the card; arg = NB_SAVE_* | slot << 8 (1..4
                            for .srm and savestates, 0 otherwise); last save = its leaf
     NB_EV_CFG_CHANGED      the menu's SNES_CMD_SAVE_CFG wrote config.yml
     NB_EV_WIFI_REQ         the menu queued a request in WIFI_BLK; arg = op | seq << 8
     NB_EV_BSX_LOAD         a Satellaview cart (mapper 3) is loading from the menu and the host
                            area says NB_HS_F_BSX; arg = the load's number 1..255   memory.c
   The ROM CRC32 is not computed at load (the info screen's background job is the only one,
   and its cache does not survive the Recents write of the launch), so NB_GF_CRC stays off
   and +12 holds 0: the field is reserved for when a load gets the CRC for free, and until
   then the host hashes the file itself.  NB_GF_HARDCORE and NB_GF_RA_OFF are decided at the
   load (ra_snap_reset, cheat.c) and go out with the GAME_START's flags.

   CAPS (+24, v2).  NB_CAP_RA_CFG: the menu image this firmware loaded last advertises
   MENU_CAP_FEAT_RA ($C0FF05, memmap.h), so the user picks the RetroAchievements mode on the
   cartridge (Settings, and per game): CFG.ra_enable / CFG.ra_hardcore decide, NB_HS_F_HC is
   ignored, and the host follows the GAME_START's flags.  Without it (an older menu) the host
   decides as in v1: NB_HS_F_HC asks for hardcore, the capture is always on.  Written by
   netblk_menu() at every menu load, from the image just loaded; the last value holds while a
   game runs.  NB_CAP_CLOCK_MANUAL: CFG.link_clock is off ("Set clock via Link", Settings >
   Link), so the host leaves the cartridge's clock alone instead of setting it from the
   network's time; without it (on, or an older firmware) the host sets it as it always did.
   Written at every menu load and again at every SNES_CMD_SAVE_CFG (netblk_cfg).

   RetroAchievements, with CONFIG_RA_SNAP (the rule lives in ra_snap_reset, cheat.c):
     NB_CAP_RA_CFG set     off (no capture, NB_GF_RA_OFF) unless the game's CFG.ra_enable;
                           hardcore (NB_GF_HARDCORE) with CFG.ra_hardcore, a host with
                           NB_HS_F_RA (or NB_HS_F_HC) and no patch; softcore otherwise.  On
                           the Mk.II, with the mode on and such a host, the in-game hook is on
                           for that game even when EnableIngameHook is off (NB_GF_HOOK says
                           so): its cores have no frame counter at $F90440.  On the Mk.III the
                           hook is EnableIngameHook's, and the frames come from that counter.
     NB_CAP_RA_CFG clear   capture always on; hardcore with NB_HS_F_HC and no patch.

   BS-X.  A host that plays the Satellaview broadcast (the St.GIGA satellite) sets NB_HS_F_BSX in
   its area while it has a broadcast to give.  The Town reads the Channel Map from the page window
   (SRAM_BSX_PAGE_ADDR $900000, one 512-byte page per channel, memmap.h) once, when it boots, so
   that page has to be there before the SNES leaves reset.  load_rom, for a mapper-3 cart loaded
   from the menu (LOADROM_WAIT_SNES, not the recore reload), right after the BIOS and the optional
   /sd2snes/bsxpage.bin went to PSRAM: with 'H','S' and NB_HS_F_BSX it numbers the load (1..255,
   never 0), queues NB_EV_BSX_LOAD with that number and waits, at most NB_BSX_WAIT_MS, for the
   host area's +63 to hold it.  Meanwhile it serves the USB commands that only read or write
   memory (INFO, VGET/VPUT, GET/PUT of the SNES space: usbint_handler_mem) and nothing else, so
   the host can write the pages and then its area.  The host writes every page it uses first and
   the ack last.  No ack in time, or no flag: the load goes on with what the window holds (the
   card's bsxpage.bin, or nothing), as before.  bsxpage.bin is optional either way.  Then the
   download mailbox (bsx_dl.h) is wiped by the load, so the host arms the receiver only once the
   Town runs (its status mailbox is published).

   VERSION RULE (as for SYSINFO_BLK): fields are only ever APPENDED inside the reserved bytes
   or after the host area's end, never moved; a reader gates a new field on +2.

   WIFI_BLK.  SRAM_WIFI_ADDR ($FF4000), 437 B, lockstep with WIFI_BLK / WQ_* in
   snes/memmap.i65: the menu's requests to the host and the host's answers.
     +0     1  op       WIFI_OP_*                                 menu
     +1     1  seq      stamped by the firmware for each request   firmware
     +2   160  request payload (CONNECT: ssid[33] at +2, password[64] at +35;
               RA_LOGIN: user[33] at +2, password[64] at +35, the same fields)    menu
     +162   1  answered seq: the request seq this answer is for   host
     +163   1  status   WIFI_ST_*                                  host
     +164   1  op answered                                         host
     +165 272  answer payload: +0 connected, +1 rssi (i8), +2 ssid[33], +35 ip[16],
               +51 scan count, then scan entries of 35 B {i8 rssi, u8 enc, ssid[33]} (up to
               6, through +261), +262 the host's version text[10] (NUL-terminated, 0 = none)
               host
               RA_STATUS / RA_LOGIN / RA_LOGOUT answers (v2 hosts) keep +0..+50 and +262 and
               put, instead of the scan: +51 0, +52 'R' (WQ_A_RA_MAGIC: a host that knows the
               RA ops), +53 state (WQ_A_RA_STATE: 0 no account, 1 connected, 2 token refused,
               3 account stored, connecting, 4 module off), +54 user[33] (the RA display
               name, ASCII, NUL-terminated), +87 the host's own RA mode (informative),
               +88..+261 zero.  A host that does not know an op answers FAIL without the 'R'.
   Every answer carries the WiFi status (+0..+50): connected != 0 = on the network named by
   ssid, at ip, with rssi; connected 0 = not on one, and ssid / ip name the host's own access
   point when it has one up (empty otherwise).  The scan part counts only in an answer to
   WIFI_OP_SCAN (enc 0 = open network, the networks sorted by signal), ip is text.  Status:
   STATUS and FORGET answer OK at once; SCAN and CONNECT answer BUSY first and then a second
   answer with the SAME seq, OK or a failure.  RA_STATUS and RA_LOGOUT answer OK at once;
   RA_LOGIN answers BUSY at once and then OK, RA_DENIED, RA_OFF, RA_NET, HOSTBUSY or FAIL.
   The BUSY answer to a RA_LOGIN (and, recommended, to a CONNECT) zeroes the request's
   password field (WQ_REQ_PASS, 64 B) in the same VPUT, before status, op and answered seq,
   so the password leaves the block as soon as the host has it.  While the status is BUSY
   the payload may be half written: a reader takes the payload only once the status is past
   BUSY.  Any status >= WIFI_ST_FAIL is a failure (AUTH, NONET, HOSTBUSY and the RA_* ones say
   which; a CONNECT that failed carries
   the status it fell back to).  The host writes the payload, then status and op, then the
   answered seq (in a second answer only the status changes).
   The menu writes op and payload, then sends any SNES_CMD_WIFI_* ($30-$33: the op byte is
   what counts, and an op above WIFI_OP_FORGET goes with SNES_CMD_WIFI_GET); the firmware
   sets the answered seq one behind, adds one to seq, writes it and queues NB_EV_WIFI_REQ,
   so the host sees the request on its next look at NETBLK.  An answer is current when its
   answered seq equals the request seq.  The firmware never executes a request.
   Every answer of a host of version 0.7.0 or later (the version text at +262) but a scan's
   also carries, at +88 (WQ_A_LED), the state of its LED: 0 off, 1 on, $FF no LED driver.  +88
   is inside the scan list (the second network's enc byte), so a reader takes it only from an
   answer to another op, and only with that version: an older host leaves 0 there, which does
   NOT mean "off".
   Every answer of a host of version 0.8.0 or later but a scan's also carries, after it, the
   state of its cloud account (the same rule: an older host leaves zeroes there):
     +89    1  WQ_A_CLOUD       WQ_CLOUD_NONE (0) not paired and no code alive, WQ_CLOUD_PAIRED
                                (1), WQ_CLOUD_PAIRING (2) a pairing code alive -- or, with an empty
                                code, asked for and not there yet
     +90    8  WQ_A_CLOUD_CODE  the pairing code, NUL-terminated; empty but in state 2
     +98   33  WQ_A_CLOUD_USER  the account's display name, ASCII ('?' for what is not),
                                NUL-terminated; empty but in state 1
   Every such answer of a host of version 0.9.0 or later, while a code is alive (state 2 with a
   code), also carries the QR code of the devices page's address with the code in its query
   (scanned with a phone, the page opens with the code filled in):
     +131   1  WQ_A_QR_SIDE     the QR's side in modules: 21, 25 or 29 (version 1 to 3); 0 = none
                                (no code, or the host could not make one)
     +132 116  WQ_A_QR_BITS     its modules, row by row: side rows of (side + 7) / 8 bytes, the
                                leftmost module of a row in bit 7, 1 = dark; zero past them
   (+248..+261 stay zero; an older host leaves zeroes at +131, which reads as "no QR".)  The code
   is typed by the user on the account's devices page.
     WIFI_OP_PAIR        ask the cloud for a pairing code: OK at once (the host then asks for
                         it and polls the cloud on its own; the answers' WQ_A_CLOUD say how it
                         goes: 2 with the code, then 1 once the user typed it, or 0 when it
                         expired or could not be had), FAIL when the host is not on a network.
     WIFI_OP_UNPAIR      forget the cloud account (the host revokes its token on its own): OK,
                         FAIL when there was none.
     WIFI_OP_BACKUP_DEL  delete the cloud copy of one file: the request payload (+2) is its
                         path on the card, CP1252 as the card names it, with the leading '/',
                         NUL-terminated, 159 characters at most.  BUSY at once, then OK,
                         WIFI_ST_NONET (the cloud did not answer) or FAIL with the same seq.  On OK the host drops the file from its
                         CLOUDIDX before it answers.  The menu gets the path of a saves-screen
                         slot from the firmware (SNES_CMD_SAVES, SAVES_OP_CLOUDPATH, memory.h).
     WIFI_OP_LED         the request payload's first byte (+2): 0 = the LED off, 1 = on, kept
                         by the host; answers OK with WQ_A_LED.
     WIFI_OP_RADIO_START internet radio on (a host with NB_HS_F_RADIO): the request payload's
                         first byte (+2) is the station, 0xFF the one used last.  Answers OK at
                         once, FAIL for a start the host cannot do; the rest is in RADIO_BLK
                         (radio.h), which the firmware has ready before the event goes out.
     WIFI_OP_RADIO_STOP  internet radio off; answers OK.
     WIFI_OP_BSX_STATUS  the Satellaview broadcast (a host 0.18.0 or later): the source, the
                         transmissions the host knows and the local copy.  Request +0
                         (WQ_REQ_BSX_REFRESH) = 1: the host also fetches the list again (at most
                         once per 30 s; this answer carries the one it had).  Answers OK at once.
     WIFI_OP_BSX_SET     the Satellaview choices, stored by the host and applied from the next BS-X
                         load: request +0 (WQ_REQ_BSX_WHAT) WQ_BSX_SET_* = which of the next ones
                         count, +1 the source: an index into the list of the last answer (that
                         GameDB transmission) or WQ_BSX_CARD (the card's /sd2snes/bsx/), +2 that
                         answer's WQ_A_BSX_GEN, +3 keep a local copy of the last transmission
                         (0/1), +4 (WQ_REQ_BSX_SPEED, a host that says WQ_BSXF_SPEED) the speed of
                         the downloads: 0 = fast (as quickly as the Town takes them), 1 = original
                         (the satellite's own pace, about a third of it); it counts from the next
                         download.  Answers OK with the new state; FAIL for a bad value;
                         WIFI_ST_BSX_STALE when +2 is not the list's generation any more (nothing
                         stored; the answer brings the new list).
     WIFI_OP_BSX_SCHED   the schedule of the chosen transmission for today, a page at a time:
                         request +0 (WQ_REQ_BSX_PAGE) the page, +1 (WQ_REQ_BSX_FETCH) = 1: fetch it
                         from the GameDB first (BUSY, then the answer with the same seq); without
                         it the page comes from the copy the host fetched last (OK at once).
     WIFI_OP_RA_GAME     the game sheet's RetroAchievements line (a host that knows the op; an
                         older one answers FAIL without the 'G'): the request payload (+2) is the
                         ROM's CRC32 as the sheet shows it, 8 hex digits (GI_CRC's text).  BUSY at
                         once, then OK with the same seq once the host has looked the game up (it
                         asks the GameDB; 20 s at most): +51 0, +52 'G' (WQ_A_RG_MAGIC), +53
                         WQ_A_RG_STATUS (WQ_RG_OK: a line follows; anything else: no line -- no set
                         for the game, no network, no account), +54 the CRC's 8 digits again
                         (WQ_A_RG_CRC: the menu prints the line only on the sheet of that ROM), +63
                         WQ_A_RG_TEXT, char[25]: the line as the host made it ("RA 5/89  11/713"),
                         ASCII, right-aligned in 24 columns, NUL-terminated.  The menu prints the
                         field as it is; it has no string of its own for it.  A menu that can
                         show the game's whole list puts WQ_RG_LIST_MARK right after the CRC's
                         digits (request +8, WQ_REQ_RG_LIST): the host then writes what it
                         looked up as a RALIST block at RALOOK (below) before this answer, at
                         EVERY such request (the firmware zeroes the block's magic on its own):
                         the rows, or the header alone with the status that says why there are
                         none; and its line begins with "Start:" when a block with rows is in
                         place.  The menu's list window (START on the game info screen) sends
                         the request itself and reads RALOOK once the final answer of its seq
                         is there: it does not wait for the line.  The firmware zeroes +52 of
                         the answer at every game load: an answer of before a game is old.
                         A ROM the GameDB does not know by its CRC32 (a hack, a translation: a
                         404 ra_unknown_rom) is looked up by its RetroAchievements hash when
                         GIFILE (below) names the file of that CRC: the host reads the file over
                         the USB (seconds for a big ROM), keeps the hash for the next time and
                         asks again with it.  While it does, it writes the BUSY answer again with
                         +62 (WQ_A_RG_TICK) moved: a menu that waits counts its time limit from
                         the last tick it saw (an older host leaves +62 at 0).
                         FAIL at once for a
                         payload that is not a CRC or while a game runs.  The LED and cloud fields
                         (+88 on) are there as in any answer.
   The answers to the BSX ops (like a scan's) do not carry the LED and cloud fields.  From +51 on,
   for BSX_STATUS and BSX_SET:
     +51    1  0
     +52    1  'B' (WQ_A_BSX_MAGIC): a host that knows the BSX ops (an older one answers FAIL
               without it)
     +53    1  WQ_A_BSX_FLAGS     WQ_BSXF_*: the module is on, the local copy is on, the chosen
                                  source has a broadcast on the air now, the choice waits for the
                                  Town session to end, the local copy is being made, the last one
                                  failed, the host has the download speed setting (and wrote its
                                  row's text in LINKTXT, below, before this answer), that speed is
                                  "original"
     +54    1  WQ_A_BSX_GEN       the list's generation (moves when its transmissions change)
     +55    1  WQ_A_BSX_N         transmissions in the list (0..WQ_A_BSX_NMAX); WQ_BSX_NOLIST = none
                                  heard yet
     +56    1  WQ_A_BSX_SEL       the chosen source: an index into the list (an empty choice is the
                                  default transmission), WQ_BSX_CARD, or WQ_BSX_NOLIST (a
                                  transmission the list does not have)
     +57    1  WQ_A_BSX_MSG       why nothing is on the air (WQ_BSXF_ONLINE clear): WQ_BSX_MSG_*
     +58    1  WQ_A_BSX_KDONE     the local copy's data-groups done, +59 WQ_A_BSX_KTOTAL of them
                                  (255 at most each)
     +60   28  0
     +88  168  WQ_A_BSX_LIST      WQ_A_BSX_NMAX entries of WQ_A_BSX_ENT (21) B: +0 WQ_BSXT_*, +1 its
                                  name, ASCII ('?' for what is not), NUL-terminated (20 at most)
     +256   6  0
   and for BSX_SCHED:
     +51    1  0
     +52    1  'S' (WQ_A_BSX_MAGIC)
     +53    1  WQ_A_SC_STATE      WQ_SC_*
     +54    1  WQ_A_SC_N          entries (0..WQ_SC_MAX), sorted by start
     +55    1  WQ_A_SC_PAGE       the page these are (WQ_SC_PER of them each)
     +56   11  WQ_A_SC_DAY        the day, "YYYY-MM-DD", NUL-terminated
     +67   21  WQ_A_SC_NAME       the transmission's name, ASCII, NUL-terminated
     +88  168  WQ_A_SC_LIST       WQ_SC_PER entries of WQ_SC_ENT (42) B: +0 WQ_SCF_*, +1 start hour,
                                  +2 start minute, +3 end hour, +4 end minute (BCD, the cart's local
                                  time), +5 the program's name[21], +26 its building's name[16],
                                  ASCII, NUL-terminated
   The firmware updates (a host that answers them; an older one answers FAIL without the 'F'):
     WIFI_OP_FW_STATUS   what the host knows of the two updates: the cartridge's firmware (the
                         latest sd2snes+ release, written to /sd2snes on the card) and the host's
                         own.  Request +0 (WQ_REQ_FW_CHECK) = 1: look for them first (BUSY, then
                         the answer with the same seq once both looks ended, 40 s at most);
                         otherwise OK at once.  Without a network the answer says so
                         (WQ_FWF_NONET) and nothing is looked for.
     WIFI_OP_FW_INSTALL  install one: request +0 (WQ_REQ_FW_WHAT) WQ_FW_CART or WQ_FW_HOST.
                         BUSY at once, then more BUSY answers with the same seq as it goes (the
                         state and the percentage below; a reader may take them from a BUSY
                         answer of this op, a byte at a time), then OK or FAIL with
                         WQ_A_FW_ERR.  The cartridge's install holds the USB port for minutes:
                         the menu sends nothing (no command to the firmware either, which is busy
                         writing the files) until the final answer; OK = the files are in place
                         and take effect at the console's next power-on (the bootloader flashes
                         the new firmware, the menu is read again).  The host's: OK when its new
                         image is in place, and the host restarts a second or two later (its area
                         comes back with the new version text).  A refusal (WQ_FWE_RADIO, BUSY,
                         NONET, NOUPD) is FAIL at once.
   Their answers (like a scan's) do not carry the LED and cloud fields.  From +51 on:
     +51    1  0
     +52    1  'F' (WQ_A_FW_MAGIC)
     +53    1  WQ_A_FW_CST        the cartridge's update: WQ_FWS_*
     +54    1  WQ_A_FW_CPCT       its percentage (0..100) while it installs
     +55    1  WQ_A_FW_HST        the host's own: WQ_FWS_*
     +56    1  WQ_A_FW_HPCT       its percentage
     +57    1  WQ_A_FW_FLAGS      WQ_FWF_*
     +58    1  WQ_A_FW_ERR        why an install failed (FAIL): WQ_FWE_*
     +59    1  WQ_A_FW_TICK       moves at every answer (an install's BUSY answers say the same thing for a
                                  while: the tick tells a live one from a stalled one)
     +60   20  WQ_A_FW_CINST      the cartridge's version as the host shows it ("2.19b8": the part after
                                  "-br-" of a release; a development build's version as it is), ASCII,
                                  NUL-terminated; empty = the host has not read it
     +80   20  WQ_A_FW_CLAT       the latest release, the same form; empty = not known
     +100  12  WQ_A_FW_HLAT       the host's latest version ("0.19.0"); empty = not known (the running
                                  one is the version text at +262)
     +112  32  WQ_A_FW_FILE       while the cartridge's install writes: the file, after "/sd2snes/"
     +144 118  0
   The legend of the host's LED (a host that names the row, below):
     WIFI_OP_LED_LEGEND  what each color of the host's LED means, as lines of text for the
                         schedule's screen: the request and the answer are WIFI_OP_BSX_SCHED's
                         (+0 the page; the 'S' at +52, WQ_A_SC_STATE WQ_SC_OK, WQ_A_SC_N lines,
                         WQ_SC_PER a page), always OK at once.  Each entry is a line: +0
                         WQ_SCF_TEXT | the text palette of the menu it is printed in
                         (WQ_SCF_PAL), +1 its text, WQ_SC_TEXT_LEN (41) B, in the menu font's
                         codes (ASCII and the accents' tiles), NUL-terminated when shorter.  The
                         language is the one the menu said last (WQ_REQ_LANG).  A line may carry
                         a color of its own, the LED's: with WQ_SCF_RGB its text ends in a NUL at
                         +39 at the latest and +40 (WQ_SC_E_RGB) is the color, BGR555, low byte
                         first; a menu that knows the flag shows the line in that color and an
                         older one in the palette of the low bits.  WQ_SCF_CYCLE with it: the
                         color goes round the hues (the LED's rainbow) and +40 is one of them.
                         A colored line is never right under another one.
   A menu that knows the legend puts WQ_LANG_MARK | its language (CFG language: 0 English,
   1 Portuguese, ...) in the first payload byte of its WIFI_OP_STATUS requests (WQ_REQ_LANG); any
   other value there is what an older menu left behind and says nothing.  A host that has a
   legend answers every WIFI_OP_STATUS with the row that opens it, in that language and in the
   menu font's codes (an older host leaves zeroes: no row):
     +53   35  WQ_A_LG_DESC     the row's description, NUL-terminated
     +248  14  WQ_A_LG_LABEL    the row's text, with the ellipsis of a row that opens a screen;
                                NUL-terminated when shorter; empty = no legend
   LINKTXT.  SRAM_LINKTXT_ADDR ($FF4580), LINKTXT_SIZE (192) B, BSRAM: the text of menu rows the
   host names, so the menu holds no string for them.  The host is the only writer; the menu
   prints the fields where they are; the firmware never touches the block.  Text is in the menu
   font's codes (ASCII and the accents' tiles), NUL-terminated, in the language the menu said
   last (WQ_REQ_LANG; English for one the host has no text in).
     +0    48  LT_BSXSPD_ROW   the Satellaview submenu's download speed row, "<label> <value>",
                               the value padded with spaces to the widest one (the menu prints
                               the row again over itself after a change)
     +48  144  LT_BSXSPD_DESC  its description (the menu wraps it)
   A host that says WQ_BSXF_SPEED writes both before every BSX_STATUS / BSX_SET answer, so they
   say the speed that answer's flags say; a menu shows the row only with that flag.
   WQ_FWS_IDLE = nothing to install (or not looked for yet: see the versions), CHECKING, AVAILABLE
   (an install would change something: a newer version, or a release over a development build),
   DOWNLOADING, WRITING (the cartridge's files put in place; the host's image checked and made the
   boot one), DONE (installed), RESTART (the host restarts now), ERROR (the last look or install
   failed).

   RA_SFX.  SRAM_RA_SFX_ADDR ($FF43F8), RA_SFX_SIZE (8) B, BSRAM: the sound the console plays
   when the host saw a RetroAchievements unlock.  The host notices the unlock (it evaluates the
   game's frames); the cartridge plays a short sound through the DAC of the MSU-1 (the menu's
   sound-effect fetcher, msu1.c game_sfx_play), with the game running and its own audio going on:
   the DAC adds to the console's sound, nothing of the game's is cut.  A firmware that does it
   says so with NB_CAP_RA_SFX in NETBLK +24.  Two writers, by byte:
     +0    1  RS_REQ    host: +1 for every unlock (or burst of unlocks) to announce; the host
                        reads it back and writes it plus one (it is the only writer), wraps
     +1    1  RS_KIND   host: 0 (reserved for the kind of event; the firmware plays one sound)
     +2    1  RS_DONE   firmware: the RS_REQ it handled last
     +3    1  RS_RES    firmware: what it did with it, RS_R_*
     +4    4  reserved, 0
   The firmware zeroes the block once per boot (netblk_init) and, at every game start, makes
   RS_DONE = RS_REQ with RS_RES 0 (a request from before the game is not played).  In a game it
   looks at RS_REQ about every 100 ms, in both game loops (the MSU-1 one only answers): RS_REQ
   != RS_DONE = a request; RS_DONE is written with RS_RES, so a host that reads RS_DONE == what
   it wrote has its answer.  Requests closer than that make one sound.  The rules, in order:
     RS_R_OFF     the setting is off (CFG.ra_sound, YAML RetroAchievementsSound, Settings >
                  Link > RetroAchievements > Unlock sound; default on)
     RS_R_MSU1    an MSU-1 game: it owns the DAC, its music is never cut
     RS_R_RADIO   an internet radio session holds the DAC (the SoundLink in the BS-X Town)
     RS_R_CORE    the game runs on a core without the fetcher (every chip core: DSP, SA-1, GSU,
                  CX4, S-DD1, ...; the other consoles)
     RS_R_MUTE    the MSU-1 volume register is 0 (only the SNES writes it, and a configuration of
                  the FPGA zeroes it: the menu's NMI sets it while FEAT_MSU1 is on, which
                  netblk_menu turns on with the setting; a game on a core loaded since then has 0)
     RS_R_NOFILE  /sd2snes/sfx_achievement.pcm is missing or is not an MSU-1 PCM that fits
     RS_R_PLAYED  played
   The sound is an MSU-1 PCM file (44.1 kHz, 16-bit stereo, L == R keeps half the PSRAM on a core
   that plays mono bodies), loaded at the first request of a game into the menu's sound-effect
   window (SRAM_MENU_SFX_ADDR, idle in a game: memmap.h) and played from there by the FPGA.

   RALOOK.  SRAM_RALOOK_ADDR ($EE0000), one bank, PSRAM: the list of a game LOOKED UP for the menu's
   game info screen (WIFI_OP_RA_GAME with WQ_RG_LIST_MARK), in RALIST's layout below, with source
   RL_SRC_LOOKUP (2) and, at +24, the key the lookup was asked with: the ROM's CRC32, which the menu
   checks against the game on screen.  Valid in MENU mode only (in a game the bank is save RAM): the
   host writes it only for such a request, at every one, magic first zeroed and written last, and the
   firmware zeroes the magic at boot and at every game load.  A lookup without rows is the header
   alone with its status (RL_ST_*: no set, no connection, ...); a host from before that (0.20.0) writes
   no block then, which the menu reads as "no achievements".  The firmware never reads it.
   GIFILE.  SRAM_GIFILE_ADDR ($FF5E00), GIFILE_SIZE (272) B, BSRAM: the file of the CRC32 the game
   info screen shows (and that SNES_CMD_LINK_GAME computes), for the host's WIFI_OP_RA_GAME.  The
   firmware writes it in MENU mode, in one write, whenever GI_CRC goes ready (a sum just made, or one
   taken from its cache): +0 GI_CRC's 12 bytes as they are (the 8 hex digits, NUL, the state
   GF_READY (2), 'C','R'), +16 (GF_PATH) the file's whole path on the card, NUL-terminated (the ROM
   itself: a list entry's patch tag cut, an MSU-1 folder's ROM).  It is the file of the last CRC
   made, not of the screen shown: a host takes the path only when +0..+7 are the digits it was asked
   about, +9 is GF_READY and +10 'C','R'.  An older firmware leaves the bytes as they were (zeros, or
   anything): no such match, and the host looks the game up by its CRC32 alone.  The menu never
   reads it.
   RALIST.  SRAM_RALIST_ADDR ($DE0000), RALIST_SIZE (one bank), PSRAM: the RetroAchievements list of
   the game running, published by the HOST (which holds the set and evaluates it) for the in-game
   menu's achievements screen.  Valid in GAME mode only.  A firmware that reserves the bank says so
   with NB_CAP_RA_LIST in NETBLK +24; the firmware never reads the block: it zeroes the magic once
   per boot (netblk_init) and at every game start (netblk_game, before the GAME_START goes out), and
   the in-game menu reads it straight from PSRAM.  The host writes it while NETBLK's mode is game:
   when the game's set is loaded (or a header alone, with its status, when the game has none), at
   every unlock, and when RL_REQ moved (the screen was opened: the measured progress as it is now).
   Every rewrite zeroes the magic first, then writes the block with a new gen, then the magic LAST;
   a reader that finds the magic gone or the gen moved after it drew starts over.  All
   little-endian; text in the menu font's code page, NUL-terminated.
     +0    2  'R','L'        magic, written last
     +2    1  RL_VERSION (1)
     +3    1  source         RL_SRC_GAME (1): the game running
     +4    1  status         RL_ST_OK (1): rows follow; any other value: no list for this game
     +5    1  flags          RL_F_HARDCORE the session is a hardcore one; RL_F_PARTIAL rows were
                             left out (the counts below are still the whole set's)
     +6    2  n              rows
     +8    2  unlocked       achievements unlocked (softcore or hardcore)
     +10   2  unlocked in hardcore
     +12   2  points unlocked
     +14   2  points of the set
     +16   4  the RetroAchievements game id
     +20   2  gen            moves at every rewrite
     +22   2  size           the block's bytes, header included (below 64 KB)
     +24   4  0
     +28   1  RL_REQ         the IN-GAME MENU adds one when its screen opens (the only byte of the
                             block the host does not own; a rewrite puts back the value it read)
     +29   3  0
     +32  48  the game's title
     +80      n rows of RL_ROW (8) B:
              +0  u16  offset of the row's text from the block's start
              +2  u8   state (0 locked, 1 unlocked in softcore, 2 in hardcore) | type << 4
              +3  u8   points (255 = 255 or more)
              +4  u8   measured progress in percent, 255 = not a measured achievement
              +5  u8   the title's length, +6 the description's, +7 the measured text's
              then the text: per row the title, the description and the measured text ("12/50",
              empty = none), each NUL-terminated

   CLOUDIDX.  SRAM_CLOUDIDX_ADDR ($EC0000), CLOUDIDX_SIZE (32 KB), PSRAM: what the cloud holds of
   /sd2snes/saves/ and /sd2snes/states/, published by the HOST so the menu's saves screen can say,
   slot by slot, whether a save has its copy in the cloud.  Valid in menu mode only: in a game the
   bank is save RAM.  The host writes it (VPUT, space SNES) only while NETBLK's mode is menu, the
   entries first and the magic LAST; the firmware zeroes the magic once per boot (netblk_init:
   PSRAM survives a short power cycle) and at every game load, before the game's save RAM goes
   there.  Republished by the host at every NB_EV_MENU_READY, after reading the cloud's list, and
   after its uploads and deletes.  Not paired or the module off: the host zeroes the magic.
   Paired and on but without the cloud's list (not read yet, or the cloud has not answered since
   the host's boot or the pairing): a valid header with n = 0 and CI_F_PARTIAL | CI_F_UNAVAIL;
   once a list came, a cloud that fails later leaves the last good index in place.  Paired with
   an empty cloud: a valid index with n = 0 and no flag.  All little-endian.
     +0    2  'C','I'        magic, written last
     +2    1  CI_VERSION (1)
     +3    1  flags          CI_F_PARTIAL: not everything fit; a file missing from the index
                             may still be in the cloud.  CI_F_UNAVAIL (with CI_F_PARTIAL and
                             n = 0): the cloud's list is not there; every slot is "unknown"
                             (SAVES_CLOUD_UNKNOWN).  A firmware that predates the flag reads
                             a partial index that knows nothing and shows no state.
     +4    2  n              entries, at most CI_MAX (2729)
     +6    2  CI_ENTRY_SIZE (12)
     +8    4  gen            the host adds one at every publication
     +12   4  0
     +16      n entries of 12 B, sorted by h, ascending:
              +0  u32 h      FNV-1a 32 of the file's path on the card: CP1252 as the card names
                             it, with the leading '/', each 'a'..'z' folded to 'A'..'Z' before
                             it is hashed (no other folding); offset basis 0x811c9dc5, prime
                             0x01000193
              +4  u32 size   of the cloud copy
              +8  u16 fdate  FAT date and time of the cloud copy (its mtime, as the card's
              +10 u16 ftime  local time, turned back into FAT fields: 2 s resolution)
   Vectors: "/sd2snes/saves/SU/Super Mario World (USA).srm" 27ba9b32 (the same string in
   capitals too), "/sd2snes/states/SU/Super Mario World (USA)02.state" 4ec1ec1f,
   "/sd2snes/saves/sgb/TE/Tetris.03.srm" b9e91d49, "/sd2snes/saves/PO/Pok\xe9mon.srm" (CP1252
   e acute, not folded) 08404023.
   The firmware takes it as valid only with the magic, version 1, an entry size of 12 and
   n <= CI_MAX, AND the host area's 'H','S' with NB_HS_F_PAIRED; then it compares each slot of
   the saves screen with it (cloudidx.c, SAVES_E_CLOUD in memory.h): the path's hash looked up,
   size, fdate and ftime equal = in the cloud; another entry of that hash = an upload still to
   come.  Two different files of one hash are told apart by size and date.
*/

#ifndef NETBLK_H
#define NETBLK_H

#include <stdint.h>

#define NETBLK_VERSION      2
#define NETBLK_SIZE         512
#define NB_EV_N             8

#define NB_H_MAGIC          0
#define NB_H_VERSION        2
#define NB_H_MODE           3
#define NB_H_SIZE           4
#define NB_H_GFLAGS         6
#define NB_H_EVN            7
#define NB_H_SEQ            8
#define NB_H_CRC            12
#define NB_H_VER_OFF        16
#define NB_H_PATH_OFF       18
#define NB_H_SAVE_OFF       20
#define NB_H_HOST_OFF       22
#define NB_H_CAPS           24        /* v2 */
#define NB_EVQ              32
#define NB_EV_SIZE          8
#define NB_LASTSAVE         96
#define NB_LASTSAVE_LEN     64
#define NB_FWVER            160
#define NB_FWVER_LEN        32
#define NB_PATH             192
#define NB_PATH_LEN         256
#define NB_HOST             448
#define NB_HOST_LEN         64

/* the host area, offsets from NB_HOST */
#define NB_HS_MAGIC         0
#define NB_HS_VER           2
#define NB_HS_FLAGS         3
#define NB_HS_COUNT         4
#define NB_HS_LINKVER       5
#define NB_HS_LINKVER_LEN   10
#define NB_HS_USER          15
#define NB_HS_USER_LEN      32
#define NB_HS_IP            47
#define NB_HS_IP_LEN        16
#define NB_HS_BSX_ACK       63        /* the last NB_EV_BSX_LOAD answered (with NB_HS_F_BSX) */
#define NB_HS_VERSION       1

#define NB_HS_F_WIFI        0x01      /* the host's station is on a network (has an address) */
#define NB_HS_F_PAIRED      0x02      /* the host is paired with a cloud account */
#define NB_HS_F_HC          0x04      /* RetroAchievements hardcore: lock the next game down at load */
#define NB_HS_F_AP          0x08      /* the host's setup access point is up */
#define NB_HS_F_RA          0x10      /* the host's RetroAchievements module is on, with its account connected */
#define NB_HS_F_INET        0x20      /* the host's station has an address and reached the internet (a cloud
                                         heartbeat, RetroAchievements or a probe) in the last 5 minutes */
#define NB_HS_F_BSX         0x40      /* the host plays a Satellaview broadcast: it answers NB_EV_BSX_LOAD */
#define NB_HS_F_RADIO       0x80      /* the host plays internet radio (radio.h): it answers WIFI_OP_RADIO_START */

#define NB_MODE_BOOT        0         /* the firmware booted, or between a game and the menu */
#define NB_MODE_MENU        1
#define NB_MODE_GAME        2

#define NB_GF_PATCHED       0x01      /* an IPS/BPS patch was applied at load */
#define NB_GF_HOOK          0x02      /* the in-game hook is on for this game */
#define NB_GF_NOWRAM        0x04      /* the core has no WRAM mirror (only base and DSP have one) */
#define NB_GF_HARDCORE      0x08      /* RetroAchievements hardcore is in force */
#define NB_GF_RA_OFF        0x10      /* RetroAchievements is off for this game: no capture runs */
#define NB_GF_CRC           0x80      /* +12 holds the ROM's CRC32 */

#define NB_CAP_RA_CFG       0x01      /* the RetroAchievements mode comes from the cartridge's CFG */
#define NB_CAP_RADIO        0x02      /* this firmware serves internet radio (radio.h, SNES_CMD_RADIO) */
#define NB_CAP_RADIO_TOWN   0x04      /* ... and opens a session in the BS-X Town on the host's RH_REQ (radio.h) */
#define NB_CAP_RA_SFX       0x08      /* this firmware plays the unlock sound the host asks for in RA_SFX */
#define NB_CAP_RA_LIST      0x10      /* this firmware keeps RALIST's bank for the host's achievement list */
#define NB_CAP_CLOCK_MANUAL 0x80      /* the user turned "Set clock via Link" off: do not set the cart's clock */

#define NB_EV_MENU_READY    1
#define NB_EV_GAME_START    2
#define NB_EV_GAME_EXIT     3
#define NB_EV_SAVE_WRITTEN  4
#define NB_EV_CFG_CHANGED   5
#define NB_EV_WIFI_REQ      6
#define NB_EV_BSX_LOAD      7         /* a BS-X cart is loading: the host writes the page window, then acks */

#define NB_BSX_WAIT_MS      1500      /* how long a BS-X load waits for the host's ack */
#define NB_HOST_SILENT_MS   10000     /* no USB command for this long in the menu: the host area is cleared */

#define NB_SAVE_SRM         1         /* battery save, slot 1..4 */
#define NB_SAVE_STATE       2         /* savestate, slot 1..4 */
#define NB_SAVE_MPK         3         /* BS-X Memory Pack */
#define NB_SAVE_SLOTB       4         /* Sufami Turbo Slot B battery */
#define NB_SAVE_NES         5         /* NES battery PRG-RAM */

/* WIFI_BLK */
#define WQ_OP               0
#define WQ_SEQ              1
#define WQ_REQ              2
#define WQ_REQ_LEN          160
#define WQ_REQ_SSID         2
#define WQ_REQ_PASS         35
#define WQ_REQ_RA_USER      2         /* RA_LOGIN: the CONNECT's fields */
#define WQ_REQ_RA_PASS      35
#define WQ_ANS_SEQ          162
#define WQ_ANS_STATUS       163
#define WQ_ANS_OP           164
#define WQ_ANS              165
#define WQ_ANS_LEN          272
#define WQ_A_CONN           0         /* answer payload fields (WQ_ANS + ...) */
#define WQ_A_RSSI           1
#define WQ_A_SSID           2
#define WQ_A_IP             35
#define WQ_A_COUNT          51
#define WQ_A_LIST           52
#define WQ_A_ENT            35
#define WQ_A_NMAX           6
#define WQ_A_RA_MAGIC       52        /* RA ops: 'R' */
#define WQ_A_RA_STATE       53
#define WQ_A_RA_USER        54
#define WQ_A_RA_USER_LEN    33
#define WQ_A_RA_LMODE       87
#define WQ_A_RG_MAGIC       52        /* RA_GAME: 'G' */
#define WQ_A_RG_STATUS      53        /* WQ_RG_* */
#define WQ_A_RG_CRC         54        /* the request's 8 hex digits */
#define WQ_A_RG_TEXT        63        /* char[WQ_A_RG_TEXT_LEN], the line, right-aligned */
#define WQ_A_RG_TICK        62        /* RA_GAME's BUSY answers: moves while the host is still at it (a ROM hashed) */
#define WQ_A_RG_TEXT_LEN    25
#define WQ_RG_NONE          0         /* no line for this game */
#define WQ_RG_OK            1
#define WQ_REQ_RG_LIST      10        /* RA_GAME: WQ_RG_LIST_MARK here (after the 8 digits at WQ_REQ) = the menu shows the list */
#define WQ_RG_LIST_MARK     0xA5
_Static_assert(WQ_A_RG_CRC + 8 == WQ_A_RG_TICK && WQ_A_RG_TICK < WQ_A_RG_TEXT, "RA_GAME's tick sits between the digits and the line");
/* GIFILE (SRAM_GIFILE_ADDR): the file of the info screen's CRC32 */
#define GF_DIGITS           0         /* GI_CRC's 12 bytes: the 8 hex digits, NUL, ... */
#define GF_STATE            9         /* ... GF_READY ... */
#define GF_MAGIC            10        /* ... 'C','R' */
#define GF_READY            2
#define GF_PATH             16        /* the file's path, NUL-terminated */
#define GF_PATH_LEN         256       /* with its NUL */
#define GIFILE_SIZE         (GF_PATH + GF_PATH_LEN)
#define WQ_A_LED            88        /* hosts >= 0.7.0, every answer but a scan's: 0 off, 1 on, $FF no driver */
#define WQ_A_CLOUD          89        /* hosts >= 0.8.0, every answer but a scan's: WQ_CLOUD_* */
#define WQ_A_CLOUD_CODE     90        /* char[8] NUL: the pairing code (state WQ_CLOUD_PAIRING) */
#define WQ_A_CLOUD_CODE_LEN 8
#define WQ_A_CLOUD_USER     98        /* char[33] NUL: the account's name, ASCII (state WQ_CLOUD_PAIRED) */
#define WQ_A_CLOUD_USER_LEN 33
#define WQ_A_QR_SIDE        131       /* hosts >= 0.9.0, with a code alive: the QR's side (21/25/29), 0 = none */
#define WQ_A_QR_BITS        132       /* its modules: side rows of (side + 7) / 8 B, bit 7 = leftmost, 1 = dark */
#define WQ_A_QR_BITS_LEN    116
#define WQ_A_VER            262
#define WQ_A_VER_LEN        10
#define WIFI_BLK_SIZE       437
/* the BSX ops (hosts >= 0.18.0) */
#define WQ_REQ_BSX_REFRESH  2         /* BSX_STATUS: 1 = fetch the list again */
#define WQ_REQ_BSX_WHAT     2         /* BSX_SET: WQ_BSX_SET_* */
#define WQ_REQ_BSX_SRC      3         /* an index into the last list, WQ_BSX_CARD */
#define WQ_REQ_BSX_GEN      4         /* that list's WQ_A_BSX_GEN */
#define WQ_REQ_BSX_KEEP     5         /* 0/1 */
#define WQ_REQ_BSX_SPEED    6         /* 0 = fast, 1 = original (WQ_BSXF_SPEED hosts) */
#define WQ_REQ_BSX_PAGE     2         /* BSX_SCHED: the page */
#define WQ_REQ_BSX_FETCH    3         /* 1 = from the GameDB first */
#define WQ_BSX_SET_SRC      0x01
#define WQ_BSX_SET_KEEP     0x02
#define WQ_BSX_SET_SPEED    0x80      /* WQ_BSX_SET_KEEP / _SPEED are the bits of WQ_BSXF_KEEP / _ORIGINAL: the
                                         menu tests the flag with the bit it sends */
#define WQ_A_BSX_MAGIC      52        /* 'B' (STATUS, SET), 'S' (SCHED) */
#define WQ_A_BSX_FLAGS      53
#define WQ_A_BSX_GEN        54
#define WQ_A_BSX_N          55
#define WQ_A_BSX_SEL        56
#define WQ_A_BSX_MSG        57
#define WQ_A_BSX_KDONE      58
#define WQ_A_BSX_KTOTAL     59
#define WQ_A_BSX_LIST       88
#define WQ_A_BSX_ENT        21
#define WQ_A_BSX_NAME_LEN   21        /* with its NUL */
#define WQ_A_BSX_NMAX       8
#define WQ_BSXF_ON          0x01      /* WQ_A_BSX_FLAGS: the host's Satellaview module is on */
#define WQ_BSXF_KEEP        0x02      /* the local copy is on */
#define WQ_BSXF_ONLINE      0x04      /* the chosen source has a broadcast on the air now */
#define WQ_BSXF_PENDING     0x08      /* the choice applies at the next Town start */
#define WQ_BSXF_KBUSY       0x10      /* the local copy is being made */
#define WQ_BSXF_KFAIL       0x20      /* the last local copy failed */
#define WQ_BSXF_SPEED       0x40      /* the host has the download speed setting (WQ_BSX_SET_SPEED, LINKTXT) */
#define WQ_BSXF_ORIGINAL    0x80      /* ... and it is "original"; clear = fast */
#define LINKTXT_SIZE        192       /* LINKTXT (SRAM_LINKTXT_ADDR) */
#define LT_BSXSPD_ROW       0
#define LT_BSXSPD_ROW_LEN   48        /* with its NUL */
#define LT_BSXSPD_DESC      48
#define LT_BSXSPD_DESC_LEN  144       /* with its NUL */
#define WQ_BSXT_ONAIR       0x01      /* a WQ_A_BSX_LIST entry's flags */
#define WQ_BSXT_DEFAULT     0x02
#define WQ_BSX_CARD         0xFD      /* WQ_A_BSX_SEL, WQ_REQ_BSX_SRC: the card */
#define WQ_BSX_NOLIST       0xFF      /* WQ_A_BSX_N: no list yet; WQ_A_BSX_SEL: not in the list */
#define WQ_BSX_MSG_NONE     0         /* WQ_A_BSX_MSG */
#define WQ_BSX_MSG_NOTX     1         /* "none_enabled": no Satellaview transmission at the moment */
#define WQ_BSX_MSG_NOAIR    2         /* "none_on_air": none on the air right now */
#define WQ_BSX_MSG_CARD     3         /* no broadcast in the card's folder */
#define WQ_BSX_MSG_THIS     4         /* this transmission is off the air (others may be on) */
#define WQ_BSX_MSG_OFF      5         /* the host's Satellaview module is off */
#define WQ_A_SC_STATE       53
#define WQ_A_SC_N           54
#define WQ_A_SC_PAGE        55
#define WQ_A_SC_DAY         56
#define WQ_A_SC_DAY_LEN     11
#define WQ_A_SC_NAME        67
#define WQ_A_SC_NAME_LEN    21
#define WQ_A_SC_LIST        88
#define WQ_SC_ENT           42
#define WQ_SC_PER           4         /* entries a page */
#define WQ_SC_MAX           32
#define WQ_SC_E_PNAME       5
#define WQ_SC_E_BNAME       26
#define WQ_SC_PNAME_LEN     21
#define WQ_SC_BNAME_LEN     16
#define WQ_SCF_ONAIR        0x01
#define WQ_SCF_TEXT         0x80      /* LED_LEGEND: the entry is a line of text at +1 */
#define WQ_SCF_PAL          0x07      /* ... printed in this text palette of the menu */
#define WQ_SCF_RGB          0x40      /* ... or, by a menu that knows it, in the color at WQ_SC_E_RGB */
#define WQ_SCF_CYCLE        0x20      /* ... going round the hues */
#define WQ_SC_E_RGB         40        /* BGR555, 2 B: with WQ_SCF_RGB the text ends by +39 */
#define WQ_SC_RGB_TEXT_LEN  39        /* ... with its NUL */
#define WQ_SC_E_TEXT        1
#define WQ_SC_TEXT_LEN      41
#define WQ_REQ_LANG         2         /* STATUS: WQ_LANG_MARK | the menu's language */
#define WQ_LANG_MARK        0xA0
#define WQ_LANG_MASK        0x0F
#define WQ_A_LG_DESC        53        /* STATUS: char[35] NUL, the legend row's description */
#define WQ_A_LG_DESC_LEN    35
#define WQ_A_LG_LABEL       248       /* STATUS: char[14], the legend row's text; empty = none */
#define WQ_A_LG_LABEL_LEN   14
#define WQ_SC_OK            0         /* WQ_A_SC_STATE */
#define WQ_SC_CARD          1         /* the source is the card: no schedule */
#define WQ_SC_NONE          2         /* no schedule for the day */
#define WQ_SC_NONET         3         /* the GameDB did not answer */
#define WQ_SC_NOTX          4         /* no transmission (no list, or one it does not have) */
#define WQ_REQ_FW_CHECK     2         /* FW_STATUS: 1 = look for the updates first */
#define WQ_REQ_FW_WHAT      2         /* FW_INSTALL: WQ_FW_CART or WQ_FW_HOST */
#define WQ_FW_CART          1
#define WQ_FW_HOST          2
#define WQ_A_FW_MAGIC       52        /* 'F' */
#define WQ_A_FW_CST         53
#define WQ_A_FW_CPCT        54
#define WQ_A_FW_HST         55
#define WQ_A_FW_HPCT        56
#define WQ_A_FW_FLAGS       57
#define WQ_A_FW_ERR         58
#define WQ_A_FW_TICK        59
#define WQ_A_FW_CINST       60
#define WQ_A_FW_CLAT        80
#define WQ_A_FW_VERLEN      20        /* CINST, CLAT: with the NUL */
#define WQ_A_FW_HLAT        100
#define WQ_A_FW_HLATLEN     12
#define WQ_A_FW_FILE        112
#define WQ_A_FW_FILELEN     32
#define WQ_FWS_IDLE         0         /* WQ_A_FW_CST / WQ_A_FW_HST */
#define WQ_FWS_CHECKING     1
#define WQ_FWS_AVAILABLE    2
#define WQ_FWS_DOWNLOADING  3
#define WQ_FWS_WRITING      4
#define WQ_FWS_DONE         5
#define WQ_FWS_RESTART      6
#define WQ_FWS_ERROR        7
#define WQ_FWF_CDEV         0x01      /* WQ_A_FW_FLAGS: the cartridge runs a development build */
#define WQ_FWF_NONET        0x02      /* the host is not on a network: nothing can be looked for */
#define WQ_FWF_RADIO        0x04      /* the internet radio plays: no install while it does */
#define WQ_FWE_NONE         0         /* WQ_A_FW_ERR */
#define WQ_FWE_NONET        1         /* not on a network */
#define WQ_FWE_RADIO        2         /* the internet radio plays */
#define WQ_FWE_BUSY         3         /* an update runs already (the host's page started it) */
#define WQ_FWE_NOUPD        4         /* nothing to install */
#define WQ_FWE_DOWNLOAD     5         /* the download failed or was cut */
#define WQ_FWE_WRITE        6         /* the card refused a file */
#define WQ_FWE_IMAGE        7         /* the new version was refused (its check failed) */
#define WQ_FWE_OTHER        8
_Static_assert(WQ_A_FW_FILE + WQ_A_FW_FILELEN <= WQ_A_VER, "the update fields must end before the version text");
_Static_assert(WQ_A_FW_CLAT + WQ_A_FW_VERLEN <= WQ_A_FW_HLAT && WQ_A_FW_HLAT + WQ_A_FW_HLATLEN <= WQ_A_FW_FILE, "the update fields overlap");
_Static_assert(WQ_A_BSX_LIST + WQ_A_BSX_NMAX * WQ_A_BSX_ENT <= WQ_A_VER, "the BSX list must end before the version text");
_Static_assert(WQ_A_SC_LIST + WQ_SC_PER * WQ_SC_ENT <= WQ_A_VER, "a schedule page must end before the version text");
_Static_assert(WQ_A_SC_NAME + WQ_A_SC_NAME_LEN <= WQ_A_SC_LIST, "the schedule's header must end before its list");
_Static_assert(WQ_SC_E_BNAME + WQ_SC_BNAME_LEN == WQ_SC_ENT, "a schedule entry is 42 B");
_Static_assert(WQ_SC_MAX % WQ_SC_PER == 0, "whole pages");
_Static_assert(WQ_SC_E_TEXT + WQ_SC_TEXT_LEN == WQ_SC_ENT, "a legend line fills its entry");
_Static_assert(WQ_A_LG_DESC + WQ_A_LG_DESC_LEN <= WQ_A_LED, "the legend row's description must end before the LED");
_Static_assert(WQ_A_QR_BITS + WQ_A_QR_BITS_LEN <= WQ_A_LG_LABEL && WQ_A_LG_LABEL + WQ_A_LG_LABEL_LEN <= WQ_A_VER,
               "the legend row's text sits between the QR code and the version text");

#define WIFI_OP_NONE        0
#define WIFI_OP_SCAN        1
#define WIFI_OP_STATUS      2
#define WIFI_OP_CONNECT     3
#define WIFI_OP_FORGET      4
#define WIFI_OP_BACKUP      5         /* back the saves up now */
#define WIFI_OP_PAIR        6         /* pair with the cloud account */
#define WIFI_OP_RA_STATUS   7         /* the host's RetroAchievements account */
#define WIFI_OP_RA_LOGIN    8         /* log in with user and password (WQ_REQ_RA_*) */
#define WIFI_OP_RA_LOGOUT   9         /* forget the account */
#define WIFI_OP_BACKUP_DEL  10        /* delete the cloud copy of the file at WQ_REQ (its card path) */
#define WIFI_OP_LED         11        /* the LED off (WQ_REQ+0 = 0) or on (1) */
#define WIFI_OP_UNPAIR      12        /* forget the cloud account */
#define WIFI_OP_RADIO_START 13        /* internet radio on (radio.h): payload +0 = the station, 0xFF = the last one */
#define WIFI_OP_RADIO_STOP  14        /* internet radio off */
#define WIFI_OP_BSX_STATUS  15        /* the Satellaview broadcast: state and transmissions */
#define WIFI_OP_BSX_SET     16        /* the Satellaview choices (WQ_REQ_BSX_*) */
#define WIFI_OP_BSX_SCHED   17        /* a page of the chosen transmission's schedule */
#define WIFI_OP_FW_STATUS   20        /* the firmware updates: what the host knows (WQ_REQ_FW_CHECK = 1: look first) */
#define WIFI_OP_FW_INSTALL  21        /* install one (WQ_REQ_FW_WHAT) */
#define WIFI_OP_LED_LEGEND  22        /* a page of the LED's legend, as WIFI_OP_BSX_SCHED answers */
#define WIFI_OP_RA_GAME     23        /* the game sheet's RetroAchievements line for the ROM whose CRC32 is at WQ_REQ */

#define WIFI_ST_NONE        0         /* nothing answered yet */
#define WIFI_ST_BUSY        1
#define WIFI_ST_OK          2
#define WIFI_ST_FAIL        3         /* this one and every status above it = it did not work */
#define WIFI_ST_AUTH        4         /* CONNECT: the password was refused */
#define WIFI_ST_NONET       5         /* CONNECT: no network by that name in range */
#define WIFI_ST_HOSTBUSY    6         /* the host is busy with another request */
#define WIFI_ST_RA_DENIED   7         /* RA_LOGIN: user or password refused */
#define WIFI_ST_RA_OFF      8         /* RA_LOGIN: the host's RetroAchievements module is off */
#define WIFI_ST_RA_NET      9         /* RA_LOGIN: the RetroAchievements server could not be reached */
#define WIFI_ST_BSX_STALE   10        /* BSX_SET: the list changed since the menu read it */

#define WQ_RA_NOACCT        0         /* WQ_A_RA_STATE */
#define WQ_RA_CONNECTED     1
#define WQ_RA_REFUSED       2
#define WQ_RA_TRYING        3
#define WQ_RA_MODOFF        4

#define WQ_CLOUD_NONE       0         /* WQ_A_CLOUD */
#define WQ_CLOUD_PAIRED     1
#define WQ_CLOUD_PAIRING    2

/* RA_SFX (SRAM_RA_SFX_ADDR) */
#define RA_SFX_SIZE         8
#define RS_REQ              0
#define RS_KIND             1
#define RS_DONE             2
#define RS_RES              3
#define RS_R_NONE           0         /* nothing handled yet in this game */
#define RS_R_PLAYED         1
#define RS_R_OFF            2
#define RS_R_MSU1           3
#define RS_R_RADIO          4
#define RS_R_CORE           5
#define RS_R_MUTE           6
#define RS_R_NOFILE         7

/* CLOUDIDX (SRAM_CLOUDIDX_ADDR) */
/* RALIST (SRAM_RALIST_ADDR) */
#define RALIST_SIZE         0x10000
#define RL_H_MAGIC          0
#define RL_H_GEN            20
#define RL_H_REQ            28

#define CLOUDIDX_SIZE       0x8000
#define CI_H_MAGIC          0
#define CI_H_VERSION        2
#define CI_H_FLAGS          3
#define CI_H_N              4
#define CI_H_ESIZE          6
#define CI_H_GEN            8
#define CI_HDR_SIZE         16
#define CI_VERSION          1
#define CI_F_PARTIAL        0x01
#define CI_F_UNAVAIL        0x02
#define CI_ENTRY_SIZE       12
#define CI_E_H              0
#define CI_E_SIZE           4
#define CI_E_FDATE          8
#define CI_E_FTIME          10
#define CI_MAX              ((CLOUDIDX_SIZE - CI_HDR_SIZE) / CI_ENTRY_SIZE)   /* 2729 */

void netblk_init(void);
void netblk_mode(uint8_t mode, uint8_t type, uint32_t arg);   /* the mode, then the event */
void netblk_event(uint8_t type, uint32_t arg);
void netblk_game(const uint8_t *path);
void netblk_saved(uint8_t kind, uint8_t slot, const char *path);
void netblk_set_flag(uint8_t flag);
uint8_t netblk_current_mode(void);                            /* NB_MODE_*: what the cart runs now */
void netblk_wifi_req(void);
void netblk_menu(void);
void netblk_bsx_wait(void);                                   /* BS-X: the host's page window, bounded */
void netblk_host_watch(void);                                 /* menu loop: clears the area of a host gone quiet */
void netblk_cfg(void);                                        /* SNES_CMD_SAVE_CFG: the caps again, NB_EV_CFG_CHANGED */
void netblk_ra_sfx_game(void);                                /* RA_SFX: a game starts, older requests done */
void netblk_ra_sfx_poll(void);                                /* RA_SFX: both game loops, every turn (~100 ms gate) */
void netblk_ra_sfx_reset(void);                               /* RA_SFX: the console's reset line moved */

#define netblk_exit()  netblk_mode(NB_MODE_BOOT, NB_EV_GAME_EXIT, 0)

#endif
