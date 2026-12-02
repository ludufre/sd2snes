/* sd2snes - SD card based universal cartridge for the SNES
   Copyright (C) 2026 Luan Freitas

   SPDX-License-Identifier: GPL-2.0-only OR MIT

   This file is dual-licensed: you may use it under the terms of the GNU General
   Public License, version 2 only (as the rest of this firmware), or under the MIT
   License below, at your option.  It describes the interface between a game, the
   cartridge and the host on its USB port (addresses and data layouts), so that a
   game, a library or a host program may follow it whatever its own license.

   Permission is hereby granted, free of charge, to any person obtaining a copy
   of this software and associated documentation files (the "Software"), to deal
   in the Software without restriction, including without limitation the rights
   to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
   copies of the Software, and to permit persons to whom the Software is
   furnished to do so, subject to the following conditions:

   The above copyright notice and this permission notice shall be included in
   all copies or substantial portions of the Software.

   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
   IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
   FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
   AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
   LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
   OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
   THE SOFTWARE.

   sdk_abi.h: the game SDK's mailbox (v1) -- a game that asks for it in its header gets a
   window on PSRAM $EF0000-$EFFFFF, where it and the host exchange requests and answers.

   THE REQUEST.  In the game's header bank: the identification-block mark ("SD2SNES" at
   $xxB6, snes.h IDREG_MARK) and, in the 16 bytes below the extended header ($xxA0-$xxAF),
   the descriptor: +0 "LKSD", +4 version 1, +5 flags (bit 0 = the mailbox; the others 0),
   +6 two bytes 0, +8 the app_id (8 bytes, 0 = not registered).  Read from the ROM image
   as streamed (before a patch).  The user's answer decides (THE USER'S ANSWER below).

   THE WINDOW.  $2BB2 = SDK_MAP_BITS on a core of the Link Play map 1 (netblk.h, THE MAP):
   $E0-$EF read and write, the BRAM read -- never bit 0, so the game can never write $2BB2
   itself, nor reach $F0-$FF.  The identification block (snes.h) says why it is open or not
   (+5, IDREG_SDK_*) and where (+6, SDK_MB_BANK).

   THE MAILBOX (SRAM_SDK_MB_ADDR, link_abi.h; the 65816 sees it at the same address).  The
   firmware zeroes +0..+255 and writes +0..+31 at every load of a game whose window opens,
   with the console in reset, and never again.  One writer per byte:
     +0   4  "LKMB"                                                 firmware
     +4   1  SDK_MB_VERSION (1)                                     firmware
     +5   1  flags: bit 0 = the user's answer is stored ("always")  firmware
     +6   1  slots per ring (SDK_MB_NSLOTS, a power of two)         firmware
     +7   1  slot size in 256-byte pages (1)                        firmware
     +8   2  request ring offset (SDK_MB_REQOFF)                    firmware
     +10  2  response ring offset (SDK_MB_RSPOFF)                   firmware
     +12  2  bulk area offset (SDK_MB_BULKOFF)                      firmware
     +14  2  bulk area size (SDK_MB_BULKSIZE)                       firmware
     +16  8  the app_id of the descriptor                           firmware
     +32  1  requests written (mod 256)                             game
     +33  1  responses consumed (mod 256)                           game
     +34  1  the session's epoch (1..255)                           game
     +64  1  requests consumed (mod 256)                            host
     +65  1  responses written (mod 256)                            host
     +66  1  the epoch the host took                                host
     +67  1  the host's state (SDK_HS_*)                            host
     +68  1  heartbeat, +1 at least once a second                   host
     +69  1  host flags (SDK_HF_*)                                   host
     +70  2  the services available (SDK_SV_*)                      host
     +72  1  protocol version (1)                                   host
     +73  1  requests in flight at most                            host
     +74  2  payload per slot at most (248)                         host
     +80 16  the host's version text                                host
   Slots of 256 bytes: +0 op, +1 tag (0 = no answer unless it fails), +2 epoch, +3 status,
   +4 u16 length (0..248), +6 two bytes 0, +8 the payload.  The ops, the payloads and the
   status codes are the SDK specification's (https://sd2snes.ludufre.com/sdk/); a host answers an op it
   does not know with SDK_E_UNSUPPORTED.
   THE CARD (FILES, section 8.12 of the SDK specification).  A game's files are SDK_DIR<app_id>/<name>.  A firmware
   with NB_CAP3_FILEOFF (netblk.h) lets a USB host move a card file in pieces, so it can serve
   the mailbox between them: the FILE space's GET and PUT with the flag NB_USB_F_FILEOFF take a
   big-endian offset at NB_USB_FILEOFF_AT of the command (the name stays at 256); with
   NB_CAP3_FILELEN a GET's non-zero size (bytes 252..255) is a maximum, so a piece of a big file
   is read without the rest being sent.  The card's
   free space is not reported by the cartridge (FatFs counts it by scanning the whole FAT when
   the card's FSINFO is not valid: seconds, with a game running), so FILE_SPACE answers
   0xFFFFFFFF for it.
   VERSION RULE (as NETBLK): fields are only appended in reserved bytes, never moved. */
