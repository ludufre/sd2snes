/* Host test of the REAL src/xc.c (run_xc.sh): the Link Play side of the xc core (Xeno Crisis).
 *   - the load (xc_load_image): the LPHK table written into the soft CPU's image only in the mode,
 *     XCCRC from the two files, and the words remembered;
 *   - a session reset (xc_session_reset): the soft CPU held, then every hook word that is not as the
 *     load wrote it written again (counted in LPX_HOOK_RESET), the save area filled with LP_FILL, the RAM
 *     zeroed, the soft CPU released with the game's MSU-1 mode -- in that order;
 *   - the game loop's look (xc_hook_watch): a lost hook counted once in LPX_HOOK_RUN and never written
 *     with the soft CPU running; again after the next reset;
 *   - every session reset counted in LPX_XC_RESTARTS (the bench's proof that the soft CPU restarted);
 *   - xc_image_hit (xc.h): the image and the RAM a USB host may not write in a game of the core.
 * The card is two files in memory (the 16 MB dump, xc_soc.bin with its three tables); the PSRAM is a
 * 16 MB array; the FPGA is a log of the XC_RUN commands. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"
#include "memory.h"
#include "fileops.h"
#include "diskio.h"
#include "crc32.h"
#include "netblk.h"
#include "xc.h"

static int fails;
#define CHECK(c) do { if(!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while(0)

/* ---- the PSRAM ---- */
static uint8_t *mem;
static uint32_t mcu_addr;
void sram_writebyte(uint8_t v, uint32_t a) { mem[a & 0xffffff] = v; }
uint8_t sram_readbyte(uint32_t a) { return mem[a & 0xffffff]; }
void sram_writeblock(const void *b, uint32_t a, uint16_t n);
void sram_readblock(void *b, uint32_t a, uint16_t n) { memcpy(b, mem + a, n); }
void sram_memset(uint32_t a, uint32_t n, uint8_t v) { memset(mem + a, v, n); }
void set_mcu_addr(uint32_t a) { mcu_addr = a; }

/* ---- the FPGA: XC_RUN (0xc6 v) -- the soft CPU held (v bit 0 = 0) or running ---- */
static uint8_t spi_buf[4], spi_n, held = 1;
static int runs, holds, writes_running;          /* writes to the hook's words with the soft CPU running */
static uint8_t last_run;
void fpga_select(void) { spi_n = 0; }
void spi_tx_byte(uint8_t b) { if(spi_n < sizeof(spi_buf)) spi_buf[spi_n++] = b; }
uint8_t spi_rx_byte(void) { return 0; }
void fpga_deselect(void) {
  if(spi_n >= 2 && spi_buf[0] == FPGA_CMD_XC_RUN) {
    held = !(spi_buf[1] & 1);
    if(held) holds++; else { runs++; last_run = spi_buf[1]; }
  }
}
#define HOOK_PS 0xD0CCF8u                         /* PSRAM of flash 0x1000CCF8 */
void sram_writeblock(const void *b, uint32_t a, uint16_t n) {
  if(!held && a < HOOK_PS + 8 && a + n > HOOK_PS) writes_running++;
  memcpy(mem + a, b, n);
}

/* ---- the card: the dump and xc_soc.bin ---- */
static uint8_t *dump, soc[0x8200];
static int reads_fail;                            /* a card that fails every read */
BYTE file_buf[512];
FIL file_handle;
FRESULT file_res;
int sd_offload, ff_sd_offload, sd_offload_tgt;
static const uint8_t *fdata; static uint32_t fsize, fpos;
static const uint8_t *file_of(const char *n, uint32_t *size) {
  if(!strcmp(n, "/sd2snes/xenocrisis_rp2040.bin")) { *size = 0x1000000; return dump; }
  if(!strcmp(n, "/sd2snes/xc_soc.bin")) { *size = sizeof(soc); return soc; }
  return NULL;
}
void file_open(const uint8_t *n, BYTE fl) {
  (void)fl;
  fdata = file_of((const char *)n, &fsize);
  fpos = 0;
  file_res = fdata ? FR_OK : FR_NO_FILE;
  file_handle.fsize = fsize;
  file_handle.sclust = fdata == dump ? 1234 : 99;
}
void file_close(void) { fdata = NULL; }
UINT file_read(void) {                            /* the SD DMA of offload(): 512 B into PSRAM */
  UINT n = fpos + 512 <= fsize ? 512 : fsize - fpos;
  if(!fdata || reads_fail) { file_res = FR_DISK_ERR; return 0; }
  memcpy(mem + mcu_addr, fdata + fpos, n);
  mcu_addr += n; fpos += n; ff_sd_offload = 0;
  return n;
}
UINT file_readblock(void *b, uint32_t a, uint16_t n) {
  if(!fdata || reads_fail || a + n > fsize) return 0;
  memcpy(b, fdata + a, n);
  return n;
}
FRESULT f_lseek(FIL *f, DWORD o) { (void)f; fpos = o; ff_sd_offload = 0; return FR_OK; }
FRESULT f_read(FIL *f, void *b, UINT n, UINT *got) {
  (void)f;
  if(!fdata || reads_fail) return FR_DISK_ERR;
  if(fpos + n > fsize) n = fsize - fpos;
  memcpy(b, fdata + fpos, n);
  fpos += n; *got = n; ff_sd_offload = 0;
  return FR_OK;
}
FRESULT f_stat(const TCHAR *p, FILINFO *fi) {
  uint32_t n;
  if(!file_of((const char *)p, &n)) return FR_NO_FILE;
  fi->fsize = n; fi->fdate = 0x5B7D; fi->ftime = 0x1234;
  return FR_OK;
}

