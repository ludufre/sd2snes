/* The System Information screen's block (src/sysinfo.c, REAL) pass by pass, over a fake PSRAM and
   a card and USB server the case sets (shim_sysinfo/, run_sysinfo.sh):
   - a USB command that uses the card, queued when a pass starts, is in the way of that pass only:
     the block keeps the card's fields of the last pass and the card is not touched; only
     SI_USB_HOLD passes in a row show "SD Card removed/USB busy" (SYSINFO_FLAG_SD_GONE);
   - before the first card fields, such a pass publishes the blank "still counting" block;
   - a card taken out shows at once;
   - the SGB BIOS check runs at every opening of the screen, on the first pass that reads the card.
   Exit 0 = every case passed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"
#include "diskio.h"
#include "ff.h"
#include "memory.h"
#include "snes.h"
#include "cic.h"
#include "sysinfo.h"
#include "cfg.h"
#include "sgb.h"

/* ---- the firmware around the screen ---- */
static uint8_t *mem;
volatile enum diskstates disk_state = DISK_OK;
FATFS fatfs = { 4002, 64 };
snes_status_t STS;
cfg_t CFG;
static int usb_busy, n_getfree, n_cid, n_tacc, n_sgb;
static uint8_t cid[16] = { 0, 0x1b, 'S', 'M', 'E', 'B', '1', 'Q', 'T', 0x30, 1, 2, 3, 4, 0x01, 0x6a };

uint16_t sram_readblock(void *buf, uint32_t addr, uint16_t size) { memcpy(buf, mem + (addr & 0xffffff), size); return size; }
uint16_t sram_writeblock(void *buf, uint32_t addr, uint16_t size) { memcpy(mem + (addr & 0xffffff), buf, size); return size; }
uint8_t sram_readbyte(uint32_t addr) { return mem[addr & 0xffffff]; }
void sram_memset(uint32_t addr, uint32_t len, uint8_t val) { memset(mem + (addr & 0xffffff), val, len); }
void sram_hexdump(uint32_t addr, uint32_t len) { (void)addr; (void)len; }
void status_save_from_menu(void) {}
enum cicstates get_cic_state(void) { return CIC_OK; }
char *get_cic_statefriendlyname(enum cicstates s) { (void)s; return "CIC ok"; }
FRESULT f_getfree(const TCHAR *p, DWORD *n, FATFS **fs) { (void)p; (void)fs; n_getfree++; *n = 1000; return 0; }
uint8_t *sdn_getcid(void) { n_cid++; return cid; }
void sdn_gettacc(uint32_t *mx, uint32_t *avg) { n_tacc++; *mx = 5250; *avg = 3125; }
void sdn_tacc_restart(void) {}
int usbint_server_card_busy(void) { return usb_busy; }
uint8_t sgb_bios_state(void) { n_sgb++; return SGB_BIOS_OK; }

/* ---- the case ---- */
static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static sysinfo_blk_t blk(void) {
  sysinfo_blk_t b;
  memcpy(&b, mem + (SRAM_SYSINFO_ADDR & 0xffffff), sizeof(b));
  return b;
}
#define CARD_OFF offsetof(sysinfo_blk_t, sd_maker)
#define CARD_LEN (offsetof(sysinfo_blk_t, snes_clk_hz) - offsetof(sysinfo_blk_t, sd_maker))

/* every card field */
static int card_same(const sysinfo_blk_t *a, const sysinfo_blk_t *b) {
  return !memcmp((const uint8_t *)a + CARD_OFF, (const uint8_t *)b + CARD_OFF, CARD_LEN);
}
/* the card's identity and usage, not the access time (measured again after a "removed") */
static int card_id_same(const sysinfo_blk_t *a, const sysinfo_blk_t *b) {
  size_t t = offsetof(sysinfo_blk_t, tacc_avg_int), u = offsetof(sysinfo_blk_t, card_used_mb);
  return !memcmp((const uint8_t *)a + CARD_OFF, (const uint8_t *)b + CARD_OFF, t - CARD_OFF)
      && !memcmp((const uint8_t *)a + u, (const uint8_t *)b + u, offsetof(sysinfo_blk_t, snes_clk_hz) - u);
}

static int open_screen(void) {
  mem[(SRAM_MENU_ADDR + MENU_ADDR_SYSINFO_CAPS) & 0xffffff] = MENU_CAP_MAGIC0;
  mem[(SRAM_MENU_ADDR + MENU_ADDR_SYSINFO_CAPS + 1) & 0xffffff] = MENU_CAP_MAGIC1;
  mem[(SRAM_MENU_ADDR + MENU_ADDR_SYSINFO_CAPS + 2) & 0xffffff] = MENU_CAP_SYSINFO_VER;
  return sysinfo_open();
}