#ifndef SDK_ABI_H
#define SDK_ABI_H

#define SDK_DESC_MAGIC      "LKSD"
#define SDK_DESC_SIZE       16
#define SDK_DESC_VERSION    1
#define SDK_DESC_F_MAILBOX  0x01
#define SDK_DESC_APPID      8

#define SDK_MAP_BITS        0x0E      /* $2BB2: $E0-$EF read (bit 3) and write (bit 2), the BRAM read (bit 1) */
#define SDK_MB_BANK         0xEF

/* the identification block's +5 (snes.h, IDREG v3) */
#define IDREG_SDK_NONE      0         /* no descriptor (or a firmware before IDREG v3) */
#define IDREG_SDK_OPEN      1         /* the mailbox is open at +6:0000 */
#define IDREG_SDK_DECLINED  2         /* the user said "play offline" at this load */
#define IDREG_SDK_NO_MAP    3         /* this core cannot open it */
#define IDREG_SDK_DENIED    4         /* the stored answer is "never", or a descriptor this firmware refuses */
#define IDREG_SDK_NO_ASK    5         /* nothing stored and no way to ask (USB boot, a menu that cannot) */
#define IDREG_SDK_BUSY      6         /* loaded in the Link Play mode */

/* THE USER'S ANSWER (SDK_CONSENT_FILE), one line per game, at most SDK_CONSENT_MAX:
     <app_id, 16 lowercase hex digits> Y|N <the ROM header's title>
   Y = allow, N = don't allow.  The menu asks at a game's first load (a menu with
   MENU_CAP_FEAT_SDKASK, from its game list: never a USB boot, an autoboot nor the Link Play
   mode) and the firmware appends the answer after the load; a full file loses its oldest
   line.  B in the question goes back to the menu and stores nothing.  With no line and no
   way to ask, the game runs closed (IDREG_SDK_NO_ASK).  A host revokes an answer by
   removing its line (the menu asks again at the next load), only with the menu running.
   Every game's own files live in SDK_DIR<app_id in 16 lowercase hex>/. */
#define SDK_DIR             "/sd2snes/sdk/"
#define SDK_CONSENT_FILE    "/sd2snes/sdk/consent.txt"
#define SDK_CONSENT_MAX     64
#define SDK_CONSENT_TITLE   32        /* title characters kept in a line */
#define SDK_CONSENT_LINE    (16 + 3 + SDK_CONSENT_TITLE + 2)   /* a line, its newline and a NUL */
/* the answer a load goes with (sdkgate.h sdk_decide) */
#define SDK_ACCESS_NONE     0xFF      /* no line */
#define SDK_ACCESS_ALLOW    1         /* Y */
#define SDK_ACCESS_DENY     2         /* N */
#define SDK_ACCESS_DECLINE  3         /* "Don't allow" answered at this very load */

#define SDK_MB_MAGIC        "LKMB"
#define SDK_MB_VERSION      1
#define SDK_MB_FW_BYTES     32        /* the firmware's part of the header */
#define SDK_MB_HDR_SIZE     256
#define SDK_MB_NSLOTS       16
#define SDK_MB_REQOFF       0x0100
#define SDK_MB_RSPOFF       0x1100
#define SDK_MB_BULKOFF      0x4000
#define SDK_MB_BULKSIZE     0xC000
#define SDK_MB_F_STORED     0x01

#define SDK_MB_REQ_HEAD     0x20
#define SDK_MB_RSP_TAIL     0x21
#define SDK_MB_GAME_EPOCH   0x22
#define SDK_MB_REQ_TAIL     0x40
#define SDK_MB_RSP_HEAD     0x41
#define SDK_MB_HOST_EPOCH   0x42
#define SDK_MB_STATE        0x43
#define SDK_MB_HEARTBEAT    0x44
#define SDK_MB_HFLAGS       0x45
#define SDK_MB_SERVICES     0x46
#define SDK_MB_PROTO        0x48
#define SDK_MB_MAXFLIGHT    0x49
#define SDK_MB_MAXPAYLOAD   0x4A
#define SDK_MB_HOSTVER      0x50
#define SDK_SLOT_SIZE       256
#define SDK_SLOT_PAYLOAD    8
#define SDK_MAX_PAYLOAD     248

