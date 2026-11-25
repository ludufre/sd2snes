#ifndef ROMSRCH_H
#define ROMSRCH_H

/* The menu's search by name, on the card's ROM index (/sd2snes/romindex.rix and its parts romindexNNN.rix,
 * romidx_fmt.h: the files the sd2snes+ Link or the Web Manager writes, read here with romidx_rd.c).  The work is the card module romidx.bin
 * (src/modules/romidx/rixmod.c, MODULE_ID_ROMIDX): the menu opens it with SNES_CMD_MOD_OPEN (MCU_PARAM+7 =
 * MODULE_ID_ROMIDX; the selected file is not used) and drives it with SNES_CMD_MOD_CTL, MCU_PARAM+0 = RIXS_CTL_*,
 * +1 = the request's seq, +2..+3 its argument.  Nothing else of the firmware knows the file.
 *
 * Opened, the module reads the index's header and publishes it (RIXS_ST_IDLE, or RIXS_ST_NOINDEX / RIXS_ST_BAD);
 * a SEARCH reads the parts' FILE sections a few sectors per pass of the menu loop (module_idle, the loop hurried)
 * and puts every name that has all the words of the query in the results, in name order across the parts (the first
 * RIXS_MAX names of the whole index): a show_menu table (RIXS_TAB) made of the menu's own template row, one row a
 * result whose text and description are its record (RIXS_REC: a row points at one of them, the records in the order
 * they came).  A part missing or of another index ends the search RIXS_ST_BAD.  The menu
 * waits on the block (no command): RIXS_ST_BUSY with the progress, then RIXS_ST_DONE.  PICK = the result the user
 * chose is still on the card (f_stat): its folder and name go to BROWSER_DIR / BROWSER_FILE for the menu's
 * filesel_nav_restore, or RIXS_PK_GONE (the card changed since the Link's walk: index it again).  Any other menu
 * command unloads the module (module_gate); the table and the records stay until the next search.
 *
 * Lockstep with RIXS_* in snes/memmap.i65.
 *
 * THE BLOCK (SRAM_RIXS_ADDR, RIXS_BYTES):
 *   +0   2  RIXS_MAGIC   'R','S'  module, at start (the menu zeroes it before MOD_OPEN)
 *   +2   1  RIXS_STATE   RIXS_ST_*
 *   +3   1  RIXS_SEQ     the seq of the last request served, written last
 *   +4   1  RIXS_COUNT   results in the table (RIXS_MAX at most)
 *   +5   1  RIXS_FLAGS   RIXS_F_*
 *   +6   1  RIXS_PCT     a search's progress, 0..100 (of the FILE section read)
 *   +7   1  RIXS_PICK    RIXS_PK_* of the last PICK
 *   +8   4  RIXS_GEN     the index's RIX_H_GEN (0 = no index)
 *   +12  4  RIXS_BUILT   its RIX_H_BUILT (Unix seconds UTC, 0 = the Link had no clock)
 *   +16  4  RIXS_FILES   its ROMs (RIX_H_NFILES)
 *   +20  4  RIXS_DIRS    its folders (RIX_H_NDIRS)
 *   +24  2  RIXS_HFLAGS  its RIX_H_FLAGS (RIX_HF_PARTIAL: the Link's walk did not see the whole card)
 *   +26  6  0
 *   +32  64 RIXS_QUERY   menu: the text, NUL-terminated (the card's bytes, as the keyboard makes them)
 *                        nobody clears it: the menu empties it before the keyboard unless it reads as the
 *                        keyboard makes them (printable ASCII, the NUL in the first 41 bytes)
 *   +96  4  RIXS_TPLHDR  menu: the table's first 4 bytes (show_menu's header: its kind and its title)
 *   +100 23 RIXS_TPLROW  menu: a result's row (MENU_ENTRY_SIZE); the module writes the text pointer at
 *                        +RIXS_ROW_TEXT and the description pointer at +RIXS_ROW_DESC of each copy
 *   +123 5  0
 *   +128 24 RIXS_DPRE    menu: what a result's description starts with, NUL-terminated (the menu's word for
 *                        the folder and ": ", in its language: "Folder: "); the folder follows it.  All zeros =
 *                        the folder alone
 *   +152..   0
 * THE RESULTS (menu mode only: in a game these banks are save RAM):
 *   RIXS_TAB  the header, RIXS_COUNT rows, a 0
 *   RIXS_REC  RIXS_RECSZ bytes a result (row i's is the one its text pointer is in):
 *     +0   48  RIXR_TEXT   the row: the file's name, cut at RIXS_W columns with the ellipsis, NUL
 *     +48  160 RIXR_DESC   the description: RIXS_DPRE, then its folder, cut at 159 bytes, NUL
 *     +208 1   RIXR_CON    RIX_C_* (the console)
 *     +209 1   RIXR_LEAF   where the name starts in RIXR_PATH
 *     +210 1   RIXR_EFLAGS RIX_EF_*
 *     +212 4   RIXR_SIZE   the file's size
 *     +216 4   RIXR_CRC    with RIX_EF_CRC: its CRC-32 (romidx_fmt.h THE CRC-32: 0 today)
 *     +256 256 RIXR_PATH   the whole path, NUL-terminated
 * The bytes of the names are the card's (FatFs, code page 1252), as the browser shows them; a byte below $20 is a '?'. */

