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
*/

/* romidx_fmt.h: the card's ROM index: the files the Link (or the Web Manager) writes after a walk of the card and the
 * cart's menu reads for its search by name (a firmware that reads them says NB_CAP2_RIXPARTS, netblk.h). This header is the files' layout alone (no code, no ESP-IDF, no FatFs):
 * the writers, the reader (romidx_rd.h) and the cart's firmware share it, byte for byte.
 *
 * THE FILES. The index is a MASTER, /sd2snes/romindex.rix (one sector: the header of the whole index), and its PARTS,
 * /sd2snes/romindex001.rix .. romindexNNN.rix (RIX_H_NPARTS of them, numbered from 1), each a file of its own with the
 * ROMs of a stretch of the walk. A writer never needs the whole index at once: a part is complete (and written) as soon
 * as the walk has given it RIX_PART_BUDGET bytes of records, so a card of any size is indexed in the same memory.
 *
 * WHERE A PART ENDS. Only the walk decides it, never the writer's memory, so every writer gives the same bytes for the
 * same card. The walk's order: the folders from "/" depth first, each listed whole before its subfolders, entries in
 * the order the card lists them (the cart's FatFs); the folders rix_skip_dir names and the files that are not ROMs (or
 * whose whole path passes RIX_PATH_MAX) left out. Each ROM of that order costs RIX_E_HDR + its name + 1 bytes, and its
 * folder RIX_D_PATH + its path + 1 + 4 more when it is the part's first ROM of that folder; a ROM whose cost would take
 * the part past RIX_PART_BUDGET starts the next part (a part always has one ROM at least). A folder can so be in two
 * parts and more: each part has a DIR record of its own for it.
 *
 * A PART. Little-endian throughout. 512-byte SECTORS: the header is sector 0, every section starts on a sector and no
 * record crosses a sector's end (a record that would not fit starts the next sector; the bytes left are zero), so a
 * reader with ONE sector of buffer parses a whole record from what it read last. Records are at least 20 bytes long:
 * a length of 0, or fewer than 2 bytes left in the sector, is the sector's padding.
 *
 *   sector 0     the part's header (RIX_P_*), its own CRC-32 in its last 4 bytes
 *   DIR section  the part's folders, in the order of their first ROM in it, one record each:
 *                  +0 2 RIX_D_LEN   the record's bytes, its path's NUL included
 *                  +2 1 RIX_D_FLAGS 0
 *                  +3 1 0
 *                  +4 .. the folder's whole path, the card's bytes (FatFs's, code page 1252), "/" for the root, no '/'
 *                       at the end, NUL-terminated
 *   DTAB section u32 per folder: the part file's offset of its DIR record (folder n at RIX_P_DTAB_OFF + 4 n)
 *   FILE section the part's ROMs, one record each, sorted by name (RIX_HF_SORTED: rix_fold'ed, the extension included;
 *                a tie by folder number, then by the walk's order):
 *                  +0  2 RIX_E_LEN    the record's bytes, its name's NUL included
 *                  +2  1 RIX_E_FLAGS  RIX_EF_*
 *                  +3  1 RIX_E_CON    RIX_C_*, by the extension
 *                  +4  2 RIX_E_DIR    its folder's number in this part (0 .. RIX_P_NDIRS - 1)
 *                  +6  4 RIX_E_SIZE   the file's size in bytes
 *                  +10 4 RIX_E_MTIME  FAT date << 16 | FAT time, as the directory entry has them (FILINFO fdate, ftime)
 *                  +14 4 RIX_E_CRC    with RIX_EF_KEY: the ROM's quick key (THE QUICK KEY); with RIX_EF_CRC: a CRC-32 of
 *                                     the ROM (THE CRC-32: no writer sets it); 0 otherwise
 *                  +18 .. its name (the leaf, the card's bytes), NUL-terminated
 *                A file's whole path is its folder's path, '/' (none after the root's "/") and its name: never longer
 *                than RIX_PATH_MAX bytes (a longer one is left out: the cart's USB protocol and LR_PATH take 255).
 *
 * THE MASTER: one sector, the header below (RIX_H_*): the generation, the totals the menu shows without reading a
 * part, the number of parts. Every part carries the master's generation and its own number: a part of another
 * generation or number is not this index's (a walk cut short, a card written by hand) and the reader takes no record
 * of it. A part is the master's only up to RIX_H_NPARTS; files of higher numbers are leftovers a writer removes.
 *
 * WRITING. The master is removed before the first part is written, the parts go in order, and the master last (written
 * as romindex.rix.part, the old one removed, the new one renamed): a reader finds no master, or a master all of whose
 * parts are there. A writer cut short leaves no index. Then the parts past the new RIX_H_NPARTS are removed.
 *
 * WHAT IS IN IT. Every file of a ROM extension (rix_console != 0) in every folder of the card but /sd2snes (and any
 * folder whose name holds "sd2snes", as the browser hides them), names and folders starting with '.' and the operating
 * systems' own folders (RIX_SKIP_DIRS). Sizes and dates as the cart listed them over its USB.
 *
 * THE CRC-32 (RIX_E_CRC, RIX_EF_CRC, RIX_H_NCRC, RIX_P_NCRC). In the layout, and read as ever, but never filled: a
 * writer leaves them 0. A walk reads no file of the card (no ROM, no game info file), so its time is the listing's
 * alone; who needs a ROM's CRC-32 (the Link's Link Play list) reads it on the cart, for that check only. Nothing of an
 * earlier index is ever taken: the index is made again from the card each time.
 *
 * THE QUICK KEY (minor 1: RIX_EF_KEY). A ROM's key is the CRC-32 (IEEE, zlib's) of two stretches of its BODY put one after
 * the other: [0, RIX_KEY_SPAN) and [RIX_KEY_AT2, RIX_KEY_AT2 + RIX_KEY_SPAN), each cut at the body's end (a body of up to
 * 128 KB has the first one alone; an empty body's key is 0). The BODY is the file without the header the catalog's CRC-32
 * leaves out: the image inside an .sfrom container; an .nes starting with "NES" $1A or an .fds with "FDS" $1A from byte
 * 16; any other file without its first 512 bytes when its size % 1024 == 512, else whole. A key goes with its body's size
 * and only with it: two different ROMs may share a key (two versions a few bytes apart; a 64 KB body and the same 64 KB
 * followed by more), so it tells that a file can be a game, and a whole CRC-32 tells that it is. The cart takes it on
 * request (the USB CRC opcode in key mode, NB_CAP3_FILEKEY in netblk.h, filecrc.h); a writer may store it in RIX_E_CRC
 * with RIX_EF_KEY (never together with RIX_EF_CRC), and RIX_EF_HDR16 when the body starts at byte 16, so the body's size
 * is RIX_E_SIZE - 16 with RIX_EF_HDR16, - 512 with RIX_EF_COPIER, else RIX_E_SIZE. An .sfrom (RIX_C_SFROM), whose body
 * the index cannot tell, never has one. Which ROMs get a key is the writer's choice (none at all is a valid index); a
 * writer of keys puts RIX_MINOR in RIX_H_MINOR and RIX_P_MINOR and counts them in RIX_H_NKEY / RIX_P_NKEY. A reader of
 * minor 0 does not look at RIX_E_CRC to decide anything: an index with keys reads as before.
 *
 * FRESHNESS. RIX_H_GEN is a number of its own for every index written (never 0; a writer counts up from the one on the
 * card), RIX_H_BUILT the time it was made (Unix seconds UTC, 0 = the writer had no clock). A reader that keeps a
 * position from one look to the next compares RIX_H_GEN first. Nothing in it says whether the card changed since: a
 * file that is not there any more fails to open (and the user is asked to index again).
 *
 * VERSIONS. RIX_H_VER is the layout: a reader takes only the one it knows (a later layout that only appends to a
 * header or to a record keeps the number and grows the records' own lengths; a reader goes by RIX_E_LEN, never by
 * sizeof). */
