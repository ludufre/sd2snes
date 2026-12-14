/* File manager, the firmware's part (see fileman.h): SNES_CMD_FM, the clipboard, the menu's
   bank $C3 and opening the card module fileops.bin, which does the actual work.  Kept to
   what has to be firmware: the Mk.II flash has a few KB left. */

#include <string.h>
#include "config.h"
#include "uart.h"
#include "ff.h"
#include "fileops.h"
#include "filetypes.h"
#include "memory.h"
#include "snes.h"
#include "psram_io.h"
#include "module.h"
#include "fileman.h"
#include "menuaux.h"

/* The clipboard's authority (fileman.h): .bss, so zero at power-on, and fileman_forget
   runs on every game load. */
uint16_t fm_clip_count;
uint8_t  fm_clip_mode;
uint8_t  fm_clip_err;
uint8_t  fm_name_hidden;   /* FM_OP_NAMECHK's answer, published in FM_CLIPINFO+7 */

void fileman_publish(void) {
  uint8_t b[FM_CLIPINFO_LEN];
  b[0] = 'F';
  b[1] = 'C';
  b[2] = FM_VERSION;
  b[3] = fm_clip_count ? fm_clip_mode : FM_CLIP_NONE;
  b[4] = fm_clip_count & 0xff;
  b[5] = fm_clip_count >> 8;
  b[6] = fm_clip_err;
  b[7] = fm_name_hidden;
  sram_writeblock(b, SRAM_FM_CLIPINFO_ADDR, sizeof(b));
}

void fileman_forget(void) {
  fm_clip_count = 0;
  fm_clip_mode = FM_CLIP_NONE;
}

/* The menu's 4th bank lives at $C3, which the Ficha's guide viewer borrows for its tiles
   (SRAM_MANUAL_S1TILES_ADDR): the menu checks the bank's magic before calling into it and
   asks for it back with FM_OP_BANK.  The 5th, $C4, comes back with it: the viewer only
   writes its top (memmap.h), but the menu checks that bank's magic too.  So does the 6th,
   $C5, the 7th, $C6, and the 8th, $C7, which the viewer's 2x page takes whole
   (SRAM_MANUAL_ZTILES_A_ADDR / _B_ADDR).  Everything the file has from $C3 on, up to the end of
   $C7.  Bounded: one stream of at most 320 KB.  Also asked for while the firmware waits for the answer to a question of a
   game load (memory.c load_ask). */
void fileman_bank(void) {
  uint32_t end;
  file_open((const uint8_t *)MENU_FILENAME, FA_READ);
  end = f_size(&file_handle);
  if(end > 0x80000UL) end = 0x80000UL;
  if(!file_res && end >= 0x40000UL
     && f_lseek(&file_handle, 0x30000UL) == FR_OK)
    psram_stream(&file_handle, SRAM_MENU_ADDR + 0x30000UL, end - 0x30000UL, NULL);
  file_close();
  file_res = 0;
}

static void fm_stat_error(uint8_t op, uint8_t err) {
  uint8_t b[6] = { FM_MAGIC0, FM_MAGIC1, FM_VERSION, FM_ST_ERROR, op, err };
  sram_writeblock(b, SRAM_FM_STAT_ADDR, sizeof(b));
}

/* The module learns its op from FM_STAT+4, written before it starts; the path is the folder
   for a paste / new folder / a delete of the marked entries / a delete with MCU_PARAM+9 set,
   the selected entry otherwise. */
static void fm_open(uint8_t op) {
  sram_writebyte(op, SRAM_FM_STAT_ADDR + 4);
  if(op == FM_OP_PASTE || op == FM_OP_MKDIR || op == FM_OP_RMSEL
     || (op == FM_OP_RMDIR && snescmd_readbyte(SNESCMD_MCU_PARAM + 9))) {
    sram_readstrn(file_lfn, snes_get_mcu_param() & 0xffffff, 256);
    file_lfn[255] = 0;
  } else {
    get_selected_name(file_lfn);
  }
  /* a folder's directory entry ends in '/' (scan_dir); the module wants the bare path */
  size_t n = strlen((const char *)file_lfn);
  if(n > 1 && file_lfn[n - 1] == '/') file_lfn[n - 1] = 0;
  module_open(op >= FM_OP_RMDIR ? MODULE_ID_RMDIR : MODULE_ID_FILEOP, (const char *)file_lfn);
}

void fileman_command(void) {
  uint8_t op = snescmd_readbyte(SNESCMD_MCU_PARAM + 8);
  fm_name_hidden = 0;
  switch(op) {
    case FM_OP_NAMECHK:
    case FM_OP_CLIP:
      menuaux_cmd(SNES_CMD_FM);   /* the name check and the clipboard (menuaux.c) */
      break;
    case FM_OP_BANK:
      fileman_bank();
      break;
    case FM_OP_UNCLIP:
      fileman_forget();
      break;
    case FM_OP_PASTE:
      if(!fm_clip_count) {
        fm_stat_error(op, FM_ERR_NOCLIP);
        break;
      }
      /* a paste spends the clipboard, a copy's as well as a cut's: the
         module reads the entries from PSRAM, which keeps them for this paste */
      fileman_forget();
      fm_open(op);
      break;
    case FM_OP_RENAME:
    case FM_OP_VIEW:
    case FM_OP_MKDIR:
    case FM_OP_RMDIR:
    case FM_OP_RMSEL:
      fm_open(op);
      break;
    default:                                  /* FM_OP_PROBE */
      break;
  }
  fileman_publish();
}