#define SDK_HS_ABSENT       0
#define SDK_HS_READY        1
#define SDK_HS_POLICY_OFF   2
#define SDK_HS_BUSY         3
#define SDK_HS_USER_OFF     4

#define SDK_HF_ONLINE       0x01
#define SDK_HF_PAIRED       0x02
#define SDK_HF_REGISTERED   0x04
#define SDK_HF_DEVMODE      0x08
#define SDK_HF_RA           0x10

#define SDK_SV_CORE         0x0001
#define SDK_SV_LED          0x0002
#define SDK_SV_IDENTITY     0x0004
#define SDK_SV_KV           0x0008
#define SDK_SV_SCORE        0x0010
#define SDK_SV_HTTP         0x0020
#define SDK_SV_PRESENCE     0x0040
#define SDK_SV_ROOMS        0x0080

#define SDK_OP_HELLO        0x01
#define SDK_OP_STATUS       0x02
#define SDK_OP_TIME         0x03
#define SDK_OP_LED          0x04
#define SDK_OP_IDENTITY     0x05
#define SDK_OP_KV_GET       0x10
#define SDK_OP_KV_PUT       0x11
#define SDK_OP_KV_DEL       0x12
#define SDK_OP_SCORE_POST   0x18
#define SDK_OP_SCORE_TOP    0x19
#define SDK_OP_SCORE_ME     0x1A
#define SDK_OP_FETCH_OPEN   0x20      /* a URL, read in pieces (the main service; sections 1A and 8.8 of the SDK specification) */
#define SDK_OP_FETCH_READ   0x21
#define SDK_OP_FETCH_CLOSE  0x22
#define SDK_OP_FILE_FETCH   0x24      /* FILES: the game's folder on the card (section 8.12 of the SDK specification) */
#define SDK_OP_FILE_LIST    0x25
#define SDK_OP_FILE_READ    0x26
#define SDK_OP_FILE_DELETE  0x27
#define SDK_OP_PRESENCE     0x28
#define SDK_OP_FILE_SPACE   0x29      /* this firmware reports no free space of the card: 0xFFFFFFFF */
#define SDK_OP_ROOM_CREATE  0x30
#define SDK_OP_ROOM_JOIN    0x31
#define SDK_OP_ROOM_LEAVE   0x32
#define SDK_OP_PEER_SEND    0x33
#define SDK_RSP             0x80
#define SDK_EV_HOST_STATE   0xC0
#define SDK_EV_ROOM_STATE   0xC1
#define SDK_EV_PEER_DATA    0xC2
#define SDK_EV_PEER_DROPS   0xC3
#define SDK_EV_FILE_PROGRESS 0xC4
#define SDK_FILE_NAME_MAX   32        /* a file name: 1..32 of [A-Za-z0-9._-], not starting with '.' */

#define SDK_FO_RESUME       0x01      /* FETCH_OPEN flags: Range from the offset, the etag as If-Range */
#define SDK_FO_COND         0x02      /* ... the etag as If-None-Match */
#define SDK_FR_NOT_MODIFIED 0x01      /* FETCH_OPEN answer flags */
#define SDK_FR_PROXY        0x02
#define SDK_FR_RANGES       0x04
#define SDK_FR_PARTIAL      0x08
#define SDK_FR_NO_LENGTH    0x10
#define SDK_FD_EOF          0x01      /* FETCH_READ answer flags */

#define SDK_OK              0x00
#define SDK_E_UNSUPPORTED   0x01
#define SDK_E_BADREQ        0x02
#define SDK_E_DENIED        0x03
#define SDK_E_OFFLINE       0x04
#define SDK_E_BUSY          0x05
#define SDK_E_RATE          0x06
#define SDK_E_QUOTA         0x07
#define SDK_E_NOTFOUND      0x08
#define SDK_E_TOOBIG        0x09
#define SDK_E_TIMEOUT       0x0A
#define SDK_E_REMOTE        0x0B
#define SDK_E_DOMAIN        0x0C
#define SDK_E_CONFLICT      0x0D
#define SDK_E_RANGE         0x0E
#define SDK_E_INTERNAL      0x0F
#define SDK_DENY_UNREGISTERED 1
#define SDK_DENY_POLICY     2
#define SDK_DENY_USER       3
#define SDK_DENY_UNPAIRED   4
#define SDK_DENY_STATE      5
#define SDK_DENY_APP_OFF    6

#endif