#ifndef ROMIDX_FMT_H
#define ROMIDX_FMT_H

#define RIX_PATH            "/sd2snes/romindex.rix"           /* the master */
#define RIX_PART            "/sd2snes/romindex.rix.part"      /* the master being written */
#define RIX_LEAF            "romindex.rix"
#define RIX_PART_PRE        "/sd2snes/romindex"               /* part n: RIX_PART_PRE, n in 3 digits, RIX_PART_EXT */
#define RIX_PART_EXT        ".rix"
#define RIX_PART_PATH_LEN   25                                /* "/sd2snes/romindex001.rix" and its NUL */

#define RIX_SEC             512
#define RIX_MAGIC0          'R'
#define RIX_MAGIC1          'I'
#define RIX_MAGIC2          'D'
#define RIX_MAGIC3          'X'       /* the master's; a part's is 'P' */
#define RIX_MAGIC3_PART     'P'
#define RIX_VER             1
#define RIX_MINOR           1         /* what a writer of THE QUICK KEY puts in RIX_H_MINOR / RIX_P_MINOR (0: an older one) */
#define RIX_KEY_SPAN        65536u    /* THE QUICK KEY: the body's [0, RIX_KEY_SPAN) and ... */
#define RIX_KEY_AT2         131072u   /* ... [RIX_KEY_AT2, RIX_KEY_AT2 + RIX_KEY_SPAN), each cut at the body's end */
#define RIX_PATH_MAX        255       /* a file's whole path, bytes (no NUL) */
#define RIX_NAME_MAX        255       /* a leaf, bytes (no NUL) */
#define RIX_DIRS_MAX        65535     /* a part's folders (RIX_E_DIR is a u16) */
#define RIX_PARTS_MAX       999       /* parts at most (three digits): the walk's ROMs past them are left out
                                         (RIX_HF_PARTIAL); 999 parts hold 450,000 ROMs at the least */
