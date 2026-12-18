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

   link_abi.h: the addresses of the cartridge's map that a host on the USB port uses

   The host (the sd2snes+ Link, or any program on the other end of the USB cable) reads and
   writes these blocks with VGET/VPUT, space SNES.  Their layouts are in netblk.h, radio.h and
   linkplay.h; the rest of the map, and the guards that keep these regions clear of their
   neighbours, are in memmap.h, which includes this file.  Lockstep with snes/memmap.i65.

   Macros only -- no storage, no includes.
*/

#ifndef LINK_ABI_H
#define LINK_ABI_H

#define SRAM_WIFI_ADDR         (0xFF4000L) /* WIFI_BLK, the menu's requests to the host and its answers (WQ_* in netblk.h) */
#define SRAM_LPARM_ADDR        (0xFF43C0L) /* LPARM, the Link Play arming block (netblk.h, linkplay.h) */
#define SRAM_RA_SFX_ADDR       (0xFF43F8L) /* RA_SFX, the RetroAchievements unlock sound's mailbox (netblk.h) */
#define SRAM_RADIO_ADDR        (0xFF4400L) /* RADIO_BLK, the internet radio (radio.h) */
#define SRAM_RADIO_DIAG_ADDR   (0xFF4540L) /* RADIO_DIAG, the radio's diagnostics (radio.h) */
#define SRAM_LROOM_ADDR        (0xFF4640L) /* LROOM, the rooms of Link Play and the link cable (netblk.h) */
#define SRAM_LPFP_ADDR         (0xFF4800L) /* LPFP, the Link Play image's fingerprint (netblk.h) */
#define SRAM_LPOLICY_ADDR      (0xFF5200L) /* LPOLICY, the host's policy and its message for the menu (netblk.h) */
#define SRAM_LFRIEND_ADDR      (0xFF5300L) /* LFRIEND, the friend requests and the invitation waiting, for the menu (netblk.h) */
#define SRAM_NOWPLAY_ADDR      (0xFF5600L) /* NOWPLAY, what the menu's players play (netblk.h) */
#define SRAM_GIFILE_ADDR       (0xFF5E00L) /* GIFILE, the file whose CRC32 the info screen shows (netblk.h) */
#define SRAM_LPX_ADDR          (0xFF43E0L) /* LPX, the game's second identity (XCCRC) in the Link Play mode, 8 B (netblk.h) */
#define SRAM_LP_KEEP3_ADDR     (0xEAD000L) /* map 3: where a host keeps "LPK1" + the firmware's 512-byte BRAM (netblk.h, THE MAP) */
#define SRAM_LP_SAVE_ADDR      (0xCC0000L) /* the Link Play session's shared save, 128 KB at most (netblk.h, LP_F_SAVE) */
#define SRAM_RALIST_ADDR       (0xDE0000L) /* RALIST, the RetroAchievements list, one bank (netblk.h) */
#define SRAM_CLOUDIDX_ADDR     (0xEC0000L) /* CLOUDIDX, the cloud's save index, 32 KB (netblk.h) */
#define SRAM_CLOUDVER_ADDR     (0xECA000L) /* CLOUDVER, a save's cloud versions (netblk.h) */
#define SRAM_THEMEPIC_ADDR     (0xEDC000L) /* THEMEPIC, a cloud theme's picture, 8 KB (netblk.h) */
#define SRAM_RALOOK_ADDR       (0xEE0000L) /* RALOOK, the RetroAchievements lookup, one bank (netblk.h) */
#define SRAM_SDK_MB_ADDR       (0xEF0000L) /* the game SDK's mailbox, one bank, the game's and the host's (sdk_abi.h) */

#endif
