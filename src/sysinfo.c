#include <arm/bits.h>
#include <string.h>
#include "config.h"
#include "version.h"
#include "diskio.h"
#include "ff.h"
#include "timer.h"
#include "uart.h"
#include "fileops.h"
#include "memory.h"
#include "snes.h"
#include "fpga.h"
#include "fpga_spi.h"
#include "cic.h"
#include "sdnative.h"
#include "sysinfo.h"
#include "usbinterface.h"
#include "cfg.h"
#include "sgb.h"
#include "msu1.h"   /* menu_sfx_pump/active: menu sound effects via the MSU-1 DAC */
#include "netblk.h"

extern snes_status_t STS;
extern cfg_t CFG;

static uint32_t sd_tacc_max, sd_tacc_avg;
/* 1 = this screen already published the card's fields: the partial block of a pass that
   measures (FS_BUSY, below) goes out only before that, not at every pass of a measurement
   that a polling host spreads over many passes (sdn_gettacc) -- the card lines blinked */
static uint8_t si_card_shown;
/* Passes in a row that found the USB server holding the card (usbint_server_card_busy: a
   host command that reads or writes it).  A host's card command is in the way of one pass
   (the screen's loop serves one command a pass), and the sd2snes+ Link sends them in the
   menu among its memory polling: taken at once, each one blinked the card's lines into
   "SD Card removed/USB busy" and started the access time over.  Up to SI_USB_HOLD passes
   the block keeps the card's fields of the last pass (without touching the card); only a
   hold that lasts is shown.  A card taken out (disk_state, debounced by the SysTick) is
   shown at once. */
#define SI_USB_HOLD 10
static uint8_t si_usb_passes;
/* The SGB BIOS state, asked again at every opening of the screen: the files or
   CFG.sgb_bios_version may have changed since the last one (a card swapped, a BIOS put on
   it over USB, the SGB settings).  sgbbios.c answers from its kept verdict while the two
   files' identity is the same, and reads them only when it changed.  It looks at the card,
   so it runs only on the pass that reads the card -- probing with the card out would report
   MISSING. */
static uint8_t sgb_state;

/* the measured SNES master clock count (this screen is its only reader) */
uint32_t get_snes_sysclk() {
  FPGA_SELECT();
  FPGA_TX_BYTE(FPGA_CMD_GETSYSCLK);
  FPGA_TX_BYTE(0x00); /* dummy (copy current sysclk count to register) */
  uint32_t result = (FPGA_RX_BYTE()) << 24;
  result |= (FPGA_RX_BYTE()) << 16;
  result |= (FPGA_RX_BYTE()) << 8;
  result |= (FPGA_RX_BYTE());
  FPGA_DESELECT();
  return result;
}

static int write_sysinfo(int sd_measured);
static void write_sysinfo_legacy(void);

/* The screen's setup (sysinfo_loop runs the screen, see sysloop.c).  Returns 1 when the
   menu reads the binary sysinfo_blk_t, 0 for an older one (handed the legacy line here). */
int sysinfo_open(void) {
  uint8_t caps[4];
  int v2;
  sd_tacc_max = 0;
  sd_tacc_avg = 0;
  si_card_shown = 0;
  si_usb_passes = 0;
  sgb_state = SGB_BIOS_CHECK;
  sdn_tacc_restart();
  /* Which screen is on the other side? A menu that carries the capability marker reads the
     binary sysinfo_blk_t; anything older still expects 13 formatted text lines it cannot get
     any more. Probed once here, not per pass: the menu image cannot change while the screen
     is open. */
  sram_readblock(caps, SRAM_MENU_ADDR + MENU_ADDR_SYSINFO_CAPS, sizeof(caps));
  v2 = (caps[0] == MENU_CAP_MAGIC0 && caps[1] == MENU_CAP_MAGIC1
        && caps[2] >= MENU_CAP_SYSINFO_VER);
  if(!v2) {
    write_sysinfo_legacy();
  }
  return v2;
}

/* One pass of the screen (every 100 ms): refresh the block */
int sysinfo_pass(int sd_measured) {
  return write_sysinfo(sd_measured);
}

/* Firmware newer than the menu: the old screen renders 13 fixed 40-char lines straight out of
   this region, so hand it one English line asking for a menu update and blank the rest. Called
   once - the screen is static from then on, but the 100 ms loop keeps running so USB and the
   command handshake stay alive. */
static void write_sysinfo_legacy(void) {
  static const char msg[] = "Update menu (m3nu.bin)";
  char linebuf[40];
  memset(linebuf, 0x20, sizeof(linebuf));
  memcpy(linebuf, msg, sizeof(msg) - 1);
  sram_writeblock(linebuf, SRAM_SYSINFO_ADDR, sizeof(linebuf));
  sram_memset(SRAM_SYSINFO_ADDR + sizeof(linebuf), 12 * sizeof(linebuf), 0x20);
}

