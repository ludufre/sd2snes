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
     +25   1  caps2                      NB_CAP2_* (v2; 0 from an older firmware), with +24  firmware
     +26   1  state                      NB_ST_* (0 from an older firmware)       firmware
     +27   1  NB_LPMAP_*: the Link Play map of the core this game runs on ("Link Play", THE MAP
              below), with the game flags                                  firmware
     +28   1  caps3                      NB_CAP3_* (0 from an older firmware), with +24  firmware
     +29   1  game flags 2               NB_GF2_* of the game running, with +6 (0 from an
              older firmware): the game SDK (sdk_abi.h)                     firmware
     +30   2  reserved, 0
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
                            for .srm and savestates, 5 for the game's Link Play save
                            <stem>.lp.srm, 0 otherwise); last save = its leaf
     NB_EV_CFG_CHANGED      the menu's SNES_CMD_SAVE_CFG wrote config.yml
     NB_EV_WIFI_REQ         the menu queued a request in WIFI_BLK; arg = op | seq << 8
     NB_EV_BSX_LOAD         a Satellaview cart (mapper 3) is loading from the menu and the host
                            area says NB_HS_F_BSX; arg = the load's number 1..255   memory.c
   The ROM CRC32 is not computed at load (a load streams the file from the card straight into
   PSRAM, and reading it back costs seconds): +12 holds 0 and NB_GF_CRC is off at the
   GAME_START, and the firmware computes it only for a host that asks (LP_F_CRC, "Link Play"
   below), a slice per turn of the game loop, while the game runs.  NB_GF_CRC is then set in
   +6 with no event of its own: a host that asked reads the header until it shows.  A game
   loaded again from the same file (same path, same size, no patch) once its CRC was known
   starts with the value and NB_GF_CRC already in its GAME_START.  NB_GF_HARDCORE,
   NB_GF_RA_OFF and NB_GF_LINKPLAY are decided at the load (ra_snap_reset, cheat.c;
   linkplay_load) and go out with the GAME_START's flags.

   STATE (+26).  NB_ST_LOADING: the menu started a game load (SNES_CMD_LOADROM and its kin, main.c)
   and it is not over yet; mode stays NB_MODE_MENU until the GAME_START, and the flag goes with
   every mode change (netblk_mode) or with the load refused.  The firmware serves no USB while it
   streams the ROM, but it does serve memory commands where the load waits: the question of the
   experimental cores (load_confirm_experimental, up to 10 minutes) and the Satellaview wait
   (netblk_bsx_wait).  A host that moves card files reads it there as a game about to run, not as
   the menu: a file command sent then would only wait for the end of the load (and be dropped
   unanswered once it waited longer than the host would, usbinterface.c usbint_drop_stale).
   NB_ST_XCPEND: this game's identity has a second part, XCCRC (below: Xeno Crisis on map 3) -- wait
   for NB_ST_XCCRC and compare it as NB_H_CRC is compared; without it (every other game, the sa1
   core's included) there is none.  NB_ST_XCCRC: LPX holds it.  This firmware sums XCCRC during the
   load, so the GAME_START comes with both bits or with neither; a host that sees NB_ST_XCPEND alone
   waits.  The two are written with the rest of the byte at every GAME_START.

   XCCRC (LPX, SRAM_LPX_ADDR $FF43E0, +0, 4 B, BSRAM, firmware; with NB_ST_XCCRC).  Xeno Crisis (the
   xc core) runs the cartridge's RP2040 firmware from a dump on the card (xc.h), which NB_H_CRC (the
   128 KB SNES ROM) says nothing of; two consoles of a session must run the same dump and the same
   xc_soc.bin.  A game of the xc core loaded in the mode with the hook (map 3) has, from its
   GAME_START, one CRC32 (the zlib one) of, in this order:
     - /sd2snes/xenocrisis_rp2040.bin from offset 0 for 0xD00000 bytes (the image; the save area at
       0xFF8000 is the user's and stays out);
     - /sd2snes/xc_soc.bin from offset 0x200 for 0x8000 bytes (the replacement bootrom and the
       firmware additions as the load puts them in PSRAM, each padded to 16 KB with 0xFF).
   Both read from the card, never from PSRAM, whose copy the load patches, and differently on the
   two boards (the Mk.II's MK2P table); so two consoles show the same value exactly when they run the
   same files, whatever their boards, and any tool can compute it from the two files.  The dump's
   part is summed during the load (the soft CPU held, before the console runs: some seconds,
   13 MB at the card's speed) and remembered until the power goes, with the file's size, date,
   time, first cluster and a sum of 8 of its sectors: the loads after it (a session's BOOT, the
   next session) read only those 8 sectors and xc_soc.bin.  A load that cannot read the files
   publishes map 0 (no hook).  A host that runs a session of map 3 on the xc core compares XCCRC
   between the two consoles ("Link Play", THE MAP): a different one is a different dump or
   xc_soc.bin.  Zeroed at boot and at every GAME_START, with the rest of LPX:
     +4  LPX_HOOK_RESET  words of the Link Play hook (xc_soc.bin's LPHK) found not as the load wrote
                         them at a session reset, and written again then, the soft CPU held (saturates
                         at 255): something wrote the soft CPU's image after the load
     +5  LPX_HOOK_RUN    1 once a look of the game loop (~100 ms) found them so while the game ran
                         (never written there: the next session reset does), again after each reset
     +6  LPX_XC_RESTARTS soft CPU restarts by a session reset in this load (xc_session_reset, saturates)
     +7  1 reserved, 0
   Diagnostics for a host or a bench: the session goes on either way.

   CAPS3 (+28).  NB_CAP3_LPMAP3: this firmware publishes map 3 (NB_LPMAP_ROMBLOB: the sa1 core in the
   mode, the xc core with the hook of its own xc_soc.bin, XCCRC); a host offers a game of map 3 only
   with it, so that an older firmware is told apart in the menu, before a room (the xc core's file
   on the card can still say no at the load: NB_H_LPMAP 0).  Written with +24, at every menu load and
   SNES_CMD_SAVE_CFG.
   NB_CAP3_FILEKEY: the USB server's CRC opcode (0x10, filecrc.h) takes the key mode (command byte
   FILECRC_C_MODE = FILECRC_MODE_KEY): each path's QUICK KEY (romidx_fmt.h THE QUICK KEY: the CRC-32
   of the body's first 64 KB and of the 64 KB at 128 KB, at most 128 KB read on the cart, never split
   between commands) with its body's size and the header left out.  Without it (an older firmware)
   the byte is not read and the answer is the whole file's CRC-32, which says so with its entries'
   byte 1 at 0: a host asks for keys only with the bit.  A constant of this firmware, with +24.
   NB_CAP3_SDK: this firmware opens the game SDK's mailbox (sdk_abi.h) and writes NB_H_GFLAGS2.
   NB_CAP3_FILEOFF: the USB server's GET and PUT of the FILE space take the flag NB_USB_F_FILEOFF
   (command byte 6) with a big-endian offset at NB_USB_FILEOFF_AT (bytes 248..251; the name stays at
   256): a GET sends the file from the offset (the answer's size is the file's size minus the offset;
   an offset past the end is an error, nothing sent), a PUT opens the file without truncating it
   (created when missing) and writes from the offset, which must not be past the file's size (equal
   appends).  A host moves a big file in pieces with it, serving the rest between them (the game
   SDK's files, sdk_abi.h THE CARD).  Without it the flag is ignored: a GET from byte 0, a PUT that
   rewrites the whole file -- a host sends the flag only with the bit.  A constant, with +24.
   NB_CAP3_FILELEN: with NB_USB_F_FILEOFF a GET of the FILE space takes the command's size (bytes
   252..255, big-endian) as a maximum when it is not 0: the answer's size is the smaller of it and
   the rest of the file, and only that much is sent (a host reads a piece of a big file without
   draining the rest).  0 = to the end, as before.  Without the bit the size is not read and the
   whole rest comes; the answer's size says which, so a host may send it either way.  A constant,
   with +24.
   NB_CAP3_LGPATH: SNES_CMD_LINK_GAME takes LR_WHERE_PATH (the game LR_PATH names, a host's) and answers
   LR_G_MISSING to LR_G_ASK ("Rooms" below).  Without it (an older firmware) +8 = 3 would name the browser's file,
   so a menu sends it only with the bit.  A constant, with +24.
   NB_CAP3_FRIENDS: the menu image loaded last advertises MENU_CAP_FEAT2_FRIENDS (memmap.h, the marker's second
   feature byte): it has the friends' screens, follows LFRIEND and sends ops 40..43 and WQ_RM_RF_INVITE ("Friends
   and finding players" below).  NB_CAP3_MATCH: ... MENU_CAP_FEAT2_MATCH: it has the screens of finding players
   (open rooms, available, the quick match: ops 45 and 46, WQ_RM_RF_PUBLIC, WQ_GBL_MODE_RSEARCH) and takes the
   counts of WIFI_OP_LP_GAMES (WQ_LPGF_COUNTS).  Without them (a block read, an older menu) a host sends no
   invitation, no challenge and no count to the menu.  Written by netblk_menu() from the image just loaded, like
   NB_CAP2_FWCHAN; the last value holds while a game runs.  A firmware that may write either bit also plays
   RA_SFX's RS_KIND 1..4 (below).  +28's eight bits are all taken with them: a later capability goes in a byte of
   its own (+30).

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
   NB_CAP2_FWCHAN (+25): the menu image loaded last advertises MENU_CAP_FEAT_FWCHAN, the row of the
   cartridge's update channel (WIFI_OP_FW_CHAN): the user chooses the channel there, and a host
   that was never told one keeps to the releases.  Without it (a block read, an older menu) the
   user has no way to choose, and such a host offers the betas.  Written by netblk_menu() from
   the image just loaded; the last value holds while a game runs.

   NB_CAP_LINKPLAY: this firmware has the Link Play mode (LPARM, "Link Play" below).
   NB_CAP_ROOM: this firmware keeps LROOM and serves SNES_CMD_LINK_GAME ("Rooms" below).
   CAPS2 (+25, the second byte; +24's eight bits are all taken, and an older firmware leaves the
   reserved byte 0).  NB_CAP2_LPSAVE: the Link Play mode shares a save (LPARM v2: LP_F_SAVE,
   LP_F_KEEP, "Link Play" below).  NB_CAP2_FILECRC: the USB server answers the CRC opcode
   (0x10, filecrc.h): the size and CRC-32 of card files, read on the cart, while the menu runs
   (a game gets the error FILECRC_E_BUSY); a host without it reads the files over the USB.
   NB_CAP2_FONTTXT: the menu image loaded last advertises MENU_CAP_FEAT_FONTTXT: it prints the
   names a host gives it (WQ_A_CLOUD_USER, LR_PEER, WQ_A_GBL_PEER, the WQ_A_BSX_LIST names) in the
   menu font's codes, the
   bytes 0x80..0xF0 included (the accented letters, Cyrillic; the code page of the Ficha's
   transcoder, gameinfo.c gi_font_latin1 / gi_font_cyrillic), so the host sends them so; without
   it (a block read, an older menu) they stay ASCII, as before.  Written by netblk_menu() from the
   image just loaded, like NB_CAP2_FWCHAN.
   Written with +24, at every menu load and SNES_CMD_SAVE_CFG.
   NB_CAP2_LPMAP: this firmware writes NB_H_LPMAP (+27) with every GAME_START ("Link Play", THE MAP
   below); without it (an older firmware) +27 is the reserved 0 and says nothing.  NB_CAP2_LPGSU:
   this board can run a GSU game with the Link Play map (NB_LPMAP_GSU).  On the Mk.III: always (the
   release's fpga_gsu.bi3 has it; a bitstream file says nothing of itself until it is configured, so
   an older fpga_gsu.bi3 on the card shows only at the load, as NB_H_LPMAP = 0, which a host takes as
   WQ_RM_R_CARTFW).  On the Mk.II: only when /sd2snes/fpga_gsulp.bit is on the card (fpga_gsu.bit has
   no room for the map), looked at with the caps, again at every GAME_START and before the event of
   the menu's request of a Link Play room (WIFI_OP_ROOM_SET, WQ_RM_KIND_LINKPLAY) or of the Link Play
   list (WIFI_OP_LP_GAMES) -- a file put on the card while the menu runs counts from there -- and
   never per turn.  NB_CAP2_PAL: the game of a session
   will run at 50 Hz (PAL): what a host tells a room, which refuses two consoles of different video
   standards (WQ_RM_R_VIDEO).  With the SuperCIC in pair mode it is the region of the ROM that
   SNES_CMD_LINK_GAME named (LR_PATH's header, as the load will find it): the mode gives the game the
   video mode "auto", its region, whatever the user chose (VideoModeGame, a game option, back at the
   next load).  Without pair mode it is the console's own standard (PPU2's $213F bit 4, as the menu
   read it at its boot), and only from a menu image that says it reports it (MENU_CAP_FEAT_VIDEO): an
   older menu leaves the bit 0, so a 50 Hz console without pair mode under an older menu reads as a
   60 Hz one (the menu update that brings the reasons 35 and 36 brings MENU_CAP_FEAT_VIDEO too).
   Rewritten with +24, after every command of the menu when it moved, when SNES_CMD_LINK_GAME names
   a game, and before every NB_EV_WIFI_REQ of the menu: a host reading the event reads it as the game
   of the room will run.
   NB_CAP2_RIXPARTS: this firmware's release reads the card's ROM index in parts (romidx_fmt.h: the
   master /sd2snes/romindex.rix and its romindexNNN.rix, through the card module romidx.bin that ships
   with it).  A host writes an index only then: without the bit (an older firmware, whose search
   takes the index of a single file and calls the master "damaged") it refuses the walk with
   WQ_RIX_E_CARTFW and leaves the card as it is.  A constant of this firmware, written with +24.
   +25's eight bits are all taken with it: a later capability goes in a byte of its own (+28).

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

   Link Play.  LPARM, SRAM_LPARM_ADDR ($FF43C0), LPARM_SIZE (32) B, BSRAM: how a host that plays
   a game over the network in lockstep (two consoles fed the same pads, frame by frame, by a
   service the host installs in the game's NMI) asks the cartridge to get out of the way.  A
   firmware that reads it says so with NB_CAP_LINKPLAY.  Two writers, by byte:
     +0    2  'L','P'       host: magic
     +2    1  LPARM_VERSION (2); a later layout only appends, and counts up.  The firmware takes
                            a block of version 1 (the first 8 bytes, a host before the shared
                            save) and reads the bytes from +8 only in one of version 2 or later
     +3    1  flags         host: LP_F_*
     +4    1  LP_FILL       host: the byte the game's save RAM is filled with in the mode
     +5    1  LP_FILL_REQ   host: +1 = fill the save RAM again now (the mode only)
     +6    1  LP_RESULT     host: how its last session ended, for a menu to show; the firmware
                            never reads it
     +7    1  LP_FILL_DONE  firmware: the LP_FILL_REQ it handled last
     +8    4  LP_KEEP_CRC   host (v2): with LP_F_KEEP, the CRC32 of the save RAM as the session
                            started with it
     +12   1  LP_APPLY      host (v2): a request number (never 0): at the console's next reset
                            the window goes to the save RAM first (below)
     +13   3  reserved, 0   host
     +16   1  LP_SV_RES     firmware (v2): what this load did of LP_F_SAVE, LP_SV_*
     +17   1  LP_KEEP_ON    firmware (v2): 1 = the session's save RAM goes to the card at the end
     +18   1  LP_APPLY_DONE firmware (v2): the LP_APPLY it carried out last (0 at every load)
     +19   1  LP_BACKUP     firmware (v2): where the save file the session's RAM replaced was kept
                            (LP_F_BACKUP, LP_BK_*; 0 = no such write yet; LP_BK_OWN from a
                            firmware that keeps the session's save in a file of its own)
     +20   4  LP_SV_LEN     firmware (v2): the game's save RAM in bytes (romprops' RAM size), 0
                            for a game without a battery
     +24   4  LP_SV_CRC     firmware (v2): with LP_SV_STAGED or LP_SV_NOFILE, the CRC32 of the
                            LP_SV_LEN bytes at SRAM_LP_SAVE_ADDR as the load left them
     +28   4  LP_APPLY_CRC  firmware (v2): the CRC32 of the save RAM right after LP_APPLY_DONE's copy
   The firmware writes +16..+31 at every load in the mode, before the game runs (all of them 0
   but LP_SV_LEN out of LP_F_SAVE), and the host never writes them.  A host that arms the block
   for a new load writes its own bytes of v2 (+8..+15) as 0 with the rest.  CRC32: the usual one
   (crc32_init, finalize), over the bytes as they are.
   LP_F_ARM: THE MODE.  Decided at every game load (linkplay_load, load_rom), from the menu, a
   list, autoboot or a USB BOOT alike, and it lasts until the next load: with the block armed
   the game is loaded in Link Play mode and its GAME_START says NB_GF_LINKPLAY.  In the mode,
   and only for that game (CFG holds the game's values as with its game options, so
   config.yml and the next game never see any of it):
     - the in-game hook is off (NB_GF_HOOK clear), whatever EnableIngameHook says, and with it
       savestates, the in-game menu, the gestures and the WRAM cheats; the user's ROM cheats are
       not programmed either.  On a core whose SNESCMD BRAM is 512 bytes the host's service
       takes the cells of the hook's code, so the host installs only after it read the flags;
     - RetroAchievements is off for it (NB_GF_RA_OFF): no capture, no forced hook;
     - the save RAM is NOT read from the card: the cart's RAM is filled with LP_FILL, and again
       whenever LP_FILL_REQ moves (the firmware knows the RAM's size; the host then writes
       whatever else its game wants there).  Nothing the game does to it is ever written to
       the card: no autosave, no save on a reset, on the way back to the menu or on a USB
       BOOT, no Memory Pack, Slot B, NES battery or clock file either.  The user's own save
       file is as it was when the mode began -- unless the host shares a save (LP_F_SAVE,
       LP_F_KEEP below);
     - the mode ends with the game.  The host ends it by clearing LP_F_ARM (or the block): the
       firmware then leaves the game for the menu on its own, as a reset to the menu does
       (GAME_EXIT, MENU_READY), since a game left running would look like a normal one and
       save nothing.  The same when the host goes away: with no USB command at all for
       NB_HOST_SILENT_MS the firmware zeroes the block and leaves the game.  A host that
       wants the menu and its block kept (a rematch) sends MENU_RESET instead.
   The block is looked at about every 100 ms in both game loops (linkplay_poll: one body).
   In the menu a host gone quiet loses the block with its area (netblk_host_watch); the
   firmware zeroes it at every boot.
   A game that already runs enters the mode by being loaded again: the host arms the block and
   sends a USB BOOT of NETBLK's path.  A BOOT that finds a game running first leaves it as a
   reset to the menu does (its save RAM written if it changed, GAME_EXIT), then loads, and the
   new game gets its own GAME_START.
   LP_F_CRC: the host wants NB_GF_CRC / +12 for the game that runs, in the mode or not (above).
   The bytes summed are the ROM image as the load left it in PSRAM, from 0, the file's size
   (of a Game Boy game: the Game Boy ROM file, not the SNES BIOS that runs it)
   without a copier header: the file's own CRC32 unless a patch was applied (NB_GF_PATCHED) or
   something wrote into the image since (ROM cheat codes of a game not in the mode, the host's
   own patches: a host asks before it installs).
   THE SHARED SAVE (v2, NB_CAP2_LPSAVE): the two consoles of a session start from the save of
   ONE card (the room's master's) and the session's save RAM goes back to BOTH cards at the end.
   The firmware does the two ends of it on its own card; the copy between the consoles, and the
   decision to share at all, are the hosts'.
     THE LINK PLAY SAVE: a game's shared save lives in a file of its own on each card,
       <stem>.lp.srm beside the game's battery-save slots (same folder, same key, patch-aware),
       and never in one of the four slots: Link Play never reads a slot but to start that file,
       and never writes one.
     LP_F_SAVE (read at the load, with LP_F_ARM): the game's Link Play save -- or, while the
       card has none, the save of the game's active slot, as a load out of the mode would read
       it (its name, slot and patch): the first session starts from the player's own -- is
       loaded, over a fresh RAM (LP_SV_LEN bytes of $FF, of $00 on the GSU core), into the
       staging window SRAM_LP_SAVE_ADDR instead of the cart's RAM, which gets LP_FILL as above;
       the card itself is only read (a save still at its old place next to the ROM, from a
       firmware of long ago, is not moved: that is LP_SV_ERROR, below).  The game never sees the
       window, and nothing but the host reads or writes it.  LP_SV_RES says what came of it:
       LP_SV_STAGED (a file was there), LP_SV_NOFILE (neither file: the window holds the fresh
       RAM), LP_SV_NOSAVE (nothing staged: no battery RAM, a Sufami Turbo cart, or more RAM than
       LP_SAVE_MAX), LP_SV_ERROR (the card failed, the file was shorter than it said, or the save
       sits at its old place: never taken for "no save").  Firmware from before the Link Play
       save staged the active slot's file and wrote the session's RAM back over it (with
       LP_F_BACKUP below); the bytes a host sees and sends are the same either way.
     LP_APPLY (with LP_F_ARM): the window -- the console's own staged save, or what its host
       wrote there (another console's) -- goes to the save RAM, LP_SV_LEN bytes, at the
       console's next reset, while it is held (snes_reset_held: the USB RESET, a short reset),
       so the game starts from it and nothing of the game before can write over it; then
       LP_APPLY_CRC, then LP_APPLY_DONE = LP_APPLY.  Once per request -- and again at every
       reset until the KEEP is latched, so a reset of the console before the host's own (the
       button) cannot leave the game's writes in.  Every load in the mode clears the host's
       bytes of v2 and the KEEP flag in the block: they can only be a session's before it.
     So the two hosts of a session: the master's reads its window (LP_SV_CRC), the other's
     writes the same bytes into its own window; both ask LP_APPLY and reset their consoles,
     and both find LP_APPLY_CRC = the window's CRC32 before the session's first tick (the two
     RAMs are then the same, bit for bit).  LP_F_KEEP comes only once the session runs: a
     session that never starts writes nothing anywhere.
     LP_F_KEEP (looked at about every 100 ms, with LP_F_ARM; latched): the cart's RAM now holds
       the session's save; when the game is left, by ANY way out (the host clearing LP_F_ARM,
       the host gone silent, a reset to the menu, MENU_RESET, a USB BOOT), the firmware writes
       it to the game's Link Play save as a normal game's reset does its own -- if its CRC32 is no longer
       LP_KEEP_CRC, i.e. if the session changed it.  Only that file: nothing else the mode
       keeps off the card is written.  A look with LP_F_ARM and no LP_F_KEEP takes it back; a
       look at a block without LP_F_ARM (the host ending the session, or gone) keeps what was
       latched.  It is latched only once an LP_APPLY was carried out in this load (the RAM is
       the window's).
     LP_F_BACKUP (latched with LP_F_KEEP; the console whose save the session's replaces, the
       guest's): with the Link Play save there is nothing to keep -- no slot is written -- and
       LP_BACKUP says LP_BK_OWN.  A firmware from before it moved the active slot's file to the
       lowest free slot (LP_BK_SLOT1..), else to "<file>.bak" (LP_BK_BAK), and wrote nothing when
       that failed (LP_BK_FAIL).  LP_KEEP_ON echoes the latch; every load clears it.  The KEEP is latched only
       on a look, so a host that sets it waits for LP_KEEP_ON before it counts on it.

   THE MAP (NB_H_LPMAP, NETBLK +27, with NB_CAP2_LPMAP): how the host's service reaches the game's
   memory while a session runs.  Decided at every game load, in the mode or not, from the core the
   load configured -- for the GSU core, from the core's own answer to the probe (FPGA_CMD_CONFIG_READ,
   group $4C 'L', index 0: $02 = this bitstream has the map; an older one answers 0) -- and written
   before the GAME_START, with its flags:
     NB_LPMAP_NONE  0  the core has no Link Play map (cx4, sdd1, spc7110, the Game Boy and NES
                       cores, gsu3, a GSU core without it; sa1 and xc out of the mode, xc without
                       the hook): a host installs nothing there
     NB_LPMAP_IDENT 1  $2BB2 (bits 1-0: the SNESCMD BRAM, read / write; 3-2: $E0-$EF; 5-4: $F0-$FF)
                       opens those windows to the game, each on PSRAM at its own address: base, dsp,
                       st0011, st0018, sms, a26, bootleg (and the Mk.II's basex, bsx, dspx)
     NB_LPMAP_GSU   2  the GSU core with the map: $2BB2 as above, but bits 5-4 are kept and do nothing
                       ($F0-$FF stays the GSU RAM's mirror); the BRAM's second half, $2C00-$2DFF, is the
                       game's with the cmd bits (a 512-byte BRAM: the same cells as $2A00-$2BFF, so the
                       game never writes $2DB2-$2DFF); and $E0-$EF reads and writes PSRAM $E8-$EF (the
                       core ORs in address bit 19): $E8-$EF is a mirror of $E0-$E7, and what the game
                       sees at $Ex:yyyy is at the USB address $Ex:yyyy | SRAM_LP_WIN_GSU_BIAS ($080000,
                       memmap.h) -- "+ the BIAS" only for $E0-$E7.  The window answers in SlowROM time
                       only (2.68 MHz): a game image that uses it runs its code and data there as SlowROM.
     NB_LPMAP_ROMBLOB 3  the 512-byte BRAM at $2A00-$2BFF to the game, opened by the firmware with
                       FEAT_CMD_UNLOCK in the mode only (the core's own bit, no register: there is
                       no $2BB2 -- cell $1B2 is an ordinary byte -- and no $E0-$EF window); the
                       host's code lives inside the ROM image (USB address = offset in the
                       image), where the game's own mapping shows it to the 65816; the cells
                       $2BAD-$2BB1 ($2DAD-$2DB1 in the host's numbering of the BRAM's second half)
                       are the game's (G and H): no piece over them, and a restore leaves them as
                       the game has them.  Published only for a game loaded in the mode: the sa1
                       core's, and the xc core's when the load applied xc_soc.bin's Link Play hook
                       (its LPHK table: the soft CPU's firmware writes H and arms G at every logic
                       frame) -- without the hook G would never be armed, so the load publishes 0.
                       The copy of the firmware's BRAM a host keeps for its restore ("LPK1" + the
                       512 B) goes to SRAM_LP_KEEP3_ADDR ($EAD000, link_abi.h) on map 3, whatever
                       the core: $E2D000 (maps 1's) is the soft CPU's RAM on the xc core and the
                       BW-RAM of a large sa1 game.  What a host must never write on map 3 (it is the
                       game's, the firmware's or the soft CPU's): on xc, PSRAM $020000-$D27FFF (the
                       soft CPU's image), $E00000-$E4DFFF (the SRAM chip: save area, RP2040 RAM,
                       its USB RAM and register shadow) and so $CC0000 (no shared save); on sa1,
                       the BW-RAM ($E00000 + the game's RAM size) and the I-RAM; on both, the ROM
                       image but the blobs its game image declares (and the patches), and the
                       BRAM but the pieces.  On the xc core the shared save is refused
                       (LP_SV_NOSAVE: the window is inside its flash image), every session reset
                       restarts the soft CPU (snes_reset_held: held, the save area filled with
                       LP_FILL, its RAM zeroed, released) and the game's identity is NB_H_CRC and
                       XCCRC (LPX, with NB_ST_XCPEND / NB_ST_XCCRC).  On the sa1 core the save is
                       shared as on any other.
   Every load of a core with the register (1 or 2) writes $2BB2 = 0 (BRAM cell $1B2) before the console
   leaves reset, whatever a session before left there -- but a combo cart's game (loaded from its base
   ROM's menu) keeps the unlock its base ROM wrote, as before the map.  In the mode the firmware also fixes the GSU's
   speed bit (CFG.gsu_speed = 0, a game option: the next load has the user's again), so that every
   console of a session runs the GSU alike; and on a Mk.II it configures /sd2snes/fpga_gsulp.bit, the
   GSU core with the map and without the in-game hook, in place of fpga_gsu.bit when that file is on
   the card (without it: fpga_gsu.bit, whose probe says what it has).  A host that needs map 2 and
   finds NB_H_LPMAP != 2 after the GAME_START refuses the session with WQ_RM_R_CARTFW (the file on
   the card is older than the firmware), never installs on it.  So does a host that needs map 3 and
   finds NB_H_LPMAP != 3 (an xc_soc.bin without the hook on the card: the two are of one build; or a
   firmware without NB_CAP3_LPMAP3, which the host leaves out before the room already).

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
     +98   33  WQ_A_CLOUD_USER  the account's display name, ASCII ('?' for what is not) -- the
                                menu font's codes with NB_CAP2_FONTTXT --, NUL-terminated; empty
                                but in state 1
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
     WIFI_OP_RESTART     restart the host (a host of version 0.34.0 or later): its power only,
                         everything it keeps (the network, the accounts, the choices) stays.  OK
                         at once, and the host restarts about a second later; it then finds the
                         cartridge again and writes the host area anew, as at any boot.
                         WIFI_ST_HOSTBUSY instead while it writes something a restart would leave
                         half done (its own update or the cartridge's, a save restored from the
                         cloud, a file being moved).
     WIFI_OP_RADIO_START internet radio on (a host with NB_HS_F_RADIO): the request payload's
                         first byte (+2) is the station, 0xFF the one used last.  Answers OK at
                         once, FAIL for a start the host cannot do; the rest is in RADIO_BLK
                         (radio.h), which the firmware has ready before the event goes out.  A
                         station picked from the list (WIFI_OP_RADIO_LIST) comes with block +3
                         (WQ_REQ_RD_LMARK) = WQ_RD_LMARK ($C7) and block +4 (WQ_REQ_RD_LGEN) = the
                         WQ_A_RDL_GEN of the list it was picked from.  Any other value at +3 (an
                         older menu leaves there whatever its last request had, never $C7) = no
                         list: the index is taken as it always was.  With the mark and a
                         generation that is not the host's list's any more, the host does NOT play
                         that index: it answers FAIL with WIFI_ST_RDL_STALE and the 'T' answer of
                         a RADIO_LIST page 0 (the new list), and goes on with the station it played
                         (it serves the session the firmware opened for the start, RH_GEN and all,
                         with RH_SEL that station's place in the new list); the menu asks the list
                         again, once, and shows it.  The same generation: OK, as today.
     WIFI_OP_RADIO_STOP  internet radio off; answers OK.
     WIFI_OP_RADIO_LIST  the radio's stations, a page at a time, for the menu's list (a host that
                         answers it says so with LR_HC_RADIOLIST in LROOM's LR_HCAPS; the menu then
                         shows "A: Stations" on its radio screen, and "A: Next station" with any
                         other host, as it always did).  Request (offsets in the block, the
                         BSX_SCHED's layout): +2 (WQ_REQ_RDL_PAGE) the page, the stations
                         page * WQ_RDL_PER on; the rest of the payload is 0.  Answered OK at once
                         from the list a WIFI_OP_RADIO_START would index right now (the user's
                         stations first, in their order, then the GameDB's): no network, no card
                         access (the menu asks while a session plays, so the rule that nothing
                         is read from the card beside a session holds).  Like the BSX ops,
                         without the LED and cloud fields.  From +51 on:
                           +51    1  0
                           +52    1  'T' (WQ_A_RDL_MAGIC), in an OK and in a FAIL alike: a FAIL
                                     without it is a host that does not know the op
                           +53    1  WQ_A_RDL_N: stations in the whole list, 0..WQ_RDL_MAX
                           +54    1  WQ_A_RDL_PAGE: the page these are
                           +55    1  WQ_A_RDL_GEN: the list's generation, 1..255 (never 0): it moves
                                     whenever the list changes (the user's file read again, the
                                     GameDB's list fetched again with a difference); the menu
                                     takes the pages of one list only and starts over on another
                           +56    4  0
                           +60  192  WQ_A_RDL_LIST: WQ_RDL_PER names of WQ_RDL_ENT (32) B, the
                                     station's name as RD_STATION shows it (the menu font's codes
                                     with NB_CAP2_FONTTXT, ASCII and '?' otherwise), NUL-terminated,
                                     31 bytes at most, zero-padded; zero past the list's end
                           +252  10  0
                         FAIL with the 'T' for a page past the list.  The index the menu then
                         sends in WIFI_OP_RADIO_START (payload +0) is the station's place in that
                         list, with the list's mark and generation (WQ_REQ_RD_LMARK, above): a
                         list that changed in between is refused, not played.  Every answer is one
                         VPUT of the answer area (437 B at the most), the radio's 4 KB PUTs keep
                         their pace.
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
     +60    1  WQ_A_BSX_TXT       WQ_BSX_TXT_MARK ('K') when the host wrote the download speed's
                                  row in parts (a request with the mark at WQ_REQ_BSX_TXT, below):
                                  then LT_BSXSPD_ROW holds the row's label alone and +61 / +74 the
                                  names of its two values; 0 = the row as one text (an older host)
     +61   13  WQ_A_BSX_FAST      with the mark: the "fast" value's name, NUL-terminated
     +74   13  WQ_A_BSX_ORIG      ... the "original" one's
     +87    1  0
     +88  168  WQ_A_BSX_LIST      WQ_A_BSX_NMAX entries of WQ_A_BSX_ENT (21) B: +0 WQ_BSXT_*, +1 its
                                  name, ASCII ('?' for what is not; the menu font's codes with
                                  NB_CAP2_FONTTXT), NUL-terminated (20 at most)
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
                                  ASCII, NUL-terminated.  WQ_SCF_ONAIR (bit 0): on the air now
                                  (the menu shows it green).  WQ_SCF_ALLDAY (bit 1): the programme
                                  runs the whole day; the menu shows its own "All day" in the
                                  times' 11 columns and does not read +1..+4.  The host still
                                  writes the programme's real window there (what an older menu
                                  shows).  Bit 7 is clear in a schedule (WQ_SCF_TEXT is the
                                  legend's).
   The firmware updates (a host that answers them; an older one answers FAIL without the 'F'):
     WIFI_OP_FW_STATUS   what the host knows of the two updates: the cartridge's firmware (the
                         latest of its channel, below, written to /sd2snes on the card) and the host's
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
     WIFI_OP_FW_CHAN     choose the channel of the cartridge's update (a host whose answers say
                         WQ_FWF_CHAN; the menu sends it to no other): request +0 (WQ_REQ_FW_CHAN)
                         WQ_FWC_STABLE (releases only) or WQ_FWC_BETA (the betas too: the newest
                         published, a beta or a release).  The host stores it, and when the channel
                         in force changed it forgets the latest it knew and looks again, as
                         FW_STATUS with WQ_REQ_FW_CHECK = 1 does (BUSY, then the answer with the same
                         seq).  FAIL with WQ_FWE_BUSY while an install runs, WQ_FWE_OTHER for another
                         value; either way the answer says the channel in force, and the menu shows
                         that one, never the one it asked for.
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
     +60   20  WQ_A_FW_CINST      the cartridge's version as the host shows it, ASCII, NUL-terminated:
                                  of the older form ("1.11.2-br-3.0b20") the part after "-br-"
                                  ("3.0b20"); of the short form ("3.0b21") as it comes; a development
                                  build's version as it is; empty = the host has not read it.  A host
                                  that reads both forms says WQ_FWF_SHORTVER: the menu installs only
                                  through such a host (one that does not would take a cartridge on the
                                  short form for a development build and offer it a downgrade)
     +80   20  WQ_A_FW_CLAT       the latest of the channel, the same form; empty = not known
     +100  12  WQ_A_FW_HLAT       the host's latest version ("0.19.0"); empty = not known (the running
                                  one is the version text at +262)
     +112  32  WQ_A_FW_FILE       while the cartridge's install writes: the file, after "/sd2snes/"
     +144   1  WQ_A_FW_CHAN       with WQ_FWF_CHAN: the channel of the cartridge's update, WQ_FWC_*
     +145   1  WQ_A_FW_SRC        with WQ_FWF_CHAN: where WQ_A_FW_CLAT came from, WQ_FWSRC_*: the
                                  channel's manifest on the CDN, or GitHub's latest release (no manifest
                                  could be read: a beta channel then knows only the releases)
     +146 116  0
   The Game Boy link cable (a host that answers WIFI_OP_GBL_STATUS with the 'L' at +52; one that
   does not know the op answers FAIL at once with an ordinary status payload, whose +52 is never
   'L').  The host plays a Game Boy game's link cable over the network (the game runs on the
   cartridge's SGB or GBC core and the host reaches its link port over USB); this is where the menu
   chooses how.  The menu asks WIFI_OP_GBL_STATUS before it opens its Link submenu, and the 'L' in
   an OK answer is all that puts the link cable's row there: no version of the host is looked at.
   The request's fields are given here as OFFSETS IN THE BLOCK, the values of their defines (the
   payload starts at block +2, WQ_REQ):
     WIFI_OP_GBL_STATUS  what the host's link cable module is set to and how far it got.  No
                         payload (the menu zeroes it).  Answers OK at once.
     WIFI_OP_GBL_SET     choose the mode: block +2 (WQ_REQ_GBL_MODE) WQ_GBL_MODE_*, and with it
                           WQ_GBL_MODE_OFF      nothing else.
                           WQ_GBL_MODE_LHOST    nothing else: the host listens on the local network
                                                (for an emulator that speaks the same link protocol,
                                                or another host in WQ_GBL_MODE_LCONN).
                           WQ_GBL_MODE_LCONN    block +99 (WQ_REQ_GBL_HOST) char[63]: the other
                                                side's name or address, optionally ":" and a port,
                                                ASCII, NUL-terminated.  Empty = the address the host
                                                has stored (FAIL with WQ_GBL_R_NOHOST when it has
                                                none).
                           WQ_GBL_MODE_RHOST    nothing else: the host asks the relay for a room.
                           WQ_GBL_MODE_RJOIN    block +3 (WQ_REQ_GBL_CODE) char[7]: the room's code,
                                                6 characters of WQ_GBL_CODE_ALPHABET (the menu sends
                                                capitals and nothing else) and a NUL.
                         Every other payload byte is 0.  BUSY at once, then, with the same seq, OK
                         (the mode is in force and stored; the answer says the state, and a
                         room-host's answer brings the room's code) or FAIL with WQ_A_GBL_REASON
                         saying why.  The host answers within 20 s; a Link Play room
                         (WQ_RM_KIND_LINKPLAY, RHOST or RJOIN) within 24 s, the menu's
                         wait being 1500 frames (25 s NTSC).
                         A SET of a mode other than off also turns the host's link cable module on,
                         so WQ_GBL_R_MODOFF is never the answer to a SET (it is a state's reason).
                         A room mode needs the host paired with a cloud account (WQ_GBLF_PAIRED):
                         FAIL with WQ_GBL_R_NOTPAIRED otherwise.
                         After a FAIL the answer's other fields are the state as it is NOW: the
                         mode of before when that was off or a local one (nothing changed); off
                         when it was a room mode (the host leaves the room to try the new one, and
                         its code is gone).
                         A room is CREATED at the SET (its code comes with the OK) but ENTERED when
                         a Game Boy game starts: a room-join's code is only tried then, so a wrong
                         code typed with no game running gets OK and state IDLE, and the refusal
                         (WQ_GBL_R_BADCODE, WQ_GBL_R_FULL, ...) shows in the state once a game runs.
                         The host keeps the mode and the address across its restarts; a room's code
                         is of the session only (a host that lost it reports the mode with an empty
                         code and says why in WQ_A_GBL_REASON).
                         The request's fields sit outside block +35..+98 (WQ_REQ_PASS, which the
                         menu wipes after every request): a request the user gave up on is still
                         read whole.
   Their answers (like a scan's) do not carry the LED and cloud fields.  Offsets in the answer's
   payload (WQ_ANS + ..., as every WQ_A_* define), from +51 on:
     +51    1  0
     +52    1  'L' (WQ_A_GBL_MAGIC)
     +53    1  WQ_A_GBL_MODE      WQ_GBL_MODE_*: the mode in force
     +54    1  WQ_A_GBL_STATE     WQ_GBL_ST_*: OFF (mode off), IDLE (a mode is set and no Game Boy
                                  game runs: the link starts with the game), WAIT (waiting for the
                                  other side: listening, connecting, alone in the room), LINKED,
                                  ERROR (it stopped: the reason says why)
     +55    1  WQ_A_GBL_REASON    WQ_GBL_R_*: why there is no link, or why a GBL_SET failed;
                                  WQ_GBL_R_NONE (0) = nothing to say, which is also what the host
                                  sends for a condition this list has no code for (a guest waiting
                                  for the room's host, a core without a link port); WQ_GBL_R_UNKNOWN
                                  (255) = a reason the host has no code for at all.  With a state
                                  other than ERROR it is a passing condition (the other side left
                                  and may come back, the relay is being tried again).  A reader
                                  shows the reason when there is one and the state otherwise; 255
                                  and any value it does not know read as "not available".
     +56    1  WQ_A_GBL_PORT      the link port of the Game Boy core that runs: WQ_GBL_PORT_*;
                                  WQ_GBL_PORT_UNKNOWN outside a game (the menu never shows it)
     +57    1  WQ_A_GBL_FLAGS     WQ_GBLF_PAIRED: the host is paired, the room modes can be asked for
     +58    7  WQ_A_GBL_CODE      the room's code (the room modes), NUL-terminated; empty = none
     +65   23  0
     +88   63  WQ_A_GBL_HOST      the address of the mode in force, ASCII, NUL-terminated, as the
                                  menu shows it and hands it back: WQ_GBL_MODE_LCONN the other side's
                                  as stored, with ":" and the port only when that is not 8765;
                                  WQ_GBL_MODE_LHOST this host's own address, always with ":" and its
                                  port, what the other side connects to (empty while it is not on a
                                  network); empty in the other modes
     +151  33  WQ_A_GBL_PEER      the other side's name while linked (a room's player, as the relay
                                  names it), ASCII ('?' for what is not; the menu font's codes with
                                  NB_CAP2_FONTTXT), NUL-terminated; empty = not known (a local link
                                  has none)
     +184  78  0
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
   Every answer to a WIFI_OP_STATUS of a host of version 0.26.0 or later (the version text at
   +262) also carries, at +52 (WQ_A_NAT), the type of NAT the host measured on its network, for
   the menu to show in the Wi-Fi row's description:
     +52    1  WQ_A_NAT         WQ_NAT_PRESENT (bit 7): a measurement is there; without it nothing
                                is known and the rest says nothing.  Bits 0-2 (WQ_NAT_TYPE): 1 Open,
                                2 Moderate, 3 Strict, 4 Blocked (WQ_NAT_OPEN..WQ_NAT_BLOCKED; any
                                other value: not known).  Bits 3-4 (WQ_NAT_METHOD, >> WQ_NAT_MSHIFT):
                                how the host opened its port on the router, 0 none, 1 PCP, 2 NAT-PMP,
                                3 UPnP (WQ_NAT_M_*).  Bit 5 (WQ_NAT_CGNAT): the router itself is
                                behind the provider's NAT (carrier-grade).  Bit 6 (WQ_NAT_STALE):
                                the measurement is more than an hour old.
   +52 is free only in that answer: in the others it is a magic ('R', 'G', 'B', 'S', ...) or a
   byte of the scan's list, and an older host leaves 0 there, so a reader takes it only from a
   STATUS answer of that version.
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
   say the speed that answer's flags say; a menu shows the row only with that flag.  A menu that
   shows the row as a label and a value (a value row of its own, the two values' names from the
   answer) puts WQ_BSX_TXT_MARK at request +7 (WQ_REQ_BSX_TXT) of every BSX_STATUS / BSX_SET: a
   host that knows the mark then writes LT_BSXSPD_ROW with the label alone (no value, no padding)
   and answers with the mark at WQ_A_BSX_TXT and the names at WQ_A_BSX_FAST / WQ_A_BSX_ORIG; one
   that does not leaves +60 at 0 and the row as one text, which such a menu shows as before.  A
   request without the mark (an older menu) always gets the row as one text.

   The time zone (a host that says LR_HC_TZ in LROOM's LR_HCAPS).  The host sets the cartridge's
   clock from the network in the zone chosen here: a zone of a list of regions and cities, as the
   IANA names them (America/Sao_Paulo), each with its daylight saving rule, or a fixed offset
   (one set as minutes through the host's own API, an older host's setting).  No zone chosen =
   America/Sao_Paulo, the fixed UTC-3 an older host used; the cartridge's clock follows the offset
   of the moment, so it changes with daylight saving (the host sets it again at the next menu after
   the change).  Both ops answer with the 'Z' at +52; an older host answers FAIL without it.
     WIFI_OP_TZ_LIST     a page of a list: request +2 (WQ_REQ_TZ_REGION) a region's index, its
                         cities, or WQ_TZ_REGIONS, the regions; +3 (WQ_REQ_TZ_PAGE) the page.  OK
                         at once (the list is the host's own, no network).  FAIL with the 'Z' for a
                         region or a page that is not there.
     WIFI_OP_TZ_SET      choose a zone: request +2 (WQ_REQ_TZ_REGION) the region, +3
                         (WQ_REQ_TZ_CITY) the city's index in it, WQ_TZ_FIRST = the region's first
                         city.  Stored by the host; BUSY, then OK with the same seq and the answer of
                         a TZ_LIST of that region's page 0 (the zone in force is the new one).  FAIL
                         with the 'Z' for an index that is not there.
   The answer of both, from +51 on:
     +51    1  0
     +52    1  'Z' (WQ_A_TZ_MAGIC)
     +53    1  WQ_A_TZ_REG        the region of the zone in force; WQ_TZ_NONE for a fixed offset
     +54    1  WQ_A_TZ_CITY       its city's index in the region; WQ_TZ_NONE as above
     +55    1  WQ_A_TZ_N          the names of the list asked, all its pages (WQ_TZ_NMAX at most)
     +56    1  WQ_A_TZ_PAGE       the page answered
     +57    1  WQ_A_TZ_PN         the names in this page
     +58    2  WQ_A_TZ_OFF        the offset in force now, minutes east of UTC, i16, low byte first
                                  (daylight saving included)
     +60   24  WQ_A_TZ_NOW        the zone in force as the menu shows it, ASCII, NUL-terminated:
                                  "America/Sao Paulo" ('_' as a space), "UTC-03:00" for an offset
     +84  176  WQ_A_TZ_NAMES      the page's names, one after the other, each NUL-terminated, ASCII,
                                  '_' as a space, WQ_TZ_NAME_LEN B at most with its NUL; a page holds
                                  the next names that fit (the list's order never changes)
     +260   2  0
   WQ_FWS_IDLE = nothing to install (or not looked for yet: see the versions), CHECKING, AVAILABLE
   (an install would change something: a newer version, or a release over a development build),
   DOWNLOADING, WRITING (the cartridge's files put in place; the host's image checked and made the
   boot one), DONE (installed), RESTART (the host restarts now), ERROR (the last look or install
   failed).

   Rooms.  Two things a host plays over the network go through a room two players share by a
   code: the Game Boy link cable above (kind WQ_RM_KIND_GBLINK) and Link Play (kind
   WQ_RM_KIND_LINKPLAY: LPARM, above).  Both take the menu's requests through the link cable's two
   ops, which are the room ops (WIFI_OP_ROOM_STATUS = WIFI_OP_GBL_STATUS, WIFI_OP_ROOM_SET =
   WIFI_OP_GBL_SET): the same modes, the same code and alphabet, the same answer.  What a room adds
   sits in bytes those ops left zero, so a menu or a host that knows only the link cable goes on
   as it was.  A firmware that keeps LROOM (below) and serves SNES_CMD_LINK_GAME says so with
   NB_CAP_ROOM in NETBLK +24; a host that knows the rooms says so by publishing LROOM, which it
   does only with that bit.
   The request's new fields, OFFSETS IN THE BLOCK like the link cable's:
     +10    1  WQ_REQ_RM_KIND     WQ_RM_KIND_*: whose room.  0, which is what a menu that zeroes
                                  the payload sends, is the link cable.
     +11    1  WQ_REQ_RM_POLICY   WQ_RM_POL_*: how the two sides may reach each other (automatic:
                                  directly when the two networks allow it, through the relay
                                  otherwise; only directly; only through the relay; WQ_RM_POL_ASK, to
                                  a host with LR_HC2_RELAYS: automatic, and the players are asked before
                                  the relay)
     +12    9  WQ_REQ_RM_CRC      Link Play: the CRC32 of the ROM to play, 8 hex digits and a NUL,
                                  GI_CRC's text as SNES_CMD_LINK_GAME left it (the file's bytes
                                  without a copier header).  The host picks the game by it and
                                  answers WQ_RM_R_UNSUPPORTED for one it cannot play.
     +21    1  WQ_REQ_RM_FLAGS    WQ_RM_RF_PATH: LROOM's LR_PATH names the file to start (Link Play;
                                  and the link cable, below: a Game Boy file the host starts once
                                  the other player is in the room)
   They all sit below block +35 (WQ_REQ_PASS), like the code.  WIFI_OP_ROOM_STATUS reads +10 alone
   (the state of that kind's room; also how a menu asks whether the host has the kind).  The local
   modes (WQ_GBL_MODE_LHOST, WQ_GBL_MODE_LCONN) are the link cable's only: with another kind they
   are WQ_GBL_R_BADARG.  A Link Play room is created (WQ_GBL_MODE_RHOST) and entered
   (WQ_GBL_MODE_RJOIN) AT THE SET, in the menu, with no game running: once the two sides agree the
   host arms LPARM and starts LR_PATH with a USB BOOT on both consoles, and when the session ends
   the cartridge is back in the menu on its own (LPARM).
   The answer's new fields, offsets in the payload (the link cable's "+65 23 0" and "+184 78 0"):
     +54        WQ_A_GBL_STATE    two more states: WQ_RM_ST_STARTING (the two sides agreed, the host
                                  is about to start the game; of the Link Play kind, and of a link
                                  cable room asked for with WQ_RM_RF_PATH, below) and
                                  WQ_RM_ST_ENDED (the session is over: the reason says how; of the
                                  Link Play kind only).  For the link cable the state is
                                  the ROOM's (WAIT alone in it, LINKED with the other side there)
                                  whether a Game Boy game runs or not, and IDLE is a mode set with
                                  no room; that no game runs is said by WQ_GBLF_NOGAME.
     +55        WQ_A_GBL_REASON   more reasons, WQ_RM_R_* (15..WQ_RM_R_LAST), of both kinds; a menu shows
                                  its generic "not available" for one past what it knows
     +57        WQ_A_GBL_FLAGS    one more flag, WQ_GBLF_NOGAME: no Game Boy game runs (the link
                                  cable: the room is there and the cable is not plugged yet)
     +65    1  WQ_A_RM_KIND       the kind this answer is about: the request's +10 again.  A host
                                  from before the rooms leaves 0 here whatever was asked, so a menu
                                  takes an answer only when this is the kind it asked for.
     +66    1  WQ_A_RM_PHASE      the host's own finer step inside the state, 0 = nothing to say; a
                                  menu shows a text of its own only for the values it knows
     +67    1  WQ_A_RM_PATH       WQ_RM_PATH_*: how the two sides reach each other
     +68    2  WQ_A_RM_RTT        the round trip between them, ms; 0 = not measured
     +70    1  WQ_A_RM_DELAY      Link Play: the frames of delay the session runs with
     +71    1  WQ_A_RM_SEAT       which player this console is (0 = the one that created the room)
     +72    2  WQ_A_RM_EXPIRES    seconds until a room nobody entered closes; 0 = no limit running
     +74    1  WQ_A_RM_POLICY     WQ_RM_POL_*: the policy in force
     +75    1  WQ_A_RM_KINDS      WQ_RM_KINDS_*: the kinds this host has
     +76    1  WQ_A_RM_GSEATS    WQ_GBL_MODE_RGAME's answer: the game's seats (3..5), 0 = a game of
                                  two; 0 in every other answer
     +77   11  0
     +184  20  WQ_A_RM_PEERHW     what the other side plays on ("sd2snes Mk.III"), ASCII,
                                  NUL-terminated; empty = not known
     +204  58  0
   WQ_RM_R_BUSY: the host has one transport for both kinds, and the room of the OTHER kind holds
   it; the user leaves that room first.
   WQ_RM_R_TIMEOUT: a Link Play room (RHOST or RJOIN) that neither opened nor failed in the
   host's time, with nothing of the network failing on the way (a slow card, a slow DNS, ...);
   the host left it, and the same request again may well work.  WQ_GBL_R_NOINET stays the
   answer when the cloud could not be reached.  A menu from before this reason says "not
   available" for it.
   A link cable room asked for from a Game Boy game's context menu (a host with LR_HC_GBBOOT,
   below) is the link cable's ROOM_SET (kind 0, RHOST or RJOIN) with two fields more: +12 the
   Game Boy ROM's CRC32 (GI_CRC's 8 digits; the host may send it, in small letters, as the room's
   game.rom_crc32, a label the cloud never compares) and +21 WQ_RM_RF_PATH: LR_PATH names the
   .gb / .gbc file the host starts.  The SET is served as ever; the host copies LR_PATH as it
   takes it (a path that is empty or not a .gb / .gbc one: FAIL with WQ_GBL_R_BADARG, no room).
   The first time the room is LINKED after that SET the host publishes WQ_RM_ST_STARTING with
   LR_KIND 0, waits 1.5 s at least (the menu puts its screen out) and starts the file with a USB
   BOOT, as Link Play does.  The path counts once: after the BOOT, or when the room ends or is
   left before it, the host forgets it and the room goes on as any link cable room (WAIT /
   LINKED, NB_GF_GBCORE, Settings > Link).  The other player leaving before the BOOT puts the
   room back to WAIT and the path stays pending.  A BOOT that fails, or no GAME_START with
   NB_GF_GBCORE in 30 s: the room as it is, published, and the path forgotten.  A later SET
   replaces the pending path; OFF drops it.  Without WQ_RM_RF_PATH nothing of this happens.
     WIFI_OP_LP_GAMES    the games the host can play in a Link Play room, as the GameDB lists them
                         (GET /api/link-cloud/v1/play/games), a page of WQ_LPG_PER at a time.  A
                         host that has it says so with LR_HC_LPGAMES in LROOM's LR_HCAPS.
                         Request (offsets in the block, the BSX_SCHED's layout): +2
                         (WQ_REQ_LPG_PAGE) the page, games page * WQ_LPG_PER on; +3
                         (WQ_REQ_LPG_FETCH) = 1: fetch the list from the GameDB first (BUSY, then
                         the answer with the same seq, within 20 s), replacing the host's copy;
                         0: the page of the copy, at once (no copy -- none fetched yet, or the last
                         fetch failed -- does as 1).  The rest of the payload is 0.  The menu asks
                         page 0 with 1 and the next ones, in order, with 0.  Answered OK with a
                         list (which may be empty) or FAIL with the reason, and like the BSX ops
                         without the LED and cloud fields.  From +51 on:
                           +51    1  0
                           +52    1  'P' (WQ_A_LPG_MAGIC), in an OK and in a FAIL alike: a FAIL without
                                     it is a host that does not know the op
                           +53    1  WQ_A_LPG_REASON: 0 with OK; with FAIL, WQ_GBL_R_NONET (no network),
                                     WQ_GBL_R_NOTPAIRED (no device token, or 401), WQ_RM_R_NOTALLOWED
                                     (403 not_allowed, 503 play_disabled), WQ_GBL_R_RATE (429),
                                     WQ_GBL_R_NOINET (no answer, a timeout, TLS, 5xx, not the list) or
                                     WQ_RM_R_UNKNOWN.  A 404 not_found (a GameDB from before the list)
                                     is an empty list, OK
                           +54    1  WQ_A_LPG_N: games in the whole list, 0..WQ_LPG_MAX
                           +55    1  WQ_A_LPG_PAGE: the page these are
                           +56    1  WQ_A_LPG_GEN: the copy's generation, 1..255: +1 at every fetch that
                                     worked, 0 skipped (a reader of several pages takes them only with
                                     page 0's)
                           +57    1  WQ_A_LPG_FLAGS: WQ_LPGF_PARTIAL = the GameDB had more games than
                                     WQ_LPG_MAX (the copy has the first ones of the order below)
                           +58  204  WQ_A_LPG_LIST: WQ_LPG_PER entries of WQ_LPG_ENT (68) B, zero past the
                                     list's end: +0 the game's crc, 8 hex digits in CAPITALS (as GI_CRC
                                     shows a CRC32), no NUL; +8 its name, char[60], NUL-terminated, 59
                                     characters at most, zero-padded
                         The copy is sorted by name (ASCII, small and capital letters alike), a tie
                         by the crc.  The name is the GameDB's, made ASCII by the host: $20..$7E as
                         they are, a Latin letter with a mark as its base letter (e acute -> e,
                         sharp s -> ss, ae / oe ligatures -> ae / oe), the usual typography as its
                         ASCII (quotes, dashes, the ellipsis -> "...", TM), anything else '?', cut
                         at 59 bytes after that; an empty name is the game's key.  The menu shows
                         any byte outside $20..$7E as '?' all the same.
                         THE CARD (a host with a ROM index of this card, /sd2snes/romindex.rix,
                         romidx_fmt.h; WQ_LPGF_CARD in the flags says so): +51 (WQ_A_LPG_CARD)
                         carries, for the page's entries, bit i (WQ_LPG_CARD_ON << i) = entry i of
                         the page is on the card (a file of the index whose CRC32, read on the
                         cart, is the entry's crc) and bit 4 + i (WQ_LPG_CARD_CHK << i) = the host
                         is still looking for entry i (the walk, or files being read by CRC32);
                         WQ_LPGF_CHECKING = some entry of the list is still being looked for, so a
                         menu may ask its pages again later for more bits.  Without WQ_LPGF_CARD
                         (+51 is 0 then) the host knows nothing of the card.  An entry on the card
                         can be played with no file picked: ROOM_SET with WQ_RM_RF_BYCRC (below).
                         The bits are what the host knew when it answered: a card changed since
                         (files moved by a computer) is found out by the room (WQ_RM_R_NOROM).
                         THE COUNTS (a host with LR_HC2_MATCH, to a cartridge that says NB_CAP3_MATCH;
                         WQ_LPGF_COUNTS in the flags says so): each entry's name is cut at 57
                         characters (its NUL at +65 at the latest) and +66 (WQ_LPG_E_NROOMS) is the
                         number of open rooms of that game this console could enter now, +67
                         (WQ_LPG_E_NAVAIL) the number of players available for it (accounts, not
                         consoles), both 255 for 255 or more ("Friends and finding players" below).
                         A snapshot of the host's last look at the cloud: they may change from one
                         answer to the next without the generation moving.  Without the flag the two
                         bytes are the name's zero padding.
   WQ_RM_RF_BYCRC (Link Play rooms, with WQ_LPGF_CARD): the request's WQ_REQ_RM_CRC is an entry of
   the list, and the host starts the file its ROM index has for it instead of LR_PATH (which the
   menu leaves alone: SNES_CMD_LINK_GAME is not sent).  With both flags BYCRC wins.  No file for
   that crc, or one the card does not have any more: FAIL with WQ_RM_R_NOROM at once, no room; the
   host walks the card again.  Everything else of the room is as with WQ_RM_RF_PATH.  A link cable
   room (kind 0) takes it too, with a host that has LR_HC2_FRIENDS or LR_HC2_MATCH, in an invitation
   (RHOST, RJOIN) and in an open room (RJOIN): the host starts the .gb / .gbc its index has for the
   CRC32 once the other player is in, as WQ_RM_RF_PATH starts LR_PATH ("Friends and finding players").
   Rooms of 3 to 5 players (seats).  A Link Play game whose image has S seats (S = 3..5) is played
   in a room of up to S players, a LOBBY: whoever enters takes the first free place of its list,
   and the player who created it (place 0, the master) starts the game once two or more are in.
   A host that keeps lobbies says so with LR_HC2_SEATS in LROOM's LR_HCAPS2; a menu that shows the
   lobby says so with WQ_RM_RF_NMENU in every room request it sends (create, enter, start, the
   game's look): the bit is of the request, so it never goes stale.  A game with seats is played in
   a lobby or in a room of two over the same image ("classic"), the creator's choice: the menu
   first asks the host what the game is (WQ_GBL_MODE_RGAME, below: its seats, from the game's
   image), then offers "a room for 2" and "a room for up to S", and creates the one picked:
   WQ_RM_RF_LOBBY with WQ_RM_RF_NMENU = the lobby, without it the room of two.  One who enters by
   code takes the room's kind (a lobby says LR_NSEATS = S).  Without WQ_RM_RF_NMENU (a menu from
   before the lobby) the host never shows a lobby: it plays a game with seats in a room of two,
   and it leaves a lobby entered by code with WQ_RM_R_CARTFW.  Without LR_HC2_SEATS (a host from
   before the lobby) a menu shows the room of two it always did.
   The game's look: ROOM_SET of the Link Play kind with WQ_GBL_MODE_RGAME and the CRC32 at
   WQ_REQ_RM_CRC (no code).  It opens nothing and leaves nothing: BUSY at once, then OK with
   WQ_A_RM_GSEATS = the seats of the image the cloud has for that ROM (3..5; 0 = a game of two),
   or FAIL with the reason within 16 s (WQ_RM_R_UNSUPPORTED: no image; the network's).  A host
   from before the lobby answers WQ_GBL_R_BADARG, and a menu asks only with LR_HC2_SEATS.
   The look of a list entry (WQ_RM_RF_BYCRC): before its OK a host also writes the card's file for
   that CRC32 -- the one a room would start -- to LROOM's LR_PATH (all 256 bytes, the NUL and zeroes
   after it; the menu leaves LR_PATH alone on that way in) and says so with WQ_GBLF_RIXPATH in
   WQ_A_GBL_FLAGS, so that the menu can have the firmware look at what that file's load needs
   (SNES_CMD_LINK_GAME with LR_WHERE_PATH, NB_CAP3_LGPATH) before any room, as it does for a file it
   picked.  No such file (the index has none, the cart could not read the candidates): no flag, the
   OK as ever (the room's request then fails as it always did).  The flag is of the look's answer
   alone (LR_FLAGS never has it); an older host never sets it and the menu goes on as before.
   Starting: ROOM_SET of the Link Play kind with WQ_GBL_MODE_RSTART (no code; the flags as in the
   room's other requests).  It acts on the room in force and opens no other: BUSY at once, then OK
   once the cloud took the start, or FAIL with the reason within 16 s (WQ_RM_R_FEW: fewer than two
   in; WQ_RM_R_RELAYFAIL, WQ_RM_R_RELAYFULL); the room stays open after a refusal.  No room, a
   room of the other kind or of two, or a console that is not the master: WQ_GBL_R_BADARG.  A host
   from before the lobby answers WQ_GBL_R_BADARG to every RSTART, and a menu offers it only with
   LR_HC2_SEATS.  RSTART and RGAME are modes of the Link Play kind only: the link cable's modes
   still end at WQ_GBL_MODE_LAST.
   LROOM's lobby fields, in the host's part (all zero in a room of two and with no room), and its
   names, after LR_PATH:
     +88   1  LR_NSEATS    S, the game's seats; 0 = a room of two, or none
     +89   1  LR_NSEATED   the places taken in the lobby's list, bit k = place k
     +90   1  LR_NPRES     the players of the session as the master fixed them (bit k = place k);
                           0 before the start
     +91   1  LR_NFLAGS    LR_NF_MASTER this console created the room; LR_NF_STARTED the cloud took
                           the start; LR_NF_CANSTART the master may start (two or more in);
                           LR_NF_FULL S are in
     +92   1  LR_NCUT      the players cut from the session (bit k = place k), at its end
     +93   3  0
     +384 64  LR_NNAMES    LR_NN_MAX entries of LR_NN_ENT (16) B for the OTHER places, in the
                           list's order: +0 the place (0..4; LR_NN_EMPTY = no entry), +1 the name,
                           14 characters at most and a NUL, coded as LR_PEER
   LR_SEAT and the places are positions in the lobby's list, place 0 the master.  The start keeps
   their order, so place k is player k+1 in the game: the number a menu shows in the lobby is the
   player's, and only someone leaving the list before the start moves the ones after.  A menu reads
   LR_NNAMES only with LR_NSEATS nonzero; the firmware zeroes +88 with the host's part when the
   host goes quiet, so it never zeroes +384 then.  The host writes LR_NNAMES in the VPUT of the
   host's part, before it: +384..+447, +5..+95, and +0..+4 last (LR_GEN).
   A lobby's states: WQ_GBL_ST_WAIT in the lobby (LR_NFLAGS says who may start); WAIT with
   LR_NF_STARTED while the players agree through the relay (LR_PHASE the phase "connecting");
   WQ_RM_ST_STARTING once they did (the menu puts its screen out, and the host's BOOT comes 1.5 s
   later at least, as in a room of two); nothing during the session; WQ_RM_ST_ENDED at its end
   (LR_RES_*, LR_NCUT).  A lobby full when one enters by code: WQ_GBL_R_FULL, as a room of two.
   Its own reasons: WQ_RM_R_MASTERLEFT (the master left: the session ended for all),
   WQ_RM_R_DROPPED (this console was cut from the session), WQ_RM_R_FEW (a start with fewer than
   two), WQ_RM_R_LATE (the session started without this console).
   Friends and finding players (a host with LR_HC2_FRIENDS, LR_HC2_MATCH or both; a menu with NB_CAP3_FRIENDS,
   NB_CAP3_MATCH: each side offers a part only when the other says it has it -- a menu never sends ops 40..46,
   WQ_RM_RF_INVITE or WQ_RM_RF_PUBLIC to a host without the bit, which an older host would take as a room by code).
   The cloud owns all of it (friendships, presence, invitations, open rooms, who is available, the search); the
   host caches it and is the menu's only way to it; the firmware keeps the blocks and does nothing else.  The match
   itself is a room as above: an invitation, an open room and a quick match all end in the room of today (the same
   transport, the BOOT by the hosts).  The two halves are switched off separately by the operator's policy,
   LPOL_F_FRIENDS and LPOL_F_MATCH (LPOLICY): a host then refuses their ops with WQ_RM_R_POLICY and a menu greys
   their rows.  A challenge is an invitation to a player who is not a friend: it needs LPOL_F_MATCH alone, and the
   host delivers challenges with LPOL_F_FRIENDS set.
   THE MENU'S CAPS.  A host asks the cloud for this console's invitations (the inbox) only while NB_H_CAPS3 says
   NB_CAP3_FRIENDS (friends' invitations) or NB_CAP3_MATCH (challenges; and only then does it publish this console
   as available), the value of the last menu load holding while a game runs: without the bit the cloud takes the
   console as one that cannot be invited (the inviter is told WQ_RM_R_INVUNAVAIL at once).  A menu with the screens
   also looks at the bits in NB_H_CAPS3: a menu newer than the firmware that loaded it (the window before the power
   cycle that a firmware update needs) finds them 0, and tells the user to restart the console instead.
   EVERY REQUEST of these ops (40..46, 50) and of a room with the flags below has its payload +2..+34 zeroed first, then
   its fields written: a field left from an earlier request (a filter) would count.
   THE LISTS.  Op 40 (WIFI_OP_FR_LIST), op 45 (WIFI_OP_MM_ROOMS) and op 46's list (WQ_MMW_LIST) are paged as
   WIFI_OP_LP_GAMES is, with the same answer: request (ops 40 and 45; op 46's below) +2 the page, +3 = 1: from the
   cloud first (BUSY, then the answer with the same seq within 20 s; a menu asks page 0 with 1 and the next pages,
   in order, with 0; no copy, or a copy of another source or filter, does as 1); answered OK or FAIL with the op's
   magic at +52 in both, +53 the reason (0 with OK), +54 the entries of the whole list (255 at most), +55 the page,
   +56 the copy's generation (1..255, 0 skipped: a reader takes the other pages only with page 0's), +57 flags
   (WQ_LPGF_PARTIAL: the cloud had more than the copy holds), +58 WQ_LPG_PER (3) entries of WQ_LPG_ENT (68) B, zero
   past the list's end.  The host keeps one copy per op and source (WQ_REQ_FR_SRC; op 45 with its two filters).
   THE WINDOWS (op 40 only: the friends and the blocked have no limit in the cloud).  The list is read a window at
   a time: request +14 (WQ_REQ_FRL_WIN) the window, 0 = the first; window w is the entries w x WQ_FRL_WIN_N to
   (w + 1) x WQ_FRL_WIN_N - 1 of the whole list, in the cloud's order, and the pages above are pages of the window
   (+2 page p = the window's entries 3p..3p+2, +54 the entries of THIS window, 0..WQ_FRL_WIN_N).  The host's copy
   is one window: a fetch 0 for another window does as 1.  A host that reads +14 says WQ_LPGF_WIN in every OK of
   op 40, with: +51 (WQ_A_FRL_TOTLO) and +53 (WQ_A_FRL_TOTHI, in an OK only: a FAIL's +53 is its reason) the
   entries of the whole list, u16, 65535 for more; WQ_LPGF_MORE = window w + 1 has entries (a menu offers "more"
   only with it, so a host without windows, which never says it, is never asked for one); WQ_LPGF_PARTIAL = there
   are entries past this window's last one (the next windows, or a window cut short).  A window past the list's
   end (the list shrank) is an OK with no entry and no WQ_LPGF_MORE: a menu then goes back to window 0.  The
   sources WQ_FR_SRC_AVAIL and WQ_FR_SRC_RECENT have one window (window 0 whatever +14 says, never WQ_LPGF_MORE).
   A request without the field (+14 is 0 after the wipe below: an older menu) is window 0, as before.  Op 26 and
   ops 45 and 46 have nothing at +14 (their fields end at +13): a menu may write the window there for every list,
   0 for theirs.
   Like the BSX ops, without the LED and cloud fields.  Names are in the menu font's codes (NB_CAP2_FONTTXT; ASCII
   without it), NUL-terminated and zero-padded.  The other ops (41, 42, 43, and 46 but its list) answer BUSY at once,
   then, with the same seq within 20 s, OK or FAIL with the magic and the reason the same way; their fields end
   before +88 (the LED and cloud fields, which they carry).  A FAIL without the magic is a host that does not know
   the op.  The request's fields are offsets in the block, all below WQ_REQ_PASS.
     WIFI_OP_FR_LIST  'A'  request +4 (WQ_REQ_FR_SRC), +14 (WQ_REQ_FRL_WIN) the window: WQ_FR_SRC_FRIENDS the
                           friends, with no limit, as the cloud orders them, which is stable from one window to
                           the next: the requests this account received, then its friends, then the requests it
                           sent, each by nickname (the presence moves nobody; the invitation to this console is
                           LFRIEND's, the main menu's row), WQ_FR_SRC_AVAIL
                           the players available now with a game in common with this console (best first),
                           WQ_FR_SRC_RECENT the last opponents of public matches, WQ_FR_SRC_BLOCKED the accounts
                           this one blocked (for WQ_FRA_UNBLOCK; the cloud keeps 200 at most).  An entry:
                             +0   4  WQ_FRE_ID     the account's id, u32 LE, never 0
                             +4   1  WQ_FRE_PRES   WQ_FRP_* in bits 0-3; bits 4-5 (WQ_FRP_BARS_SHIFT) the quality
                                                   as WQ_MMRE_BARS (AVAIL only, else 0)
                             +5   1  WQ_FRE_FLAGS  WQ_FREF_*
                             +6  25  WQ_FRE_NICK   the nickname, 24 characters at most
                             +31  8  WQ_FRE_CRC    a game's CRC32, 8 hex digits in capitals, no NUL; zeroes =
                                                   none: AVAIL the best game in common (what a challenge asks
                                                   for), RECENT the last game played together; FRIENDS the game
                                                   the friend plays (a game running, or a match's), the CRC of
                                                   the ROM file as the friend's host knows it, with LFR_C_FRCRC
                                                   in LFRIEND's LFR_CAPS; zeroes and the name alone when the
                                                   cloud does not know it, and always zeroes without the bit
                             +39 29  WQ_FRE_GAME   that game's name, 28 characters at most (FRIENDS: the game the
                                                   friend plays, when the friend shows it)
                           A friend is offline, online, busy, playing (a game runs) or in a match (a seat in a
                           live room); an available player is available or playing (the challenge may wait for
                           the menu); a recent one 0 (not shown) or available; a blocked one 0.  Invisible and
                           blocked accounts are never in the other sources.  WQ_FREF_INVIN says the friend's
                           invitation waits for THIS ACCOUNT: it may be for another console of it (the cloud sends
                           one only to consoles whose card has the game), so a menu offers to accept only with
                           LFRIEND's LFR_INV_PENDING (with LFR_C_INVLIST: an entry of op 50 whose WQ_FRIE_FROM is
                           the friend's WQ_FRE_ID), and otherwise says the invitation is for another console.
     WIFI_OP_FR_FIND  'A'  request +2 (WQ_REQ_FR_NICK) a nickname, char[25] NUL, as typed: ASCII, A-Z a-z 0-9 _ . -
                           (the cloud matches it whole, small and capital letters alike).  OK: +54 (WQ_A_FR_ID)
                           u32 LE the account, +58 (WQ_A_FR_REL) WQ_FRREL_*, +59 (WQ_A_FR_NICK) char[25] the
                           nickname as the cloud writes it.  FAIL WQ_FR_R_NOTFOUND, also for an account that
                           blocked this one.
     WIFI_OP_FR_ACT   'A'  request +2 (WQ_REQ_FR_ACT) WQ_FRA_*, +3 (WQ_REQ_FR_ID) u32 LE: an account (add,
                           accept, refuse, remove, block, unblock) or an invitation (WQ_FRA_INV_REFUSE:
                           LFRIEND's LFR_INV_ID or an op 50 entry's WQ_FRIE_ID; WQ_FRA_INV_CANCEL: 0 = this console's own invitation, which
                           leaving its room also cancels).  OK: +54 WQ_A_FR_ID and +58 WQ_A_FR_REL as they are
                           after it (0 for an invitation).
     WIFI_OP_FR_ME    'A'  request +2 (WQ_REQ_FR_WHAT) WQ_FRW_READ; WQ_FRW_STATE with +3 a WQ_FRST_*;
                           WQ_FRW_SHOWGAME, WQ_FRW_REQOPEN with +3 0 / 1.  OK (to a change: as it is after
                           it): +54 (WQ_A_FR_STATE) WQ_FRST_*, +55 (WQ_A_FR_MEF) WQ_FRMF_*, +56
                           (WQ_A_FR_MENICK) char[25] this account's nickname, +81 (WQ_A_FR_NFRIENDS) its
                           friends, +82 (WQ_A_FR_NREQ) the requests it received and did not answer, both 255 for
                           more; a host with windows also says them whole: +83 (WQ_A_FR_NFRIENDS16) and +85
                           (WQ_A_FR_NREQ16), u16 LE, 65535 for more (0 and 0 from an older host: then +81, +82).
     WIFI_OP_MM_ROOMS 'O'  the open rooms this console could enter now (the cloud lists a room only to a console
                           that would pass the entry: the game on its card, the same image and video standard, no
                           block either way, a seat, the privacy rule), best first.  Request +4
                           (WQ_REQ_MMR_KIND) a kind, WQ_RM_KIND_*, or WQ_MMR_ANYKIND; +5 (WQ_REQ_MMR_CRC)
                           char[9] a game's CRC32 as WQ_REQ_RM_CRC, empty = any.  An entry:
                             +0   4  WQ_MMRE_ID    the room's number in the cloud, u32 LE, never 0: the same for
                                                   the room's whole life and never given to another room, so a
                                                   menu may keep it across lists and searches; the cloud enters
                                                   by it (WQ_RM_RF_PUBLIC), and a number whose room is gone is
                                                   WQ_RM_R_PUBCLOSED, never another room
                             +4   1  WQ_MMRE_KIND  WQ_RM_KIND_*
                             +5   1  WQ_MMRE_BARS  the estimated quality, 1..3 bars; 0 = not known (no relay in
                                                   common: such rooms come last)
                             +6   1  WQ_MMRE_FLAGS WQ_MMRF_*
                             +7   1  WQ_MMRE_SEATS the seats taken in bits 0-3, the room's seats (2..5) in 4-7
                             +8   8  WQ_MMRE_CRC   the game's CRC32, 8 hex digits in capitals, no NUL
                             +16 25  WQ_MMRE_NICK  the nickname of the player who opened it
                             +41 27  WQ_MMRE_GAME  the game's name, 26 characters at most
     WIFI_OP_MM_ME    'M'  this account's choices for finding players.  Request +2 (WQ_REQ_MM_WHAT) WQ_MMW_*,
                           +3 (WQ_REQ_MM_VAL) its value, +4 (WQ_REQ_MM_CRC) char[9] a game's CRC32 as
                           WQ_REQ_RM_CRC (MARK, MOVE), +13 (WQ_REQ_MM_FETCH) 1 = from the cloud first (READ, LIST):
                             WQ_MMW_READ     nothing else
                             WQ_MMW_AVAIL    +3 1 = available, 0 = not (AVAILABLE below)
                             WQ_MMW_MARK     +3 1 = mark the game, 0 = unmark it; a game marked goes last
                             WQ_MMW_MOVE     +3 the game's new place among the marked ones, 1..n
                             WQ_MMW_HIDEIP   +3 1 = this account's public matches always through the relay
                             WQ_MMW_CONSENT  +3 1 = the user accepted the first-time screen, 0 = withdrawn
                             WQ_MMW_LIST     +3 the page, +13 the fetch, as the lists above
                           OK to all but the list (to a change: as it is after it): +54 (WQ_A_MM_FLAGS)
                           WQ_MMF_*, +55 (WQ_A_MM_NMARK) the games marked, +56 (WQ_A_MM_NGAMES) the inventory's
                           games (the Link Play list's games this card has), +57 (WQ_A_MM_LGEN) the list's
                           generation, which moves with every mark and move.  THE LIST is the inventory in a
                           WIFI_OP_LP_GAMES page's layout: the marked games first, in the order of preference,
                           then the others by name; +51 (WQ_A_MML_MARK) bit i = entry i of the page is marked;
                           +56 the list's generation, the same counter as WQ_A_MM_LGEN; +57 WQ_LPGF_PARTIAL and
                           nothing else (no WQ_LPGF_CARD: +51 is not the card's); an entry is +0 the CRC32 (8
                           digits, no NUL), +8 the name char[58], ASCII as the Link Play list's, +66 (WQ_MMLE_POS)
                           its place in the order, 1..n, 0 = not marked, +67 0.  The marks and the order are the
                           account's (one list for the quick match and for being available); a game new on the
                           card comes marked, last.
     WIFI_OP_FR_INVITES 'I'  the invitations and challenges waiting for this console (a host that says LFR_C_INVLIST
                           in LFRIEND's LFR_CAPS): the ones LFRIEND counts (LFR_NINV), the oldest first, so the first
                           is LFRIEND's LFR_INV_*.  Paged as THE LISTS (+2 the page; +3 is not read: the host's copy is
                           the inbox of its last heartbeat, so it answers OK at once, no BUSY), +56 the list's
                           generation, the same counter as LFRIEND's LFR_IGEN, +57 WQ_LPGF_PARTIAL (the cloud had more
                           than WQ_FRI_MAX) and nothing else, no window (+14 is not read).  An entry:
                             +0   4  WQ_FRIE_ID     the invitation's id, u32 LE, never 0: what the accept
                                                    (WQ_REQ_RM_ID) and the refusal (WQ_FRA_INV_REFUSE) carry; a later
                                                    invitation has a greater id
                             +4   1  WQ_FRIE_KIND   its room's kind, WQ_RM_KIND_*
                             +5   1  WQ_FRIE_ORIGIN LFR_ORG_*
                             +6   1  WQ_FRIE_FLAGS  LFR_F_QUIET, LFR_F_RELAY as LFR_FLAGS says them; bits 4-5
                                                    (WQ_FRP_BARS_SHIFT) the estimated quality, 1..3 bars, 0 = not known
                             +7   2  WQ_FRIE_SECS   the seconds left to answer when the page was answered, u16 LE
                             +9   8  WQ_FRIE_CRC    the game's CRC32, 8 hex digits in capitals, no NUL
                             +17  4  WQ_FRIE_FROM   who invites: the account's id, u32 LE (a friend's WQ_FRE_ID)
                             +21 25  WQ_FRIE_NICK   ... its nickname, coded as LR_PEER
                             +46 22  WQ_FRIE_GAME   the game's name, 21 characters at most, coded the same way
                           Every entry is answered as LFRIEND's invitation is (INVITATIONS below: accept, refuse),
                           with its WQ_FRIE_ID, WQ_FRIE_KIND and WQ_FRIE_CRC in place of LFR_INV_*.
   Their reasons (+53), and the rooms' below: the network's (WQ_GBL_R_NONET, WQ_GBL_R_NOTPAIRED, WQ_GBL_R_NOINET,
   WQ_GBL_R_RATE, WQ_GBL_R_BADARG), WQ_RM_R_NOTALLOWED, WQ_RM_R_POLICY, WQ_RM_R_CONSENT (every public thing: op 45,
   op 40 with WQ_FR_SRC_AVAIL, WQ_MMW_AVAIL, open rooms, challenges, the search), WQ_RM_R_INVISIBLE (the account
   is Invisible, WQ_FRST_INVISIBLE: it does nothing public -- WQ_MMW_AVAIL 1, a ROOM_SET with WQ_RM_RF_PUBLIC
   (open, enter), WQ_GBL_MODE_RSEARCH, a challenge -- and a menu says so), WQ_RM_R_UNKNOWN, and the account's
   own WQ_FR_R_* (from WQ_FR_R_FIRST, past every room reason; a room's answer may carry them too).  A menu shows its
   generic "not available" for a number it has no text for.
   INVITATIONS (LR_HC2_FRIENDS; a challenge: LR_HC2_MATCH).  WIFI_OP_ROOM_SET with WQ_RM_RF_INVITE and block +22
   (WQ_REQ_RM_ID) u32 LE.  An invitation opens a room of two, or a lobby with one player invited.
     invite, challenge   WQ_GBL_MODE_RHOST, the kind, the game, WQ_REQ_RM_ID the account (a friend's WQ_FRE_ID; a
                         challenge's WQ_FRE_ID or LR_S_PID).  The game: Link Play, WQ_REQ_RM_CRC with
                         WQ_RM_RF_BYCRC (or WQ_RM_RF_PATH, a file the menu picked); the link cable,
                         WQ_REQ_RM_CRC with WQ_RM_RF_PATH and LR_PATH (the "Link cable..." row of a Game Boy
                         game, as today) or with WQ_RM_RF_BYCRC.  The CRC32 is always there (the cloud looks
                         for the game in the cards of the account invited).  The host opens the room and the
                         cloud the invitation as one thing (a request repeated makes neither twice).  OK once both
                         are there; FAIL at once with WQ_RM_R_INVNOROM (no console of that account online has the
                         game), WQ_RM_R_INVUNAVAIL (offline, Invisible, blocked, not available for that game, a
                         console that cannot be invited: one answer for all of them) or WQ_RM_R_INVEXISTS (an
                         invitation between the two, either way, is alive, or one waits for that account).  Then
                         LROOM shows the room with LR_F_INVITE: WQ_GBL_ST_WAIT, LR_PEER the player invited,
                         LR_EXPIRES the seconds left to answer; an answer and the room goes on as any (the other
                         player in, STARTING and the BOOT, or LINKED for the link cable) or ends in
                         WQ_GBL_ST_ERROR with WQ_RM_R_INVREFUSED, WQ_RM_R_INVEXPIRED, WQ_RM_R_INVUNAVAIL or
                         WQ_RM_R_INVNOROM (the invited console's card no longer had the game).  WQ_GBL_MODE_OFF
                         cancels.
     accept              WQ_GBL_MODE_RJOIN, no code, the kind LFR_INV_KIND, WQ_REQ_RM_CRC = LFR_INV_CRC (and a
                         NUL), WQ_RM_RF_BYCRC (the host starts the card's file for that CRC32: of the link cable
                         kind a .gb / .gbc its index has, as WQ_RM_RF_PATH would start LR_PATH), WQ_REQ_RM_ID =
                         LFR_INV_ID.  Accepting is entering: the cloud seats this console in the same
                         transaction.  FAIL WQ_RM_R_INVGONE (cancelled, expired, taken by another console of the
                         account, its room closed), WQ_RM_R_NOROM, or a room's reason.  Any entry of op 50 is
                         accepted the same way, with its WQ_FRIE_KIND, WQ_FRIE_CRC and WQ_FRIE_ID.
     refuse              WIFI_OP_FR_ACT, WQ_FRA_INV_REFUSE with LFR_INV_ID (or an op 50 entry's WQ_FRIE_ID).
   OPEN ROOMS (LR_HC2_MATCH), of both kinds.  WIFI_OP_ROOM_SET with WQ_RM_RF_PUBLIC:
     open                WQ_GBL_MODE_RHOST: a room without a code (LR_CODE empty, LR_F_PUBLIC) that WIFI_OP_MM_ROOMS
                         lists; a room by code is never listed.  The game as a room by code gives it (Link Play:
                         WQ_REQ_RM_CRC and WQ_RM_RF_BYCRC or WQ_RM_RF_PATH; the link cable: the CRC32 and
                         WQ_RM_RF_PATH from a Game Boy game's row, as today).
     enter               WQ_GBL_MODE_RJOIN, no code, WQ_REQ_RM_ID = WQ_MMRE_ID, the kind WQ_MMRE_KIND,
                         WQ_REQ_RM_CRC = WQ_MMRE_CRC, and WQ_RM_RF_BYCRC (Link Play: always; the link cable: the
                         host starts the .gb / .gbc the index has, FAIL WQ_RM_R_NOROM without one; without the flag
                         it is the link cable's room of today, the player loads the game later).  At once, with no
                         countdown: the room goes on as one entered by code (Link Play: WAIT while the two connect,
                         STARTING, the BOOT; the link cable: LINKED).  FAIL WQ_RM_R_PUBCLOSED (gone, full, no longer
                         for this console), WQ_RM_R_NOCOMMON, WQ_RM_R_CONSENT, WQ_RM_R_RELAYREQ, or a room's reason.
     The one who opened the room sees who came in (LR_PEER) and can only leave (WQ_GBL_MODE_OFF, which closes it); a
     player is never put out.  WQ_RM_RF_INVITE with WQ_RM_RF_PUBLIC is WQ_GBL_R_BADARG.
   THE QUICK MATCH (LR_HC2_MATCH; Link Play only).  WIFI_OP_ROOM_SET with WQ_GBL_MODE_RSEARCH, the Link Play kind,
   WQ_RM_RF_BYCRC (and WQ_RM_RF_NMENU, as always), WQ_REQ_RM_CRC one game's CRC32 or empty (block +12 = 0: every
   game marked), +26 (WQ_REQ_RM_SACT) WQ_RM_SACT_*:
     WQ_RM_SACT_START    start the search (a room or search of this console is left first): BUSY, then OK once
                         the cloud has it, within 16 s, or FAIL (WQ_RM_R_CONSENT; WQ_RM_R_NOCOMMON, no marked game
                         on this card; WQ_FR_R_NICKPEND; WQ_RM_R_POLICY; the network's)
     WQ_RM_SACT_SKIP     in WQ_RM_ST_FOUNDAV or WQ_RM_ST_MATCHED with LR_MODE WQ_GBL_MODE_RSEARCH: not this one:
                         back to looking, never offered that account again in this search: OK at once.  Only the
                         mode, the kind and +26 count (the rest is ignored); with LR_MODE anything else it is
                         WQ_GBL_R_BADARG
   WQ_GBL_MODE_OFF ends it.  The host asks the cloud on its own, at the pace the cloud sets, while the search
   lasts.  LROOM meanwhile, published once a second in these three states (LR_KIND Link Play, LR_MODE
   WQ_GBL_MODE_RSEARCH):
     WQ_RM_ST_SEARCH     looking; LR_S_SECS the seconds since it started; LR_REASON 0, or the reason the last
                         match found failed (below)
     WQ_RM_ST_FOUNDAV    a player available with a game in common: LR_PEER the nickname, LR_S_PID the account,
                         LR_S_CRC / LR_S_GAME the game, LR_S_BARS, LR_S_FLAGS.  Nothing goes out without the
                         user: the challenge (INVITATIONS, WQ_REQ_RM_ID = LR_S_PID, the game LR_S_CRC) ends the
                         search; WQ_RM_SACT_SKIP or OFF otherwise.  The search goes on meanwhile and may turn
                         into WQ_RM_ST_MATCHED: a challenge sent at that moment undoes the pair (the other side
                         goes back to its search), as expected.
     WQ_RM_ST_MATCHED    a match found, starting by itself when LR_EXPIRES (WQ_MM_COUNTDOWN at first) reaches 0:
                         LR_PEER, LR_S_CRC / LR_S_GAME / LR_S_BARS / LR_S_FLAGS.  Either (1) the search entered an
                         open room, or (2) the cloud paired two searches.  The searcher(s) see it with LR_MODE
                         WQ_GBL_MODE_RSEARCH, and B is WQ_RM_SACT_SKIP: (2) both go back to their searches; (1) the
                         searcher leaves and the room is open again for its owner.  The OWNER of the open room of
                         (1), who was not searching, sees WQ_RM_ST_MATCHED too (the nickname, the bars, the
                         countdown) with LR_MODE WQ_GBL_MODE_RHOST: its only key is leaving (WQ_GBL_MODE_OFF,
                         which closes the room).
     WQ_GBL_ST_ERROR     it stopped: LR_REASON
   After the countdown the room goes on by itself (WAIT while the two connect, STARTING, the BOOT), and a searcher's
   LR_MODE stays WQ_GBL_MODE_RSEARCH until the BOOT.  A room or pair reached by the search that fails before the
   BOOT, for any reason of a room (the other side left, the hole that did not open, a slow link, WQ_RM_R_TIMEOUT,
   ...), goes back to WQ_RM_ST_SEARCH with LR_MODE WQ_GBL_MODE_RSEARCH and LR_REASON that reason (for a line of the
   screen, never a popup); the host skips that account by itself.  A match found that the OTHER searcher cancelled in
   its countdown (its WQ_RM_SACT_SKIP) is WQ_RM_R_PEERSKIP there, only in this state (a menu from before this reason
   says "not available" for it).  The search ends in WQ_GBL_ST_ERROR only for a
   reason of the network, the policy, the consent or the account (WQ_FR_R_*), and otherwise with OFF or the BOOT;
   also with another ROOM_SET, a menu load (NB_EV_MENU_READY) or a game start that is not its own BOOT.  It forms
   pairs only; a lobby of 3 to 5 it finds is entered as from the list (no countdown: the lobby above).  LROOM's +384
   holds the LR_S_* fields in the three states (LR_NSEATS is 0 then), and LR_NNAMES in every other.
   THE LINK CABLE (kind 0) has open rooms and invitations, never the search nor the countdown: entering or accepting
   goes to LINKED as a room by code, and the one who opened it can only leave.
   AVAILABLE (WQ_MMW_AVAIL).  While it is on, players who see this account may challenge it (INVITATIONS; LFRIEND
   with LFR_ORG_PUBLIC).  It lasts while this console's heartbeat does (a session of Link Play holds it) and never
   comes back on by itself; two challenges in a row that expire unanswered turn it off in the cloud
   (WQ_MMF_AUTOOFF says so until the next WQ_MMW_AVAIL).  The host keeps the wish in its RAM across a session and
   publishes it again after; its restart forgets it.
     WIFI_OP_ROMIDX      the host's ROM index of the card (/sd2snes/romindex.rix, romidx_fmt.h: the
                         file the menu reads for its search by name, and what the Link Play list's
                         card bits come from).  Request: +2 (WQ_REQ_RIX_CMD) WQ_RIX_CMD_STATUS (0)
                         = how it stands; WQ_RIX_CMD_BUILD (1) = walk the card and write the file
                         again (a walk that runs goes on: no second one); WQ_RIX_CMD_CANCEL (2) =
                         stop a walk (the file on the card stays as it was).  Answered at once, OK
                         (a FAIL without 'I' at +52 is a host that does not know the op), like the
                         BSX ops without the LED and cloud fields.  The walk lists every folder of
                         the card (LS, a folder at a time, only while the menu runs and nothing
                         else holds the cart: a game, the radio, a Link Play session or the link
                         cable pause it) and writes the index in parts as the walk fills them
                         (romidx_fmt.h: one PUT a part, the master last): ~15 to 40 s for 10,000
                         ROMs in 500 folders.  It reads no file of the card for it (no ROM, no game
                         info file).  A cartridge without NB_CAP2_RIXPARTS is refused: BUILD
                         answers OK with WQ_RIX_ST_ERROR and WQ_RIX_E_CARTFW ("update the
                         cartridge's firmware"), nothing walked, nothing written.
                         THE INDEX'S SCREEN.  While the walk lists folders, writes the file or
                         reads CRC32s the cart serves the USB and not the menu (a big folder's LS
                         ~0.25 s, the file's PUT ~1.5 s, a CRC32 seconds), so the walk runs only
                         with the menu parked on its indexing screen, which asks for this op
                         (any command) at least every WQ_RIX_POLL_MS: a host that gets none for
                         WQ_RIX_ATTEND_MS pauses the job (WQ_RIX_ST_PAUSED) and gives it up
                         WQ_RIX_GIVEUP_MS later (WQ_RIX_E_MENU).  The menu sends BUILD and stays
                         on the screen until the state is IDLE or ERROR again (B: CANCEL).  A walk
                         asked for elsewhere (the Link's web page, its API) with the cart in the
                         menu sets LROOM's LR_RIX to LR_RIX_WANT: a menu that knows the screen
                         opens it by itself (from the browser) and asks this op, which starts the
                         walk (LR_RIX_RUN until the job ends); no request within WQ_RIX_WANT_MS
                         (an older menu, or one inside some other screen) = the job is given up
                         with WQ_RIX_E_MENU, and the web page says why.  No walk ever starts on
                         its own (WQ_RIXF_AUTO stays clear).  From +51 on:
                           +51    1  0
                           +52    1  'I' (WQ_A_RIX_MAGIC)
                           +53    1  WQ_A_RIX_REASON: 0; with FAIL (no memory for the walk)
                                     WQ_RM_R_UNKNOWN
                           +54    1  WQ_A_RIX_STATE: WQ_RIX_ST_IDLE, _WALKING, _WRITING, _CHECKING
                                     (files read by CRC32 for the Link Play list), _PAUSED (waits
                                     for the menu, or for the cart), _ERROR (the last walk failed:
                                     WQ_A_RIX_ERR)
                           +55    1  WQ_A_RIX_FLAGS: WQ_RIXF_FILE = the card has an index this host
                                     wrote or read (WQ_A_RIX_GEN); WQ_RIXF_STALE = the host changed
                                     ROM files of the card since (a walk is due); WQ_RIXF_PARTIAL =
                                     the file's walk did not see the whole card (RIX_HF_PARTIAL);
                                     WQ_RIXF_AUTO = the host walks on its own
                           +56    4  WQ_A_RIX_GEN: the file's RIX_H_GEN, 0 = none known
                           +60    4  WQ_A_RIX_FILES: the ROMs in it (walking: found so far)
                           +64    4  WQ_A_RIX_FOLDERS: the folders the walk listed
                           +68    4  WQ_A_RIX_BUILT: the file's RIX_H_BUILT (Unix seconds, 0 = unknown)
                           +72    2  WQ_A_RIX_CRC_DONE, +74 2 WQ_A_RIX_CRC_TOTAL: files read by CRC32
                                     for the Link Play list / to read
                           +76    1  WQ_A_RIX_LP_ON: games of the Link Play list found on the card
                           +77    1  WQ_A_RIX_ERR: the last walk's error, WQ_RIX_E_* (0 = none; a
                                     menu that has no text for a number says the indexing stopped)
                           +78    1  WQ_A_RIX_PCT: the walk's progress, 0..100 (a guess: the folders
                                     listed against the last walk's)
     WIFI_OP_PATCH_LIST  the romhacks and translations the cloud has for a ROM (the GameDB's GET
     WIFI_OP_PATCH_PIC   /api/link-cloud/v1/patches*, with the paired device token or, without
     WIFI_OP_PATCH_GET   pairing, the host's anonymous one), one entry's picture, and installing an
                         entry's patch files next to the ROM.  A host that has them says so with
                         LR_HC_PATCHES in LROOM's LR_HCAPS.  Every answer carries 'X'
                         (WQ_A_PX_MAGIC) at +52, in an OK and in a FAIL alike (a FAIL without it is
                         a host that does not know the op), WQ_A_PX_REASON at +53 (0 with OK, a
                         WQ_PX_R_* with FAIL) and, with WQ_PX_R_RATE / _QUOTA / _BUSY,
                         WQ_A_PX_RETRY (u16, minutes until the cloud takes the request again,
                         rounded up, 0 = unknown) and WQ_A_PX_PAIRHELPS (1 = pairing the Link with
                         an account lifts the limit).  Like the BSX ops, without the LED and cloud
                         fields.  The request's fields are offsets in the block, below WQ_REQ_PASS.
                         Texts the host writes are in the menu font with NB_CAP2_FONTTXT (ralist's
                         transcode), ASCII without it.
                         PATCH_LIST.  Request: +2 (WQ_REQ_PX_CRC) the ROM's CRC32, 8 hex digits in
                         capitals (as GI_CRC), no NUL; +10 (WQ_REQ_PX_FETCH) 1 = ask the cloud
                         (BUSY, then the answer with the same seq within 30 s), 0 = the copy the
                         host holds if it is of this crc (at once; none = as 1); +11
                         (WQ_REQ_PX_LANG) WQ_LANG_MARK | the menu's language, as STATUS; +12
                         (WQ_REQ_PX_CAPS) the sources the menu shows besides Romhack Plaza and
                         romhacking.net: WQ_PX_CAP_SMWC = SMW Central (a menu from before the field
                         sends 0, and the host leaves those entries out of its list);
                         WQ_PX_CAP_FIND = the menu searches and names entries short (to a host
                         that says LR_HC2_PXFIND in LROOM's LR_HCAPS2): +100 (WQ_REQ_PX_Q) is the
                         search, printable ASCII, NUL-terminated within WQ_PX_Q_LEN ("" = the
                         whole list), and every record's PXR_TITLE is the entry's title for a list
                         of this one game (the cloud's "short": no game's name in front, a
                         translation by its language and version) while PXR_VER keeps the
                         version.  With a search the list holds only the entries the cloud finds
                         for it (a cloud that does not search: the ones whose title holds each
                         word), PXL_FLAGS / WQ_A_PX_FLAGS say WQ_PXF_L_FIND, and N = 0 is an
                         OK too (nothing found).  The host's copy (FETCH = 0) is of one search.
                         Without the bit +100 is not read and the titles are the sites' own.
                         Before an
                         OK the host writes the list as the PATCHLIST block (below) with this seq;
                         the answer then has +54 WQ_A_PX_N (u16, entries in the block), +56
                         WQ_A_PX_GEN (the block's), +57 WQ_A_PX_FLAGS (WQ_PXF_L_*), +58 WQ_A_PX_TOTAL
                         (u16, entries the cloud has, more than WQ_PX_MAX = PARTIAL).  An empty list
                         is an OK with N = 0 (the cloud does not know the crc, or has nothing).
                         PATCH_PIC.  Request: +2 (WQ_REQ_PX_SRC) the entry's source and +3
                         (WQ_REQ_PX_ID, u32) its id, as a PATCHLIST record gives them; +7
                         (WQ_REQ_PX_N) the picture, 0..images-1; +8 (WQ_REQ_PX_PCRC) the crc as
                         above; +16 (WQ_REQ_PX_PFMT) the format wanted: WQ_PX_PF_GSS (0) the 1-frame
                         .fmv for a mode-3 band, WQ_PX_PF_COV (1) a .cov v4 of WQ_PX_COV_W x
                         WQ_PX_COV_H 16x16 OBJ sprites (96 x 80) for a mode-5 screen (GET
                         /v1/patches/image?...&fmt=cov).  A host from before the format gives a .gss
                         whatever is asked: the menu reads PXP_FMT.  BUSY, then within 20 s OK after
                         the PATCHPIC block (below) holds that picture with this seq, or FAIL
                         (WQ_PX_R_NOPIC: no such picture, or one the cloud would convert only for a
                         paired device).
                         PATCH_GET.  Request: WQ_REQ_PX_SRC / _ID / _PCRC as PATCH_PIC (+7 is 0), and
                         +16 (WQ_REQ_PX_GLANG) the language mark.  The ROM is the file at LR_PATH:
                         the menu runs SNES_CMD_LINK_GAME for it first (it needs the crc anyway) and
                         the host reads LR_PATH once, when it starts.  The host takes the entry
                         (GET /v1/patches/download, retrying a 202 'preparing' for up to 2 min),
                         downloads every file of it into its own memory (Range pieces, each file's
                         SHA-256 checked), and only then writes each one to the card in a single
                         PUT as "<ROM's folder>/<ROM's name without extension><file's suffix>.<ips|
                         bps>" (the suffix the cloud gives, cut so the name stays under the
                         firmware's PATCH_BASENAME_LEN and the path under IPS_PATH_LEN, both with
                         their NUL; the ROM's own name too long for that = WQ_PX_R_PATH), under its
                         final name, over any older file of that name (no temporary name renamed in
                         after: on a Mk.II the commands after a rename were answered out of step),
                         then checked (the card's CRC, or a read back); a file the check refuses is
                         removed.  So the pre-boot patch dialog lists each file for the ROM.  While it works it answers BUSY again and again with the
                         same seq (as FW_INSTALL: on a phase change at once, on a new percentage at
                         most every 500 ms, anyway every 3 s), the progress at +54..+130:
                           +54  WQ_A_PX_PHASE  WQ_PX_PH_*: PREP (asking the cloud, waiting a
                                               'preparing'), DOWN (downloading), WRITE (writing the
                                               card: no answer can be written while a PUT runs, up
                                               to ~15 s for 6 MB), CHECK, DONE (the final OK)
                           +55  WQ_A_PX_FILE   the file being worked on, 1-based
                           +56  WQ_A_PX_FILES  files in the entry
                           +57  WQ_A_PX_PCT    0..100, the whole job
                           +58  WQ_A_PX_DONE   u32, bytes downloaded (or written, in WRITE)
                           +62  WQ_A_PX_SIZE   u32, bytes of all the files (0 = not known yet)
                           +66  WQ_A_PX_TICK   +1 at every answer, so the menu tells live from stuck
                           +67  WQ_A_PX_NAME   char[64], the file's name on the card (its basename),
                                               NUL-terminated; with the final OK
                                               the first file written
                         The menu sends nothing while a PATCH_GET runs, except a cancel: a PATCH_GET
                         with WQ_REQ_PX_SRC = 0.  It stops a job still in PREP or DOWN (nothing was
                         written; the old seq's answer is dropped) and is answered OK at once; a job
                         already in WRITE or CHECK goes to its end and the cancel is answered after,
                         with the job's result.  The console leaving the menu stops the job as well
                         (WQ_PX_R_GAME, the files it wrote removed).  Files of a
                         format the firmware cannot apply are skipped; none left = WQ_PX_R_FORMAT.
                         The files of one entry must fit in the host's free memory together, else
                         WQ_PX_R_SPACE.
   PATCHLIST.  SRAM_PATCHLIST_ADDR ($ED0000), one bank, written by the host on the USB port in MENU
   mode only, for WIFI_OP_PATCH_LIST.  In a game the bank is save RAM (as CLOUDIDX's): the menu
   trusts the block only when PXL_SEQ is the seq of the request it made, after that request's OK.
     +0    2  'P','X'   magic, written LAST (zeroed first, then the records and the header)
     +2    1  PXL_VER   1
     +3    1  PXL_SEQ   the WIFI_BLK seq of the PATCH_LIST it answers
     +4    1  PXL_GEN   1..255, +1 at every list written
     +5    1  PXL_FLAGS WQ_PXF_L_*
     +6    2  PXL_N     records, 0..WQ_PX_MAX
     +8    2  PXL_TOTAL entries the cloud has
     +10   2  PXL_NTR   records of translations
     +12   2  PXL_NHK   records of hacks
     +14   8  PXL_CRC   the ROM's crc, as asked
     +22   1  PXL_LANG  the language mark asked
     +256     the records, PX_REC (256) B each, in the order the menu shows: translations into the
              menu's language first, then the cloud's order (newest first).  A record:
       +0    1  PXR_SRC     WQ_PX_SRC_RHP (1) Romhack Plaza, WQ_PX_SRC_RHDN (2) romhacking.net,
                            WQ_PX_SRC_SMWC (3) SMW Central (only when the request had WQ_PX_CAP_SMWC)
       +1    1  PXR_TYPE    WQ_PX_T_HACK (0), WQ_PX_T_TRANS (1)
       +2    1  PXR_FLAGS   WQ_PXF_R_*
       +3    1  PXR_IMAGES  pictures, 0..255
       +4    4  PXR_ID      u32, the entry's id at its source
       +8    2  PXR_LANG    a translation's language, ISO 639-1 in capitals ("PT"); "  " otherwise
       +10  12  PXR_VER     the version, NUL-terminated (11 characters at most), "" = none
       +22  11  PXR_DATE    the release date, already written for the menu's language
                            ("22/02/2004", "2004-02-22"...), NUL-terminated, "" = none
       +33   1  PXR_NFILES  the entry's patch files the firmware can apply (0 = not known yet: a
                            Romhack Plaza entry nobody downloaded)
       +34   1  PXR_FMTS    bit 0 IPS, bit 1 BPS
       +35   1  PXR_HDR     the first file's header mode: 0 auto, 1 headered, 2 headerless
       +36   4  PXR_SIZE    u32, bytes of those files (0 = not known)
       +40  64  PXR_TITLE   NUL-terminated
       +104 40  PXR_AUTH    the authors, ", " between them, NUL-terminated ("" = none)
       +144 112 PXR_SUM     the description's start, one paragraph, cut at a word, NUL-terminated
   PATCHPIC.  SRAM_PATCHPIC_ADDR ($EC8000), PX_PIC_SIZE (8 KB) reserved, written by the host in MENU
   mode only, for WIFI_OP_PATCH_PIC, trusted as PATCHLIST (by PXP_SEQ):
     +0    2  'P','G'   magic, written LAST
     +2    1  PXP_SEQ   the WIFI_BLK seq of the PATCH_PIC it answers
     +3    1  PXP_N     the picture
     +4    1  PXP_SRC
     +5    4  PXP_ID    u32
     +9    1  PXP_FMT   WQ_PX_PF_*: what +16 holds (a host from before the format writes 0 here)
     +10   2  PXP_LEN   u16, the file's bytes at +16 (0 from a host from before the format: a .gss)
     +16      the picture as the cloud gives it, in PXP_FMT:
              WQ_PX_PF_GSS: a 1-frame .fmv (".gss", 7104 B: header 16 'F','V' .., palette 88 x BGR555
              for CGRAM 168..255, 12 x 9 tiles 8bpp whose values are 168 + the colour), the layout
              gi_fmv_begin reads;
              WQ_PX_PF_COV: a .cov v4 as covgen writes it and load_cover_region reads it (header
              COVER_HEADER_SIZE 'C','V'.. with w_spr / h_spr / n_palettes, then n_palettes x 32 B of
              OBJ palettes for CGRAM 128.., the BLOCKMAP w_spr x h_spr B, then h_spr x 1024 B of 4bpp
              tiles in a 16-wide name grid), WQ_PX_COV_W x WQ_PX_COV_H sprites, 8 palettes at most.
              A USB PUT pads to 512 B, hence the 8 KB.
   The Link Play relays (a host that says LR_HC2_RELAYS in LROOM's LR_HCAPS2).  When two consoles
   cannot reach each other directly the match goes through a relay; the host measures the round trip
   to each (UDP, or TCP to one without UDP) and keeps the results; the cloud picks the relay of each
   room by the round trips of everybody in it.  One op, WIFI_OP_RELAYS, answered at once (the
   measurement runs on; the menu asks again to follow it).
   The request: +2 (WQ_REQ_RL_CMD) WQ_RL_LOOK, WQ_RL_TEST (measure them all again; FAIL while a room
   is open), WQ_RL_ROOM (the open room's path, below), WQ_RL_YES (this player accepts the relay
   offered; FAIL when nothing is asked) or WQ_RL_REMOVE (the lobby's creator takes a player out of it, before
   the match; FAIL when it cannot); +3 (WQ_REQ_RL_PAGE) the page answered, WQ_RL_PAGE_N relays each
   (WQ_RL_REMOVE: the player's place, 1..).
   The answer, in an OK and in a FAIL (a FAIL without the 'L' is a host that does not know the op):
     +52    1  'L' (WQ_A_RL_MAGIC)
     +53    1  WQ_A_RL_STATE      WQ_RLS_*
     +54    1  WQ_A_RL_N          the relays, all the pages (WQ_RL_MAX at most)
     +55    1  WQ_A_RL_DONE       ... measured so far in the test that runs; = N when none does
     +56    1  0
     +57    1  WQ_A_RL_GEN        changes when the list or its order does
     +58    1  WQ_A_RL_PN         the relays in this page
     +59    4  WQ_A_RL_WHEN       when they were measured, the console's local time: day, month, hour,
                                  minute; month 0 = not known
     +63  182  WQ_A_RL_ENT        WQ_RL_PAGE_N entries of WQ_RL_ENT_LEN B, the lowest latency first
                                  (in the list's order while a test runs):
                                    +0  2  the latency in ms, low byte first; WQ_RL_MS_NONE = no
                                           answer, WQ_RL_MS_WAIT = not measured yet
                                    +2 24  its name, coded as LR_PEER, NUL-terminated
   THE ROOM'S PATH (WQ_RL_ROOM, WQ_RL_YES and WQ_RL_REMOVE), after the 'L':
     +53    1  WQ_A_RR_ASK        WQ_RR_ASK_*: the two players have no direct path and the relay is
                                  offered (only to a menu that opened the room with WQ_RM_POL_ASK): _ME, the
                                  room's creator, who decides; _PEER, the other, who waits (the creator: said yes)
     +54    1  WQ_A_RR_ME         WQ_RR_NET_*: this console's network
     +55    1  WQ_A_RR_PEER       WQ_RR_NET_*: the other's, in a room of two
     +56    1  WQ_A_RR_SECS       the seconds left to answer
     +57    1  WQ_A_RR_DELAY      the delay foreseen, in frames; 0 = not known
     +58    2  WQ_A_RR_RTT        the round trip between the two through the relay offered, in ms
     +60    1  WQ_A_RR_FAR        a lobby: the places too far from the others, a bit each; not 0 =
                                  the room cannot start
     +61   10  WQ_A_RR_MS         a lobby: each place's round trip to the relay, in ms, two bytes;
                                  WQ_RL_MS_WAIT = not known
     +71   24  WQ_A_RR_NAME       the relay offered (a lobby: the one it would use), as LR_PEER; empty = none

   Themes from the cloud (Browser settings > Themes, a host that says LR_HC2_THEMES in LROOM's
   LR_HCAPS2).  The Studio's gallery of menu themes (the cloud's GET /api/catalog/link/themes and
   /api/catalog/link/themes/<id>, open, no token), listed in the menu and fetched to the card one
   at a time.  Every answer carries 'E' (WQ_A_TH_MAGIC) at +52, in an OK and in a FAIL alike (a
   FAIL without it is a host that does not know the op), and WQ_A_TH_REASON at +53 (0 with OK, a
   WQ_PX_R_* with FAIL: the same numbers and meanings as the cloud patches').  Like the BSX ops,
   without the LED and cloud fields.  The request's fields are offsets in the block, below
   WQ_REQ_PASS.  Texts the host writes are in the menu font with NB_CAP2_FONTTXT, ASCII without it.
     WIFI_OP_THEME_LIST  a window of the gallery, newest first.  Request: +2 (WQ_REQ_TH_OFFSET, u16)
                         the index of the first theme wanted; +4 (WQ_REQ_TH_FETCH) 1 = ask the
                         cloud (BUSY, then the answer with the same seq within 30 s), 0 = the copy
                         the host holds if it is of this offset, text and order (at once; none = as
                         1); +5 (WQ_REQ_TH_SORT) the order, WQ_TH_SORT_* (0 = newest first, what a
                         host without the order gives anyway); +6 (WQ_REQ_TH_Q) char[WQ_TH_Q_LEN], a
                         text to look for in the names and authors, ASCII, NUL-terminated ("" = all).  Before an OK the host writes up
                         to WQ_TH_MAX themes as the THEMELIST block (below) with this seq; the answer
                         then has +54 WQ_A_TH_N (u16, records in the block), +56 WQ_A_TH_GEN (the
                         block's), +57 WQ_A_TH_FLAGS (WQ_THF_L_*), +58 WQ_A_TH_TOTAL (u16, themes
                         the cloud has for the text; more than offset + N = PARTIAL, the menu asks
                         the next window with offset + N).  No theme = an OK with N = 0.  A host
                         that knows the order says WQ_THF_L_SORT in the flags of every LIST answer
                         (and of the block): the records are in the order asked and carry THR_DATE.
                         Without it the menu offers no order and shows no date.  A host that answers
                         WIFI_OP_THEME_PREVIEW says WQ_THF_L_PREVIEW the same way; without it the menu
                         shows no picture of a cloud theme (a frame and the name).
     WIFI_OP_THEME_PREVIEW  one theme's picture into THEMEPIC (below).  Request: +2 (WQ_REQ_TH_ID) the
                         record's THR_ID, NUL-terminated.  BUSY, then within 20 s OK after the
                         THEMEPIC block holds that theme's picture with this seq, or FAIL:
                         WQ_PX_R_NOPIC (the cloud has no picture of it), WQ_PX_R_GONE (no such
                         theme), WQ_PX_R_GAME (the console left the menu), WQ_PX_R_CARD, WQ_PX_R_BADARG
                         (a malformed id) or a network reason.  A newer request drops the answer
                         (the menu asks again when the cursor stops).  The host may keep the last
                         pictures and answer them without the cloud.  It never stops a THEME_GET in
                         WRITE or CHECK, like THEME_LIST.  The cloud's GET
                         /api/catalog/link/themes/<id>/preview (open, no token) gives the file.
     WIFI_OP_THEME_GET   one theme onto the card.  Request: +2 (WQ_REQ_TH_ID) the record's THR_ID,
                         NUL-terminated ("" = cancel).  The host asks the cloud for the theme, takes
                         the whole .thm into its own memory (its SHA-256 checked), and only then
                         writes it as "/sd2snes/themes/<the cloud's file name>"
                         (the folder made when missing; the name cut so the path stays under
                         WQ_TH_PATH_LEN with its NUL, the extension kept), over any older file of
                         that name, then checks it (the card's CRC, or a read back); a file the
                         check refuses is removed.  With NB_CAP3_FILEOFF the host need not hold the
                         whole file: it may take it from the cloud and write it in pieces under the
                         final name (PUT at an offset), the SHA-256 checked over all of them before
                         the card's check; a refused file is removed all the same.  The host never touches the menu's choice: the
                         firmware's preview (below) does.  While it works it answers BUSY again and
                         again with the same seq (as PATCH_GET: on a phase change at once, on a new
                         percentage at most every 500 ms, anyway every 3 s), the progress at
                         +54..+66 as PATCH_GET's (WQ_A_TH_PHASE a WQ_PX_PH_*, WQ_A_TH_PCT,
                         WQ_A_TH_DONE, WQ_A_TH_SIZE, WQ_A_TH_TICK); the final OK has +67
                         (WQ_A_TH_PATH) the card path written, NUL-terminated.  A cancel (a GET with
                         an empty id) stops a job in PREP or DOWN (nothing written) and is answered
                         OK at once; in WRITE or CHECK the job goes to its end first.  The console
                         leaving the menu stops the job as well (WQ_PX_R_GAME, the file removed).
                         A theme the cartridge's firmware is too old for (THR_FW above NB_FWVER) is
                         refused with WQ_PX_R_FORMAT; one bigger than the host can hold, with
                         WQ_PX_R_SPACE.
   THEMELIST.  In PATCHLIST's bank (SRAM_PATCHLIST_ADDR, $ED0000: the two screens are never open
   together, and each trusts the block only by its own magic and seq), written by the host on the
   USB port in MENU mode only, for WIFI_OP_THEME_LIST.  In a game the bank is save RAM.
     +0    2  'T','L'   magic, written LAST (zeroed first, then the records and the header)
     +2    1  THL_VER   1
     +3    1  THL_SEQ   the WIFI_BLK seq of the THEME_LIST it answers
     +4    1  THL_GEN   1..255, +1 at every list written
     +5    1  THL_FLAGS WQ_THF_L_*
     +6    2  THL_N     records, 0..WQ_TH_MAX
     +8    2  THL_TOTAL themes the cloud has for the text
     +10   2  THL_OFFSET the first record's index in the cloud's list
     +256     the records, TH_REC (128) B each, in the cloud's order.  A record:
       +0    1  THR_FLAGS   WQ_THF_R_*: BG (an animated background), FONT, MUSIC, SFX (what it
                            brings), NEWFW (the cartridge's firmware is older than THR_FW: the menu
                            shows it and does not offer it)
       +1    1  0
       +2    2  THR_DATE    u16 LE, when the gallery published it, as a FAT date (bits 15-9 the
                            year - 1980, 8-5 the month, 4-0 the day); 0 = not known (always 0
                            without WQ_THF_L_SORT)
       +4    4  THR_SIZE    u32, the .thm's bytes
       +8   26  THR_ID      the cloud's id, NUL-terminated
       +34  10  THR_FW      the firmware it needs ("3.0"), NUL-terminated
       +44  48  THR_NAME    NUL-terminated, 46 characters at most (the menu's list is that wide)
       +92  36  THR_AUTH    the author, NUL-terminated
   THEMEPIC.  SRAM_THEMEPIC_ADDR ($EDC000), TPC_SIZE (8 KB) reserved, in THEMELIST's bank above
   its records, written by the host on the USB port in MENU mode only, for WIFI_OP_THEME_PREVIEW, and
   trusted as THEMELIST (by TPC_SEQ).  In a game the bank is save RAM.
     +0    2  'T','P'   magic, written LAST (zeroed first)
     +2    1  TPC_SEQ   the WIFI_BLK seq of the THEME_PREVIEW it answers
     +3    1  TPC_VER   TPC_VERSION (1)
     +4   26  TPC_ID    the theme's THR_ID, NUL-terminated
     +30   2  TPC_LEN   u16, the file's bytes at +32
     +32      TPC_FILE  the picture: the menu screen with the theme, halved (128 x 112), as a .cov v4
                        (cover.h: 'C','V', version 4, bpp 4) of exactly TPC_WSPR x TPC_HSPR (8 x 7)
                        16x16 OBJ sprites and 1..TPC_PALS (6) palettes: +0 the 12-byte header
                        (+4 w_spr 8, +5 h_spr 7, +6 n_palettes, +8 bpp 4), then n_palettes x 32 B
                        of OBJ palettes (16 BGR555 LE, entry 0 transparent and never drawn), then
                        the BLOCKMAP (56 B, row-major, a palette 0..n-1 per 16x16 block), then the
                        tiles: 224 4bpp planar 8x8 tiles (7168 B) in raster order, 16 a row, 14
                        rows: the OBJ name grid (sprite (sx,sy) = tile 32 sy + 2 sx), one DMA.
                        TPC_LEN = 12 + 32 n_palettes + 56 + 7168.
   A theme on the card has the same picture at hand when its .thm carries THEME_SLOT_PREVIEW (19): the
   same .cov, 128 x 112, but up to 8 palettes (the theme dialog's).  A theme without it has only its
   logo and its palette to show.
   The preview (the firmware's side, not the host's): the menu hands the path WQ_A_TH_PATH gave to
   the firmware, which reloads the menu with that theme without storing it; the menu then asks to
   keep it or go back, and only "keep" writes it to the configuration.  A power cycle in between
   leaves the theme of before.
   Cloud assets (a host that says LR_HC2_ASSETS in LROOM's LR_HCAPS2): what the GameDB has for the
   games of the card, put on the card by the host (the browser's context menu: a ROM or a folder).
   The menu names the target with SNES_CMD_LINK_GAME first (LR_PATH: the ROM, or the folder), then:
     WIFI_OP_ASSETS      request +2 (WQ_REQ_AS_CMD) WQ_AS_CMD_STATUS (0) = how the job stands;
                         WQ_AS_CMD_START (1) = a job for LR_PATH: +3 (WQ_REQ_AS_KINDS) the files
                         wanted, WQ_AS_K_*; +4 (WQ_REQ_AS_SCOPE) WQ_AS_SC_FILE = the ROM LR_PATH
                         names, WQ_AS_SC_FOLDER = every ROM of the folder LR_PATH names and of its
                         subfolders; +5 (WQ_REQ_AS_FLAGS) WQ_ASF_REPLACE = write over a file that
                         is on the card already (without it such a file is kept, and counted);
                         a job that runs is replaced by the new one.  WQ_AS_CMD_CANCEL (2) = stop
                         the job (the files written so far stay: each one was checked whole).
                         Answered at once, OK (a FAIL without 'D' at +52 is a host that does not
                         know the op).  THE JOB.  Each ROM is named to the cloud by its file's name
                         and size first (the catalog's ROM names), and only a ROM the cloud cannot
                         place by name is read for its CRC32 (the cart's CRC opcode, NB_CAP2_FILECRC;
                         from byte 512 when the size % 1024 is 512, as GI_CRC); then the cloud says
                         which files it has for that CRC32, and each one wanted goes where the
                         firmware looks for it (path_asset: the cover .cov beside the ROM; .gcv,
                         .gss, .fmv, the clip's sound .qoa, the manual .man and the game info .yml
                         in /sd2snes/info; the cheats .yml in /sd2snes/cheats), written whole and
                         read back (its CRC32).  It runs as WIFI_OP_ROMIDX's walk does: the menu
                         stays on its screen and asks STATUS at least every WQ_AS_POLL_MS; with no
                         request for WQ_AS_ATTEND_MS the job pauses, and WQ_AS_GIVEUP_MS later it
                         ends with WQ_AS_E_MENU.  A game, the radio, a Link Play session or the
                         link cable pause it as well.  From +51 on:
                           +51    1  0
                           +52    1  'D' (WQ_A_AS_MAGIC)
                           +53    1  WQ_A_AS_REASON: 0; with FAIL WQ_AS_E_*
                           +54    1  WQ_A_AS_STATE: WQ_AS_ST_IDLE (no job since the host's boot),
                                     _LISTING (the folders), _WORKING (the ROMs), _PAUSED, _DONE,
                                     _ERROR (WQ_A_AS_ERR), _CANCELLED
                           +55    1  WQ_A_AS_PCT: 0..100, the ROMs handled against the ROMs found
                           +56    2  WQ_A_AS_ROMS: ROMs found (u16 here and below)
                           +58    2  WQ_A_AS_DONE: ROMs handled
                           +60    2  WQ_A_AS_KNOWN: ROMs the cloud knows
                           +62    2  WQ_A_AS_FILES: files written
                           +64    2  WQ_A_AS_KEPT: files kept (on the card already)
                           +66    2  WQ_A_AS_FAILED: files not written (the card, the cloud)
                           +68    4  WQ_A_AS_BYTES: bytes written (u32)
                           +72    1  WQ_A_AS_TICK: moves with every answer that is not the last
                           +73    1  WQ_A_AS_FPCT: the file being written, 0..100 (a large one)
                           +74    1  WQ_A_AS_ERR: the job's error, WQ_AS_E_* (0 = none)
                           +75    1  WQ_A_AS_KIND: the job's WQ_REQ_AS_KINDS
                           +76   40  WQ_A_AS_NAME: the ROM being handled, the menu font's codes,
                                     NUL-terminated ("" = none)
   Restoring a save from the cloud (the saves screen's "Restore from the cloud...", a host that says
   LR_HC_CLOUDVER in LROOM's LR_HCAPS).  The cloud keeps each file's current copy and up to three
   earlier ones; these two ops let the menu list them and put one on the card.  Restoring changes
   the CARD only: nothing goes up to the cloud for it, and the restored file goes up only when the
   game writes it again (the host keeps a mark "restored, not to upload" for that path until then,
   or until the file changes).  The cloud column of the slot says "pending" meanwhile, which is
   true.  Like the BSX ops, the answers carry no LED and cloud fields.  The request's fields are
   OFFSETS IN THE BLOCK:
     +2  .. +151  WQ_REQ_CV_PATH   the card path of slot 1 of the kind (SAVES_OP_CLOUDPATH with
                                   slot 0), "/" first, CP1252, NUL-terminated by +151 at the latest;
                                   the host derives the other slots' paths from it (the known suffix).
                                   It crosses WQ_REQ_PASS (+35..+98), which the menu wipes after every
                                   answer: the menu writes the path again before each request
     +152  WQ_REQ_CV_KIND   WQ_CV_KIND_SRM (battery saves) or WQ_CV_KIND_STATE (savestates)
     +153  WQ_REQ_CV_LANG   WQ_LANG_MARK | the menu's language (the date's order, SAVES_DATE_FMT_INIT)
     +154  WQ_REQ_CV_FETCH  CLOUD_VERS: 1 = ask the cloud (always, from the menu)
     +155  WQ_REQ_CV_GEN    CLOUD_GET: the CLOUDVER's CVL_GEN the record came from
     +156  WQ_REQ_CV_ENT    CLOUD_GET: the record's index in that CLOUDVER; WQ_CV_ENT_CANCEL ($FF) =
                            cancel the restore in course
     +157  WQ_REQ_CV_DST    CLOUD_GET: the slot to write, 0..3 (never the Link Play save)
     WIFI_OP_CLOUD_VERS  the copies the cloud has of the four slots of the kind.  BUSY at once, then,
                         within 20 s, the CLOUDVER block (below) written with this seq and OK with the
                         same seq: +54 WQ_A_CV_N (records), +55 WQ_A_CV_GEN (the block's), +56
                         WQ_A_CV_FLAGS (WQ_CVF_PARTIAL: the cloud had more than CV_MAX).  No copy at
                         all is an OK with N = 0.  Copies with the same bytes in one slot are one
                         record (the newest); the Link Play save is never listed.
     WIFI_OP_CLOUD_GET   put record WQ_REQ_CV_ENT on the card as slot WQ_REQ_CV_DST.  The host checks
                         the generation and the path (STALE / BADARG), downloads the copy into its
                         own memory first (its SHA-256 checked: DAMAGED), writes it with a single
                         USB PUT under the file's final name (mkdir -p; no temporary name renamed in
                         after, the Mk.II rule of PATCH_GET), then checks it (the card's CRC, or a read
                         back, 3 tries: CARD).  It refuses BUSY with a Link Play or Game Boy room
                         armed, a firmware install or a PATCH_GET in course.  While it works it
                         answers BUSY again and again with the same seq (as PATCH_GET: on a phase
                         change at once, on a new percentage at most every 500 ms, anyway every 3 s):
                         +54 WQ_A_CV_PHASE (WQ_CV_PH_*: PREP, DOWN, WRITE, CHECK, DONE), +55
                         WQ_A_CV_PCT (0..100), +56 WQ_A_CV_TICK (+1 at every answer).  The final OK
                         has +57 WQ_A_CV_RFLAGS: WQ_CVRF_SAME = the slot had those bytes already
                         (nothing written).  A cancel (a CLOUD_GET with WQ_REQ_CV_ENT =
                         WQ_CV_ENT_CANCEL) stops a job still in PREP or DOWN (nothing written; answered
                         OK at once, the job's seq dropped); in WRITE or CHECK the job goes to its end
                         and the cancel is answered after it, with its result.  The console leaving
                         the menu ends the job (WQ_CV_R_GAME): the host writes only in MENU mode, and
                         a game never runs then, so Link Play's "nothing on the card" holds.
   Deleting from the cloud (a host that says LR_HC_CLOUDDEL in LROOM's LR_HCAPS as well): two more
   ops with the same request fields (the path written again before each request, as for CLOUD_GET).
   Both change the CLOUD only, never the card; the host republishes CLOUDIDX after them.
     WIFI_OP_CLOUD_VDEL  delete ONE earlier copy: record WQ_REQ_CV_ENT of the CLOUDVER of generation
                         WQ_REQ_CV_GEN (the list the menu shows; the path and the kind are that
                         list's).  A record that is a file's current copy is refused (BADARG: the
                         current copy goes with WIFI_OP_BACKUP_DEL), a generation that is not the
                         CLOUDVER's any more too (STALE), a copy no longer in the cloud is GONE.  BUSY
                         at once, then OK (nothing more in the answer) or FAIL, same seq.  The menu
                         asks CLOUD_VERS again after it.
     WIFI_OP_CLOUD_GDEL  delete every file the cloud has of the GAME whose slot 1 path is at
                         WQ_REQ_CV_PATH (the menu sends the battery saves' slot 1, SAVES_OP_CLOUDPATH
                         kind 0 slot 0, and WQ_CV_KIND_SRM at WQ_REQ_CV_KIND).  What counts as the
                         game is the host's rule: the same base name and its "<base> - <patch>"
                         variants, their battery saves, savestates, Link Play save and Memory Pack,
                         every copy of each (the current one and the earlier ones).  BUSY at once,
                         then BUSY again with the same seq as it goes (at least on every file done):
                         +54 WQ_A_CVD_DELETED the files deleted so far, +55 WQ_A_CVD_TOTAL the files it
                         found (0 while it still lists them).  The final OK has +54 WQ_A_CVD_DELETED
                         and +55 WQ_A_CVD_FAILED (u8 each, 255 at the most); nothing found is an OK
                         with both 0.  A FAIL carries the reason it could not go on (NONET, NOINET,
                         NOTPAIRED, RATE, BUSY, BADARG, UNSUP).  The menu shows the progress as
                         DELETED of TOTAL and gives the Link up when neither moves for 60 s.
   Every answer carries 'V' (WQ_A_CV_MAGIC) at +52, in an OK and in a FAIL alike (a FAIL without it
   is a host that does not know the op), WQ_A_CV_REASON at +53 (0 with OK, a WQ_CV_R_* with FAIL)
   and, with WQ_CV_R_RATE, WQ_A_CV_RETRY at +58 (u16, minutes, 0 = unknown).
   CLOUDVER.  SRAM_CLOUDVER_ADDR ($ECA000), CLOUDVER_SIZE (4 KB) reserved, written by the host in
   MENU mode only, for WIFI_OP_CLOUD_VERS; in a game the bank is save RAM (as PATCHLIST's): the
   menu trusts the block only when CVL_SEQ is the seq of the request it made, after its OK.
     +0    2  'C','V'   magic, written LAST
     +2    1  CVL_VER   CLOUDVER_VERSION (1)
     +3    1  CVL_SEQ   the WIFI_BLK seq of the CLOUD_VERS it answers
     +4    1  CVL_GEN   1..255, +1 at every list written (CLOUD_GET hands it back)
     +5    1  CVL_KIND  the kind asked (WQ_CV_KIND_*)
     +6    1  CVL_N     records, 0..CV_MAX
     +7    1  CVL_FLAGS WQ_CVF_*
     +8    8  0
     +16      CVL_N records of CVR_SIZEOF (32) B, GROUPED BY SLOT (slot 0 to 3; in a slot its
              current copy first, then the earlier ones from the newest to the oldest):
       +0    1  CVR_FLAGS  WQ_CVRF_CUR: the file's current copy in the cloud
       +1   17  CVR_DATE   the copy's date and time, "DD/MM/YYYY HH:MM" in the order of the language
                           asked, exactly as SAVES_E_DATE (memory.h) writes a card file's
                           (SAVES_DATE_FMT_INIT), NUL-terminated
       +18   8  CVR_SIZE   its size as SAVES_E_SIZE writes it ("8 KB"), NUL-terminated
       +26   1  CVR_SLOT   its slot, 0..3
       +27   1  0
       +28   4  CVR_BYTES  u32, its size in bytes
   LROOM.  SRAM_LROOM_ADDR ($FF4640), LROOM_SIZE (448) B, BSRAM: the room as it is NOW, so a menu
   follows it by reading memory instead of asking, and what the menu and the firmware hand the
   host for it.  Three writers, by range:
     +0    2  'L','R'          host: magic
     +2    1  LROOM_VERSION (1); a later layout only appends, and counts up
     +3    1  LR_KINDS         host: WQ_RM_KINDS_*, the kinds it has
     +4    1  LR_GEN           host: +1 at every publication, written LAST
     +5    1  LR_KIND          host: whose room the fields below are of; WQ_RM_KIND_NONE = none
     +6    1  LR_MODE          host: WQ_GBL_MODE_*
     +7    1  LR_STATE         host: WQ_GBL_ST_* / WQ_RM_ST_*
     +8    1  LR_REASON        host: WQ_GBL_R_* / WQ_RM_R_*
     +9    1  LR_PHASE         host: as WQ_A_RM_PHASE
     +10   1  LR_PATHK         host: WQ_RM_PATH_*
     +11   1  LR_FLAGS         host: LR_F_PAIRED, LR_F_NOGAME, LR_F_ALTERN, LR_F_INVITE, LR_F_PUBLIC
                               (WQ_GBLF_*'s bits)
     +12   2  LR_RTT           host: ms; 0 = not measured
     +14   1  LR_DELAY         host
     +15   1  LR_SEAT          host
     +16   2  LR_EXPIRES       host: seconds
     +18   1  LR_POLICY_NOW    host: WQ_RM_POL_*, the policy in force
     +19   1  LR_HCAPS         host: LR_HC_*, what this host does on top of the rooms (an older one
                               leaves 0): LR_HC_LPGAMES it answers WIFI_OP_LP_GAMES, LR_HC_GBBOOT
                               it starts LR_PATH for a link cable room asked with WQ_RM_RF_PATH,
                               LR_HC_PATCHES the cloud patches' ops, LR_HC_RADIOLIST it answers
                               WIFI_OP_RADIO_LIST, LR_HC_CLOUDVER the restore's ops, LR_HC_CLOUDDEL the
                               deletes of one copy and of a whole game (WIFI_OP_CLOUD_VDEL / _GDEL),
                               LR_HC_TZ it answers WIFI_OP_TZ_LIST / WIFI_OP_TZ_SET, LR_HC_ROMIDX
                               it keeps a ROM index of the card (WIFI_OP_ROMIDX, the card bits of
                               WIFI_OP_LP_GAMES, WQ_RM_RF_BYCRC)
     +20   7  LR_CODE          host: the room's code, NUL-terminated
     +27  33  LR_PEER          host: the other side's name (ASCII; the menu font's codes with
                               NB_CAP2_FONTTXT)
     +60  20  LR_PEERHW        host: what the other side plays on
     +80   1  LR_RES_GEN       host: +1 for every session that ended (never 0 once one did)
     +81   1  LR_RES_REASON    host: how the last one ended, WQ_RM_R_*
     +82   2  LR_RES_SECS      host: how long it lasted, seconds
     +84   1  LR_RES_KIND      host: its kind
     +85   1  LR_RIX           host (with LR_HC_ROMIDX): LR_RIX_WANT = a walk of the card was asked
                               for elsewhere (the Link's web page, its API) and waits for the menu's
                               indexing screen; LR_RIX_RUN = a walk (or its CRC32 reads) runs with
                               that screen up; 0 = none (WIFI_OP_ROMIDX, "the index's screen")
     +86   1  LR_HCAPS2        host: LR_HC2_*, a second byte of what the host does (0 = an older host)
     +87   1  LR_LEDLVL        host (with LR_HC2_LEDBRIGHT): the LED's brightness level, 1..WQ_LEDB_LEVELS;
                               0 = no LED driver
     +88   5  LR_N*            host (with LR_HC2_SEATS): a lobby of 3 to 5 players ("Rooms of 3 to 5
                               players", above); 0 in a room of two
     +93   1  LR_HCAPS3   LR_HC3_*, more of what the host does; 0 = an older host
     +94   2  0
     +96   1  LR_SEEN          menu: the LR_RES_GEN it has shown the user
     +97   1  LR_POLICY        menu: the policy the user chose (the row's own byte)
     +98   1  LR_RIXSEEN       menu: the LR_GEN of the last LR_RIX_WANT its browser opened the
                               indexing screen for (zeroed with the block at boot)
     +99   5  0
     +104  1  LR_G_RES         SNES_CMD_LINK_GAME: the menu writes LR_G_PENDING, the firmware
                               LR_G_OK, LR_G_FAIL or LR_G_MISSING (an older firmware leaves it as
                               it was)
     +105  1  LR_G_CLASS       firmware: LR_CLASS_* of the file, by its name
     +106  1  LR_G_FLAGS       firmware: LR_GF_PATCH = the list entry the user picked carries a
                               patch (the path and the CRC are the ROM's own all the same)
     +107 19  LR_FP_*          firmware: what SNES_CMD_LINK_FP found (below)
     +126  2  0
     +128 256 LR_PATH          firmware: the selected file's whole path on the card,
                               NUL-terminated: what the host starts with its USB BOOT
     +384 64  LR_NNAMES        host (with LR_HC2_SEATS): the names of a lobby's other places (above);
                               read only with LR_NSEATS nonzero
              or, in LR_STATE WQ_RM_ST_SEARCH / _FOUNDAV / _MATCHED (LR_NSEATS 0 then; "Friends and finding
              players", THE QUICK MATCH), the search's fields (host, with LR_HC2_MATCH):
                 +384  1  LR_S_FLAGS  LR_SF_RELAY the match goes through the relay ("through the server");
                                      LR_SF_PLAYING the player found is playing (the challenge may wait)
                 +385  1  LR_S_BARS   the estimated quality, 1..3 bars, 0 = not known
                 +386  2  LR_S_SECS   SEARCH: the seconds since the search started, u16 LE
                 +388  4  LR_S_PID    FOUNDAV: the account to challenge, u32 LE (WQ_REQ_RM_ID)
                 +392  8  LR_S_CRC    FOUNDAV / MATCHED: the game's CRC32, 8 hex digits in capitals, no NUL
                 +400 37  LR_S_GAME   ... its name, 36 characters at most, coded as LR_PEER, NUL-terminated
                 +437 11  0
   The host owns +0..+95 (LR_HOST_LEN) and LR_NNAMES, and writes them in one VPUT whose last range is LR_GEN: a
   reader copies the range and takes the copy only when LR_GEN is the same before and after.  It
   publishes at every change of state; once a second only while a room waits with no game running
   (the time left moves); and while a Game Boy game's cable is linked only when the link begins
   and when it ends, so the round trip a menu shows is the one of the state published last.  The
   firmware never reads the host's part: it zeroes the whole block once per boot (netblk_init)
   and +0..+95 when the host goes quiet in the menu (netblk_host_watch), and it does NOT at a game
   load -- a link cable room lasts across it, and the result of a Link Play session has to be
   there when the menu is back.
   SNES_CMD_LINK_GAME (snes.h): MCU_PARAM as the other commands of a selected game take it, +8 =
   where the game is (0 browser, 1 recents, 2 favorites; LR_WHERE_PATH = the file LR_PATH names
   already, which a host wrote with WQ_GBLF_RIXPATH: a firmware with NB_CAP3_LGPATH).  The firmware writes LR_G_CLASS,
   LR_G_FLAGS and LR_PATH, starts the game info screen's CRC32 job on that file (GI_CRC: pending,
   or ready at once from its cache; the job runs between the menu's commands and ANY command ends
   it, so the menu sends none until GI_CRC says ready or failed) and then writes LR_G_RES with
   the other two.  LR_G_FAIL = no file by that selection (or a path that does not fit): nothing
   else was written and no job runs.  A file that cannot be read shows as GI_CRC's "failed".
   LR_G_MISSING, only when the menu asks for it with MCU_PARAM+9 = LR_G_ASK (a room's Create or
   Join; never the cloud patches' screen, which sends the same command for the game's path and
   CRC32, nor an older menu): the file is there, and a load of it would be refused for another file
   the card lacks (a chip's core or firmware, a BIOS: what a game load checks before its ACK, with
   the same inputs -- the game's own options of its <stem>.yml first, as the load applies them; a
   Super NES file as the host's BOOT loads it in the Link Play mode, a Game Boy one by the core it
   routes to).  LR_G_CLASS, LR_G_FLAGS and LR_PATH are written and the job runs, as with LR_G_OK,
   and the menu's error region (MCU_ERR_CODE $FF1000, the file's name at $FF1001) names it as a
   refused load's popup does.  A menu opens no room for such a game.  Without LR_G_ASK the answer
   is the one of before, whatever the card lacks.  An older firmware never answers it (the BOOT is
   refused later, at the start).  +9 is the sender's to write at every SNES_CMD_LINK_GAME (a
   room LR_G_ASK, the cloud patches' screen 0).  Not looked at (the load still refuses): a card without its
   overlay 5 (the menu names it at its boot), a protected bootleg (the load's CRC scan of 1-3 MB is
   not run here).
   SNES_CMD_LINK_FP (snes.h): the fingerprint of the game a context menu opens on, for the menu to
   compare with LPFP (below) before it shows "Play online...".  MCU_PARAM as SNES_CMD_LINK_GAME takes
   it (+8 = where the game is), +9 = the header classes to read, bit n-1 for LF_HDR n.  The firmware
   takes the file as SNES_CMD_LINK_GAME does (a list entry's ROM part, never its patch), opens it only
   when it is of LR_CLASS_SNES, and reads at most 4 bytes per class asked: one f_open and a sector or
   two, no CRC32, no job, no SD-DMA.  The answer is one write, done before the $55:
     +107  1  LR_FP_RES        the menu writes LR_G_PENDING; the firmware LR_G_OK, or LR_G_FAIL = no
                               file by that selection, or a SNES one that would not open
     +108  1  LR_FP_CLASS      LR_CLASS_* of the ROM, by its name
     +109  1  LR_FP_HDRS       the classes read (bit n-1 = LF_HDR n): one asked for that the file is
                               too short for is left out; 0 for a file not of LR_CLASS_SNES
     +110  4  LR_FP_SIZE       the ROM's size in bytes without a copier header (LE)
     +114 12  LR_FP_BYTES      the 4 bytes at each class's offset (LF_HDR_OFF), class 1 first
   The copier header is the CRC32's rule (GI_CRC): 512 bytes when the file's size % 1024 == 512.  An
   older firmware ACKs the command as unknown: LR_FP_RES stays LR_G_PENDING, and the menu shows the
   row as it would with no fingerprints at all.
   LPFP.  SRAM_LPFP_ADDR ($FF4800), LPFP_SIZE (256) B, BSRAM: the fingerprints of the games the host can
   play in a Link Play room, so the menu can grey the context row "Play online..." of a SNES game
   that is none of them without a CRC32 or a question to the network.  It is a filter, never the
   identity: a room request still carries the CRC32 and the GameDB still decides.  A game's
   fingerprint is the ROM's size without a copier header and the 4 bytes of its internal header at
   "checksum complement, checksum" ($xFDC) of one header class; the GameDB serves it with the list
   (GET /api/link-cloud/v1/play/games, "fp", taken from the game image, where the bytes are a check
   at that offset), so a file whose CRC32 is the game's matches it by construction.  One writer,
   the host:
     +0    2  'L','F'          magic
     +2    1  LPFP_VERSION (1)
     +3    1  LF_N             entries, 0..LF_MAX
     +4    1  LF_GEN           +1 at every publication (0 skipped), written LAST
     +5    1  LF_FLAGS         LF_F_PARTIAL: the list has games this block does not hold (more than
                               LF_MAX, or one the GameDB has no fingerprint for): the menu greys
                               nothing by the block then
     +6    2  0
     +8   248 LF_N entries of LF_ENT (8) B, any order:
               +0  3  LF_E_SIZE   the ROM's size in bytes, without a copier header (LE)
               +3  1  LF_E_HDR    LF_HDR_LOROM (1: ROM offset $7FDC), LF_HDR_HIROM (2: $FFDC) or
                                  LF_HDR_EXHIROM (3: $40FFDC)
               +4  4  LF_E_BYTES  the ROM's 4 bytes there, in their order
   The host publishes the copy of the list it holds: when it reaches the cart (its host area), when
   the copy changes, and again whenever it finds the block not its own (the firmware zeroed it); it
   zeroes LF_GEN first (a VPUT of its own), then writes the entries and +0..+7 last.  A reader takes
   the block only with the magic, a version it knows, LF_F_PARTIAL clear and the same nonzero LF_GEN
   before and after it read the entries.  No block (none published yet, a host without the list, a
   list the host could not fetch, a Link from before this block) = no fingerprints: the menu shows
   the row as it always did.  An empty list published (LF_N 0) = no game is supported.  The host
   never writes the block while a session runs (Link Play or the link cable).  The firmware zeroes
   it at boot (netblk_init) and when the host goes quiet in the menu (netblk_host_watch, with LROOM's
   host part), never at a game load.
   RA_SFX.  SRAM_RA_SFX_ADDR ($FF43F8), RA_SFX_SIZE (8) B, BSRAM: the sound the console plays
   when the host saw a RetroAchievements unlock.  The host notices the unlock (it evaluates the
   game's frames); the cartridge plays a short sound through the DAC of the MSU-1 (the menu's
   sound-effect fetcher, msu1.c game_sfx_play), with the game running and its own audio going on:
   the DAC adds to the console's sound, nothing of the game's is cut.  A firmware that does it
   says so with NB_CAP_RA_SFX in NETBLK +24.  Two writers, by byte:
     +0    1  RS_REQ    host: +1 for every unlock (or burst of unlocks) to announce; the host
                        reads it back and writes it plus one (it is the only writer), wraps
     +1    1  RS_KIND   host: which sound, RS_K_*: RS_K_UNLOCK (0) the unlock sound; 1..4 the menu's
                        effect of that number (RS_K_CURSOR, RS_K_CONFIRM, RS_K_BACK, RS_K_ERROR:
                        /sd2snes/sfx_cursor.pcm, sfx_confirm.pcm, sfx_back.pcm, sfx_error.pcm, the files the
                        menu plays), for an invitation or a challenge that came with a game running
                        (RS_K_INVITE, "Friends and finding players", LFRIEND).  Only to a firmware that
                        publishes NB_CAP3_FRIENDS or NB_CAP3_MATCH: an older one plays the unlock sound for
                        any kind.  The host writes RS_KIND before RS_REQ (two ranges of one VPUT, RS_REQ
                        last), and asks once per invitation (its id), never again at the menu.  A host uses
                        RS_K_INVITE and RS_K_UNLOCK only: the menu's effects' cache has 4 places, and a
                        fifth sound in one game would be RS_R_NOFILE
     +2    1  RS_DONE   firmware: the RS_REQ it handled last
     +3    1  RS_RES    firmware: what it did with it, RS_R_*
     +4    4  reserved, 0
   The firmware zeroes the block once per boot (netblk_init) and, at every game start, makes
   RS_DONE = RS_REQ with RS_RES 0 (a request from before the game is not played).  In a game it
   looks at RS_REQ about every 100 ms, in both game loops (the MSU-1 one only answers): RS_REQ
   != RS_DONE = a request; RS_DONE is written with RS_RES, so a host that reads RS_DONE == what
   it wrote has its answer.  Requests closer than that make one sound.  The rules, in order:
     RS_R_OFF     the setting is off (CFG.ra_sound, YAML RetroAchievementsSound, Settings >
                  Link > RetroAchievements > Unlock sound; default on) -- for RS_K_UNLOCK; for the
                  kinds 1..4: the parental lock is on (CFG.lock_code holds a code the menu takes: 4 to
                  10 buttons of 1..12); for every kind: a game in the Link Play mode
     RS_R_KIND    a kind past RS_K_LAST: nothing played
     RS_R_MSU1    an MSU-1 game: it owns the DAC, its music is never cut
     RS_R_RADIO   an internet radio session holds the DAC (the SoundLink in the BS-X Town)
     RS_R_CORE    the game runs on a core without the fetcher (every chip core: DSP, SA-1, GSU,
                  CX4, S-DD1, ...; the other consoles)
     RS_R_MUTE    the MSU-1 volume register is 0 (only the SNES writes it, and a configuration of
                  the FPGA zeroes it: the menu's NMI sets it while FEAT_MSU1 is on, which
                  netblk_menu turns on with the setting, or with a menu that says NB_CAP3_FRIENDS or
                  NB_CAP3_MATCH (an invitation's sound); a game on a core loaded since then has 0)
     RS_R_NOFILE  /sd2snes/sfx_achievement.pcm (the kind's file) is missing or is not an MSU-1 PCM
                  that fits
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
   LPOLICY.  SRAM_LPOLICY_ADDR ($FF5200), LPOLICY_SIZE (256) B, BSRAM: what the host's online
   services may do, as its operator's policy says (a server the host reads), and the message the menu
   shows about it.  The host decides and enforces: it refuses itself what a policy turns off (its
   RetroAchievements, rooms, cloud, radio, ...); the block only tells the cartridge, so the menu can say
   why and the firmware does not lock a game down for a hardcore mode the host will not play.  The
   policy only takes away: it never turns on what the user turned off, never stops a game from being
   loaded or played, and never touches the updates (the host's own, the cartridge's).
     +0   2  'P','L'   (LPOL_MAGIC0/1) a policy is in force; written last
     +2   1  LPOL_VERSION (1), the layout
     +3   1  action    LPOL_A_*: the strongest in force.  NOTICE = a message, nothing off; DISABLE =
                       the features of +6 are off; UPDATE = this host's or this cartridge's version is
                       withdrawn: every online feature is off (+6 = LPOL_F_ALL) until it is updated
     +4   2  id        u16 LE, never 0: changes whenever what the user would see changes (action,
                       features, text)
     +6   2  features  u16 LE, LPOL_F_*: what is off
     +8   1  counter   the host adds one at every write of the block
     +9   1  reserved, 0
     +10  2  ack       u16 LE: the id of the last message the menu showed (the MENU's: see below)
     +12  4  reserved, 0
     +16 240 text      the message, in the menu font's codes, NUL-terminated, in the language the menu
                       said last (WQ_REQ_LANG; English for Japanese and Chinese, as LINKTXT), the
                       whole of it (the host's own sentence and its operator's, if any): the menu wraps
   The host writes +2..+9 and +12..+255 first and the magic last; +10 only in its first write after it
   finds the cartridge (the ack it kept from an earlier read, 0 if none), never after: from then on +10
   is the menu's.  It writes again whenever the policy, the menu's language or the cartridge changes,
   and with its host area.  No policy, or one that takes nothing away and says nothing: magic 0.
   Valid only while the host area (NETBLK +448) says 'H','S': the firmware zeroes the magic where it
   zeroes the host area (at boot, and when the host goes quiet in the menu), so a block left by a host
   that is gone is never read as a policy.  The menu: with the magic and LPOL_VERSION, at every menu
   load and whenever it changes while the menu runs, shows the text in a window, for UPDATE at every
   menu load, for NOTICE and DISABLE only when id != ack, and then writes the id at +10; it greys the
   rows of the features that are off (cosmetic: the host refuses them anyway), and a greyed row's
   activation shows the text again.  The firmware: at a game load, with CONFIG_RA_SNAP (ra_snap_reset,
   cheat.c), LPOL_F_RA reads as RetroAchievements off for that game and LPOL_F_RA_HC as softcore (no
   lock down).  It never writes the block but its magic.  An older firmware or menu ignores the block;
   an older host writes none (magic 0, or zeroed as above).
   LFRIEND.  SRAM_LFRIEND_ADDR ($FF5300), LFRIEND_SIZE (256) B, BSRAM: what the host's friends and finding players
   have for the menu without a request (a host with LR_HC2_FRIENDS or LR_HC2_MATCH; "Friends and finding players"
   above): the friend requests waiting and the invitations (or challenges) waiting for this console: the oldest
   one whole here, how many there are and the newest one's id (LFR_C_INVLIST; all of them through op 50), and who
   asked to be a friend last (LFR_C_REQNICK).  In the mould of LPOLICY: two writers, by range, and the generation
   written last.  The block was 128 B before LFR_HOST2: a firmware of then zeroes only +0..+127 at its boot, and
   +128..+255 are free in it.
     +0   2  'F','R'   (LFR_O_MAGIC; the values LFR_MAGIC0/1) host
     +2   1  LFR_O_VERSION: LFRIEND_VERSION (1), the layout; a later one only appends, counts up  host
     +3   1  LFR_GEN   +1 at every publication (0 skipped), written LAST                         host
     +4   1  LFR_NREQ  friend requests received and not answered (255 for 255 or more)           host
     +5   1  LFR_INV   LFR_INV_NONE (0), LFR_INV_PENDING (1): an invitation waits for an answer   host
     +6   1  LFR_INV_KIND    its room's kind, WQ_RM_KIND_*                                     host
     +7   1  LFR_INV_ORIGIN  LFR_ORG_FRIEND a friend's invitation, LFR_ORG_PUBLIC a challenge of a player
                             who saw this account available                                    host
     +8   4  LFR_INV_ID      the invitation's id, u32 LE, never 0 with LFR_INV_PENDING: what the
                             accept (WQ_REQ_RM_ID) and the refusal (WQ_FRA_INV_REFUSE) carry, and what
                             tells one invitation from another                                 host
     +12  8  LFR_INV_CRC     the game's CRC32, 8 hex digits in capitals, no NUL                 host
     +20  2  LFR_INV_SECS    the seconds left to answer when this was published, u16 LE          host
     +22  1  LFR_FLAGS       LFR_F_QUIET the account is Busy: the invitation is there but not
                             announced (no icon, no sound; the friends' screen shows it);
                             LFR_F_RELAY the match would go through the relay                   host
     +23  1  LFR_INV_BARS    the estimated quality, 1..3 bars, 0 = not known                    host
     +24 25  LFR_INV_NICK    who invites: the nickname, coded as LR_PEER, NUL-terminated        host
     +49 37  LFR_INV_GAME    the game's name, 36 characters at most, coded the same way          host
     +86  1  LFR_LREV        moves (+1, wraps) whenever the friends list or a relation changes in
                             the cloud: a menu with the friends' screen open asks op 40 again, with
                             the fetch, when it moved                                           host
     +87  1  LFR_CAPS        LFR_C_*, what this host fills (0 from an older host, which leaves the
                             fields below 0): LFR_C_INVLIST +88..+93 and op 50, LFR_C_REQNICK
                             LFR_REQ_ID and LFR_REQ_NICK, LFR_C_FRCRC op 40's WQ_FR_SRC_FRIENDS
                             entries carry WQ_FRE_CRC (a menu finds the game's cover by it)     host
     +88  1  LFR_NINV        the invitations waiting for this console, the one at LFR_INV included:
                             op 50's entries (0..WQ_FRI_MAX)                                    host
     +89  1  LFR_IGEN        the generation of that list (1..255, 0 skipped): it moves when an
                             invitation comes, goes or changes what it shows, never for the
                             seconds alone; op 50's +56 says the same counter                   host
     +90  4  LFR_INV_NEW     the greatest id of the list (the invitation that came last), u32 LE,
                             0 = none                                                           host
     +94  2  0                                                                                 host
     +96  4  LFR_SEEN_INV    the menu's: the LFR_INV_ID it announced last (0 = none)            menu
     +100 1  LFR_SEEN_NREQ   the menu's: the LFR_NREQ it announced last                         menu
     +101 1  LFR_SCREEN      the menu's: LFR_SCR_* the screen of these features it has open: 0 none,
                             LFR_SCR_FRIENDS, LFR_SCR_LISTS (the Link Play list, Players, the open
                             rooms, the marked games), LFR_SCR_SEARCH; written when it opens one,
                             zeroed when it closes it and at the menu's boot                    menu
     +102 26 0                                                                                 menu
     +128 4  LFR_REQ_ID      with LFR_C_REQNICK: the account that asked to be a friend last (of the
                             requests LFR_NREQ counts), u32 LE: what WQ_FRA_ACCEPT / WQ_FRA_REFUSE
                             carry; 0 = none                                                    host
     +132 25 LFR_REQ_NICK    ... its nickname, coded as LR_PEER, NUL-terminated; empty = none   host
     +157 35 0                                                                                 host
     +192 64 0, nobody's
   The host reads LFR_SCREEN with the rest of the block, at least every 2 s while NETBLK's mode is menu (with its
   look at NETBLK: no request of the cart's), and asks the cloud faster while it is not 0 (the cloud sets the pace).
   The host owns +0..+95 (LFR_HOST_LEN) and +128..+191 (LFR_HOST2, LFR_HOST2_LEN) and writes them in one VPUT
   whose last range is +0..+3 (the magic, the version and LFR_GEN): whenever the account's requests or its waiting
   invitations change, and at least every 10 s while an invitation waits (LFR_INV_SECS); it never writes +96..+127
   nor +192..+255.  LFRIEND_VERSION stays 1: a menu takes the block only with the version it knows, and the new
   fields are told by LFR_CAPS alone.  A reader copies +0..+95 and takes the
   copy only with the magic, a version it knows and the same LFR_GEN before and after.  An answered, cancelled,
   expired invitation, or one another console of the account took: LFR_INV 0.  The menu, in its idle loop (as it
   looks at the ROM index), announces an invitation once per LFR_INV_ID (icon, sound, the first row of the main
   menu) and writes LFR_SEEN_INV, and the requests only when LFR_NREQ grows past LFR_SEEN_NREQ (which it then
   writes, and lowers when LFR_NREQ comes down); a new generation alone (the seconds moving) announces nothing.
   A menu that knows LFR_C_INVLIST announces instead once per LFR_INV_NEW (when it is greater than LFR_SEEN_INV,
   which it then writes with it): an invitation that comes while another waits is announced too, and one that goes
   never makes an older one announced again; the count is LFR_NINV, and the list op 50 (read again when LFR_IGEN
   moves).  With LFR_C_REQNICK the requests' notice names LFR_REQ_NICK.
   With a game running nobody reads the block: the host asks RA_SFX for RS_K_INVITE once per LFR_INV_ID (a host
   with LFR_C_INVLIST: once per LFR_INV_NEW; never with LFR_F_QUIET) and the invitation waits for the menu.  Valid only while the host area (NETBLK +448) says
   'H','S': the firmware zeroes the whole block at its boot (the menu's bytes too: PSRAM comes up with anything),
   and its magic alone where it zeroes LPOLICY's when the host goes quiet in the menu; the host writes it again when
   it finds the cartridge.  A menu takes a NEW invitation (an LFR_INV_ID it has not announced) only from two copies
   in a row that are the same: a copy taken across the host's write may hold half of it.  No host with the friends or
   finding players: magic 0.  Nothing of it ever goes to the card.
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
#define NB_H_CAPS2          25        /* v2: 0 from a firmware before it */
#define NB_H_STATE          26        /* NB_ST_*: 0 from a firmware before it */
#define NB_H_LPMAP          27        /* v2: NB_LPMAP_* of the game's core, with the GAME_START (NB_CAP2_LPMAP) */
#define NB_H_CAPS3          28        /* NB_CAP3_*: 0 from a firmware before it */
#define NB_H_GFLAGS2        29        /* NB_GF2_*: 0 from a firmware before it */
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

#define NB_ST_LOADING       0x01      /* +26: a game load from the menu is under way (STATE above) */
#define NB_ST_XCCRC         0x02      /* +26: LPX holds the soft CPU image's CRC32 (XCCRC above) */
#define NB_ST_XCPEND        0x04      /* +26: this game's identity has XCCRC too (Xeno Crisis on map 3) */

#define NB_GF_PATCHED       0x01      /* an IPS/BPS patch was applied at load */
#define NB_GF_HOOK          0x02      /* the in-game hook is on for this game */
#define NB_GF_NOWRAM        0x04      /* the core has no WRAM mirror (only base and DSP have one) */
#define NB_GF_HARDCORE      0x08      /* RetroAchievements hardcore is in force */
#define NB_GF_RA_OFF        0x10      /* RetroAchievements is off for this game: no capture runs */
#define NB_GF_LINKPLAY      0x20      /* the game was loaded in Link Play mode (LPARM) */
#define NB_GF_GBCORE        0x40      /* a Game Boy core runs (SGB or GBC) and the host reaches its registers at 0x80FF00-0x80FFFF */
#define NB_GF_CRC           0x80      /* +12 holds the ROM's CRC32 */
#define NB_GF2_SDK          0x01      /* GFLAGS2: the game SDK's mailbox is open for this game (sdk_abi.h, SRAM_SDK_MB_ADDR) */
#define NB_GF2_SDK_ASKED    0x02      /* GFLAGS2: the game carries the SDK descriptor, open or not (the reason: IDREG +5) */

#define NB_CAP_RA_CFG       0x01      /* the RetroAchievements mode comes from the cartridge's CFG */
#define NB_CAP_RADIO        0x02      /* this firmware serves internet radio (radio.h, SNES_CMD_RADIO) */
#define NB_CAP_RADIO_TOWN   0x04      /* ... and opens a session in the BS-X Town on the host's RH_REQ (radio.h) */
#define NB_CAP_RA_SFX       0x08      /* this firmware plays the unlock sound the host asks for in RA_SFX */
#define NB_CAP_RA_LIST      0x10      /* this firmware keeps RALIST's bank for the host's achievement list */
#define NB_CAP_LINKPLAY     0x20      /* this firmware has the Link Play mode and the CRC on request (LPARM) */
#define NB_CAP_ROOM         0x40      /* this firmware keeps LROOM for the host's rooms and serves SNES_CMD_LINK_GAME */
#define NB_CAP_CLOCK_MANUAL 0x80      /* the user turned "Set clock via Link" off: do not set the cart's clock */
#define NB_CAP2_LPSAVE      0x01      /* CAPS2: the Link Play mode shares a save (LPARM v2: LP_F_SAVE, LP_F_KEEP) */
#define NB_CAP2_FWCHAN      0x02      /* CAPS2: the menu loaded last has the update channel's row (MENU_CAP_FEAT_FWCHAN) */
#define NB_CAP2_FILECRC     0x04      /* CAPS2: the USB server's CRC opcode (0x10): card files hashed on the cart, in the menu */
#define NB_CAP2_FONTTXT     0x08      /* CAPS2: the menu loaded last takes the host's names in its font's codes (MENU_CAP_FEAT_FONTTXT) */
#define NB_CAP2_LPMAP       0x10      /* CAPS2: this firmware writes NB_H_LPMAP with every GAME_START ("Link Play", THE MAP) */
#define NB_CAP2_LPGSU       0x20      /* CAPS2: this board has a GSU core with the map (NB_LPMAP_GSU): Mk.III always, Mk.II with fpga_gsulp.bit on the card */
#define NB_CAP2_PAL         0x40      /* CAPS2: the session's game will run at 50 Hz: the ROM's region in pair mode, else the console's (MENU_CAP_FEAT_VIDEO) */
#define NB_CAP2_RIXPARTS    0x80      /* CAPS2: this firmware's release reads the ROM index in parts (romidx_fmt.h): a host writes one only then */
#define NB_CAP3_LPMAP3      0x01      /* CAPS3: this firmware publishes map 3 (NB_LPMAP_ROMBLOB) and XCCRC ("Link Play", THE MAP) */
#define NB_CAP3_FILEKEY     0x02      /* CAPS3: the CRC opcode (0x10) takes FILECRC_MODE_KEY: a ROM's quick key (romidx_fmt.h) on the cart */
#define NB_CAP3_SDK         0x04      /* CAPS3: this firmware opens the game SDK's mailbox (sdk_abi.h) and writes NB_H_GFLAGS2 */
#define NB_CAP3_FILEOFF     0x08      /* CAPS3: the FILE space's GET and PUT take NB_USB_F_FILEOFF (a file in pieces) */
#define NB_CAP3_FILELEN     0x10      /* CAPS3: with NB_USB_F_FILEOFF a FILE GET's non-zero size (bytes 252..255) is a maximum */
#define NB_CAP3_LGPATH      0x20      /* CAPS3: SNES_CMD_LINK_GAME takes LR_WHERE_PATH and answers LR_G_MISSING ("Rooms") */
#define NB_CAP3_FRIENDS     0x40      /* CAPS3: the menu loaded last has the friends' screens (MENU_CAP_FEAT2_FRIENDS); with it RS_KIND 1..4 */
#define NB_CAP3_MATCH       0x80      /* CAPS3: ... the screens of finding players (MENU_CAP_FEAT2_MATCH); with it RS_KIND 1..4 */
#define NB_USB_F_FILEOFF    0x20      /* the USB command's flag (byte 6): an offset at NB_USB_FILEOFF_AT (NB_CAP3_FILEOFF) */
#define NB_USB_FILEOFF_AT   248       /* ... big-endian, bytes 248..251 of the command */

#define LPX_XCCRC           0         /* LPX (SRAM_LPX_ADDR): the soft CPU image's CRC32, with NB_ST_XCCRC */
#define LPX_HOOK_RESET      4         /* ... hook words written again at the session resets (diagnostics) */
#define LPX_HOOK_RUN        5         /* ... hook found lost while the game ran (diagnostics) */
#define LPX_XC_RESTARTS     6         /* ... soft CPU restarts by session resets (diagnostics) */
#define LPX_SIZE            8

#define NB_LPMAP_NONE       0         /* NB_H_LPMAP: the core has no Link Play map (or an older firmware) */
#define NB_LPMAP_IDENT      1         /* ... $2BB2 opens the BRAM and $E0-$EF on PSRAM at the same address */
#define NB_LPMAP_GSU        2         /* ... the GSU core: USB address = the 65816's | SRAM_LP_WIN_GSU_BIAS ($E8-$EF mirrors $E0-$E7); SlowROM */
#define NB_LPMAP_ROMBLOB    3         /* ... the BRAM at $2A00-$2BFF by FEAT_CMD_UNLOCK, the host's code in the ROM image (sa1, xc with the hook; in the mode) */

#define NB_EV_MENU_READY    1
#define NB_EV_GAME_START    2
#define NB_EV_GAME_EXIT     3
#define NB_EV_SAVE_WRITTEN  4
#define NB_EV_CFG_CHANGED   5
#define NB_EV_WIFI_REQ      6
#define NB_EV_BSX_LOAD      7         /* a BS-X cart is loading: the host writes the page window, then acks */

#define NB_BSX_WAIT_MS      1500      /* how long a BS-X load waits for the host's ack */
#define NB_HOST_SILENT_MS   10000     /* no USB command for this long in the menu: the host area is cleared */

#define NB_SAVE_SRM         1         /* battery save, slot 1..4; 5 = the Link Play save (<stem>.lp.srm) */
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
/* LPOLICY (SRAM_LPOLICY_ADDR): the host's policy and its message */
#define LPOLICY_SIZE        256
#define LPOL_MAGIC0         'P'
#define LPOL_MAGIC1         'L'
#define LPOL_VERSION        1
#define LPOL_O_MAGIC        0
#define LPOL_O_VERSION      2
#define LPOL_O_ACTION       3
#define LPOL_O_ID           4         /* u16 LE */
#define LPOL_O_FEATURES     6         /* u16 LE, LPOL_F_* */
#define LPOL_O_COUNTER      8
#define LPOL_O_ACK          10        /* u16 LE, the menu's */
#define LPOL_O_TEXT         16
#define LPOL_TEXT_LEN       240       /* with its NUL */
#define LPOL_A_NONE         0
#define LPOL_A_NOTICE       1
#define LPOL_A_DISABLE      2
#define LPOL_A_UPDATE       3
#define LPOL_F_RA           0x0001    /* RetroAchievements */
#define LPOL_F_RA_HC        0x0002    /* RetroAchievements hardcore (softcore stays) */
#define LPOL_F_LINKPLAY     0x0004    /* Link Play rooms */
#define LPOL_F_GBLINK       0x0008    /* the Game Boy link cable over the network */
#define LPOL_F_CLOUD        0x0010    /* the cloud's saves (backup, the Saves screen's cloud column) */
#define LPOL_F_RADIO        0x0020    /* internet radio */
#define LPOL_F_BSX          0x0040    /* the Satellaview broadcast from the network */
#define LPOL_F_PATCHES      0x0080    /* patches from the cloud */
#define LPOL_F_PRESENCE     0x0100    /* the presence report (Discord) */
#define LPOL_F_SDK          0x0200    /* the game SDK: a host serves no mailbox (sdk_abi.h) */
#define LPOL_F_FRIENDS      0x0400    /* the friends list, its presence and invitations (ops 40..43, WQ_RM_RF_INVITE to a friend) */
#define LPOL_F_MATCH        0x0800    /* finding players: open rooms, available, challenges, the quick match (ops 45, 46) */
#define LPOL_F_THEMES       0x1000    /* themes from the cloud (ops 47, 48) */
#define LPOL_F_ALL          0xFFFF    /* with LPOL_A_UPDATE: bits a host does not know yet are off too */
_Static_assert(LPOL_O_TEXT + LPOL_TEXT_LEN == LPOLICY_SIZE, "LPOLICY's text ends the block");
/* NOWPLAY (SRAM_NOWPLAY_ADDR): what the menu's .spc / .nsf / .pcm player plays, for a host's "listening" (the
   Discord presence).  The firmware is the only writer: the whole block at every change (a track starts, the next one,
   the player closes), NP_SEQ +1 each time and the magic last.  NP_KIND 0 = nothing plays (the player closed, a game
   started); a paused track still counts.  The texts are Windows-1252 (an ID666 tag or an NSF header is Latin-1, a
   file name is the card's code page), NUL-terminated, cut to fit: an .spc's song title and its game, an .nsf's title
   and its artist, a .pcm's file name without the extension and its folder's name.  A firmware without it leaves the
   magic off. */
#define NOWPLAY_SIZE        128
#define NOWPLAY_VERSION     1
#define NP_MAGIC0           'N'
#define NP_MAGIC1           'P'
#define NP_O_MAGIC          0
#define NP_O_VERSION        2
#define NP_KIND             3         /* NP_K_* */
#define NP_SEQ              4         /* +1 at every change */
#define NP_TITLE            16
#define NP_SUB              72
#define NP_TEXT_LEN         56        /* with the NUL */
#define NP_K_NONE           0
#define NP_K_SPC            1
#define NP_K_NSF            2
#define NP_K_PCM            3
_Static_assert(NP_SUB + NP_TEXT_LEN == NOWPLAY_SIZE, "NOWPLAY's second text ends the block");
/* LFRIEND (SRAM_LFRIEND_ADDR): the friend requests and the invitation waiting for this console */
#define LFRIEND_SIZE        256
#define LFRIEND_VERSION     1
#define LFR_MAGIC0          'F'       /* the values at LFR_O_MAGIC */
#define LFR_MAGIC1          'R'
#define LFR_O_MAGIC         0
#define LFR_O_VERSION       2
#define LFR_GEN             3         /* +1 at every publication (0 skipped), written last */
#define LFR_NREQ            4         /* friend requests waiting, 255 = 255 or more */
#define LFR_INV             5         /* LFR_INV_NONE / LFR_INV_PENDING */
#define LFR_INV_KIND        6         /* WQ_RM_KIND_* */
#define LFR_INV_ORIGIN      7         /* LFR_O_* */
#define LFR_INV_ID          8         /* u32 LE, never 0 with LFR_INV_PENDING */
#define LFR_INV_CRC         12        /* 8 hex digits in capitals, no NUL */
#define LFR_INV_SECS        20        /* u16 LE: the seconds left when published */
#define LFR_FLAGS           22        /* LFR_F_* */
#define LFR_INV_BARS        23        /* 1..3, 0 = not known */
#define LFR_INV_NICK        24        /* char[WQ_FR_NICK_LEN], coded as LR_PEER */
#define LFR_INV_GAME        49        /* char[LFR_INV_GAME_LEN] */
#define LFR_INV_GAME_LEN    37
#define LFR_LREV            86        /* moves when the friends list or a relation changed: op 40 again */
#define LFR_CAPS            87        /* LFR_C_*: what this host fills (0 from an older one) */
#define LFR_NINV            88        /* LFR_C_INVLIST: the invitations waiting, op 50's entries */
#define LFR_IGEN            89        /* ... their list's generation (1..255, 0 skipped), op 50's +56 */
#define LFR_INV_NEW         90        /* ... u32 LE: the greatest id of the list, 0 = none */
#define LFR_HOST_LEN        96        /* +0..+95: the host's */
#define LFR_HOST2           128       /* +128..+191: the host's too */
#define LFR_HOST2_LEN       64
#define LFR_REQ_ID          128       /* LFR_C_REQNICK: u32 LE, the account that asked last, 0 = none */
#define LFR_REQ_NICK        132       /* ... char[WQ_FR_NICK_LEN], coded as LR_PEER */
#define LFR_C_INVLIST       0x01      /* LFR_CAPS: LFR_NINV, LFR_IGEN, LFR_INV_NEW and op 50 (WIFI_OP_FR_INVITES) */
#define LFR_C_REQNICK       0x02      /* ... LFR_REQ_ID and LFR_REQ_NICK */
#define LFR_C_FRCRC         0x04      /* ... op 40's WQ_FR_SRC_FRIENDS entries carry WQ_FRE_CRC, the game the friend plays */
#define LFR_SEEN_INV        96        /* the menu's: u32, the LFR_INV_ID it announced last */
#define LFR_SEEN_NREQ       100       /* the menu's: the LFR_NREQ it announced last */
#define LFR_SCREEN          101       /* the menu's: LFR_SCR_*, the screen open */
#define LFR_SCR_NONE        0
#define LFR_SCR_FRIENDS     1         /* the friends */
#define LFR_SCR_LISTS       2         /* the Link Play list, Players, the open rooms, the marked games */
#define LFR_SCR_SEARCH      3         /* the quick match */
#define LFR_INV_NONE        0
#define LFR_INV_PENDING     1
#define LFR_ORG_FRIEND      0         /* LFR_INV_ORIGIN: a friend's invitation */
#define LFR_ORG_PUBLIC      1         /* ... a challenge of a player who saw this account available */
#define LFR_F_QUIET         0x01      /* LFR_FLAGS: the account is Busy: no announcement (icon, sound) */
#define LFR_F_RELAY         0x02      /* ... the match would go through the relay */
_Static_assert(LFR_INV_CRC + 8 == LFR_INV_SECS && LFR_INV_SECS + 2 == LFR_FLAGS && LFR_INV_NICK == LFR_INV_BARS + 1
               && LFR_INV_NICK + 25 == LFR_INV_GAME && LFR_INV_GAME + LFR_INV_GAME_LEN <= LFR_HOST_LEN
               && LFR_INV_GAME + LFR_INV_GAME_LEN <= LFR_LREV && LFR_LREV < LFR_HOST_LEN
               && LFR_SEEN_INV == LFR_HOST_LEN && LFR_SEEN_NREQ + 1 == LFR_SCREEN && LFR_SCREEN < LFRIEND_SIZE,
               "LFRIEND's fields: the host's part, then the menu's");
_Static_assert(LFR_LREV + 1 == LFR_CAPS && LFR_CAPS + 1 == LFR_NINV && LFR_NINV + 1 == LFR_IGEN && LFR_IGEN + 1 == LFR_INV_NEW
               && LFR_INV_NEW + 4 <= LFR_HOST_LEN && LFR_HOST2 >= LFR_SCREEN + 1 && LFR_REQ_ID == LFR_HOST2
               && LFR_REQ_NICK == LFR_REQ_ID + 4 && LFR_REQ_NICK + 25 <= LFR_HOST2 + LFR_HOST2_LEN
               && LFR_HOST2 + LFR_HOST2_LEN <= LFRIEND_SIZE && LFRIEND_SIZE == 256,
               "LFRIEND's second part: the list's fields in the host's first part, the request's in its second");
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
#define WQ_REQ_BSX_TXT      7         /* BSX_STATUS / BSX_SET: WQ_BSX_TXT_MARK = the speed row in parts */
#define WQ_BSX_TXT_MARK     0x4B      /* 'K' */
#define WQ_A_BSX_TXT        60        /* WQ_BSX_TXT_MARK: LT_BSXSPD_ROW is the label, the values follow */
#define WQ_A_BSX_FAST       61        /* char[WQ_A_BSX_VAL_LEN] NUL */
#define WQ_A_BSX_ORIG       74
#define WQ_A_BSX_VAL_LEN    13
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
#define WQ_SCF_ALLDAY       0x02      /* BSX_SCHED: the programme runs the whole day (the times say nothing) */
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
#define WQ_A_NAT            52        /* STATUS, hosts >= 0.26.0: the NAT type measured, WQ_NAT_* */
#define WQ_NAT_PRESENT      0x80      /* WQ_A_NAT: a measurement is there (0 = nothing known) */
#define WQ_NAT_TYPE         0x07      /* ... the type: */
#define WQ_NAT_OPEN         1
#define WQ_NAT_MODERATE     2
#define WQ_NAT_STRICT       3
#define WQ_NAT_BLOCKED      4
#define WQ_NAT_METHOD       0x18      /* ... how the port was opened, (WQ_A_NAT & this) >> WQ_NAT_MSHIFT: */
#define WQ_NAT_MSHIFT       3
#define WQ_NAT_M_NONE       0
#define WQ_NAT_M_PCP        1
#define WQ_NAT_M_NATPMP     2
#define WQ_NAT_M_UPNP       3
#define WQ_NAT_CGNAT        0x20      /* ... behind the provider's NAT (carrier-grade) */
#define WQ_NAT_STALE        0x40      /* ... measured more than an hour ago */
#define WQ_SC_OK           0         /* WQ_A_SC_STATE */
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
#define WQ_FWF_CHAN         0x08      /* the host has the update's channels: WIFI_OP_FW_CHAN, WQ_A_FW_CHAN, WQ_A_FW_SRC */
#define WQ_FWF_SHORTVER     0x10      /* the host reads both forms of the cartridge's version ("1.11.2-br-3.0b20", "3.0b21"); a menu on the short form installs only through such a host */
#define WQ_FWF_COLDER       0x20      /* the cartridge's offer is the stable channel's release under the beta it runs (an earlier version) */
#define WQ_FWF_HOLDER       0x40      /* the host's own offer is the same: the release under the beta it runs */
#define WQ_REQ_FW_CHAN      2         /* FW_CHAN: WQ_FWC_* */
#define WQ_FWC_STABLE       1         /* WQ_REQ_FW_CHAN, WQ_A_FW_CHAN: the releases */
#define WQ_FWC_BETA         2         /* the betas too */
#define WQ_A_FW_CHAN        144       /* WQ_FWC_* */
#define WQ_A_FW_SRC         145       /* WQ_FWSRC_* */
#define WQ_FWSRC_NONE       0         /* WQ_A_FW_SRC: nothing found yet */
#define WQ_FWSRC_CDN        1         /* the channel's manifest */
#define WQ_FWSRC_GITHUB     2         /* GitHub's latest release, without a manifest */
#define WQ_FWE_NONE         0         /* WQ_A_FW_ERR */
#define WQ_FWE_NONET        1         /* not on a network */
#define WQ_FWE_RADIO        2         /* the internet radio plays */
#define WQ_FWE_BUSY         3         /* an update runs already (the host's page started it) */
#define WQ_FWE_NOUPD        4         /* nothing to install */
#define WQ_FWE_DOWNLOAD     5         /* the download failed or was cut */
#define WQ_FWE_WRITE        6         /* the card refused a file */
#define WQ_FWE_IMAGE        7         /* the new version was refused (its check failed) */
#define WQ_FWE_OTHER        8
/* the Game Boy link cable ops (a host that answers GBL_STATUS with WQ_A_GBL_MAGIC) */
#define WQ_REQ_GBL_MODE     2         /* GBL_SET: WQ_GBL_MODE_* */
#define WQ_REQ_GBL_CODE     3         /* room-join: char[7] NUL, 6 characters of WQ_GBL_CODE_ALPHABET */
#define WQ_GBL_CODE_LEN     7         /* with its NUL */
#define WQ_REQ_GBL_HOST     99        /* local-connect: char[63] NUL, "name" or "name:port"; empty = the stored one */
#define WQ_GBL_HOST_LEN     63        /* with its NUL */
#define WQ_GBL_CODE_ALPHABET "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"
#define WQ_A_GBL_MAGIC      52        /* 'L' */
#define WQ_A_GBL_MODE       53        /* WQ_GBL_MODE_* */
#define WQ_A_GBL_STATE      54        /* WQ_GBL_ST_* */
#define WQ_A_GBL_REASON     55        /* WQ_GBL_R_* */
#define WQ_A_GBL_PORT       56        /* WQ_GBL_PORT_* */
#define WQ_A_GBL_FLAGS      57        /* WQ_GBLF_* */
#define WQ_A_GBL_CODE       58        /* char[WQ_GBL_CODE_LEN] */
#define WQ_A_GBL_HOST       88        /* char[WQ_GBL_HOST_LEN] */
#define WQ_A_GBL_PEER       151       /* char[WQ_A_GBL_PEER_LEN] */
#define WQ_A_GBL_PEER_LEN   33
#define WQ_GBL_MODE_OFF     0         /* WQ_REQ_GBL_MODE, WQ_A_GBL_MODE */
#define WQ_GBL_MODE_LHOST   1         /* local network: wait for the other side to connect */
#define WQ_GBL_MODE_LCONN   2         /* local network: connect to WQ_REQ_GBL_HOST */
#define WQ_GBL_MODE_RHOST   3         /* a room on the relay: create it (the answer brings its code) */
#define WQ_GBL_MODE_RJOIN   4         /* a room on the relay: enter the one WQ_REQ_GBL_CODE names */
#define WQ_GBL_MODE_LAST    4
#define WQ_GBL_ST_OFF       0         /* WQ_A_GBL_STATE: the mode is off */
#define WQ_GBL_ST_IDLE      1         /* a mode is set; no Game Boy game runs */
#define WQ_GBL_ST_WAIT      2         /* waiting for the other side */
#define WQ_GBL_ST_LINKED    3         /* linked (WQ_A_GBL_PEER names the other side when known) */
#define WQ_GBL_ST_ERROR     4         /* stopped: WQ_A_GBL_REASON says why */
#define WQ_GBL_R_NONE       0         /* WQ_A_GBL_REASON */
#define WQ_GBL_R_NOTPAIRED  1         /* a room mode, and the host is not paired (or its token was refused) */
#define WQ_GBL_R_NOINET     2         /* the relay cannot be reached: no internet */
#define WQ_GBL_R_RELAYOFF   3         /* the relay is switched off */
#define WQ_GBL_R_BADCODE    4         /* no room by that code, or the code expired */
#define WQ_GBL_R_FULL       5         /* two are in the room already */
#define WQ_GBL_R_IDLE       6         /* the room was closed for lack of traffic */
#define WQ_GBL_R_PEERLEFT   7         /* the other side left */
#define WQ_GBL_R_CLOSED     8         /* the room ended (replaced, its time limit) */
#define WQ_GBL_R_RATE       9         /* too many rooms created: try later */
#define WQ_GBL_R_NOHOST     10        /* local-connect without an address */
#define WQ_GBL_R_NONET      11        /* the host is not on a network */
#define WQ_GBL_R_MODOFF     12        /* the host's link cable module is switched off (its own page turns it on) */
#define WQ_GBL_R_UNREACH    13        /* local-connect: the other side did not answer, or speaks another protocol version */
#define WQ_GBL_R_BADARG     14        /* GBL_SET: a mode, an address or a code the host does not take */
#define WQ_GBL_R_LAST       14
#define WQ_GBL_R_UNKNOWN    255       /* a reason the host has no code for: "not available" */
#define WQ_GBL_PORT_UNKNOWN 0         /* WQ_A_GBL_PORT: no Game Boy game runs */
#define WQ_GBL_PORT_NONE    1         /* the core that runs has no link port */
#define WQ_GBL_PORT_FULL    2         /* the full port */
#define WQ_GBL_PORT_MIN     3         /* the minimal port (the Mk.II's SGB core) */
#define WQ_GBLF_PAIRED      0x01      /* WQ_A_GBL_FLAGS: the host is paired with a cloud account */
_Static_assert(WQ_A_FW_FILE + WQ_A_FW_FILELEN <= WQ_A_VER, "the update fields must end before the version text");
_Static_assert(WQ_A_FW_CLAT + WQ_A_FW_VERLEN <= WQ_A_FW_HLAT && WQ_A_FW_HLAT + WQ_A_FW_HLATLEN <= WQ_A_FW_FILE, "the update fields overlap");
_Static_assert(WQ_A_FW_FILE + WQ_A_FW_FILELEN <= WQ_A_FW_CHAN && WQ_A_FW_SRC < WQ_A_VER, "the channel's fields sit after the file");
_Static_assert(WQ_A_BSX_LIST + WQ_A_BSX_NMAX * WQ_A_BSX_ENT <= WQ_A_VER, "the BSX list must end before the version text");
_Static_assert(WQ_A_SC_LIST + WQ_SC_PER * WQ_SC_ENT <= WQ_A_VER, "a schedule page must end before the version text");
_Static_assert(WQ_A_SC_NAME + WQ_A_SC_NAME_LEN <= WQ_A_SC_LIST, "the schedule's header must end before its list");
_Static_assert(WQ_SC_E_BNAME + WQ_SC_BNAME_LEN == WQ_SC_ENT, "a schedule entry is 42 B");
_Static_assert(WQ_SC_MAX % WQ_SC_PER == 0, "whole pages");
_Static_assert(WQ_SC_E_TEXT + WQ_SC_TEXT_LEN == WQ_SC_ENT, "a legend line fills its entry");
_Static_assert(WQ_A_LG_DESC + WQ_A_LG_DESC_LEN <= WQ_A_LED, "the legend row's description must end before the LED");
_Static_assert(WQ_A_QR_BITS + WQ_A_QR_BITS_LEN <= WQ_A_LG_LABEL && WQ_A_LG_LABEL + WQ_A_LG_LABEL_LEN <= WQ_A_VER,
               "the legend row's text sits between the QR code and the version text");
_Static_assert(WQ_REQ_GBL_CODE + WQ_GBL_CODE_LEN <= WQ_REQ_PASS && WQ_REQ_GBL_HOST >= WQ_REQ_PASS + 64
               && WQ_REQ_GBL_HOST + WQ_GBL_HOST_LEN <= WQ_REQ + WQ_REQ_LEN,
               "the link cable request's fields stay out of the password field, which the menu wipes");
_Static_assert(WQ_A_GBL_CODE + WQ_GBL_CODE_LEN <= WQ_A_GBL_HOST && WQ_A_GBL_HOST + WQ_GBL_HOST_LEN <= WQ_A_GBL_PEER
               && WQ_A_GBL_PEER + WQ_A_GBL_PEER_LEN <= WQ_A_VER, "the link cable answer's fields overlap");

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
#define WIFI_OP_RADIO_LIST  33        /* a page of the radio's stations (WQ_REQ_RDL_PAGE), a host with LR_HC_RADIOLIST */
#define WIFI_OP_BSX_STATUS  15        /* the Satellaview broadcast: state and transmissions */
#define WIFI_OP_BSX_SET     16        /* the Satellaview choices (WQ_REQ_BSX_*) */
#define WIFI_OP_BSX_SCHED   17        /* a page of the chosen transmission's schedule */
#define WIFI_OP_FW_STATUS   20        /* the firmware updates: what the host knows (WQ_REQ_FW_CHECK = 1: look first) */
#define WIFI_OP_FW_INSTALL  21        /* install one (WQ_REQ_FW_WHAT) */
#define WIFI_OP_FW_CHAN     27        /* the cartridge's update channel (WQ_REQ_FW_CHAN), then a look */
#define WIFI_OP_LED_LEGEND  22        /* a page of the LED's legend, as WIFI_OP_BSX_SCHED answers */
#define WIFI_OP_RA_GAME     23        /* the game sheet's RetroAchievements line for the ROM whose CRC32 is at WQ_REQ */
#define WIFI_OP_GBL_STATUS  24        /* the Game Boy link cable: the mode and the state */
#define WIFI_OP_GBL_SET     25        /* choose its mode (WQ_REQ_GBL_*) */
#define WIFI_OP_RESTART     38        /* restart the host, its power only (a host 0.34.0 or later) */
#define WIFI_OP_ROMIDX      39        /* the host's ROM index of the card (WQ_REQ_RIX_CMD): its state, a walk, a cancel */
/* the LED's brightness from the menu (a host with LR_HC2_LEDBRIGHT) */
#define WIFI_OP_LED_BRIGHT  44        /* WQ_REQ_LEDB_LVL: 1..WQ_LEDB_LEVELS = store that level, 0 = read it */
#define WQ_REQ_LEDB_LVL     2         /* block offset of the request's level (WQ_REQ + 0) */
#define WQ_LEDB_LEVELS      5
#define WQ_A_LEDB_MAGIC     52        /* 'Y', in an OK and in a FAIL */
#define WQ_A_LEDB_LVL       53        /* the level now, 1..WQ_LEDB_LEVELS (0 = no LED driver) */
#define WQ_A_LEDB_N         54        /* WQ_LEDB_LEVELS */
#define WQ_A_LEDB_RAW       55        /* the brightness now, 1..255 */
#define WQ_A_LEDB_PCT       56        /* ... in percent, 1..100 */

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
#define WIFI_ST_RDL_STALE   11        /* RADIO_START with WQ_RD_LMARK: the stations' list changed since the menu read it */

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
#define RS_R_KIND           8         /* a kind past RS_K_LAST */
#define RS_K_UNLOCK         0         /* RS_KIND: the RetroAchievements unlock sound (CFG.ra_sound's file) */
#define RS_K_CURSOR         1         /* ... the menu's effects, by the menu's numbers: /sd2snes/sfx_cursor.pcm */
#define RS_K_CONFIRM        2         /* ... sfx_confirm.pcm */
#define RS_K_BACK           3         /* ... sfx_back.pcm */
#define RS_K_ERROR          4         /* ... sfx_error.pcm */
#define RS_K_LAST           4
#define RS_K_INVITE         RS_K_CONFIRM   /* an invitation or a challenge with a game running (LFRIEND) */

/* LPARM (SRAM_LPARM_ADDR) */
#define LPARM_SIZE          32
#define LPARM_VERSION       2         /* the layout a host writes */
#define LPARM_VERSION_MIN   1         /* ... and the oldest the firmware takes (its first 8 bytes) */
#define LP_MAGIC            0
#define LP_VER              2
#define LP_FLAGS            3
#define LP_FILL             4
#define LP_FILL_REQ         5
#define LP_RESULT           6
#define LP_FILL_DONE        7
#define LP_KEEP_CRC         8         /* v2, u32, host */
#define LP_APPLY            12        /* v2, host: a request number, never 0 */
#define LP_HOST_V2_END      16        /* the host's bytes of v2: +8..+15 */
#define LP_SV_RES           16        /* v2, firmware: LP_SV_* */
#define LP_KEEP_ON          17        /* v2, firmware */
#define LP_APPLY_DONE       18        /* v2, firmware */
#define LP_BACKUP           19        /* v2, firmware: LP_BK_* */
#define LP_SV_LEN           20        /* v2, u32, firmware */
#define LP_SV_CRC           24        /* v2, u32, firmware */
#define LP_APPLY_CRC        28        /* v2, u32, firmware */
#define LP_FW_V2            LP_SV_RES /* the firmware's bytes of v2: +16..+31, written together at a load */
#define LP_F_ARM            0x01      /* load the next game in Link Play mode; cleared = leave it */
#define LP_F_CRC            0x02      /* compute the running ROM's CRC32 (NB_GF_CRC) */
#define LP_F_SAVE           0x04      /* v2: stage the game's save file at the load (SRAM_LP_SAVE_ADDR) */
#define LP_F_KEEP           0x08      /* v2: the RAM is the session's save: written to the card at the end if it changed */
#define LP_F_BACKUP         0x10      /* v2, with LP_F_KEEP: the save file replaced is kept first (LP_BK_OWN: none is) */
#define LP_BK_SLOT1         1         /* LP_BACKUP 1..4: kept as save slot 1..4 of the game (the slot numbers users see) */
#define LP_BK_BAK           0x0B      /* ... as "<file>.bak" (no slot free) */
#define LP_BK_OWN           0x0C      /* nothing to keep: the session's save went to the game's Link Play save */
#define LP_BK_NOFILE        0x0E      /* there was no save file to keep */
#define LP_BK_FAIL          0x0F      /* it could not be kept: the session's RAM was not written */
#define LP_SV_NONE          0         /* not asked (no LP_F_SAVE), or a firmware before the shared save */
#define LP_SV_STAGED        1         /* the save file is in the window, LP_SV_CRC */
#define LP_SV_NOFILE        2         /* the game has no save file on this card: the window holds the fresh RAM */
#define LP_SV_NOSAVE        3         /* nothing staged: no battery RAM, a Sufami Turbo cart, more than LP_SAVE_MAX */
#define LP_SV_ERROR         4         /* the card failed reading the save, or it sits at its old place: nothing to share */
#define LP_SAVE_MAX         0x20000UL /* the most save RAM staged (128 KB) */
_Static_assert(LP_FILL_DONE == 7 && LP_KEEP_CRC == 8 && LP_APPLY_CRC + 4 == LPARM_SIZE,
               "LPARM v2 only appends to v1's 8 bytes");

/* Rooms: the room ops are the link cable's (WQ_REQ_GBL_*, WQ_A_GBL_*, WQ_GBL_*), and these come
   on top.  WQ_REQ_RM_* are offsets in the block, WQ_A_RM_* in the answer's payload. */
#define WIFI_OP_ROOM_STATUS WIFI_OP_GBL_STATUS
#define WIFI_OP_ROOM_SET    WIFI_OP_GBL_SET
#define WIFI_OP_LP_GAMES    26        /* a page of the games the host can play in a Link Play room (WQ_REQ_LPG_*) */
#define WIFI_OP_TZ_LIST     30        /* a page of the time zones' regions or of a region's cities (WQ_REQ_TZ_*) */
#define WIFI_OP_TZ_SET      31        /* choose the time zone (WQ_REQ_TZ_REGION, WQ_REQ_TZ_CITY) */
#define WQ_REQ_TZ_REGION    2         /* TZ_LIST, TZ_SET: a region's index; TZ_LIST: WQ_TZ_REGIONS */
#define WQ_REQ_TZ_PAGE      3         /* TZ_LIST: the page */
#define WQ_REQ_TZ_CITY      3         /* TZ_SET: the city's index in the region, WQ_TZ_FIRST */
#define WQ_TZ_REGIONS       0xFF      /* WQ_REQ_TZ_REGION: the list of the regions */
#define WQ_TZ_FIRST         0xFF      /* WQ_REQ_TZ_CITY: the region's first city */
#define WQ_TZ_NONE          0xFF      /* WQ_A_TZ_REG / _CITY: a fixed offset, no zone of the list */
#define WQ_A_TZ_MAGIC       52        /* 'Z' */
#define WQ_A_TZ_REG         53
#define WQ_A_TZ_CITY        54
#define WQ_A_TZ_N           55
#define WQ_A_TZ_PAGE        56
#define WQ_A_TZ_PN          57
#define WQ_A_TZ_OFF         58        /* i16, minutes east of UTC */
#define WQ_A_TZ_NOW         60        /* char[WQ_A_TZ_NOW_LEN] NUL */
#define WQ_A_TZ_NOW_LEN     24
#define WQ_A_TZ_NAMES       84        /* the page's names, NUL-terminated each */
#define WQ_A_TZ_NAMES_LEN   176
#define WQ_TZ_NAME_LEN      20        /* a name with its NUL, at most */
#define WQ_TZ_NMAX          48        /* names in a list, at most */
_Static_assert(WQ_A_TZ_NOW + WQ_A_TZ_NOW_LEN == WQ_A_TZ_NAMES && WQ_A_TZ_NAMES + WQ_A_TZ_NAMES_LEN <= WQ_A_VER,
               "the time zone answer's fields overlap");
/* WIFI_OP_RADIO_LIST: the request's field is an offset in the block (the BSX_SCHED's), the answer's in its payload */
#define WQ_REQ_RDL_PAGE     2         /* the page asked */
#define WQ_A_RDL_MAGIC      52        /* 'T', in an OK and in a FAIL */
#define WQ_A_RDL_N          53        /* stations in the whole list */
#define WQ_A_RDL_PAGE       54        /* the page these are */
#define WQ_A_RDL_GEN        55        /* the list's generation, 1..255 */
#define WQ_A_RDL_LIST       60        /* WQ_RDL_PER names of WQ_RDL_ENT B */
#define WQ_RDL_PER          6         /* stations a page */
#define WQ_RDL_ENT          32        /* a name with its NUL, zero-padded (RD_STATION_LEN) */
#define WQ_RDL_MAX          32        /* stations in a list, at most */
#define WQ_REQ_RD_LMARK     3         /* RADIO_START: WQ_RD_LMARK = the station is a place in a RADIO_LIST list (offsets in the block) */
#define WQ_REQ_RD_LGEN      4         /* ... that list's WQ_A_RDL_GEN */
#define WQ_RD_LMARK         0xC7
_Static_assert(WQ_A_RDL_LIST + WQ_RDL_PER * WQ_RDL_ENT <= WQ_A_VER, "a station page must end before the version text");
_Static_assert(WQ_A_BSX_ORIG + WQ_A_BSX_VAL_LEN < WQ_A_BSX_LIST, "the speed row's values overlap the list");
#define WQ_REQ_RM_KIND      10        /* WQ_RM_KIND_* */
#define WQ_REQ_RM_POLICY    11        /* WQ_RM_POL_* */
#define WQ_REQ_RM_CRC       12        /* Link Play: char[WQ_RM_CRC_LEN], the ROM's CRC32 as GI_CRC's text */
#define WQ_RM_CRC_LEN       9         /* 8 hex digits and the NUL */
#define WQ_REQ_RM_FLAGS     21        /* WQ_RM_RF_* */
#define WQ_RM_RF_PATH       0x01      /* LROOM's LR_PATH names the file to start (Link Play; the link cable: a Game Boy file) */
#define WQ_RM_RF_BYCRC      0x02      /* the host starts the file its ROM index has for WQ_REQ_RM_CRC: Link Play (WQ_LPGF_CARD); the link
                                         cable's invitations and open rooms with LR_HC2_FRIENDS / _MATCH (a .gb / .gbc) */
#define WQ_RM_RF_INVITE     0x04      /* an invitation (RHOST: WQ_REQ_RM_ID = the account) or its accept (RJOIN: = LFR_INV_ID), both kinds */
#define WQ_RM_RF_NMENU      0x08      /* Link Play: this menu shows the lobby of 3 to 5 players (every request it sends) */
#define WQ_RM_RF_LOBBY      0x10      /* ... with WQ_RM_RF_NMENU, a create of a game with seats is a lobby (without it: a room of two) */
#define WQ_RM_RF_PUBLIC     0x20      /* an open room (LR_HC2_MATCH), both kinds: RHOST opens one without a code, RJOIN enters WQ_REQ_RM_ID */
#define WQ_REQ_RM_ID        22        /* u32 LE, with WQ_RM_RF_INVITE or WQ_RM_RF_PUBLIC: an account, an invitation, a room */
#define WQ_REQ_RM_SACT      26        /* WQ_GBL_MODE_RSEARCH: WQ_RM_SACT_* */
#define WQ_RM_SACT_START    0         /* start the search */
#define WQ_RM_SACT_SKIP     1         /* not the player found, nor the pair made: the search goes on without that account (LR_MODE RSEARCH only) */
#define WQ_GBL_MODE_RSTART  5         /* WQ_REQ_GBL_MODE, Link Play kind only: the master starts the lobby in force */
#define WQ_GBL_MODE_RGAME   6         /* WQ_REQ_GBL_MODE, Link Play kind only: the game of WQ_REQ_RM_CRC's seats (WQ_A_RM_GSEATS) */
#define WQ_GBL_MODE_RSEARCH 7         /* WQ_REQ_GBL_MODE, Link Play kind only: the quick match (LR_HC2_MATCH, WQ_REQ_RM_SACT) */
#define WQ_RM_MODE_LAST     7         /* the last mode of a Link Play room (the link cable's: WQ_GBL_MODE_LAST) */
#define WQ_MM_COUNTDOWN     10        /* WQ_RM_ST_MATCHED (the quick match only): the seconds before the match starts by itself */
#define WQ_A_RM_GSEATS      76        /* WQ_GBL_MODE_RGAME's answer: the game's seats (3..5), 0 = a game of two */
#define WQ_RM_KIND_GBLINK   0         /* WQ_REQ_RM_KIND, WQ_A_RM_KIND, LR_KIND, LR_RES_KIND */
#define WQ_RM_KIND_LINKPLAY 1
#define WQ_RM_KIND_NONE     0xFF      /* LR_KIND: no room */
#define WQ_RM_KINDS_GBLINK  0x01      /* WQ_A_RM_KINDS, LR_KINDS: 1 << kind */
#define WQ_RM_KINDS_LINKPLAY 0x02
#define WQ_RM_POL_AUTO      0         /* WQ_REQ_RM_POLICY, WQ_A_RM_POLICY, LR_POLICY, LR_POLICY_NOW */
#define WQ_RM_POL_DIRECT    1
#define WQ_RM_POL_RELAY     2
#define WQ_RM_POL_ASK       3
#define WQ_RM_POL_LAST      3
#define WQ_A_RM_KIND        65        /* the kind answered: a menu takes the answer only with the one it asked for */
#define WQ_A_RM_PHASE       66
#define WQ_A_RM_PATH        67        /* WQ_RM_PATH_* */
#define WQ_A_RM_RTT         68        /* u16, ms; 0 = not measured */
#define WQ_A_RM_DELAY       70
#define WQ_A_RM_SEAT        71
#define WQ_A_RM_EXPIRES     72        /* u16, seconds */
#define WQ_A_RM_POLICY      74        /* WQ_RM_POL_* */
#define WQ_A_RM_KINDS       75        /* WQ_RM_KINDS_* */
#define WQ_A_RM_PEERHW      184       /* char[WQ_RM_PEERHW_LEN] */
#define WQ_RM_PEERHW_LEN    20        /* with its NUL */
#define WQ_RM_PATH_NONE     0         /* WQ_A_RM_PATH, LR_PATHK: not connected */
#define WQ_RM_PATH_LAN      1         /* directly, on the same local network */
#define WQ_RM_PATH_WAN      2         /* directly, across the internet */
#define WQ_RM_PATH_RELAY    3         /* through the relay */
#define WQ_GBLF_NOGAME      0x02      /* WQ_A_GBL_FLAGS: no Game Boy game runs (the link cable's room goes by its own state) */
#define WQ_GBLF_ALTERN      0x04      /* WQ_A_GBL_FLAGS: the game played in the room takes turns as the master of the link */
#define WQ_GBLF_RIXPATH     0x08      /* WQ_A_GBL_FLAGS, a BYCRC look's answer (WQ_GBL_MODE_RGAME): LR_PATH names the card's file for its CRC32 */
#define WQ_GBLF_INVITE      0x10      /* WQ_A_GBL_FLAGS, LR_FLAGS: the room is an invitation waiting for LR_PEER's answer */
#define WQ_GBLF_PUBLIC      0x20      /* ... the room is an open one (WQ_RM_RF_PUBLIC): no code, listed by WIFI_OP_MM_ROOMS */
#define WQ_RM_ST_STARTING   5         /* WQ_A_GBL_STATE, LR_STATE: agreed, the game is about to start (Link Play, and a link
                                         cable room asked with WQ_RM_RF_PATH) */
#define WQ_RM_ST_ENDED      6         /* ... the session is over (the reason says how; Link Play only) */
#define WQ_RM_ST_SEARCH     7         /* ... WQ_GBL_MODE_RSEARCH: looking (LR_S_SECS; LR_REASON: why the last match found failed, or 0) */
#define WQ_RM_ST_FOUNDAV    8         /* ... a player available to challenge (LR_PEER, LR_S_PID, LR_S_CRC, LR_S_GAME) */
#define WQ_RM_ST_MATCHED    9         /* ... the quick match found one: it starts by itself when LR_EXPIRES reaches 0 */
#define WQ_RM_ST_LAST       9
#define WQ_RM_R_BUSY        15        /* WQ_A_GBL_REASON, LR_REASON, LR_RES_REASON: the transport is taken by the other kind's room */
#define WQ_RM_R_UNSUPPORTED 16        /* Link Play: the host cannot play this ROM */
#define WQ_RM_R_MISMATCH    17        /* the other console's game is not this one */
#define WQ_RM_R_KIND        18        /* the room is of the other kind */
#define WQ_RM_R_OLDLINK     19        /* the host's firmware is too old for the room */
#define WQ_RM_R_NOTALLOWED  20        /* the account may not play yet */
#define WQ_RM_R_NAT         21        /* the two networks allow no direct connection */
#define WQ_RM_R_SLOW        22        /* the connection is too slow to play */
#define WQ_RM_R_UNSTABLE    23        /* the connection loses too many packets */
#define WQ_RM_R_LOST        24        /* the connection was lost */
#define WQ_RM_R_DESYNC      25        /* the two games went out of step */
#define WQ_RM_R_CART        26        /* the cartridge could not start the session */
#define WQ_RM_R_RELAYFULL   27        /* the relay is full: try in a few minutes */
#define WQ_RM_R_RELAYFAIL   28        /* the relay could not be used */
#define WQ_RM_R_EXPIRED     29        /* nobody entered the room in time */
#define WQ_RM_R_NOGBGAME    30        /* the link cable waits for a Game Boy game (a state's reason, not a failure) */
#define WQ_RM_R_STOP        31        /* the session ended because a player ended it, or the game did */
#define WQ_RM_R_DAMAGED     32        /* Link Play: the game's image came damaged from the cloud (its SHA-256 is not the one
                                         the cloud gave): trying again may do */
#define WQ_RM_R_SAVE        33        /* Link Play: the shared save did not go through (or did not reach the console's RAM):
                                         the session did not start, nothing was changed on either card */
#define WQ_RM_R_NOROM       34        /* Link Play, WQ_RM_RF_BYCRC: the card has no file of that crc (any more) */
#define WQ_RM_R_CARTFW      35        /* Link Play: the cartridge's firmware (or a core file on its card) is too old for this
                                         game: only with NB_CAP2_LPMAP (an older cartridge gets WQ_RM_R_CART, whose text
                                         its menu has) */
#define WQ_RM_R_VIDEO       36        /* Link Play: the two consoles have different video standards (PAL and NTSC,
                                         NB_CAP2_PAL) */
#define WQ_RM_R_POLICY      37        /* Link Play and the link cable: the host refused the room because its operator's
                                         policy turned the feature off, or wants the host or the cartridge updated
                                         (LPOLICY: its text says which) */
#define WQ_RM_R_INVNOROM    38        /* an invitation: no console of the account invited has the game */
#define WQ_RM_R_INVREFUSED  39        /* ... the player invited said no */
#define WQ_RM_R_INVUNAVAIL  40        /* ... the player cannot be invited now (offline, Invisible, not available: one answer) */
#define WQ_RM_R_INVEXPIRED  41        /* ... nobody answered in time */
#define WQ_RM_R_MASTERLEFT  42        /* Link Play, a lobby: the player who created the room left, the session ended */
#define WQ_RM_R_DROPPED     43        /* ... this console lost the connection and was cut from the session */
#define WQ_RM_R_FEW         44        /* ... a start with fewer than two players in the room */
#define WQ_RM_R_LATE        45        /* ... the session started without this console */
#define WQ_RM_R_TIMEOUT     46        /* Link Play: the room did not open (or was not entered) in time, nothing failed */
#define WQ_RM_R_PUBCLOSED   47        /* an open room: gone, full, or no longer one this console may enter */
#define WQ_RM_R_NOCOMMON    48        /* no game in common (an open room, a challenge), or none marked on this card (the search) */
#define WQ_RM_R_CONSENT     49        /* this account has not accepted the first-time screen of public matches (WQ_MMW_CONSENT) */
#define WQ_RM_R_RELAYREQ    50        /* a player wants the relay (WQ_MMW_HIDEIP) and the room cannot have it: never direct instead */
#define WQ_RM_R_INVGONE     51        /* an accept: the invitation is no longer there (cancelled, expired, taken, its room closed) */
#define WQ_RM_R_INVEXISTS   52        /* an invitation: one between the two, or one for that account, is alive already */
#define WQ_RM_R_INVISIBLE   53        /* this account is Invisible: no public match (the state is changed in the friends' screen) */
#define WQ_RM_R_PEERSKIP    54        /* the quick match: the other player cancelled the match found in its countdown (back to looking) */
#define WQ_RM_R_REMOVED     55        /* a lobby: the player who created the room took this one out of it */
#define WQ_RM_R_LAST        55
#define WQ_RM_R_UNKNOWN     WQ_GBL_R_UNKNOWN   /* 255: a reason the host has no code for */
_Static_assert(WQ_REQ_GBL_CODE + WQ_GBL_CODE_LEN <= WQ_REQ_RM_KIND && WQ_REQ_RM_POLICY < WQ_REQ_RM_CRC
               && WQ_REQ_RM_CRC + WQ_RM_CRC_LEN <= WQ_REQ_RM_FLAGS && WQ_REQ_RM_FLAGS < WQ_REQ_PASS,
               "a room request's fields follow the code and end before the password field, which the menu wipes");
_Static_assert(WQ_A_GBL_CODE + WQ_GBL_CODE_LEN <= WQ_A_RM_KIND && WQ_A_RM_KINDS < WQ_A_GBL_HOST
               && WQ_A_GBL_PEER + WQ_A_GBL_PEER_LEN <= WQ_A_RM_PEERHW && WQ_A_RM_PEERHW + WQ_RM_PEERHW_LEN <= WQ_A_VER,
               "a room answer's fields fill the link cable answer's zeroes");
_Static_assert(WQ_RM_R_BUSY == WQ_GBL_R_LAST + 1 && WQ_RM_ST_STARTING == WQ_GBL_ST_ERROR + 1,
               "the room's reasons and states go on where the link cable's end");
_Static_assert(WQ_GBL_MODE_RSTART == WQ_GBL_MODE_LAST + 1 && WQ_GBL_MODE_RGAME == WQ_GBL_MODE_RSTART + 1
               && WQ_A_RM_GSEATS > WQ_A_RM_KINDS && WQ_A_RM_GSEATS < WQ_A_GBL_HOST
               && !(WQ_RM_RF_LOBBY & (WQ_RM_RF_PATH | WQ_RM_RF_BYCRC | WQ_RM_RF_INVITE | WQ_RM_RF_NMENU))
               && !(WQ_RM_RF_NMENU & (WQ_RM_RF_PATH | WQ_RM_RF_BYCRC | WQ_RM_RF_INVITE))
               && WQ_RM_R_INVNOROM == WQ_RM_R_POLICY + 1 && WQ_RM_R_MASTERLEFT == WQ_RM_R_INVEXPIRED + 1
               && WQ_RM_R_TIMEOUT == WQ_RM_R_LATE + 1,
               "the lobby's mode, flag and reasons follow the room's");
_Static_assert(WQ_GBL_MODE_RSEARCH == WQ_GBL_MODE_RGAME + 1 && WQ_RM_MODE_LAST == WQ_GBL_MODE_RSEARCH
               && WQ_RM_ST_SEARCH == WQ_RM_ST_ENDED + 1 && WQ_RM_ST_MATCHED == WQ_RM_ST_LAST
               && WQ_RM_R_PUBCLOSED == WQ_RM_R_TIMEOUT + 1 && WQ_RM_R_INVISIBLE == WQ_RM_R_INVEXISTS + 1
               && WQ_RM_R_PEERSKIP == WQ_RM_R_INVISIBLE + 1 && WQ_RM_R_REMOVED == WQ_RM_R_PEERSKIP + 1
               && WQ_RM_R_REMOVED == WQ_RM_R_LAST
               && !(WQ_RM_RF_PUBLIC & (WQ_RM_RF_PATH | WQ_RM_RF_BYCRC | WQ_RM_RF_INVITE | WQ_RM_RF_NMENU | WQ_RM_RF_LOBBY))
               && WQ_REQ_RM_FLAGS + 1 == WQ_REQ_RM_ID && WQ_REQ_RM_ID + 4 == WQ_REQ_RM_SACT && WQ_REQ_RM_SACT < WQ_REQ_PASS
               && !(WQ_GBLF_INVITE & (WQ_GBLF_PAIRED | WQ_GBLF_NOGAME | WQ_GBLF_ALTERN | WQ_GBLF_RIXPATH))
               && !(WQ_GBLF_PUBLIC & (WQ_GBLF_PAIRED | WQ_GBLF_NOGAME | WQ_GBLF_ALTERN | WQ_GBLF_RIXPATH | WQ_GBLF_INVITE)),
               "the friends' and finding players' mode, states, reasons, flags and fields follow the room's, below the password field");
/* WIFI_OP_LP_GAMES: the request's fields are offsets in the block (the BSX_SCHED's), the answer's in its payload */
#define WQ_REQ_LPG_PAGE     2         /* the page asked */
#define WQ_REQ_LPG_FETCH    3         /* 1 = fetch the list from the GameDB first */
#define WQ_A_LPG_MAGIC      52        /* 'P', in an OK and in a FAIL */
#define WQ_A_LPG_REASON     53        /* 0, or with FAIL a WQ_GBL_R_* / WQ_RM_R_* */
#define WQ_A_LPG_N          54        /* games in the whole list */
#define WQ_A_LPG_PAGE       55        /* the page these are */
#define WQ_A_LPG_GEN        56        /* the copy's generation, 1..255 */
#define WQ_A_LPG_FLAGS      57        /* WQ_LPGF_* */
#define WQ_A_LPG_LIST       58        /* WQ_LPG_PER entries of WQ_LPG_ENT B */
#define WQ_LPG_PER          3         /* games a page */
#define WQ_LPG_ENT          68
#define WQ_LPG_E_CRC        0         /* 8 hex digits in capitals, no NUL */
#define WQ_LPG_CRC_LEN      8
#define WQ_LPG_E_NAME       8         /* char[WQ_LPG_NAME_LEN], ASCII, NUL-terminated */
#define WQ_LPG_NAME_LEN     60        /* with its NUL */
#define WQ_LPG_MAX          255       /* games the list holds at most */
#define WQ_LPGF_PARTIAL     0x01      /* the GameDB had more games than WQ_LPG_MAX */
#define WQ_LPGF_CARD        0x02      /* the host has a ROM index of the card: +51 carries the card's bits, ROOM_SET takes WQ_RM_RF_BYCRC */
#define WQ_LPGF_CHECKING    0x04      /* ... and is still looking for some entry of the list (walking, reading CRC32s) */
#define WQ_A_LPG_CARD       51        /* WQ_LPG_CARD_ON << i, WQ_LPG_CARD_CHK << i: entry i of the page (with WQ_LPGF_CARD) */
#define WQ_LPG_CARD_ON      0x01      /* ... is on the card */
#define WQ_LPG_CARD_CHK     0x10      /* ... is still being looked for */
#define WQ_LPGF_COUNTS      0x08      /* WQ_A_LPG_FLAGS: the entries carry the counts (LR_HC2_MATCH, to NB_CAP3_MATCH): */
#define WQ_LPG_NAME_LEN_C   58        /* ... the name then, with its NUL */
#define WQ_LPG_E_NROOMS     66        /* ... the game's open rooms this console could enter, 255 = 255 or more */
#define WQ_LPG_E_NAVAIL     67        /* ... the players available for it, 255 = 255 or more */
_Static_assert(WQ_LPG_E_NAME + WQ_LPG_NAME_LEN_C == WQ_LPG_E_NROOMS && WQ_LPG_E_NAVAIL + 1 == WQ_LPG_ENT
               && WQ_LPG_E_NAME + WQ_LPG_NAME_LEN == WQ_LPG_ENT && !(WQ_LPGF_COUNTS & (WQ_LPGF_PARTIAL | WQ_LPGF_CARD | WQ_LPGF_CHECKING)),
               "the counts take the last two bytes of a Link Play list entry's name");
/* Friends and finding players (a host with LR_HC2_FRIENDS / LR_HC2_MATCH; netblk.h "Friends and finding players").
   The request's fields are offsets in the block, the answer's in its payload. */
#define WIFI_OP_FR_LIST     40        /* a page of the friends, the players available or the recent ones (WQ_REQ_FR_SRC) */
#define WIFI_OP_FR_FIND     41        /* an account by its nickname (WQ_REQ_FR_NICK) */
#define WIFI_OP_FR_ACT      42        /* add, accept, refuse, remove, block, unblock; refuse or cancel an invitation (WQ_FRA_*) */
#define WIFI_OP_FR_ME       43        /* this account's state and options (WQ_FRW_*) */
#define WIFI_OP_MM_ROOMS    45        /* a page of the open rooms this console could enter */
#define WIFI_OP_MM_ME       46        /* the choices for finding players: available, the games marked and their order, ... (WQ_MMW_*) */
#define WQ_REQ_FRL_PAGE     2         /* the lists (40, 45): the page; 46's list: WQ_REQ_MM_VAL */
#define WQ_REQ_FRL_FETCH    3         /* the lists (40, 45): 1 = from the cloud first; 46: WQ_REQ_MM_FETCH */
#define WQ_A_FRL_MAGIC      52        /* every answer: the op's magic, in an OK and in a FAIL */
#define WQ_A_FRL_REASON     53        /* 0, or with FAIL a WQ_GBL_R_* / WQ_RM_R_* / WQ_FR_R_* */
#define WQ_A_FRL_N          54        /* the lists: the entries of the whole list (op 40: of the window) */
#define WQ_A_FRL_PAGE       55        /* ... the page these are */
#define WQ_A_FRL_GEN        56        /* ... the copy's generation, 1..255 */
#define WQ_A_FRL_FLAGS      57        /* ... WQ_LPGF_PARTIAL; op 40: WQ_LPGF_MORE, WQ_LPGF_WIN */
#define WQ_A_FRL_LIST       58        /* ... WQ_LPG_PER entries of WQ_LPG_ENT B */
#define WQ_REQ_FRL_WIN      14        /* op 40: the window, 0 = the first (THE WINDOWS); nothing of ops 26, 45, 46 */
#define WQ_FRL_WIN_N        150       /* op 40: the entries of a window, at most (WQ_LPG_PER x 50) */
#define WQ_A_FRL_TOTLO      51        /* op 40, with WQ_LPGF_WIN: the entries of the whole list, low byte */
#define WQ_A_FRL_TOTHI      53        /* ... high byte, in an OK only (65535 = 65535 or more) */
#define WQ_LPGF_MORE        0x10      /* WQ_A_FRL_FLAGS, op 40: the next window has entries */
#define WQ_LPGF_WIN         0x20      /* ... the host reads WQ_REQ_FRL_WIN and says the total (every OK of op 40) */
#define WQ_A_FR_MAGIC_V     'A'       /* ops 40..43 */
#define WQ_A_MMR_MAGIC_V    'O'       /* op 45 */
#define WQ_A_MM_MAGIC_V     'M'       /* op 46 */
/* op 40 */
#define WQ_REQ_FR_SRC       4         /* WQ_FR_SRC_* */
#define WQ_FR_SRC_FRIENDS   0
#define WQ_FR_SRC_AVAIL     1         /* players available now with a game in common (LR_HC2_MATCH) */
#define WQ_FR_SRC_RECENT    2         /* the last opponents of public matches (LR_HC2_MATCH) */
#define WQ_FR_SRC_BLOCKED   3         /* the accounts this one blocked (WQ_FRA_UNBLOCK) */
#define WQ_FRE_ID           0         /* u32 LE */
#define WQ_FRE_PRES         4         /* WQ_FRP_* | bars << WQ_FRP_BARS_SHIFT */
#define WQ_FRE_FLAGS        5         /* WQ_FREF_* */
#define WQ_FRE_NICK         6         /* char[WQ_FR_NICK_LEN] */
#define WQ_FRE_CRC          31        /* 8 hex digits in capitals, no NUL; zeroes = none */
#define WQ_FRE_GAME         39        /* char[WQ_FRE_GAME_LEN] */
#define WQ_FR_NICK_LEN      25        /* a nickname (24 characters at most) and its NUL */
#define WQ_FRE_GAME_LEN     29
#define WQ_FRP_MASK         0x0F
#define WQ_FRP_OFFLINE      0         /* WQ_FRE_PRES & WQ_FRP_MASK; also "nothing to say" (RECENT) */
#define WQ_FRP_ONLINE       1
#define WQ_FRP_BUSY         2
#define WQ_FRP_PLAYING      3         /* a game runs */
#define WQ_FRP_INMATCH      4         /* a seat in a live room */
#define WQ_FRP_AVAIL        5         /* available (AVAIL, RECENT) */
#define WQ_FRP_BARS_SHIFT   4         /* bits 4-5: the quality, 1..3 bars, 0 = not known (AVAIL) */
#define WQ_FREF_REQIN       0x01      /* WQ_FRE_FLAGS: this account asked to be a friend */
#define WQ_FREF_REQOUT      0x02      /* ... it was asked by this one */
#define WQ_FREF_INVIN       0x04      /* ... its invitation waits for this console (LFRIEND) */
#define WQ_FREF_INVOUT      0x08      /* ... this console's invitation waits for it */
#define WQ_FREF_FRIEND      0x10      /* ... a friend (AVAIL, RECENT: no "add a friend") */
#define WQ_FREF_BLOCKED     0x20      /* ... this account blocked it (RECENT) */
#define WQ_FREF_RELAY       0x40      /* ... a match with it goes through the relay (AVAIL) */
/* op 41 */
#define WQ_REQ_FR_NICK      2         /* char[WQ_FR_NICK_LEN] NUL, ASCII: A-Z a-z 0-9 _ . - */
#define WQ_A_FR_ID          54        /* u32 LE (41, 42) */
#define WQ_A_FR_REL         58        /* WQ_FRREL_* (41, 42) */
#define WQ_A_FR_NICK        59        /* char[WQ_FR_NICK_LEN] (41) */
#define WQ_FRREL_NONE       0
#define WQ_FRREL_FRIEND     1
#define WQ_FRREL_REQOUT     2         /* this account asked it */
#define WQ_FRREL_REQIN      3         /* it asked this account */
#define WQ_FRREL_CLOSED     4         /* it takes no requests */
#define WQ_FRREL_SELF       5         /* this account */
#define WQ_FRREL_BLOCKED    6         /* this account blocked it */
/* op 42 */
#define WQ_REQ_FR_ACT       2         /* WQ_FRA_* */
#define WQ_REQ_FR_ID        3         /* u32 LE */
#define WQ_FRA_ADD          1
#define WQ_FRA_ACCEPT       2
#define WQ_FRA_REFUSE       3
#define WQ_FRA_REMOVE       4
#define WQ_FRA_BLOCK        5
#define WQ_FRA_UNBLOCK      6
#define WQ_FRA_INV_REFUSE   7         /* WQ_REQ_FR_ID = LFR_INV_ID */
#define WQ_FRA_INV_CANCEL   8         /* WQ_REQ_FR_ID = 0: this console's own invitation */
/* op 43 */
#define WQ_REQ_FR_WHAT      2         /* WQ_FRW_* */
#define WQ_REQ_FR_VAL       3
#define WQ_FRW_READ         0
#define WQ_FRW_STATE        1         /* WQ_REQ_FR_VAL = WQ_FRST_* */
#define WQ_FRW_SHOWGAME     2         /* ... 1 = friends see the game this account plays */
#define WQ_FRW_REQOPEN      3         /* ... 1 = this account takes friend requests */
#define WQ_A_FR_STATE       54        /* WQ_FRST_* */
#define WQ_A_FR_MEF         55        /* WQ_FRMF_* */
#define WQ_A_FR_MENICK      56        /* char[WQ_FR_NICK_LEN] */
#define WQ_A_FR_NFRIENDS    81
#define WQ_A_FR_NREQ        82
#define WQ_A_FR_NFRIENDS16  83        /* u16 LE, 65535 for more (a host with windows; 0 from an older one) */
#define WQ_A_FR_NREQ16      85        /* u16 LE, 65535 for more (... ) */
#define WQ_FRST_ONLINE      0
#define WQ_FRST_BUSY        1         /* invitations kept without an announcement */
#define WQ_FRST_INVISIBLE   2         /* as offline to everyone, invitations included */
#define WQ_FRMF_SHOWGAME    0x01
#define WQ_FRMF_REQOPEN     0x02
#define WQ_FRMF_NICKPEND    0x04      /* no nickname chosen yet: friends and finding players wait for it (the account's page) */
/* op 45 */
#define WQ_REQ_MMR_KIND     4         /* WQ_RM_KIND_*, WQ_MMR_ANYKIND */
#define WQ_REQ_MMR_CRC      5         /* char[WQ_RM_CRC_LEN], empty = any game */
#define WQ_MMR_ANYKIND      0xFF
#define WQ_MMRE_ID          0         /* u32 LE: the cloud's number of the room, for its whole life, never reused */
#define WQ_MMRE_KIND        4
#define WQ_MMRE_BARS        5         /* 1..3, 0 = not known */
#define WQ_MMRE_FLAGS       6         /* WQ_MMRF_* */
#define WQ_MMRE_SEATS       7         /* taken | seats << 4 */
#define WQ_MMRE_CRC         8         /* 8 hex digits in capitals, no NUL */
#define WQ_MMRE_NICK        16        /* char[WQ_FR_NICK_LEN] */
#define WQ_MMRE_GAME        41        /* char[WQ_MMRE_GAME_LEN] */
#define WQ_MMRE_GAME_LEN    27
#define WQ_MMRF_RELAY       0x01      /* the match goes through the relay ("through the server") */
#define WQ_MMRF_FRIEND      0x02      /* the room's player is a friend */
#define WQ_MMRF_LOBBY       0x04      /* a lobby of 3 to 5 */
/* op 46 */
#define WQ_REQ_MM_WHAT      2         /* WQ_MMW_* */
#define WQ_REQ_MM_VAL       3
#define WQ_REQ_MM_CRC       4         /* char[WQ_RM_CRC_LEN] */
#define WQ_REQ_MM_FETCH     13        /* 1 = from the cloud first (READ, LIST) */
#define WQ_MMW_READ         0
#define WQ_MMW_AVAIL        1         /* WQ_REQ_MM_VAL 1 = available */
#define WQ_MMW_MARK         2         /* ... 1 = mark WQ_REQ_MM_CRC, 0 = unmark it */
#define WQ_MMW_MOVE         3         /* ... WQ_REQ_MM_CRC's new place among the marked games, 1..n */
#define WQ_MMW_HIDEIP       4         /* ... 1 = public matches always through the relay */
#define WQ_MMW_CONSENT      5         /* ... 1 = the first-time screen was accepted, 0 = withdrawn */
#define WQ_MMW_LIST         6         /* ... the page of the list (a WIFI_OP_LP_GAMES page's layout) */
#define WQ_A_MM_FLAGS       54        /* WQ_MMF_* */
#define WQ_A_MM_NMARK       55
#define WQ_A_MM_NGAMES      56
#define WQ_A_MM_LGEN        57        /* the list's generation */
#define WQ_MMF_AVAIL        0x01
#define WQ_MMF_HIDEIP       0x02
#define WQ_MMF_CONSENT      0x04
#define WQ_MMF_NICKPEND     0x08      /* as WQ_FRMF_NICKPEND */
#define WQ_MMF_AUTOOFF      0x10      /* two challenges in a row expired unanswered: the cloud turned "available" off */
#define WQ_A_MML_MARK       51        /* the list: bit i = entry i of the page is marked */
#define WQ_MMLE_POS         66        /* the list's entry: its place in the order, 1..n, 0 = not marked */
/* WIFI_OP_FR_INVITES (the invitations waiting, a host with LFRIEND's LFR_C_INVLIST): paged as THE LISTS */
#define WIFI_OP_FR_INVITES  50        /* a page of the invitations and challenges waiting for this console */
#define WQ_A_FRI_MAGIC_V    'I'
#define WQ_FRI_MAX          15        /* the entries the list holds at most (5 pages) */
#define WQ_FRIE_ID          0         /* u32 LE, never 0; a later invitation has a greater id */
#define WQ_FRIE_KIND        4         /* WQ_RM_KIND_* */
#define WQ_FRIE_ORIGIN      5         /* LFR_ORG_* */
#define WQ_FRIE_FLAGS       6         /* LFR_F_QUIET, LFR_F_RELAY | bars << WQ_FRP_BARS_SHIFT */
#define WQ_FRIE_SECS        7         /* u16 LE: the seconds left when the page was answered */
#define WQ_FRIE_CRC         9         /* 8 hex digits in capitals, no NUL */
#define WQ_FRIE_FROM        17        /* u32 LE: who invites (the account) */
#define WQ_FRIE_NICK        21        /* char[WQ_FR_NICK_LEN], coded as LR_PEER */
#define WQ_FRIE_GAME        46        /* char[WQ_FRIE_GAME_LEN] */
#define WQ_FRIE_GAME_LEN    22
_Static_assert(WQ_FRIE_SECS + 2 == WQ_FRIE_CRC && WQ_FRIE_CRC + 8 == WQ_FRIE_FROM && WQ_FRIE_FROM + 4 == WQ_FRIE_NICK
               && WQ_FRIE_NICK + WQ_FR_NICK_LEN == WQ_FRIE_GAME && WQ_FRIE_GAME + WQ_FRIE_GAME_LEN == WQ_LPG_ENT
               && WQ_FRI_MAX % WQ_LPG_PER == 0 && WQ_FRI_MAX <= WQ_LPG_MAX && (LFR_F_QUIET | LFR_F_RELAY) < (1 << WQ_FRP_BARS_SHIFT),
               "an entry of op 50 fills a list's 68 bytes; the flags leave bits 4-5 to the bars");
/* the account's reasons (+53 of these answers, and of a room's), past every room reason */
#define WQ_FR_R_FIRST       64
#define WQ_FR_R_NICKPEND    64        /* no nickname chosen yet */
#define WQ_FR_R_NOTFOUND    65        /* no account by that nickname (or one that blocked this one: never told) */
#define WQ_FR_R_FULL        66        /* a friends list is full (this account's or the other's) */
#define WQ_FR_R_CLOSED      67        /* the account takes no friend requests */
#define WQ_FR_R_TOOMANY     68        /* too many requests or searches for now: later */
#define WQ_FR_R_SELF        69        /* that is this account */
#define WQ_FR_R_ALREADY     70        /* friends already, or the request is there already */
#define WQ_FR_R_GONE        71        /* the request or the invitation is no longer there */
#define WQ_FR_R_LAST        71
_Static_assert(WQ_A_FRL_LIST == WQ_A_LPG_LIST && WQ_A_FRL_MAGIC == WQ_A_LPG_MAGIC && WQ_A_FRL_GEN == WQ_A_LPG_GEN
               && WQ_A_FRL_FLAGS == WQ_A_LPG_FLAGS && WQ_A_FRL_N == WQ_A_LPG_N && WQ_A_FRL_PAGE == WQ_A_LPG_PAGE
               && WQ_A_MML_MARK == WQ_A_LPG_CARD && WQ_REQ_FRL_PAGE == WQ_REQ_LPG_PAGE && WQ_REQ_FRL_FETCH == WQ_REQ_LPG_FETCH,
               "the lists are paged as the Link Play list");
_Static_assert(WQ_FRE_NICK == WQ_FRE_FLAGS + 1 && WQ_FRE_NICK + WQ_FR_NICK_LEN == WQ_FRE_CRC && WQ_FRE_CRC + 8 == WQ_FRE_GAME
               && WQ_FRE_GAME + WQ_FRE_GAME_LEN == WQ_LPG_ENT, "a person's entry fills 68 B");
_Static_assert(WQ_MMRE_CRC + 8 == WQ_MMRE_NICK && WQ_MMRE_NICK + WQ_FR_NICK_LEN == WQ_MMRE_GAME
               && WQ_MMRE_GAME + WQ_MMRE_GAME_LEN == WQ_LPG_ENT, "an open room's entry fills 68 B");
_Static_assert(WQ_MMLE_POS == WQ_LPG_E_NROOMS && WQ_REQ_FR_SRC > WQ_REQ_FRL_FETCH && WQ_REQ_MMR_KIND > WQ_REQ_FRL_FETCH
               && WQ_REQ_MMR_CRC + WQ_RM_CRC_LEN <= WQ_REQ_PASS && WQ_REQ_FR_NICK + WQ_FR_NICK_LEN <= WQ_REQ_PASS
               && WQ_REQ_MM_CRC + WQ_RM_CRC_LEN == WQ_REQ_MM_FETCH && WQ_REQ_MM_FETCH < WQ_REQ_PASS
               && WQ_A_FR_NICK + WQ_FR_NICK_LEN <= WQ_A_LED && WQ_A_FR_NREQ < WQ_A_LED && WQ_A_MM_LGEN < WQ_A_LED
               && WQ_A_FR_MENICK + WQ_FR_NICK_LEN == WQ_A_FR_NFRIENDS && WQ_A_FR_REL > WQ_A_FR_ID + 3,
               "the friends' and finding players' fields: requests below the password field, answers before the version text");
_Static_assert(WQ_FR_R_FIRST > WQ_RM_R_LAST && WQ_FR_R_LAST < WQ_GBL_R_UNKNOWN && WIFI_OP_MM_ROOMS == WIFI_OP_LED_BRIGHT + 1,
               "the account's reasons sit past the rooms'; op 44 is the LED's");
_Static_assert(WQ_LPG_PER <= 4 && WQ_A_LPG_CARD < WQ_A_LPG_MAGIC, "the card's bits: one byte for a page");
_Static_assert(WQ_REQ_FRL_WIN > WQ_REQ_FR_SRC && WQ_REQ_FRL_WIN >= WQ_REQ_MMR_CRC + WQ_RM_CRC_LEN
               && WQ_REQ_FRL_WIN > WQ_REQ_MM_FETCH && WQ_REQ_FRL_WIN > WQ_REQ_LPG_FETCH && WQ_REQ_FRL_WIN < WQ_REQ_PASS,
               "the window: past every list's own fields (26, 40, 45, 46), below the password field");
_Static_assert(WQ_FRL_WIN_N % WQ_LPG_PER == 0 && WQ_FRL_WIN_N / WQ_LPG_PER <= 255 && WQ_FRL_WIN_N <= 255,
               "a window: whole pages, its count in WQ_A_FRL_N");
_Static_assert(WQ_A_FRL_TOTLO == WQ_A_LPG_CARD && WQ_A_FRL_TOTHI == WQ_A_FRL_REASON && WQ_A_FRL_TOTLO < WQ_A_FRL_MAGIC
               && !((WQ_LPGF_MORE | WQ_LPGF_WIN) & (WQ_LPGF_PARTIAL | WQ_LPGF_CARD | WQ_LPGF_CHECKING | WQ_LPGF_COUNTS))
               && (WQ_LPGF_MORE & WQ_LPGF_WIN) == 0,
               "the windows' total and flags: +51 (op 40 has no card bits), an OK's reason byte, flags of their own");
_Static_assert(WQ_A_FR_NFRIENDS16 == WQ_A_FR_NREQ + 1 && WQ_A_FR_NREQ16 == WQ_A_FR_NFRIENDS16 + 2 && WQ_A_FR_NREQ16 + 2 <= WQ_A_LED,
               "op 43's whole counts, before the LED's byte");
/* WIFI_OP_ROMIDX: the request's field is an offset in the block, the answer's in its payload */
#define WQ_REQ_RIX_CMD      2         /* WQ_RIX_CMD_* */
#define WQ_RIX_CMD_STATUS   0
#define WQ_RIX_CMD_BUILD    1
#define WQ_RIX_CMD_CANCEL   2
#define WQ_A_RIX_MAGIC      52        /* 'I', in an OK and in a FAIL */
#define WQ_A_RIX_REASON     53
#define WQ_A_RIX_STATE      54        /* WQ_RIX_ST_* */
#define WQ_A_RIX_FLAGS      55        /* WQ_RIXF_* */
#define WQ_A_RIX_GEN        56        /* u32 */
#define WQ_A_RIX_FILES      60        /* u32 */
#define WQ_A_RIX_FOLDERS    64        /* u32 */
#define WQ_A_RIX_BUILT      68        /* u32 */
#define WQ_A_RIX_CRC_DONE   72        /* u16 */
#define WQ_A_RIX_CRC_TOTAL  74        /* u16 */
#define WQ_A_RIX_LP_ON      76
#define WQ_A_RIX_ERR        77        /* WQ_RIX_E_* */
#define WQ_A_RIX_PCT        78
#define WQ_RIX_ST_IDLE      0
#define WQ_RIX_ST_WALKING   1
#define WQ_RIX_ST_WRITING   2
#define WQ_RIX_ST_CHECKING  3
#define WQ_RIX_ST_PAUSED    4
#define WQ_RIX_ST_ERROR     5
#define WQ_RIXF_FILE        0x01
#define WQ_RIXF_STALE       0x02
#define WQ_RIXF_PARTIAL     0x04
#define WQ_RIXF_AUTO        0x08
#define WQ_RIX_E_USB        1         /* the cart stopped answering the walk */
#define WQ_RIX_E_MEMORY     2         /* no memory for the index */
#define WQ_RIX_E_WRITE      3         /* the card did not take the file */
#define WQ_RIX_E_ROOT       4         /* the card's root could not be listed */
#define WQ_RIX_E_MENU       5         /* the menu's indexing screen did not come (or went away) */
#define WQ_RIX_E_CARTFW     6         /* the cart's firmware reads no index in parts (no NB_CAP2_RIXPARTS): nothing walked, nothing written */
#define WQ_RIX_POLL_MS      2000      /* the indexing screen asks WIFI_OP_ROMIDX at least this often */
#define WQ_RIX_ATTEND_MS    8000      /* ... a host without a request for this long pauses the job */
#define WQ_RIX_GIVEUP_MS    60000     /* ... and gives it up this much later (WQ_RIX_E_MENU) */
#define WQ_RIX_WANT_MS      120000    /* LR_RIX_WANT: the menu's first request has this long to come (a menu open on the TV first has to be closed: the browser at rest takes the request) */
_Static_assert(WQ_A_RIX_PCT < WQ_A_VER, "the index's answer ends before the version text");
_Static_assert(WQ_LPG_E_NAME + WQ_LPG_NAME_LEN == WQ_LPG_ENT && WQ_LPG_E_CRC + WQ_LPG_CRC_LEN == WQ_LPG_E_NAME,
               "a game entry is its crc and its name");
_Static_assert(WQ_A_LPG_LIST + WQ_LPG_PER * WQ_LPG_ENT <= WQ_A_VER, "a page of games must end before the version text");
_Static_assert(WQ_REQ_LPG_FETCH + 1 <= WQ_REQ_PASS, "the games' request sits below the password field");

/* Cloud patches: WIFI_OP_PATCH_LIST / _PIC / _GET (the request's fields are offsets in the block, the answer's
   in its payload), and the PATCHLIST / PATCHPIC blocks */
#define WIFI_OP_PATCH_LIST  28        /* the cloud's patches for the ROM whose crc is at WQ_REQ_PX_CRC */
#define WIFI_OP_PATCH_PIC   29        /* one entry's picture into PATCHPIC */
#define WIFI_OP_PATCH_GET   32        /* install an entry's files next to the ROM at LR_PATH (WQ_REQ_PX_SRC 0 = cancel) */
#define WQ_REQ_PX_CRC       2         /* LIST: char[8], hex in capitals */
#define WQ_REQ_PX_FETCH     10        /* LIST: 1 = ask the cloud first */
#define WQ_REQ_PX_LANG      11        /* LIST: WQ_LANG_MARK | the menu's language */
#define WQ_REQ_PX_CAPS      12        /* LIST: WQ_PX_CAP_*, the sources the menu shows besides RHP and RHDN */
#define WQ_PX_CAP_SMWC      0x01      /* WQ_REQ_PX_CAPS: SMW Central entries (WQ_PX_SRC_SMWC) */
#define WQ_PX_CAP_FIND      0x02      /* WQ_REQ_PX_CAPS: WQ_REQ_PX_Q is a search, PXR_TITLE the short title (LR_HC2_PXFIND) */
#define WQ_REQ_PX_Q         100       /* LIST with WQ_PX_CAP_FIND: char[WQ_PX_Q_LEN], printable ASCII, NUL-terminated */
#define WQ_PX_Q_LEN         33        /* 32 characters and the NUL */
#define WQ_REQ_PX_SRC       2         /* PIC, GET: WQ_PX_SRC_*; GET with 0 = cancel */
#define WQ_REQ_PX_ID        3         /* PIC, GET: u32 */
#define WQ_REQ_PX_N         7         /* PIC: the picture */
#define WQ_REQ_PX_PCRC      8         /* PIC, GET: char[8] */
#define WQ_REQ_PX_GLANG     16        /* GET: WQ_LANG_MARK | the menu's language */
#define WQ_REQ_PX_PFMT      16        /* PIC: WQ_PX_PF_* */
#define WQ_PX_PF_GSS        0         /* the 1-frame .fmv (mode-3 band) */
#define WQ_PX_PF_COV        1         /* a .cov v4, WQ_PX_COV_W x WQ_PX_COV_H OBJ sprites (mode 5) */
#define WQ_PX_COV_W         6         /* 16x16 sprites: 96 px */
#define WQ_PX_COV_H         5         /* 80 px */
#define WQ_PX_CRC_LEN       8
#define WQ_A_PX_MAGIC       52        /* 'X' */
#define WQ_A_PX_REASON      53        /* WQ_PX_R_* */
#define WQ_A_PX_N           54        /* LIST: u16 */
#define WQ_A_PX_GEN         56        /* LIST */
#define WQ_A_PX_FLAGS       57        /* LIST: WQ_PXF_L_* */
#define WQ_A_PX_TOTAL       58        /* LIST: u16 */
#define WQ_A_PX_PHASE       54        /* GET: WQ_PX_PH_* */
#define WQ_A_PX_FILE        55
#define WQ_A_PX_FILES       56
#define WQ_A_PX_PCT         57
#define WQ_A_PX_DONE        58        /* u32 */
#define WQ_A_PX_SIZE        62        /* u32 */
#define WQ_A_PX_TICK        66
#define WQ_A_PX_NAME        67        /* char[WQ_PX_NAME_LEN] */
#define WQ_PX_NAME_LEN      64
#define WQ_A_PX_RETRY       131       /* u16, minutes, with WQ_PX_R_RATE / _QUOTA / _BUSY */
#define WQ_A_PX_PAIRHELPS   133       /* 1 = pairing lifts the limit */
#define WQ_PX_R_NONE        0
#define WQ_PX_R_NONET       1         /* no network */
#define WQ_PX_R_NOINET      2         /* the cloud did not answer (timeout, TLS, 5xx, not the expected body) */
#define WQ_PX_R_RATE        3         /* 429 rate_limited: too fast */
#define WQ_PX_R_QUOTA       4         /* 429 quota_exceeded: the day's quota */
#define WQ_PX_R_BUSY        5         /* 429 busy: a global cap */
#define WQ_PX_R_NOTOKEN     6         /* no token can be had now (anonymous registration refused or waiting) */
#define WQ_PX_R_PAIR        7         /* 403 pair_required: only a paired Link gets this one */
#define WQ_PX_R_FAILED      8         /* 502 upstream_failed: the patch's site failed */
#define WQ_PX_R_GONE        9         /* 404: the entry or the file is no more */
#define WQ_PX_R_CARD        10        /* the card refused a write, or the check after it failed 3 times */
#define WQ_PX_R_PATH        11        /* the ROM's name leaves no room for a patch's name */
#define WQ_PX_R_SPACE       12        /* the files do not fit in the host's memory */
#define WQ_PX_R_FORMAT      13        /* no file the firmware can apply */
#define WQ_PX_R_CANCEL      14        /* cancelled by the menu */
#define WQ_PX_R_GAME        15        /* the console left the menu */
#define WQ_PX_R_BADARG      16        /* a malformed request, or no ROM at LR_PATH */
#define WQ_PX_R_DAMAGED     17        /* a file's SHA-256 is not the cloud's */
#define WQ_PX_R_NOPIC       18        /* PIC: no such picture (or one only a paired Link gets converted) */
#define WQ_PX_R_UNKNOWN     255
/* WIFI_OP_ASSETS (the cloud's files for the card's games, a host with LR_HC2_ASSETS) */
#define WIFI_OP_ASSETS      49
#define WQ_REQ_AS_CMD       2         /* WQ_AS_CMD_* */
#define WQ_REQ_AS_KINDS     3         /* START: WQ_AS_K_* */
#define WQ_REQ_AS_SCOPE     4         /* START: WQ_AS_SC_* */
#define WQ_REQ_AS_FLAGS     5         /* START: WQ_ASF_* */
#define WQ_AS_CMD_STATUS    0
#define WQ_AS_CMD_START     1
#define WQ_AS_CMD_CANCEL    2
#define WQ_AS_K_COVER       0x01      /* the cover: .cov beside the ROM, .gcv */
#define WQ_AS_K_INFO        0x02      /* the game info .yml, with its descriptions */
#define WQ_AS_K_CHEATS      0x04      /* the cheats .yml */
#define WQ_AS_K_SHOT        0x08      /* the snapshot .gss */
#define WQ_AS_K_CLIP        0x10      /* the clip .fmv and its sound */
#define WQ_AS_K_MANUAL      0x20      /* the manual .man */
#define WQ_AS_K_BASIC       0x07
#define WQ_AS_K_ALL         0x3f
#define WQ_AS_SC_FILE       1
#define WQ_AS_SC_FOLDER     2
#define WQ_ASF_REPLACE      0x01
#define WQ_A_AS_MAGIC       52        /* 'D', in an OK and in a FAIL */
#define WQ_A_AS_REASON      53
#define WQ_A_AS_STATE       54        /* WQ_AS_ST_* */
#define WQ_A_AS_PCT         55
#define WQ_A_AS_ROMS        56        /* u16 */
#define WQ_A_AS_DONE        58        /* u16 */
#define WQ_A_AS_KNOWN       60        /* u16 */
#define WQ_A_AS_FILES       62        /* u16 */
#define WQ_A_AS_KEPT        64        /* u16 */
#define WQ_A_AS_FAILED      66        /* u16 */
#define WQ_A_AS_BYTES       68        /* u32 */
#define WQ_A_AS_TICK        72
#define WQ_A_AS_FPCT        73
#define WQ_A_AS_ERR         74        /* WQ_AS_E_* */
#define WQ_A_AS_KIND        75
#define WQ_A_AS_NAME        76        /* char[WQ_AS_NAME_LEN] */
#define WQ_AS_NAME_LEN      40
#define WQ_AS_ST_IDLE       0
#define WQ_AS_ST_LISTING    1
#define WQ_AS_ST_WORKING    2
#define WQ_AS_ST_PAUSED     3
#define WQ_AS_ST_DONE       4
#define WQ_AS_ST_ERROR      5
#define WQ_AS_ST_CANCELLED  6
#define WQ_AS_E_NONET       1         /* no network */
#define WQ_AS_E_CLOUD       2         /* the cloud did not answer, or refused (429) */
#define WQ_AS_E_CARD        3         /* the card refused the files */
#define WQ_AS_E_USB         4         /* the cart stopped answering */
#define WQ_AS_E_MEMORY      5         /* no memory for the job */
#define WQ_AS_E_MENU        6         /* the menu's screen went away */
#define WQ_AS_E_PATH        7         /* no ROM or folder at LR_PATH */
#define WQ_AS_E_BUSY        8         /* the host is busy with something that writes the card */
#define WQ_AS_POLL_MS       2000
#define WQ_AS_ATTEND_MS     8000
#define WQ_AS_GIVEUP_MS     60000
#define WQ_PX_PH_PREP       1
#define WQ_PX_PH_DOWN       2
#define WQ_PX_PH_WRITE      3
#define WQ_PX_PH_CHECK      4
#define WQ_PX_PH_DONE       5
#define WQ_PXF_L_PARTIAL    0x01      /* the cloud had more entries than WQ_PX_MAX */
#define WQ_PXF_L_PAIRED     0x02      /* the host is paired with an account */
#define WQ_PXF_L_FIND       0x04      /* the list is a search's (WQ_PX_CAP_FIND with a WQ_REQ_PX_Q) */
#define WQ_PXF_R_PAIR       0x01      /* PXR_FLAGS: only a paired Link can install it now (a Romhack Plaza entry not cached) */
#define WQ_PXF_R_LANG       0x02      /* a translation into the menu's language */
#define WQ_PX_SRC_RHP       1
#define WQ_PX_SRC_RHDN      2
#define WQ_PX_SRC_SMWC      3
#define WQ_PX_T_HACK        0
#define WQ_PX_T_TRANS       1
#define WQ_PX_MAX           255       /* records the PATCHLIST holds */
/* PATCHLIST (SRAM_PATCHLIST_ADDR) */
#define PX_LIST_SIZE        0x10000L
#define PXL_MAGIC           0         /* 'P','X' */
#define PXL_VER             2
#define PXL_SEQ             3
#define PXL_GEN             4
#define PXL_FLAGS           5
#define PXL_N               6         /* u16 */
#define PXL_TOTAL           8         /* u16 */
#define PXL_NTR             10        /* u16 */
#define PXL_NHK             12        /* u16 */
#define PXL_CRC             14        /* char[8] */
#define PXL_LANG            22
#define PXL_VERSION         1
#define PXL_RECS            256       /* the first record */
#define PX_REC              256
#define PXR_SRC             0
#define PXR_TYPE            1
#define PXR_FLAGS           2
#define PXR_IMAGES          3
#define PXR_ID              4         /* u32 */
#define PXR_LANG            8         /* char[2] */
#define PXR_VER             10        /* char[PXR_VER_LEN] */
#define PXR_VER_LEN         12
#define PXR_DATE            22        /* char[PXR_DATE_LEN] */
#define PXR_DATE_LEN        11
#define PXR_NFILES          33
#define PXR_FMTS            34
#define PXR_HDR             35
#define PXR_SIZE            36        /* u32 */
#define PXR_TITLE           40        /* char[PXR_TITLE_LEN] */
#define PXR_TITLE_LEN       64
#define PXR_AUTH            104       /* char[PXR_AUTH_LEN] */
#define PXR_AUTH_LEN        40
#define PXR_SUM             144       /* char[PXR_SUM_LEN] */
#define PXR_SUM_LEN         112
/* PATCHPIC (SRAM_PATCHPIC_ADDR) */
#define PX_PIC_SIZE         0x2000L
#define PXP_MAGIC           0         /* 'P','G' */
#define PXP_SEQ             2
#define PXP_N               3
#define PXP_SRC             4
#define PXP_ID              5         /* u32 */
#define PXP_FMT             9         /* WQ_PX_PF_* */
#define PXP_LEN             10        /* u16 */
#define PXP_FILE            16        /* the picture file */
#define PXP_GSS             16        /* the .gss */
#define PXP_GSS_LEN         7104
_Static_assert(WQ_REQ_PX_LANG < WQ_REQ_PASS && WQ_REQ_PX_CAPS < WQ_REQ_PASS && WQ_REQ_PX_GLANG < WQ_REQ_PASS
               && WQ_REQ_PX_CAPS > WQ_REQ_PX_LANG && WQ_REQ_PX_CRC + WQ_PX_CRC_LEN <= WQ_REQ_PX_FETCH
               && WQ_REQ_PX_PCRC + WQ_PX_CRC_LEN <= WQ_REQ_PX_GLANG,
               "the patch requests sit below the password field, which the menu wipes");
_Static_assert(WQ_REQ_PX_Q >= WQ_REQ_PASS + 64 && WQ_REQ_PX_Q + WQ_PX_Q_LEN <= WQ_REQ + WQ_REQ_LEN,
               "the search sits past the password field, in the request");
_Static_assert(WQ_A_PX_NAME + WQ_PX_NAME_LEN <= WQ_A_PX_RETRY && WQ_A_PX_PAIRHELPS < WQ_A_VER,
               "the patch answers end before the version text");
_Static_assert(PXR_SUM + PXR_SUM_LEN == PX_REC && PXR_AUTH + PXR_AUTH_LEN == PXR_SUM
               && PXR_TITLE + PXR_TITLE_LEN == PXR_AUTH && PXR_DATE + PXR_DATE_LEN == PXR_NFILES
               && PXR_VER + PXR_VER_LEN == PXR_DATE, "a PATCHLIST record's fields follow each other");
_Static_assert(PXL_RECS + (long)WQ_PX_MAX * PX_REC <= PX_LIST_SIZE, "the PATCHLIST holds WQ_PX_MAX records");
_Static_assert(PXP_GSS + 7168 <= PX_PIC_SIZE, "the picture and its PUT padding fit in PATCHPIC");
_Static_assert(PXP_FILE + 16 + 8 * 32 + WQ_PX_COV_W * WQ_PX_COV_H + WQ_PX_COV_H * 1024 + 511 <= PX_PIC_SIZE
               && PXP_LEN + 2 <= PXP_FILE && PXP_FMT < PXP_LEN, "a .cov picture and its PUT padding fit in PATCHPIC");

/* Themes from the cloud: WIFI_OP_THEME_LIST / _GET (the request's fields are offsets in the block, the
   answer's in its payload), and the THEMELIST block (in SRAM_PATCHLIST_ADDR's bank) */
#define WIFI_OP_RELAYS      52        /* the Link Play relays: their latency, a test, the one chosen (WQ_REQ_RL_*) */
#define WQ_REQ_RL_CMD       2
#define WQ_REQ_RL_PAGE      3
#define WQ_RL_LOOK          0
#define WQ_RL_TEST          1
#define WQ_RL_ROOM          2
#define WQ_RL_YES           3
#define WQ_RL_REMOVE        4
#define WQ_RL_LAST          4
#define WQ_RL_MAX           16
#define WQ_RL_PAGE_N        7
#define WQ_A_RL_MAGIC       52        /* 'L', in an OK and in a FAIL */
#define WQ_A_RL_STATE       53
#define WQ_A_RL_N           54
#define WQ_A_RL_DONE        55
#define WQ_A_RL_GEN         57
#define WQ_A_RL_PN          58
#define WQ_A_RL_WHEN        59        /* day, month, hour, minute */
#define WQ_A_RL_ENT         63
#define WQ_RL_ENT_LEN       26
#define WQ_RLE_MS           0         /* u16 */
#define WQ_RLE_NAME         2         /* char[WQ_RL_NAME_LEN] NUL */
#define WQ_RL_NAME_LEN      24
#define WQ_A_RR_ASK         53
#define WQ_A_RR_ME          54
#define WQ_A_RR_PEER        55
#define WQ_A_RR_SECS        56
#define WQ_A_RR_DELAY       57
#define WQ_A_RR_RTT         58
#define WQ_A_RR_FAR         60
#define WQ_A_RR_MS          61
#define WQ_A_RR_NAME        71
#define WQ_RR_ASK_NONE      0
#define WQ_RR_ASK_ME        1
#define WQ_RR_ASK_PEER      2
#define WQ_RR_NET_UNK       0
#define WQ_RR_NET_OK        1
#define WQ_RR_NET_BAD       2
#define WQ_RL_MS_NONE       0
#define WQ_RL_MS_WAIT       0xFFFF
#define WQ_RLS_IDLE         0         /* measured (N relays), or none known yet (N 0) */
#define WQ_RLS_TEST         1         /* a test runs */
#define WQ_RLS_FAILED       2         /* the last test reached none: the results are the earlier ones */
#define WQ_RLS_ROOM         3         /* a room is open: no test now */
_Static_assert(WQ_A_RL_WHEN + 4 == WQ_A_RL_ENT && WQ_RLE_NAME + WQ_RL_NAME_LEN == WQ_RL_ENT_LEN
               && WQ_A_RL_ENT + WQ_RL_PAGE_N * WQ_RL_ENT_LEN <= 260, "the relays' page fits the answer");
#define WIFI_OP_BTMOUSE     53        /* the host's Bluetooth mouse (WQ_REQ_BM_*), a host with LR_HC3_BTMOUSE */
#define WQ_REQ_BM_CMD       2         /* WQ_BM_* */
#define WQ_REQ_BM_VAL       3         /* ... its value (WQ_BM_ON: 0 or 1; WQ_BM_SPEED: 1..WQ_A_BM_SPEEDS) */
#define WQ_BM_LOOK          0
#define WQ_BM_PAIR          1         /* look for a mouse; one found takes the place of the one known */
#define WQ_BM_CANCEL        2         /* stop looking (also: 10 s without a request) */
#define WQ_BM_FORGET        3
#define WQ_BM_ON            4
#define WQ_BM_SPEED         5
#define WQ_BM_LAST          5
#define WQ_A_BM_MAGIC       52        /* 'M', in an OK and in a FAIL */
#define WQ_A_BM_STATE       53        /* WQ_BMS_* */
#define WQ_A_BM_FLAGS       54        /* WQ_BMF_* */
#define WQ_A_BM_SPEED       55
#define WQ_A_BM_SPEEDS      56
#define WQ_A_BM_ERR         57        /* WQ_BME_*: how the last search ended */
#define WQ_A_BM_SECS        58        /* the seconds the search has left */
#define WQ_A_BM_NAME        59        /* the mouse known, ASCII, NUL-terminated; empty = none */
#define WQ_BM_NAME_LEN      24
#define WQ_BMS_OFF          0         /* Bluetooth is off: no game that takes the mouse runs, and nobody pairs one */
#define WQ_BMS_SEARCH       1
#define WQ_BMS_CONNECT      2
#define WQ_BMS_READY        3
#define WQ_BMF_ON           0x01      /* the mouse is wanted */
#define WQ_BMF_PAIRED       0x02
#define WQ_BME_NONE         0
#define WQ_BME_NOTFOUND     1
#define WQ_BME_FAILED       2
#define WQ_BME_BUSY         3         /* a room or a match has the radio */
#define WQ_BME_MEMORY       4
_Static_assert(WQ_A_BM_NAME + WQ_BM_NAME_LEN <= WQ_A_LED, "the Bluetooth mouse's answer keeps a STATUS one's LED");
#define WIFI_OP_THEME_LIST  47        /* a window of the cloud's themes (WQ_REQ_TH_*) into THEMELIST */
#define WIFI_OP_THEME_GET   48        /* one theme onto the card (WQ_REQ_TH_ID; "" = cancel) */
#define WIFI_OP_THEME_PREVIEW 51      /* one theme's picture (WQ_REQ_TH_ID) into THEMEPIC */
#define WQ_REQ_TH_OFFSET    2         /* LIST: u16 */
#define WQ_REQ_TH_FETCH     4         /* LIST: 1 = ask the cloud first */
#define WQ_REQ_TH_SORT      5         /* LIST: WQ_TH_SORT_* */
#define WQ_TH_SORT_NEW      0         /* newest first (the gallery's own order) */
#define WQ_TH_SORT_OLD      1         /* oldest first */
#define WQ_TH_SORT_NAME     2         /* by name, A to Z (case and accents folded) */
#define WQ_TH_SORT_NAMEDESC 3         /* by name, Z to A */
#define WQ_REQ_TH_Q         6         /* LIST: char[WQ_TH_Q_LEN] */
#define WQ_TH_Q_LEN         24
#define WQ_REQ_TH_ID        2         /* GET: char[WQ_TH_ID_LEN] */
#define WQ_TH_ID_LEN        26
#define WQ_A_TH_MAGIC       52        /* 'E', in an OK and in a FAIL */
#define WQ_A_TH_REASON      53        /* WQ_PX_R_* */
#define WQ_A_TH_N           54        /* LIST: u16 */
#define WQ_A_TH_GEN         56        /* LIST */
#define WQ_A_TH_FLAGS       57        /* LIST: WQ_THF_L_* */
#define WQ_A_TH_TOTAL       58        /* LIST: u16 */
#define WQ_A_TH_PHASE       54        /* GET: WQ_PX_PH_* */
#define WQ_A_TH_PCT         57
#define WQ_A_TH_DONE        58        /* u32 */
#define WQ_A_TH_SIZE        62        /* u32 */
#define WQ_A_TH_TICK        66
#define WQ_A_TH_PATH        67        /* GET: char[WQ_TH_PATH_LEN], with the final OK */
#define WQ_TH_PATH_LEN      128       /* the firmware's CFG.skin_name, its NUL included */
#define WQ_THF_L_PARTIAL    0x01      /* the cloud had more themes than offset + N */
#define WQ_THF_L_SORT       0x02      /* the host took WQ_REQ_TH_SORT and fills THR_DATE */
#define WQ_THF_L_PREVIEW    0x04      /* the host answers WIFI_OP_THEME_PREVIEW */
#define WQ_THF_R_BG         0x01      /* THR_FLAGS: an animated background */
#define WQ_THF_R_FONT       0x02      /* its own font */
#define WQ_THF_R_MUSIC      0x04      /* its own music */
#define WQ_THF_R_SFX        0x08      /* its own sound effects */
#define WQ_THF_R_NEWFW      0x80      /* the cartridge's firmware is older than THR_FW */
#define WQ_TH_MAX           255       /* records the THEMELIST holds */
#define THL_MAGIC           0         /* 'T','L' */
#define THL_VER             2
#define THL_SEQ             3
#define THL_GEN             4
#define THL_FLAGS           5
#define THL_N               6         /* u16 */
#define THL_TOTAL           8         /* u16 */
#define THL_OFFSET          10        /* u16 */
#define THL_VERSION         1
#define THL_RECS            256       /* the first record */
#define TH_REC              128
#define THR_FLAGS           0
#define THR_DATE            2         /* u16 LE, a FAT date; 0 = not known */
#define THR_SIZE            4         /* u32 */
#define THR_ID              8         /* char[WQ_TH_ID_LEN] */
#define THR_FW              34        /* char[THR_FW_LEN] */
#define THR_FW_LEN          10
#define THR_NAME            44        /* char[THR_NAME_LEN] */
#define THR_NAME_LEN        48
#define THR_AUTH            92        /* char[THR_AUTH_LEN] */
#define THR_AUTH_LEN        36
_Static_assert(WQ_REQ_TH_Q + WQ_TH_Q_LEN <= WQ_REQ_PASS && WQ_REQ_TH_ID + WQ_TH_ID_LEN <= WQ_REQ_PASS
               && WQ_REQ_TH_FETCH + 1 == WQ_REQ_TH_SORT && WQ_REQ_TH_SORT + 1 == WQ_REQ_TH_Q, "the theme requests sit below the password field, which the menu wipes");
_Static_assert(WQ_A_TH_PATH + WQ_TH_PATH_LEN <= WQ_A_VER && WQ_A_TH_TICK < WQ_A_TH_PATH,
               "the theme answers end before the version text");
_Static_assert(THR_FLAGS < THR_DATE && THR_DATE + 2 == THR_SIZE && THR_ID + WQ_TH_ID_LEN == THR_FW && THR_FW + THR_FW_LEN == THR_NAME && THR_NAME + THR_NAME_LEN == THR_AUTH
               && THR_AUTH + THR_AUTH_LEN == TH_REC, "a THEMELIST record's fields follow each other");
_Static_assert(THL_RECS + (long)WQ_TH_MAX * TH_REC <= PX_LIST_SIZE, "the THEMELIST holds WQ_TH_MAX records in PATCHLIST's bank");
#define TPC_MAGIC           0         /* 'T','P' */
#define TPC_SEQ             2
#define TPC_VER             3
#define TPC_ID              4         /* char[WQ_TH_ID_LEN] */
#define TPC_LEN             30        /* u16 */
#define TPC_FILE            32        /* the .cov v4 */
#define TPC_VERSION         1
#define TPC_SIZE            0x2000L
#define TPC_LIST_OFF        0xC000L   /* SRAM_THEMEPIC_ADDR's place in THEMELIST's bank */
#define TPC_WSPR            8
#define TPC_HSPR            7
#define TPC_PALS            6
#define TPC_COV_HDR         12
#define TPC_TILES           (TPC_HSPR * 2 * 16 * 32)
#define TPC_COV_LEN(np)     (TPC_COV_HDR + 32 * (np) + TPC_WSPR * TPC_HSPR + TPC_TILES)
_Static_assert(TPC_ID + WQ_TH_ID_LEN <= TPC_LEN && TPC_LEN + 2 <= TPC_FILE && TPC_TILES == 7168
               && TPC_FILE + TPC_COV_LEN(TPC_PALS) + 511 <= TPC_SIZE, "a THEMEPIC and its PUT padding fit in 8 KB");
_Static_assert(THL_RECS + (long)WQ_TH_MAX * TH_REC <= TPC_LIST_OFF && TPC_LIST_OFF + TPC_SIZE <= PX_LIST_SIZE,
               "THEMEPIC sits above THEMELIST's records, in the same bank");

/* Restoring a save from the cloud: the ops, the request's fields (offsets in the block), the answer's
   (in its payload), the CLOUDVER block (SRAM_CLOUDVER_ADDR, memmap.h) */
#define WIFI_OP_CLOUD_VERS  34        /* the copies the cloud has of a kind's four slots, into CLOUDVER */
#define WIFI_OP_CLOUD_GET   35        /* one of them onto the card (WQ_REQ_CV_ENT, WQ_CV_ENT_CANCEL = cancel) */
#define WIFI_OP_CLOUD_VDEL  36        /* delete one earlier copy (WQ_REQ_CV_GEN, WQ_REQ_CV_ENT), a host with LR_HC_CLOUDDEL */
#define WIFI_OP_CLOUD_GDEL  37        /* delete every file of the game of WQ_REQ_CV_PATH, a host with LR_HC_CLOUDDEL */
#define WQ_REQ_CV_PATH      2         /* char[], NUL-terminated by +151: slot 1's card path */
#define WQ_REQ_CV_PATH_END  152       /* the first byte past the path's room */
#define WQ_REQ_CV_KIND      152       /* WQ_CV_KIND_* */
#define WQ_REQ_CV_LANG      153       /* WQ_LANG_MARK | the menu's language */
#define WQ_REQ_CV_FETCH     154       /* VERS: 1 = ask the cloud */
#define WQ_REQ_CV_GEN       155       /* GET: CVL_GEN */
#define WQ_REQ_CV_ENT       156       /* GET: the record's index */
#define WQ_REQ_CV_DST       157       /* GET: the slot to write, 0..3 */
#define WQ_CV_ENT_CANCEL    0xFF      /* WQ_REQ_CV_ENT: cancel the restore in course */
#define WQ_CV_KIND_SRM      0         /* = SAVES_KIND_SRM */
#define WQ_CV_KIND_STATE    1         /* = SAVES_KIND_STATE */
#define WQ_A_CV_MAGIC       52        /* 'V', in an OK and in a FAIL */
#define WQ_A_CV_REASON      53        /* WQ_CV_R_* */
#define WQ_A_CV_N           54        /* VERS: records in CLOUDVER */
#define WQ_A_CV_PHASE       54        /* GET: WQ_CV_PH_* */
#define WQ_A_CV_GEN         55        /* VERS: CVL_GEN */
#define WQ_A_CV_PCT         55        /* GET: 0..100 */
#define WQ_A_CV_FLAGS       56        /* VERS: WQ_CVF_* */
#define WQ_A_CV_TICK        56        /* GET: +1 at every answer */
#define WQ_A_CV_RFLAGS      57        /* GET's final OK: WQ_CVRF_* */
#define WQ_A_CV_RETRY       58        /* u16, minutes (WQ_CV_R_RATE), 0 = unknown */
#define WQ_A_CVD_DELETED    54        /* GDEL: the files deleted (so far, in a BUSY) */
#define WQ_A_CVD_FAILED     55        /* GDEL's final OK: the files it could not delete */
#define WQ_A_CVD_TOTAL      55        /* GDEL's BUSY: the files found (0 = still listing) */
#define WQ_CVF_PARTIAL      0x01      /* WQ_A_CV_FLAGS / CVL_FLAGS: the cloud had more copies than CV_MAX */
#define WQ_CVRF_SAME        0x01      /* WQ_A_CV_RFLAGS: the slot had those bytes already */
#define WQ_CV_PH_PREP       1
#define WQ_CV_PH_DOWN       2
#define WQ_CV_PH_WRITE      4
#define WQ_CV_PH_CHECK      5
#define WQ_CV_PH_DONE       7
#define WQ_CV_R_NONE        0
#define WQ_CV_R_NONET       1         /* the host is not on a network */
#define WQ_CV_R_NOINET      2         /* the cloud did not answer (a timeout, TLS, 5xx) */
#define WQ_CV_R_NOTPAIRED   3         /* no account on the host (no device token, or 401) */
#define WQ_CV_R_RATE        4         /* too many requests (429): WQ_A_CV_RETRY */
#define WQ_CV_R_GONE        5         /* GET: that copy is no longer in the cloud */
#define WQ_CV_R_STALE       6         /* GET: WQ_REQ_CV_GEN is not the CLOUDVER's any more */
#define WQ_CV_R_CARD        7         /* GET: the card refused the write, or the check failed 3 times */
#define WQ_CV_R_DAMAGED     9         /* GET: the download's SHA-256 is not the cloud's */
#define WQ_CV_R_BUSY        10        /* a room armed, a firmware install or a PATCH_GET in course */
#define WQ_CV_R_CANCEL      11        /* GET: cancelled by the menu */
#define WQ_CV_R_GAME        12        /* the console left the menu */
#define WQ_CV_R_BADARG      13        /* a malformed request (the path, the kind, the slot) */
#define WQ_CV_R_UNSUP       14        /* the cloud does not have the versions' routes */
#define WQ_CV_R_UNKNOWN     255
/* CLOUDVER (SRAM_CLOUDVER_ADDR) */
#define CLOUDVER_SIZE       0x1000L
#define CLOUDVER_VERSION    1
#define CVL_MAGIC           0         /* 'C','V' */
#define CVL_VER             2
#define CVL_SEQ             3
#define CVL_GEN             4
#define CVL_KIND            5
#define CVL_N               6
#define CVL_FLAGS           7
#define CVL_RECS            16        /* the first record */
#define CVR_SIZEOF          32
#define CVR_FLAGS           0         /* WQ_CVRF_CUR */
#define CVR_DATE            1         /* char[CVR_DATE_LEN], as SAVES_E_DATE */
#define CVR_DATE_LEN        17
#define CVR_SIZE            18        /* char[CVR_SIZE_LEN], as SAVES_E_SIZE */
#define CVR_SIZE_LEN        8
#define CVR_SLOT            26
#define CVR_BYTES           28        /* u32 */
#define WQ_CVRF_CUR         0x01      /* CVR_FLAGS: the file's current copy */
#define CV_MAX              20        /* records CLOUDVER holds */
/* The order of a date on the saves screen and in CLOUDVER, by the menu's language (CFG language, 0
   English .. 9 Chinese; snes/time.a65's time_date_sep): bit 7 = day first, bit 6 = year first,
   the low 6 bits the separator.  One table for the firmware's (src/memory.c saves_date_fmt) and
   the host's dates, so the contract's hash sees any difference. */
#define SAVES_DATE_FMT_INIT { 0x2f, 0xaf, 0xaf, 0xae, 0xaf, 0xaf, 0xae, 0xad, 0x6f, 0x2f }
_Static_assert(WQ_REQ_CV_PATH_END == WQ_REQ_CV_KIND && WQ_REQ_CV_DST < WQ_REQ + WQ_REQ_LEN,
               "the restore's request fields follow the path, inside the request");
_Static_assert(WQ_A_CV_RETRY + 2 <= WQ_A_VER, "the restore's answer ends before the version text");
_Static_assert(CVR_DATE + CVR_DATE_LEN == CVR_SIZE && CVR_SIZE + CVR_SIZE_LEN == CVR_SLOT
               && CVR_SLOT + 2 == CVR_BYTES && CVR_BYTES + 4 == CVR_SIZEOF, "a CLOUDVER record's fields follow each other");
_Static_assert(CVL_RECS + (long)CV_MAX * CVR_SIZEOF <= CLOUDVER_SIZE, "CLOUDVER holds CV_MAX records");

/* LROOM (SRAM_LROOM_ADDR) */
#define LROOM_SIZE          448
#define LROOM_VERSION       1
#define LR_MAGIC            0         /* 'L','R' */
#define LR_VER              2
#define LR_KINDS            3         /* WQ_RM_KINDS_* */
#define LR_GEN              4         /* +1 at every publication, written last */
#define LR_KIND             5         /* WQ_RM_KIND_* */
#define LR_MODE             6         /* WQ_GBL_MODE_* */
#define LR_STATE            7         /* WQ_GBL_ST_*, WQ_RM_ST_* */
#define LR_REASON           8         /* WQ_GBL_R_*, WQ_RM_R_* */
#define LR_PHASE            9
#define LR_PATHK            10        /* WQ_RM_PATH_* */
#define LR_FLAGS            11        /* LR_F_* */
#define LR_RTT              12        /* u16 */
#define LR_DELAY            14
#define LR_SEAT             15
#define LR_EXPIRES          16        /* u16 */
#define LR_POLICY_NOW       18        /* WQ_RM_POL_* */
#define LR_HCAPS            19        /* LR_HC_*: what the host does on top of the rooms (0 = an older host) */
#define LR_CODE             20        /* char[WQ_GBL_CODE_LEN] */
#define LR_PEER             27        /* char[WQ_A_GBL_PEER_LEN] */
#define LR_PEERHW           60        /* char[WQ_RM_PEERHW_LEN] */
#define LR_RES_GEN          80
#define LR_RES_REASON       81
#define LR_RES_SECS         82        /* u16 */
#define LR_RES_KIND         84
#define LR_HOST_LEN         96        /* +0..+95: the host's */
#define LR_SEEN             96        /* the menu's */
#define LR_POLICY           97        /* WQ_RM_POL_* */
#define LR_RIXSEEN          98        /* the menu's: the LR_GEN of the last LR_RIX_WANT it acted on */
#define LR_G_RES            104       /* LR_G_* */
#define LR_G_CLASS          105       /* LR_CLASS_* */
#define LR_G_FLAGS          106       /* LR_GF_* */
#define LR_G_LEN            24        /* +104..+127: what the menu zeroes before SNES_CMD_LINK_GAME */
#define LR_FP_RES           107       /* SNES_CMD_LINK_FP: LR_G_* */
#define LR_FP_CLASS         108       /* LR_CLASS_* */
#define LR_FP_HDRS          109       /* the classes read, bit n-1 = LF_HDR n */
#define LR_FP_SIZE          110       /* u32: the ROM's size without a copier header */
#define LR_FP_BYTES         114       /* 3 x 4 B: the bytes at LF_HDR_OFF(1..3) */
#define LR_FP_LEN           19        /* +107..+125 */
#define LR_PATH             128
#define LR_PATH_LEN         256       /* with its NUL */
#define LR_F_PAIRED         0x01      /* = WQ_GBLF_PAIRED */
#define LR_F_NOGAME         0x02      /* = WQ_GBLF_NOGAME */
#define LR_F_ALTERN         0x04      /* = WQ_GBLF_ALTERN */
#define LR_F_INVITE         0x10      /* = WQ_GBLF_INVITE */
#define LR_F_PUBLIC         0x20      /* = WQ_GBLF_PUBLIC */
#define LR_HC_LPGAMES       0x01      /* LR_HCAPS: the host answers WIFI_OP_LP_GAMES */
#define LR_HC_GBBOOT        0x02      /* ... it starts LR_PATH for a link cable room asked with WQ_RM_RF_PATH */
#define LR_HC_PATCHES       0x04      /* ... it answers WIFI_OP_PATCH_LIST / _PIC / _GET (cloud patches) */
#define LR_HC_RADIOLIST     0x08      /* ... it answers WIFI_OP_RADIO_LIST (the radio's stations as a list) */
#define LR_HC_CLOUDVER      0x10      /* ... it answers WIFI_OP_CLOUD_VERS / WIFI_OP_CLOUD_GET (restoring a save from the cloud) */
#define LR_HC_CLOUDDEL      0x20      /* ... it answers WIFI_OP_CLOUD_VDEL / WIFI_OP_CLOUD_GDEL (deleting a copy, a game's files) */
#define LR_HC_TZ            0x40      /* ... it answers WIFI_OP_TZ_LIST / WIFI_OP_TZ_SET (the time zone) */
#define LR_HC_ROMIDX        0x80      /* ... it keeps a ROM index of the card: WIFI_OP_ROMIDX, WQ_LPGF_CARD, WQ_RM_RF_BYCRC */
#define LR_RIX              85        /* host: LR_RIX_*, its index job and the menu's indexing screen */
#define LR_HCAPS2           86        /* host: LR_HC2_*, more of what the host does (0 = an older host) */
#define LR_LEDLVL           87        /* host, with LR_HC2_LEDBRIGHT: the LED's brightness level, 1..WQ_LEDB_LEVELS; 0 = no LED driver */
#define LR_HC2_FRIENDS      0x01      /* LR_HCAPS2: the friends (ops 40..43, LFRIEND, WQ_RM_RF_INVITE: "Friends and finding players") */
#define LR_HC2_MATCH        0x08      /* ... finding players (ops 45, 46, WQ_RM_RF_PUBLIC, WQ_GBL_MODE_RSEARCH, LR_S_*, WQ_LPGF_COUNTS) */
#define LR_HC2_LEDBRIGHT    0x02      /* ... it answers WIFI_OP_LED_BRIGHT and keeps LR_LEDLVL */
#define LR_HC2_SEATS        0x04      /* ... it keeps lobbies of 3 to 5 players (LR_N*, WQ_GBL_MODE_RSTART) */
#define LR_HC2_PXFIND       0x10      /* ... its WIFI_OP_PATCH_LIST takes WQ_PX_CAP_FIND (a search, short titles) */
#define LR_HC2_THEMES       0x20      /* ... it answers WIFI_OP_THEME_LIST / WIFI_OP_THEME_GET (themes from the cloud) */
#define LR_HC2_RELAYS       0x40      /* ... it measures the Link Play relays and keeps the one chosen (WIFI_OP_RELAYS) */
#define LR_HC2_ASSETS       0x80      /* ... it puts the cloud's files for the card's games on the card (WIFI_OP_ASSETS) */
#define LR_NSEATS           88        /* host: the lobby's seats (3..5); 0 = a room of two, or none */
#define LR_NSEATED          89        /* host: the places taken, bit k = place k */
#define LR_NPRES            90        /* host: the session's players as the master fixed them; 0 before the start */
#define LR_NFLAGS           91        /* host: LR_NF_* */
#define LR_NCUT             92        /* host: the players cut from the session, at its end */
#define LR_HCAPS3           93        /* host: LR_HC3_*, more of what the host does (0 = an older host) */
#define LR_HC3_BTMOUSE      0x01      /* LR_HCAPS3: the host answers WIFI_OP_BTMOUSE (a Bluetooth mouse for Mario Paint) */
#define LR_NF_MASTER        0x01      /* LR_NFLAGS: this console created the room (place 0) */
#define LR_NF_STARTED       0x02      /* ... the cloud took the start */
#define LR_NF_CANSTART      0x04      /* ... the master may start: two or more in */
#define LR_NF_FULL          0x08      /* ... all the seats are taken */
#define LR_NNAMES           384       /* host: LR_NN_MAX entries of LR_NN_ENT B, the other places in the list's order */
#define LR_NN_ENT           16
#define LR_NN_MAX           4
#define LR_NN_PLACE         0         /* the entry's place, 0..4; LR_NN_EMPTY = no entry */
#define LR_NN_NAME          1         /* char[LR_NN_NAME_LEN], as LR_PEER */
#define LR_NN_NAME_LEN      15        /* 14 characters and the NUL */
#define LR_NN_EMPTY         0xFF
/* LROOM's +384 in LR_STATE WQ_RM_ST_SEARCH / _FOUNDAV / _MATCHED (LR_NSEATS 0): the search's fields, in LR_NNAMES' place */
#define LR_S_FLAGS          384       /* host: LR_SF_* */
#define LR_S_BARS           385       /* host: 1..3 bars, 0 = not known */
#define LR_S_SECS           386       /* host: u16, SEARCH: the seconds since it started */
#define LR_S_PID            388       /* host: u32, FOUNDAV: the account to challenge (WQ_REQ_RM_ID) */
#define LR_S_CRC            392       /* host: FOUNDAV / MATCHED: the game's CRC32, 8 hex digits in capitals, no NUL */
#define LR_S_GAME           400       /* host: char[LR_S_GAME_LEN], its name, coded as LR_PEER */
#define LR_S_GAME_LEN       37        /* with its NUL */
#define LR_SF_RELAY         0x01      /* LR_S_FLAGS: the match goes through the relay */
#define LR_SF_PLAYING       0x02      /* ... the player found is playing: the challenge may wait */
#define LR_RIX_WANT         1         /* a walk asked for by the web page / the API waits for the menu's screen */
#define LR_RIX_RUN          2         /* the walk (or its CRC32 reads) runs, the screen up */
#define LR_G_OK             1
#define LR_G_FAIL           2
#define LR_G_MISSING        3         /* LR_G_RES: a file the game's load needs is missing (MCU_ERR_CODE / its name) */
#define LR_WHERE_PATH       3         /* SNES_CMD_LINK_GAME's MCU_PARAM+8: the game is the file LR_PATH names (NB_CAP3_LGPATH) */
#define LR_G_ASK            0xA5      /* SNES_CMD_LINK_GAME's MCU_PARAM+9: look at the load's files too (LR_G_MISSING) */
#define LR_G_PENDING        0xFF      /* what the menu writes before the command */
#define LR_CLASS_SNES       0         /* a Super NES ROM image */
#define LR_CLASS_GB         1         /* a Game Boy one (.gb, .gbc) */
#define LR_CLASS_OTHER      2         /* anything else: no room for it */
#define LR_GF_PATCH         0x01      /* the list entry carries a patch */
_Static_assert(LR_POLICY_NOW + 1 == LR_HCAPS && LR_HCAPS + 1 == LR_CODE, "LROOM's host capabilities sit between the policy and the code");
_Static_assert(LR_CODE + WQ_GBL_CODE_LEN == LR_PEER && LR_PEER + WQ_A_GBL_PEER_LEN == LR_PEERHW
               && LR_PEERHW + WQ_RM_PEERHW_LEN == LR_RES_GEN && LR_RES_KIND < LR_RIX && LR_RIX < LR_HCAPS2 && LR_LEDLVL < LR_HOST_LEN
               && LR_SEEN == LR_HOST_LEN
               && LR_POLICY < LR_RIXSEEN && LR_RIXSEEN < LR_G_RES && LR_G_RES + LR_G_LEN == LR_PATH && LR_PATH + LR_PATH_LEN <= LROOM_SIZE,
               "LROOM's fields overlap");
_Static_assert(LR_LEDLVL + 1 == LR_NSEATS && LR_NSEATS + 1 == LR_NSEATED && LR_NSEATED + 1 == LR_NPRES
               && LR_NPRES + 1 == LR_NFLAGS && LR_NFLAGS + 1 == LR_NCUT && LR_NCUT < LR_HOST_LEN
               && LR_NNAMES == LR_PATH + LR_PATH_LEN && LR_NNAMES + LR_NN_MAX * LR_NN_ENT == LROOM_SIZE
               && LR_NN_NAME + LR_NN_NAME_LEN == LR_NN_ENT && !(LR_HC2_SEATS & (LR_HC2_FRIENDS | LR_HC2_LEDBRIGHT)),
               "LROOM's lobby fields fill the host part's zeroes and the block's tail");
_Static_assert(LR_F_PAIRED == WQ_GBLF_PAIRED && LR_F_NOGAME == WQ_GBLF_NOGAME && LR_F_ALTERN == WQ_GBLF_ALTERN
               && LR_F_INVITE == WQ_GBLF_INVITE && LR_F_PUBLIC == WQ_GBLF_PUBLIC,
               "LROOM's flags are the answer's");
_Static_assert(LR_S_FLAGS == LR_NNAMES && LR_S_BARS == LR_S_FLAGS + 1 && LR_S_SECS == LR_S_BARS + 1 && LR_S_PID == LR_S_SECS + 2
               && LR_S_CRC == LR_S_PID + 4 && LR_S_GAME == LR_S_CRC + 8 && LR_S_GAME + LR_S_GAME_LEN <= LROOM_SIZE
               && !(LR_HC2_MATCH & (LR_HC2_FRIENDS | LR_HC2_LEDBRIGHT | LR_HC2_SEATS)),
               "the search's fields take LR_NNAMES' place");
_Static_assert(LR_G_FLAGS < LR_FP_RES && LR_FP_RES + 1 == LR_FP_CLASS && LR_FP_CLASS + 1 == LR_FP_HDRS
               && LR_FP_HDRS + 1 == LR_FP_SIZE && LR_FP_SIZE + 4 == LR_FP_BYTES && LR_FP_BYTES + 12 == LR_FP_RES + LR_FP_LEN
               && LR_FP_RES + LR_FP_LEN <= LR_G_RES + LR_G_LEN, "SNES_CMD_LINK_FP's answer sits in LROOM's firmware part, before LR_PATH");

/* LPFP (SRAM_LPFP_ADDR) */
#define LPFP_SIZE           256
#define LPFP_VERSION        1
#define LF_MAGIC            0         /* 'L','F' */
#define LF_VER              2
#define LF_N                3         /* entries */
#define LF_GEN              4         /* +1 at every publication (0 skipped), written last */
#define LF_FLAGS            5         /* LF_F_* */
#define LF_HDR_LEN          8
#define LF_ENT              8
#define LF_E_SIZE           0         /* 3 B LE: the ROM's size without a copier header */
#define LF_E_HDR            3         /* LF_HDR_* */
#define LF_E_BYTES          4         /* 4 B: the ROM's bytes at LF_HDR_OFF(LF_E_HDR) */
#define LF_MAX              ((LPFP_SIZE - LF_HDR_LEN) / LF_ENT)   /* 31 */
#define LF_F_PARTIAL        0x01      /* the list has games the block does not hold: grey nothing by it */
#define LF_HDR_LOROM        1         /* the internal header's checksum complement + checksum at ROM offset $7FDC */
#define LF_HDR_HIROM        2         /* ... at $FFDC */
#define LF_HDR_EXHIROM      3         /* ... at $40FFDC */
#define LF_HDR_OFF(n)       ((n) == LF_HDR_LOROM ? 0x7FDCUL : (n) == LF_HDR_HIROM ? 0xFFDCUL : 0x40FFDCUL)
_Static_assert(LF_HDR_LEN + LF_MAX * LF_ENT == LPFP_SIZE && LF_E_BYTES + 4 == LF_ENT, "LPFP's entries fill the block");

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
void netblk_loading(uint8_t on);                              /* NB_ST_LOADING on / off */
uint8_t netblk_current_mode(void);                            /* NB_MODE_*: what the cart runs now */
void netblk_wifi_req(void);
void netblk_menu(void);
void netblk_bsx_wait(void);                                   /* BS-X: the host's page window, bounded */
void netblk_host_watch(void);                                 /* menu loop: clears the area of a host gone quiet */
void netblk_gblink_watch(void);                               /* game loop: a host gone quiet lets go of the Game Boy link port */
void netblk_cfg(void);                                        /* SNES_CMD_SAVE_CFG: the caps again, NB_EV_CFG_CHANGED */
void netblk_pal_refresh(void);                                /* menu: NB_CAP2_PAL again when it moved (every menu command) */
void netblk_room_game(const uint8_t *path, uint8_t ask);      /* SNES_CMD_LINK_GAME: the region of LR_PATH's ROM, the CIC;
                                                                 ask = MCU_PARAM+9 is LR_G_ASK (the load's files looked at) */
void netblk_ra_sfx_game(void);                                /* RA_SFX: a game starts, older requests done */
void netblk_ra_sfx_poll(void);                                /* RA_SFX: both game loops, every turn (~100 ms gate) */
void netblk_ra_sfx_reset(void);                               /* RA_SFX: the console's reset line moved */

/* Link Play (LPARM) */
extern uint8_t linkplay_on;                                   /* the game running was loaded in the mode */
void linkplay_load(uint8_t is_menu);                          /* load_rom: decides the mode, CFG's part of it */
void linkplay_core(uint8_t close);                            /* load_rom, the core configured: the map (NB_H_LPMAP); close: $2BB2 = 0 */
void linkplay_fill(void);                                     /* the cart's RAM filled with LP_FILL */
uint8_t linkplay_poll(void);                                  /* both game loops, every turn: 1 = leave the game */
uint8_t linkplay_stage_wanted(void);                          /* the load's block asked for the save staged (LP_F_SAVE) */
void linkplay_staged(uint8_t res, uint32_t len, uint32_t crc);  /* ... and what came of it (LP_SV_*) */
uint8_t linkplay_keep_due(void);                              /* prepare_reset: the session's RAM goes to the Link Play save (LP_F_KEEP) */
void linkplay_reset(void);                                    /* snes_reset_held: the window to the RAM (LP_APPLY) */

#define netblk_exit()  netblk_mode(NB_MODE_BOOT, NB_EV_GAME_EXIT, 0)

#endif