#define RIX_PART_BUDGET     131072    /* a part's records, as the walk counts them (WHERE A PART ENDS) */
#define RIX_PART_BYTES_MAX  0x400000  /* a part file's bytes at most (a reader's position, RIX_POS_SHIFT) */
#define RIX_REC_MAX         (RIX_E_HDR + RIX_NAME_MAX + 1)    /* the longest record */

/* ---- the master's header (sector 0 of romindex.rix) ---- */
#define RIX_H_MAGIC         0         /* 'R','I','D','X' */
#define RIX_H_VER           4         /* u8 RIX_VER */
#define RIX_H_MINOR         5         /* u8 RIX_MINOR (0 from an older writer): what a later writer appended, readers ignore it */
#define RIX_H_HLEN          6         /* u16 the header's bytes: 512 */
#define RIX_H_GEN           8         /* u32 this index's number, never 0 */
#define RIX_H_BUILT         12        /* u32 Unix seconds UTC, 0 = unknown */
#define RIX_H_NDIRS         16        /* u32 folders with a ROM (each once, in however many parts) */
#define RIX_H_NFILES        20        /* u32 ROMs, in all the parts */
#define RIX_H_NPARTS        24        /* u32 parts (0 = no ROM on the card) */
#define RIX_H_PBYTES        28        /* u32 the parts' bytes, all of them */
#define RIX_H_NKEY          32        /* u32 ROMs with RIX_EF_KEY (THE QUICK KEY; 0 from a writer of minor 0) */
#define RIX_H_TOTAL         48        /* u32 the master's bytes: 512 */
#define RIX_H_FLAGS         52        /* u16 RIX_HF_* */
#define RIX_H_NCRC          56        /* u32 ROMs with RIX_EF_CRC (0: THE CRC-32) */
#define RIX_H_WALK_MS       60        /* u32 how long the walk took */
#define RIX_H_COUNT         64        /* u32[RIX_C_N]: ROMs by console (RIX_C_*), [0] = all of them */
#define RIX_H_WRITER        128       /* char[32] the writer, NUL-terminated ("sd2snes+ Link 0.37.0") */
#define RIX_H_WRITER_LEN    32
#define RIX_H_HCRC          508       /* u32 CRC-32 of the bytes 0 .. 507 */
/* (bytes 36..47, 160..507: 0) */

#define RIX_HF_SORTED       0x0001    /* every part's FILE section is sorted by rix_fold'ed name, then folder */
#define RIX_HF_PARTIAL      0x0002    /* the walk did not see the whole card (a folder it could not list, too deep, a
                                         path too long for a folder, past RIX_PARTS_MAX): some ROMs are not in it */
#define RIX_HF_SKIPPED      0x0004    /* files left out for a path longer than RIX_PATH_MAX */