/* Copy a NUL-terminated string into one of the block's fixed-size text fields. The bound is a
   runtime argument, so the terminator is always written by hand: the firmware's snprintf
   returns the length it WOULD have written (not the C99-clamped one), which makes it useless
   for building bounded strings. */
static void si_setstr(char *dst, size_t cap, const char *src) {
  /* strncpy on purpose (not strlcpy_nul): the whole sysinfo_blk_t is blitted to the
     shared BSRAM, so the zero padding travels with it -- same rule as cfg_t. */
  strncpy(dst, src, cap - 1);
  dst[cap - 1] = 0;
}

/* Append src (at most its first max bytes, up to a NUL) to the line at *pos, plain ASCII only:
   the field reaches the menu's font as it is, so anything outside 0x20..0x7e becomes '?'. */
static int si_cat(char *dst, int pos, const char *src, int max) {
  for(; max-- && *src && pos < (int)sizeof(((sysinfo_blk_t *)0)->esp_str) - 1; src++) {
    char c = *src;
    dst[pos++] = (c < 0x20 || c > 0x7e) ? '?' : c;
  }
  return pos;
}

/* The USB host's line (NETBLK's host area, netblk.h), read only: "<version> <state>", where the
   state is the address when the host is on a network and paired, and otherwise what is missing.
   No 'H','S' = no line (the flag stays clear). */
static void si_host(sysinfo_blk_t *si) {
  uint8_t h[NB_HOST_LEN];
  const char *st;
  int n;
  sram_readblock(h, SRAM_NETBLK_ADDR + NB_HOST, sizeof(h));
  if(h[NB_HS_MAGIC] != 'H' || h[NB_HS_MAGIC + 1] != 'S' || h[NB_HS_VER] < NB_HS_VERSION) return;
  si->flags |= SYSINFO_FLAG_ESP;
  n = si_cat(si->esp_str, 0, (const char *)h + NB_HS_LINKVER, NB_HS_LINKVER_LEN);
  si->esp_str[n++] = ' ';
  st = (const char *)h + NB_HS_IP;
  if(h[NB_HS_FLAGS] & NB_HS_F_WIFI) {
    if(!(h[NB_HS_FLAGS] & NB_HS_F_PAIRED)) st = "not paired";
  } else if(h[NB_HS_FLAGS] & NB_HS_F_AP) {
    n = si_cat(si->esp_str, n, "AP ", 3);
  } else {
    st = "no Wi-Fi";
  }
  si_cat(si->esp_str, n, st, NB_HS_IP_LEN);
}

/* sgb.h orders its enum CHECK/OK/MISMATCH/MISSING; the block orders by severity so the menu can
   index a word table with it. Neither side may assume the other's order. */
static uint8_t si_sgb_canon(uint8_t state) {
  switch(state) {
    case SGB_BIOS_MISSING:  return SYSINFO_SGB_MISSING;
    case SGB_BIOS_MISMATCH: return SYSINFO_SGB_MISMATCH;
    case SGB_BIOS_OK:       return SYSINFO_SGB_OK;
    default:                return SYSINFO_SGB_CHECKING;
  }
}