/* ---- the rest of the cart ---- */
snes_romprops_t romprops;
uint8_t linkplay_on;
uint32_t scratch_frame[1044 / 4];
static uint8_t lp_fill = 0xFF;
void linkplay_fill(void) { memset(mem + SRAM_SAVE_ADDR, lp_fill, romprops.ramsize_bytes); }
void msu1_audio_service(void) {}

static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static uint32_t ps32(uint32_t a) { uint32_t v; memcpy(&v, mem + a, 4); return v; }
static uint8_t lpx(uint8_t off) { return mem[SRAM_LPX_ADDR + off]; }

#define HOOK0 0xD582F2F3u                         /* bl xc_lp_prefix */
#define HOOK1 0x201FBF00u                         /* nop; movs r0, #31 */

static void cards(void) {
  dump = malloc(0x1000000);
  for(uint32_t i = 0; i < 0x1000000; i++) dump[i] = (uint8_t)(i * 2654435761u >> 24);
  put32(dump + 0xCCF8, 0xF05A2001u);              /* movs r0, #1; bl 0x1006763C (the dump's) */
  put32(dump + 0xCCFC, 0x201FFC9Fu);
  dump[0x59060] = 0x05; dump[0x59061] = 0x49;     /* the v1.00 build (xc_check_files) */
  memset(soc, 0xFF, sizeof(soc));
  put32(soc + 0, 0x434F5358u); put32(soc + 4, 1); /* "XSOC" v1 */
  uint8_t *h = soc + 0x4200;                      /* the firmware additions' header */
  put32(h + 0, 0x5843584Du); put32(h + 4, 3); put32(h + 8, 0x10F00001u); put32(h + 12, 0);   /* no main patch */
  put32(h + 16, 0x50324B4Du); put32(h + 20, 0);   /* "MK2P", empty */
  put32(h + 24, XC_LPHK_MAGIC); put32(h + 28, 2);
  put32(h + 32, 0x1000CCF8u); put32(h + 36, HOOK0);
  put32(h + 40, 0x1000CCFCu); put32(h + 44, HOOK1);
}

/* a load: the files into PSRAM, the tables, the hook in the mode; init() then releases the soft CPU */
static uint8_t load(uint8_t on) {
  linkplay_on = on;
  held = 1;
  memset(mem + SRAM_LPX_ADDR, 0, LPX_SIZE);       /* netblk_game */
  uint8_t ok = xc_load_image();
  xc_run(romprops.has_msu1);
  return ok;
}