int main(void) {
  mem = calloc(1, 1 << 24);
  if (!mem) return 2;
  CFG.sgb_bios_version = 2;
  int measured = 0, i;
  sysinfo_blk_t first, b;

  /* the screen opens, the first pass reads the card */
  CHECK(open_screen() == 1, "the v2 marker was not taken");
  measured = sysinfo_pass(measured);
  first = blk();
  CHECK(first.magic[0] == 'S' && first.magic[1] == 'I', "no block");
  CHECK(!(first.flags & (SYSINFO_FLAG_SD_GONE | SYSINFO_FLAG_FS_BUSY)), "first pass flags %02x", first.flags);
  CHECK(first.sd_maker == 0x1b && first.card_total_mb, "card fields: maker %02x total %u",
        first.sd_maker, (unsigned)first.card_total_mb);
  CHECK(first.sgb_state == SYSINFO_SGB_OK && n_sgb == 1, "SGB check: state %u, %d checks", first.sgb_state, n_sgb);
  CHECK(measured == 1, "access time not measured");
  measured = sysinfo_pass(measured);               /* the block with the access time in it */
  first = blk();
  CHECK(!(first.flags & SYSINFO_FLAG_ACC_MEASURING) && first.tacc_max_int == 5, "access time %u.%03u, flags %02x",
        first.tacc_max_int, first.tacc_max_frac, first.flags);

  /* a card command queued when the next pass starts (the Link's): nothing changes, nothing read */
  int g = n_getfree, c = n_cid, t = n_tacc;
  usb_busy = 1;
  measured = sysinfo_pass(measured);
  b = blk();
  CHECK(!(b.flags & SYSINFO_FLAG_SD_GONE), "one USB card command showed 'removed/USB busy' (flags %02x)", b.flags);
  CHECK(card_same(&first, &b), "the card's fields changed under one USB card command");
  CHECK(n_getfree == g && n_cid == c && n_tacc == t, "the card was touched with the USB server on it");
  CHECK(measured == 1, "the access time was dropped");
  usb_busy = 0;
  measured = sysinfo_pass(measured);
  b = blk();
  CHECK(!(b.flags & SYSINFO_FLAG_SD_GONE) && card_same(&first, &b), "after it: flags %02x", b.flags);

  /* a hold that lasts: SI_USB_HOLD (10) passes in a row, the 10th says so */
  usb_busy = 1;
  for (i = 1; i <= 10; i++) {
    measured = sysinfo_pass(measured);
    b = blk();
    if (i < 10) CHECK(!(b.flags & SYSINFO_FLAG_SD_GONE), "pass %d of a USB hold already shows it", i);
    else CHECK(b.flags & SYSINFO_FLAG_SD_GONE, "a USB hold of 10 passes is not shown");
  }
  usb_busy = 0;
  measured = sysinfo_pass(measured);
  b = blk();
  CHECK(!(b.flags & SYSINFO_FLAG_SD_GONE) && card_id_same(&first, &b), "the card back after a hold: flags %02x", b.flags);

  /* interleaved commands never add up to a hold */
  for (i = 0; i < 40; i++) {
    usb_busy = i & 1;
    measured = sysinfo_pass(measured);
    b = blk();
    CHECK(!(b.flags & SYSINFO_FLAG_SD_GONE), "pass %d of interleaved USB commands shows it", i);
  }
  usb_busy = 0;

  /* a card taken out: at once */
  disk_state = DISK_REMOVED;
  measured = sysinfo_pass(measured);
  b = blk();
  CHECK(b.flags & SYSINFO_FLAG_SD_GONE, "a removed card is not shown at once");
  CHECK(!b.sd_maker && !b.card_total_mb, "a removed card's fields stayed");
  disk_state = DISK_OK;
  measured = sysinfo_pass(measured);
  b = blk();
  CHECK(!(b.flags & SYSINFO_FLAG_SD_GONE) && b.sd_maker == 0x1b, "the card back: flags %02x", b.flags);

  /* the screen opened again: the SGB check runs again; a USB command on the very first pass
     gives the blank block of a count in progress, not "removed" */
  usb_busy = 1;
  measured = 0;
  CHECK(open_screen() == 1, "second opening");
  measured = sysinfo_pass(measured);
  b = blk();
  CHECK(!(b.flags & SYSINFO_FLAG_SD_GONE) && (b.flags & SYSINFO_FLAG_FS_BUSY),
        "a USB command on the first pass: flags %02x", b.flags);
  CHECK(b.sgb_state == SYSINFO_SGB_CHECKING, "the SGB state before the card is read: %u", b.sgb_state);
  usb_busy = 0;
  measured = sysinfo_pass(measured);
  b = blk();
  CHECK(n_sgb == 2 && b.sgb_state == SYSINFO_SGB_OK, "the SGB check at the second opening: %d checks, state %u",
        n_sgb, b.sgb_state);
  measured = sysinfo_pass(measured);
  CHECK(n_sgb == 2, "the SGB check ran again within one opening: %d", n_sgb);

  printf(fails ? "sysinfo: %d FAILED\n" : "sysinfo: ok\n", fails);
  free(mem);
  return fails ? 1 : 0;
}