static int write_sysinfo(int sd_measured) {
  sysinfo_blk_t si;
  int sd_ok = 0;
  uint8_t *sd_cid;
  uint32_t tacc_int;
  int32_t sysclk = get_snes_sysclk();
  uint32_t fssize;
  uint32_t fsfree;
  FATFS *ffs = &fatfs;
  /* taken once, before the card is touched: a command the USB server queued after this waits
     for the screen's loop, which serves it after the pass */
  uint8_t removed = disk_state == DISK_REMOVED;
  uint8_t usb = !removed && usbint_server_card_busy();
  if(usb) {
    if(si_usb_passes < SI_USB_HOLD) si_usb_passes++;
  } else {
    si_usb_passes = 0;
  }
  status_save_from_menu();

  memset(&si, 0, sizeof(si));
  si.magic[0] = SYSINFO_MAGIC0;
  si.magic[1] = SYSINFO_MAGIC1;
  si.version = SYSINFO_VERSION;
  si_setstr(si.fw_str, sizeof(si.fw_str), CONFIG_VERSION);
  /* hardware model: DEVICE_NAME, compile-time -- the same string the USB INFO reports */
  si_setstr(si.model_str, sizeof(si.model_str), DEVICE_NAME);
  si.sgb_ver = CFG.sgb_bios_version;
  si.sgb_state = si_sgb_canon(sgb_state);
  si.cic_state = get_cic_state();
  si_setstr(si.cic_str, sizeof(si.cic_str), get_cic_statefriendlyname(si.cic_state));
  si_host(&si);
  if(sysclk == -1) {
    si.flags |= SYSINFO_FLAG_CLK_MEASURING;
  } else {
    si.snes_clk_hz = (uint32_t)sysclk;
  }
  if(STS.is_u16) {
    si.flags |= SYSINFO_FLAG_U16;
    si.u16_serial = STS.is_u16;
    if(STS.u16_cfg & 0x01) {
      si.flags |= SYSINFO_FLAG_U16_AUTOBOOT;
    }
  }

  if(usb && si_usb_passes < SI_USB_HOLD) {
    /* the USB server has the card for a moment (SI_USB_HOLD), and the card is left alone this
       pass: the card's fields as the last pass published them, or, before any, the blank
       lines of a block still being counted */
    if(si_card_shown) {
      sram_readblock(&si.sd_maker, SRAM_SYSINFO_ADDR + offsetof(sysinfo_blk_t, sd_maker),
                     offsetof(sysinfo_blk_t, snes_clk_hz) - offsetof(sysinfo_blk_t, sd_maker));
      si.flags |= sram_readbyte(SRAM_SYSINFO_ADDR + offsetof(sysinfo_blk_t, flags))
                  & SYSINFO_FLAG_ACC_MEASURING;
    } else {
      si.flags |= SYSINFO_FLAG_FS_BUSY | SYSINFO_FLAG_ACC_MEASURING;
    }
  } else if(removed || usb) {
    /* every card-derived field stays zero from the memset; the flag tells the menu to blank
       those lines rather than print zeros */
    si.flags |= SYSINFO_FLAG_SD_GONE;
    if(removed) sdn_tacc_restart();   /* another card may come: its own access time */
    sd_measured = 0;
    sd_tacc_max = 0;
    sd_tacc_avg = 0;
    si_card_shown = 0;
  } else {
    if (!sd_measured && !si_card_shown) {
      /* Publish everything that does not depend on the card BEFORE the slow f_getfree, so the
         screen shows live values while the free space is being counted instead of sitting on
         the previous pass' block. Idempotent: the magic is already in place, so the menu never
         sees a header-less block. Both "not valid yet" flags go out with it -- every card field
         is still zero at this point, and zeros here read as real data (0MB card, serial
         00000000), not as an obvious placeholder. Cleared again straight afterwards so the
         final block only carries whichever of them the real data still justifies. */
      si.flags |= SYSINFO_FLAG_FS_BUSY | SYSINFO_FLAG_ACC_MEASURING;
      sram_writeblock(&si, SRAM_SYSINFO_ADDR, sizeof(si));
      si.flags &= (uint8_t)~(SYSINFO_FLAG_FS_BUSY | SYSINFO_FLAG_ACC_MEASURING);
    }
    /* remount before sdn_getcid so fatfs registers the disk state change first */
    f_getfree("0:", &fsfree, &ffs);
    sd_cid = sdn_getcid();

    fssize = ((uint64_t)fatfs.n_fatent - 2LL) * (uint64_t)fatfs.csize * 512LL / 1048576LL;
    fsfree = ((uint64_t)fsfree) * (uint64_t)fatfs.csize * 512LL / 1048576LL;

    si.sd_maker = sd_cid[1];
    si.sd_oem[0] = sd_cid[2];
    si.sd_oem[1] = sd_cid[3];
    si.sd_product[0] = sd_cid[4];
    si.sd_product[1] = sd_cid[5];
    si.sd_product[2] = sd_cid[6];
    si.sd_product[3] = sd_cid[7];
    si.sd_product[4] = sd_cid[8];
    si.sd_rev_maj = sd_cid[9] >> 4;
    si.sd_rev_min = sd_cid[9] & 15;
    si.sd_serial[0] = sd_cid[10];
    si.sd_serial[1] = sd_cid[11];
    si.sd_serial[2] = sd_cid[12];
    si.sd_serial[3] = sd_cid[13];
    si.sd_mfd_year = 2000 + ((sd_cid[14] & 15) << 4) + (sd_cid[15] >> 4);
    si.sd_mfd_month = sd_cid[15] & 15;
    if(sd_tacc_max) {
      tacc_int = sd_tacc_avg / 1000;
      si.tacc_avg_int = tacc_int;
      si.tacc_avg_frac = sd_tacc_avg - (tacc_int * 1000);
      tacc_int = sd_tacc_max / 1000;
      si.tacc_max_int = tacc_int;
      si.tacc_max_frac = sd_tacc_max - (tacc_int * 1000);
    } else {
      si.flags |= SYSINFO_FLAG_ACC_MEASURING;
    }
    si.card_total_mb = fssize;
    si.card_used_mb = fssize - fsfree;
    if(sgb_state == SGB_BIOS_CHECK) {
      sgb_state = sgb_bios_state();
    }
    si.sgb_state = si_sgb_canon(sgb_state);
    sd_ok = 1;
    si_card_shown = 1;
  }
  sram_writeblock(&si, SRAM_SYSINFO_ADDR, sizeof(si));

  sram_hexdump(SRAM_SYSINFO_ADDR, 13*40);
  if(sysclk != -1 && sd_ok && !sd_measured){
    sdn_gettacc(&sd_tacc_max, &sd_tacc_avg);
    if (sd_tacc_max && sd_tacc_avg) sd_measured = 1;
  }
  return sd_measured;
}
