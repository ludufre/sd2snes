/* sd2snes - SD card based universal cartridge for the SNES

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; version 2 of the License only.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, write to the Free Software
   Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA

   linkmenu.c: the menu commands of the online rooms (netblk.h, "Rooms"), once per command
   from the menu (a context menu opened, a room asked for): card overlay 4.  The
   target's name is menucmd.c's (sel_name), in file_lfn.
*/

#include <string.h>
#include "config.h"
#include "ff.h"
#include "fileops.h"
#include "memory.h"
#include "netblk.h"
#include "linkplay.h"  /* lr_class, lr_entry_cut, lr_fp_at: the game of an online room */
#include "gameinfo.h"
#include "linkmenu.h"

/* SNES_CMD_LINK_GAME: the game an online room is asked for (netblk.h, "Rooms").  The file's
   path, its class and whether the list entry carries a patch go to LROOM for the menu and the
   host, and the info screen's CRC32 job starts on the ROM itself (the patch tag is cut, as for
   the info screen): no card access here but the list's own read, and the sum runs between the
   menu's commands.  The command gate cancelled an older job, and no card module is open, so
   the FRAME is free for it.  file_lfn = the entry, raw. */
void link_game_from(void) {
  uint8_t g[3];
  uint16_t n;
  _Static_assert(LR_G_CLASS == LR_G_RES + 1 && LR_G_FLAGS == LR_G_RES + 2, "the three answer bytes go out in one write");
  g[LR_G_FLAGS - LR_G_RES] = lr_entry_cut((char*)file_lfn);
  g[LR_G_CLASS - LR_G_RES] = lr_class((const char*)file_lfn);
  g[0] = LR_G_OK;
  n = strlen((char*)file_lfn);
  if(!n || n >= LR_PATH_LEN) {
    sram_writebyte(LR_G_FAIL, SRAM_LROOM_ADDR + LR_G_RES);
    return;
  }
  sram_writeblock(file_lfn, SRAM_LROOM_ADDR + LR_PATH, n + 1);
  gi_crc_start(file_lfn);
  sram_writeblock(g, SRAM_LROOM_ADDR + LR_G_RES, sizeof(g));
}

/* SNES_CMD_LINK_FP: the fingerprint of the game a context menu opens on (netblk.h, "Rooms"), for the
   menu to hold against the host's LPFP before it shows "Play online...".  The ROM as SNES_CMD_LINK_GAME
   takes it (a list entry's ROM part, never its patch), opened only when it is a SNES one, and 4 bytes
   read per header class asked: no job, no CRC32, the whole answer in one write before the $55.
   file_lfn = the ROM's path, empty when the menu's selection named none. */
void link_fp_from(uint8_t want) {
  uint8_t a[LR_FP_LEN];
  memset(a, 0, sizeof(a));
  a[0] = LR_G_FAIL;
  if(file_lfn[0]) {
    a[LR_FP_CLASS - LR_FP_RES] = lr_class((const char*)file_lfn);
    a[0] = LR_G_OK;
    if(a[LR_FP_CLASS - LR_FP_RES] == LR_CLASS_SNES) {
      file_open(file_lfn, FA_READ);
      if(file_status != FILE_OK) {
        a[0] = LR_G_FAIL;
      } else {
        uint32_t size = file_handle.fsize, rom = size - lr_fp_skip(size);
        memcpy(a + LR_FP_SIZE - LR_FP_RES, &rom, 4);
        for(uint8_t n = LF_HDR_LOROM; n <= LF_HDR_EXHIROM; n++) {
          uint32_t at = lr_fp_at(size, n);
          UINT got;
          if((want >> (n - 1) & 1) && at && f_lseek(&file_handle, at) == FR_OK
             && f_read(&file_handle, a + LR_FP_BYTES - LR_FP_RES + 4 * (n - 1), 4, &got) == FR_OK && got == 4)
            a[LR_FP_HDRS - LR_FP_RES] |= 1 << (n - 1);
        }
        file_close();
      }
    }
  }
  sram_writeblock(a, SRAM_LROOM_ADDR + LR_FP_RES, sizeof(a));
}