static void t_load_and_reset(void) {
  romprops.has_xc = 1; romprops.ramsize_bytes = 0x8000; romprops.has_msu1 = 1;
  uint32_t v;

  /* out of the mode: the dump's code, no hook, nothing to remember */
  CHECK(load(0) && !xc_lp_ready && ps32(HOOK_PS) == 0xF05A2001u && !xc_crc_get(&v));
  /* in the mode: the hook, XCCRC of the two files */
  CHECK(load(1) && xc_lp_ready);
  CHECK(ps32(HOOK_PS) == HOOK0 && ps32(HOOK_PS + 4) == HOOK1);
  uint32_t c = crc32_init();
  for(uint32_t i = 0; i < XC_CRC_DUMP; i++) c = crc32_update(c, dump[i]);
  for(uint32_t i = 0; i < XC_CRC_SOC; i++) c = crc32_update(c, soc[XC_CRC_SOC_OFF + i]);
  CHECK(xc_crc_get(&v) && v == crc32_finalize(c));

  /* a session reset with the hook in place: nothing written again, nothing counted */
  memset(mem + XC_RAM_LO, 0x77, XC_RAM_HI - XC_RAM_LO);
  holds = runs = writes_running = 0;
  xc_session_reset();
  CHECK(holds == 1 && runs == 1 && last_run == 3 && !held && writes_running == 0);
  CHECK(lpx(LPX_HOOK_RESET) == 0 && ps32(HOOK_PS) == HOOK0 && lpx(LPX_XC_RESTARTS) == 1);
  CHECK(mem[XC_RAM_LO] == 0 && mem[XC_RAM_HI - 1] == 0 && mem[XC_RAM_LO - 1] == 0xFF);   /* RAM zeroed, the fill below */
  CHECK(mem[SRAM_SAVE_ADDR] == 0xFF && mem[SRAM_SAVE_ADDR + 0x7FFF] == 0xFF);

  /* the hook undone while the game runs (the dump's words back): the look counts it once, writes nothing */
  put32(mem + HOOK_PS, 0xF05A2001u); put32(mem + HOOK_PS + 4, 0x201FFC9Fu);
  for(int k = 0; k < 5; k++) xc_hook_watch();
  CHECK(lpx(LPX_HOOK_RUN) == 1 && writes_running == 0 && ps32(HOOK_PS) == 0xF05A2001u);
  /* ... and the next session reset puts both words back with the soft CPU held, before it runs */
  holds = runs = 0;
  xc_session_reset();
  CHECK(ps32(HOOK_PS) == HOOK0 && ps32(HOOK_PS + 4) == HOOK1 && writes_running == 0);
  CHECK(lpx(LPX_HOOK_RESET) == 2 && holds == 1 && runs == 1 && lpx(LPX_XC_RESTARTS) == 2);
  /* one word lost: one more; the look is armed again after the reset */
  put32(mem + HOOK_PS + 4, 0);
  xc_hook_watch();
  CHECK(lpx(LPX_HOOK_RUN) == 2);
  xc_session_reset();
  CHECK(lpx(LPX_HOOK_RESET) == 3 && ps32(HOOK_PS + 4) == HOOK1);
  /* a game without the MSU-1 pack: released with bit 1 clear */
  romprops.has_msu1 = 0;
  xc_session_reset();
  CHECK(last_run == 1);
  romprops.has_msu1 = 1;

  /* the counter saturates */
  mem[SRAM_LPX_ADDR + LPX_HOOK_RESET] = 0xFE;
  put32(mem + HOOK_PS, 0); put32(mem + HOOK_PS + 4, 0);
  xc_session_reset();
  CHECK(lpx(LPX_HOOK_RESET) == 0xFF);

  /* the next load out of the mode forgets the words: a reset or a look touches nothing */
  CHECK(load(0) && !xc_lp_ready);
  put32(mem + HOOK_PS, 0x12345678u);
  xc_hook_watch();
  xc_session_reset();
  CHECK(ps32(HOOK_PS) == 0x12345678u && lpx(LPX_HOOK_RESET) == 0 && lpx(LPX_HOOK_RUN) == 0);

  /* a card that fails at the identity's read: no hook, map 0 (xc_lp_ready 0), nothing remembered */
  load(1);
  CHECK(xc_lp_ready);
  reads_fail = 1;
  xc_load_image();
  reads_fail = 0;
  CHECK(!xc_lp_ready && !xc_crc_get(&v));
}

static void t_image_hit(void) {
  CHECK(XC_IMAGE_LO == 0x020000u && XC_IMAGE_HI == 0xD28000u && XC_RAM_LO == 0xE08000u && XC_RAM_HI == 0xE4E000u);
  CHECK(!xc_image_hit(0x000000, 0x20000));         /* the SNES kernel: the host's patches and blob */
  CHECK(!xc_image_hit(0x016000, 0x1000));
  CHECK(xc_image_hit(0x01FFFF, 2));                /* across into the image */
  CHECK(xc_image_hit(0x020000, 1) && xc_image_hit(HOOK_PS, 8) && xc_image_hit(0xD27FFF, 1));
  CHECK(!xc_image_hit(0xD28000, 0x100));
  CHECK(!xc_image_hit(SRAM_LP_KEEP3_ADDR, 516));   /* map 3's copy of the BRAM: the host's */
  CHECK(!xc_image_hit(SRAM_SAVE_ADDR, 0x8000));    /* the save area (LP_FILL goes there by the firmware) */
  CHECK(xc_image_hit(0xE08000, 1) && xc_image_hit(0xE4DFFF, 1) && !xc_image_hit(0xE4E000, 16));
  CHECK(!xc_image_hit(0xFF41C0, 512));             /* NETBLK and the rest of BSRAM */
  CHECK(!xc_image_hit(HOOK_PS, 0));
}

int main(void) {
  mem = calloc(1, 0x1000000);
  if(!mem) return 2;
  memset(mem + SRAM_SAVE_ADDR, 0xFF, 0x8000);
  cards();
  t_load_and_reset();
  t_image_hit();
  if(fails) { printf("xc: %d check(s) failed\n", fails); return 1; }
  printf("xc: all ok\n");
  return 0;
}
