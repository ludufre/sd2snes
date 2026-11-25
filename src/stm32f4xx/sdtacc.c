/* SD access time measurement, the System Information screen's only (card overlay code,
   see ovl.h): out of sdnative.c so that it goes to the card with the screen. */
#include <stdio.h>
#include "config.h"
#include "crc.h"
#include "crc16.h"
#include "diskio.h"
#include "spi.h"
#include "timer.h"
#include "uart.h"
#include "led.h"
#include "sdnative.h"
#include "fileops.h"
#include "bits.h"
#include "fpga_spi.h"
#include "memory.h"
#include "snes.h"
#include "usbinterface.h"

extern diskinfo0_t di;
void sdn_checkinit(BYTE drv);      /* sdnative.c */

/* The measurement goes on across calls, and a host on the USB port only pauses it.  A call
   that finds a host command queued yields to it, so that the screen's loop serves it -- but
   only after SDT_CHUNK reads of its own: the sd2snes+ Link has its next command queued at
   nearly every pass (the screen serves one a pass), and a call that gave way at once made no
   progress, so the line stayed "measuring" for as long as a Link was plugged in.  A command
   of the host, card or memory, never starts it over (it does not change the card's timing,
   and a queued command touches the card only once the loop serves it); the card gone or the
   screen left do, and so does the screen opening (sdn_tacc_restart).  *tacc_max and *tacc_avg
   are written only once all numread reads are in. */
#define SDT_CHUNK 256
static int tacc_done;                 /* 1 + the reads done so far, 0 = not started (.bss: an
                                         overlay has no initialised data) */
static uint32_t tacc_tmax, tacc_tavg;

void sdn_tacc_restart(void) {
  tacc_done = 0;
}

/* measure sd access time */
void sdn_gettacc(uint32_t *tacc_max, uint32_t *tacc_avg) {
  uint32_t sec1;
  uint32_t sec2;
  uint32_t time, time_max = tacc_tmax;
  uint32_t time_avg = tacc_tavg;
  uint32_t numread = 16384;
  int i = tacc_done - 1, start;
  int sec_step = di.sectorcount / numread - 1;
  if(disk_state == DISK_REMOVED) {
    tacc_done = 0;
    return;
  }
  sdn_checkinit(0);
  if(i < 0) {                     /* once per measurement, not at every call that made none */
    i = 0;
    time_max = 0;
    time_avg = 0;
    for (int j=0; j < 128; j++) {
      sd_offload_tgt=2;
      sd_offload=1;
      sdn_read(0, NULL, 0, 1);
      sd_offload_tgt=2;
      sd_offload=1;
      sdn_read(0, NULL, j*sec_step, 1);
    }
  }
  sec1 = 2 * i;
  sec2 = i * sec_step;
  start = i;
  for (; i < numread && (snes_get_mcu_cmd() == SNES_CMD_SYSINFO) && disk_state != DISK_REMOVED
         && (i - start < SDT_CHUNK || !usbint_server_busy()); i++) {
  /* reset timer */
    TIM2->CR1 = 0;
    sd_offload_tgt=2;
    sd_offload=1;
    sdn_read(0, NULL, sec1, 2);
    sec1 += 2;
  /* start timer at 0, count up*/
    TIM2->CNT = 0;
    TIM2->CR1 = TIM_CR1_URS | TIM_CR1_CEN;
    sd_offload_tgt=2;
    sd_offload=1;
    sdn_read(0, NULL, sec2, 1);
  /* read timer */
    time = TIM2->CNT;
  /* clear event pending */
    BITBAND(TIM2->SR, TIM_SR_UIF_Pos) = 0;
/*    sd_offload_tgt=2;
    sd_offload=1;
    sdn_read(0, NULL, sec2, 15);*/
    time_avg += time/16;
    if(time > time_max) {
      time_max = time;
    }
    sec2 += sec_step;
  }
  sd_offload=0;
  TIM2->CR1 = 0;
  tacc_done = i + 1;
  tacc_tmax = time_max;
  tacc_tavg = time_avg;
  if(i < numread) {
    if(snes_get_mcu_cmd() != SNES_CMD_SYSINFO || disk_state == DISK_REMOVED)
      tacc_done = 0;
    return;
  }
  tacc_done = 0;
  time_avg = time_avg / (i+1) * 16;
  *tacc_max = time_max/(CONFIG_CPU_FREQUENCY / 1000000)-114;
  *tacc_avg = time_avg/(CONFIG_CPU_FREQUENCY / 1000000)-114;
}