#define RIXS_MAGIC0         'R'
#define RIXS_MAGIC1         'S'

#define RIXS_MAGIC          0
#define RIXS_STATE          2
#define RIXS_SEQ            3
#define RIXS_COUNT          4
#define RIXS_FLAGS          5
#define RIXS_PCT            6
#define RIXS_PICK           7
#define RIXS_GEN            8
#define RIXS_BUILT          12
#define RIXS_FILES          16
#define RIXS_DIRS           20
#define RIXS_HFLAGS         24
#define RIXS_QUERY          32
#define RIXS_QUERY_LEN      64        /* with its NUL */
#define RIXS_TPLHDR         96
#define RIXS_TPLROW         100
#define RIXS_ROW_SIZE       23        /* MENU_ENTRY_SIZE (snes/memmap.i65) */
#define RIXS_ROW_TEXT       1         /* in a row: the text's pointer (word, bank) */
#define RIXS_ROW_DESC       11        /* ... the description's */
#define RIXS_DPRE           128       /* menu: the description's start, NUL-terminated */
#define RIXS_DPRE_LEN       24        /* with its NUL */
#define RIXS_BLK_USED       (RIXS_DPRE + RIXS_DPRE_LEN)

/* MOD_CTL, MCU_PARAM+0 */
#define RIXS_CTL_SEARCH     1         /* +2..+3 = the consoles, bit RIX_C_x (0 = any) */
#define RIXS_CTL_STOP       2         /* a search that runs ends (RIXS_ST_DONE with what it had) */
#define RIXS_CTL_PICK       3         /* +2 = the result (0-based: its row) */
#define RIXS_CTL_INFO       4         /* read the header again (after a walk: a new file) */

#define RIXS_ST_IDLE        0         /* the header is there, no search */
#define RIXS_ST_BUSY        1
#define RIXS_ST_DONE        2
#define RIXS_ST_NOINDEX     3         /* no /sd2snes/romindex.rix */
#define RIXS_ST_BAD         4         /* not an index this reader takes (damaged, of a newer layout, a part missing) */
#define RIXS_ST_ERROR       5         /* the card failed in the middle of a search */

#define RIXS_F_MORE         0x01      /* more names matched than RIXS_MAX */
#define RIXS_F_STOPPED      0x02      /* the search was stopped before the end of the file */

#define RIXS_PK_OK          1         /* BROWSER_DIR / BROWSER_FILE written */
#define RIXS_PK_GONE        2         /* the file is not on the card any more */
#define RIXS_PK_BAD         3         /* no such result */

#define RIXS_MAX            120       /* results at most */
#define RIXS_W              46        /* a row's text, in columns (the ellipsis included) */
#define RIXS_RECSZ          512

#define RIXR_TEXT           0
#define RIXR_TEXT_LEN       48
#define RIXR_DESC           48
#define RIXR_DESC_LEN       160
#define RIXR_CON            208
#define RIXR_LEAF           209
#define RIXR_EFLAGS         210
#define RIXR_SIZE           212
#define RIXR_CRC            216
#define RIXR_PATH           256
#define RIXR_PATH_LEN       256

#define RIXS_FILE           "/sd2snes/romindex.rix"

#endif
