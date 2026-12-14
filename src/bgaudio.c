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
   Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA */

#include <string.h>
#include "config.h"
#include "uart.h"
#include "memory.h"
#include "snes.h"
#include "cfg.h"
#include "fileops.h"
#include "timer.h"
#include "module.h"
#include "radio.h"
#include "bgaudio.h"

extern cfg_t CFG;

static uint8_t  bg_on;      /* a .spc plays behind the menu: its path is in the block */
static uint8_t  bg_due;     /* its length ran out: the menu resets the S-SMP for the next one */
static uint8_t  bg_run;     /* BGM_STATE said 1 (it is on the S-SMP) at the last look */
static uint16_t bg_len;     /* its length, s; 0 = none: it plays until something stops it */
static tick_t   bg_t0;
static tick_t   bg_look;

void bgaudio_publish(void) {
  uint8_t b[3] = { 'B', 'G', (uint8_t)((bg_on ? BGP_F_ON : 0) | (bg_due ? BGP_F_DUE : 0)) };
  sram_writeblock(b, SRAM_BGPLAY_ADDR, sizeof(b));
}

void bgaudio_forget(void) {
  bg_on = bg_due = 0;
}

int bgaudio_active(void) {
  return bg_on;
}

void bgaudio_clear(void) {
  if(!bg_on) return;
  bgaudio_forget();
  bgaudio_publish();
}

static int bg_start(void) {
  uint32_t len = bgspc_aux(0, BGSPC_LEN);
  if(len == BGSPC_BAD) return 0;
  bg_len = len;
  bg_on = 1;
  bg_due = 0;
  bgaudio_publish();
  return 1;
}

void bgaudio_cmd(void) {
  uint8_t op = snescmd_readbyte(SNESCMD_MCU_PARAM + 8);
  if(op == BGA_OP_RADIO) {
    radio_background();
  } else if(op == BGA_OP_SPC) {
    get_selected_name(file_lfn);
    file_lfn[BGPLAY_PATH_LEN - 1] = 0;
    sram_writeblock(file_lfn, SRAM_BGPLAY_PATH_ADDR, BGPLAY_PATH_LEN);
    bg_t0 = getticks() - snescmd_readshort(SNESCMD_MCU_PARAM + 9) * MS_TO_TICKS(1000);
    bg_run = 1;
    bg_start();
    printf("bgaudio: %s, %u s\n", file_lfn, bg_len);
  }
}

void bgaudio_gate(uint8_t cmd) {
  switch(cmd) {
    case SNES_CMD_MOD_OPEN:
      if(snescmd_readbyte(SNESCMD_MCU_PARAM + 7) != MODULE_ID_NSF) return;
    case SNES_CMD_LOADSPC:
    case SNES_CMD_PLAY_PCM:
      radio_stop_host();
    case SNES_CMD_SET_MENU_SPC:
    case SNES_CMD_CLR_MENU_SPC:
    case SNES_CMD_LOAD_ONBOARDING:
    case SNES_CMD_MEMTEST:
      bgaudio_clear();
      return;
    case SNES_CMD_RADIO:
      if(snescmd_readbyte(SNESCMD_MCU_PARAM) == RADIO_OP_START) bgaudio_clear();
      return;
  }
}

void bgaudio_idle(void) {
  tick_t now;
  if(!bg_on || bg_due) return;
  now = getticks();
  if(now - bg_look < MS_TO_TICKS(100)) return;
  bg_look = now;
  if(snescmd_readbyte(SNESCMD_BGM_STATE) != 1) {
    bg_run = 0;
  } else if(!bg_run) {
    bg_run = 1;
    bg_t0 = now;
  } else if(bg_len && now - bg_t0 >= (tick_t)bg_len * MS_TO_TICKS(1000)) {
    bg_due = 1;
    bgaudio_publish();
  }
}

int bgaudio_stage(void) {
  if(!bg_on) return 0;
  sram_readblock(file_lfn, SRAM_BGPLAY_PATH_ADDR, BGPLAY_PATH_LEN);
  file_lfn[BGPLAY_PATH_LEN - 1] = 0;
  if(bg_due && !sram_readbyte(SRAM_CFG_PLAYER_REPEAT_ADDR) && !bgspc_aux(file_lfn, BGSPC_NEXT))
    goto over;
  if(!load_spc(file_lfn, SRAM_SPC_DATA_ADDR, SRAM_SPC_HEADER_ADDR)) goto over;
  sram_writeblock(file_lfn, SRAM_BGPLAY_PATH_ADDR, BGPLAY_PATH_LEN);
  bg_run = 0;
  if(!bg_start()) goto over;
  return 1;
over:
  bgaudio_clear();
  if(CFG.enable_menu_music) return 0;
  sram_writebyte(0, SRAM_SPC_HEADER_ADDR);
  return 1;
}