/* ---- a part's header (sector 0 of romindexNNN.rix) ---- */
#define RIX_P_MAGIC         0         /* 'R','I','D','P' */
#define RIX_P_VER           4         /* u8 RIX_VER */
#define RIX_P_MINOR         5         /* u8 RIX_MINOR (0 from an older writer) */
#define RIX_P_HLEN          6         /* u16 512 */
#define RIX_P_GEN           8         /* u32 the master's RIX_H_GEN */
#define RIX_P_NUM           12        /* u32 this part's number (1 .. RIX_H_NPARTS) */
#define RIX_P_NDIRS         16        /* u32 DIR records */
#define RIX_P_NFILES        20        /* u32 FILE records */
#define RIX_P_DIR_OFF       24        /* u32 the DIR section (a multiple of 512) */
#define RIX_P_DIR_LEN       28        /* u32 its bytes (whole sectors) */
#define RIX_P_DTAB_OFF      32        /* u32 the DTAB section (a multiple of 512) */
#define RIX_P_DTAB_LEN      36        /* u32 4 * NDIRS */
#define RIX_P_FILE_OFF      40        /* u32 the FILE section (a multiple of 512) */
#define RIX_P_FILE_LEN      44        /* u32 its bytes (whole sectors) */
#define RIX_P_TOTAL         48        /* u32 the part file's bytes */
#define RIX_P_FLAGS         52        /* u16 RIX_HF_SORTED */
#define RIX_P_NCRC          56        /* u32 FILE records with RIX_EF_CRC (0: THE CRC-32) */
#define RIX_P_NKEY          60        /* u32 FILE records with RIX_EF_KEY (THE QUICK KEY; 0 from a writer of minor 0) */
#define RIX_P_BODYCRC       160       /* u32 CRC-32 of the bytes 512 .. TOTAL - 1 (a reader may skip it) */
#define RIX_P_HCRC          508       /* u32 CRC-32 of the bytes 0 .. 507 */

/* ---- a DIR record ---- */
#define RIX_D_LEN           0         /* u16 */
#define RIX_D_FLAGS         2
#define RIX_D_PATH          4

/* ---- a FILE record ---- */
#define RIX_E_LEN           0         /* u16 */
#define RIX_E_FLAGS         2
#define RIX_E_CON           3
#define RIX_E_DIR           4
#define RIX_E_SIZE          6
#define RIX_E_MTIME         10
#define RIX_E_CRC           14
#define RIX_E_NAME          18
#define RIX_E_HDR           18        /* the fixed part */

#define RIX_EF_CRC          0x01      /* RIX_E_CRC holds the ROM's CRC-32 (no writer sets it: THE CRC-32) */
#define RIX_EF_COPIER       0x02      /* size % 1024 == 512: a 512-byte copier header in front */
#define RIX_EF_KEY          0x04      /* RIX_E_CRC holds the ROM's quick key (THE QUICK KEY), never with RIX_EF_CRC */
#define RIX_EF_HDR16        0x08      /* the key's body starts at byte 16 (.nes iNES / .fds fwNES header) */

/* ---- RIX_E_CON: the console, by the extension (the cart firmware's filetype_by_ext: TYPE_ROM, TYPE_NES, TYPE_FDS) --- */
#define RIX_C_NONE          0         /* not a ROM: never in the file */
#define RIX_C_SNES          1         /* .sfc .smc .swc .fig (LR_CLASS_SNES: what a Link Play room can be for) */
#define RIX_C_SFROM         2         /* .sfrom (a SNES ROM in a container) */
#define RIX_C_BS            3         /* .bs  Satellaview */
#define RIX_C_ST            4         /* .st  Sufami Turbo */
#define RIX_C_SGB           5         /* .sgb (loads as a SNES ROM) */
#define RIX_C_GB            6         /* .gb */
#define RIX_C_GBC           7         /* .gbc */
#define RIX_C_NES           8         /* .nes */
#define RIX_C_SMS           9         /* .sms */
#define RIX_C_A26           10        /* .a26 */
#define RIX_C_FDS           11        /* .fds Famicom Disk System */
#define RIX_C_N             16        /* RIX_H_COUNT's entries */

#endif
