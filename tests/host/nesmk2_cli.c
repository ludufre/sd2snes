/* Host gate for the Mk.II NES loader (src/nesmk2.c, card overlay 3), compiled against the REAL
   source over a fake card and a fake PSRAM (run_nesmk2.sh).  It pins the routing of every mapper
   family to its core file, every refusal and its popup text, the PAL flag, the trainer skip and
   the block the player reads at PSRAM $7F00.  The resident veneer (ovl/stub3.c) clears the record
   and tests the extension before the overlay runs: done here by hand. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "ff.h"
#include "fileops.h"
#include "memory.h"
#include "cfg.h"
#include "snes.h"
#include "nes.h"
#include "nesave.h"
#include "nesmk2.h"

/* ---- the firmware's objects -------------------------------------------------------------- */
const uint8_t fpga_file_nesmk2_d[] = "d", fpga_file_nesmk2_m1[] = "m1", fpga_file_nesmk2_c6[] = "c6",
              fpga_file_nesmk2_m1k[] = "m1k", fpga_file_nesmk2_ck[] = "ck", fpga_file_nesmk2_m3k[] = "m3k",
              fpga_file_nesmk2_m3r[] = "m3r", fpga_file_nesmk2_k1a[] = "k1a", fpga_file_nesmk2_k1b[] = "k1b",
              fpga_file_nesmk2_k1c[] = "k1c", fpga_file_nesmk2_k1e[] = "k1e", fpga_file_nesmk2_k2b[] = "k2b",
              fpga_file_nesmk2_m3v[] = "m3v";
cfg_t CFG;
nes_romprops_t nes_romprops;

/* ---- fake card: one file, a header and a size ------------------------------------------- */
static uint8_t card_hdr[16];
FIL file_handle;
FRESULT file_res;
static int open_count, lseek_to;
void file_open(const uint8_t *filename, BYTE flags) { (void)filename; (void)flags; file_res = FR_OK; file_handle.fptr = 0; open_count++; }
void file_close(void) {}
UINT file_readblock(void *buf, uint32_t addr, uint16_t size) {
  if(addr + size > sizeof(card_hdr)) size = addr < sizeof(card_hdr) ? sizeof(card_hdr) - addr : 0;
  memcpy(buf, card_hdr + addr, size);
  return size;
}
FRESULT f_lseek(FIL *fp, uint32_t ofs) { fp->fptr = ofs; lseek_to = (int)ofs; return FR_OK; }

/* ---- fake PSRAM -------------------------------------------------------------------------- */
static uint8_t psram[0x100000];
static uint32_t stream_addr, stream_size;
int psram_stream(FIL *fp, uint32_t addr, uint32_t size, void (*pump)(void)) {
  (void)fp; (void)pump; stream_addr = addr; stream_size = size; return 1;
}
void sram_memset(uint32_t base, uint32_t len, uint8_t val) { if(base + len <= sizeof(psram)) memset(psram + base, val, len); }
uint16_t sram_writeblock(void *buf, uint32_t addr, uint16_t size) { memcpy(psram + addr, buf, size); return size; }
size_t strlcpy_nul(char *dst, const char *src, size_t dstsz);

/* ---- cases --------------------------------------------------------------------------------- */
static int fails, checks;
#define CHECK(c, ...) do { checks++; if(!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

static void hdr(uint8_t mapper, uint8_t prg16, uint8_t chr8, uint8_t f6low, uint8_t f7low) {
  memset(card_hdr, 0, sizeof(card_hdr));
  memcpy(card_hdr, "NES\x1a", 4);
  card_hdr[4] = prg16; card_hdr[5] = chr8;
  card_hdr[6] = (uint8_t)((mapper << 4) | f6low);
  card_hdr[7] = (uint8_t)((mapper & 0xF0) | f7low);
}
static void run(uint32_t extra) {
  memset(&nes_romprops, 0, sizeof(nes_romprops));     /* the veneer's part */
  file_handle.fsize = 16 + ((card_hdr[6] & 4) ? 512 : 0) + card_hdr[4] * 16384u + card_hdr[5] * 8192u + extra;
  nes_id(&nes_romprops, (uint8_t *)"game.nes");
}
static void expect_core(uint8_t mapper, uint8_t prg16, uint8_t chr8, const char *core) {
  hdr(mapper, prg16, chr8, 0, 0);
  run(0);
  CHECK(nes_romprops.has_nes, "mapper %u: has_nes", mapper);
  CHECK(nes_romprops.error == MENU_ERR_OK, "mapper %u prg %u chr %u: refused (%s)", mapper, prg16, chr8,
        nes_romprops.error_param ? (const char *)nes_romprops.error_param : "");
  CHECK(nes_romprops.mk2_core && !strcmp((const char *)nes_romprops.mk2_core, core),
        "mapper %u chr %u: core %s, want %s", mapper, chr8,
        nes_romprops.mk2_core ? (const char *)nes_romprops.mk2_core : "(null)", core);
  CHECK(nes_romprops.mapper_id == mapper, "mapper %u: mapper_id %u", mapper, nes_romprops.mapper_id);
}
static void expect_refused(const char *why) {
  run(0);
  CHECK(nes_romprops.has_nes && nes_romprops.error == MENU_ERR_NOIMPL, "want refusal '%s', got error %u", why, nes_romprops.error);
  CHECK(nes_romprops.error_param && !strcmp((const char *)nes_romprops.error_param, why),
        "popup '%s', want '%s'", nes_romprops.error_param ? (const char *)nes_romprops.error_param : "(null)", why);
  CHECK(nes_romprops.error_param && strlen((const char *)nes_romprops.error_param) < 20, "popup too long");
}

int main(void) {
  /* every family, CHR-RAM and CHR-ROM side */
  expect_core(0, 2, 1, "d");     expect_core(0, 1, 0, "d");   expect_core(2, 8, 0, "d");
  expect_core(7, 16, 0, "d");    expect_core(180, 8, 0, "d"); expect_core(93, 8, 0, "d");
  expect_core(1, 16, 0, "m1");   expect_core(1, 32, 0, "m1"); expect_core(1, 8, 16, "m1k");
  expect_core(34, 8, 0, "c6");
  expect_core(3, 2, 4, "ck");    expect_core(66, 8, 4, "ck"); expect_core(11, 8, 8, "ck");
  expect_core(185, 2, 1, "ck");  expect_core(140, 8, 32, "ck");
  expect_core(4, 32, 0, "m3r");  expect_core(4, 16, 32, "m3k"); expect_core(118, 32, 16, "m3k");
  expect_core(206, 8, 8, "m3v"); expect_core(33, 16, 16, "m3v"); expect_core(48, 32, 32, "m3v");
  expect_core(21, 16, 32, "k1a"); expect_core(25, 16, 16, "k1a"); expect_core(75, 8, 16, "k1a");
  expect_core(18, 16, 16, "k1b"); expect_core(69, 32, 32, "k1b"); expect_core(67, 16, 16, "k1b");
  expect_core(210, 16, 16, "k1c"); expect_core(80, 16, 16, "k1c"); expect_core(32, 16, 16, "k1c");
  expect_core(184, 2, 4, "k1c"); expect_core(89, 8, 16, "k1c");
  expect_core(19, 32, 32, "k1e");
  expect_core(9, 8, 16, "k2b");  expect_core(10, 16, 16, "k2b");

  /* families without a core on this board, mappers without a family */
  hdr(16, 16, 16, 0, 0);  expect_refused("mapper 16 no core");
  hdr(159, 16, 16, 0, 0); expect_refused("mapper 159 no core");
  hdr(24, 16, 16, 0, 0);  expect_refused("mapper 24 no core");
  hdr(5, 16, 16, 0, 0);   expect_refused("mapper 5");
  hdr(85, 16, 16, 0, 0);  expect_refused("mapper 85");
  hdr(255, 16, 16, 0, 0); expect_refused("mapper 255");
  /* the wrong CHR kind for the mapper */
  hdr(2, 8, 1, 0, 0);     expect_refused("CHR-ROM");
  hdr(3, 2, 0, 0, 0);     expect_refused("CHR-RAM");
  /* sizes */
  hdr(0, 3, 1, 0, 0);     expect_refused("PRG size");
  hdr(0, 0, 1, 0, 0);     expect_refused("PRG size");
  hdr(0, 4, 1, 0, 0);     expect_refused("PRG size");
  hdr(3, 2, 3, 0, 0);     expect_refused("CHR size");
  hdr(4, 32, 64, 0, 0);   expect_refused("CHR size");
  hdr(0, 2, 1, 0, 0); memset(&nes_romprops, 0, sizeof(nes_romprops));
  file_handle.fsize = 16 + 32768 + 8192 - 1;
  nes_id(&nes_romprops, (uint8_t *)"game.nes");
  CHECK(nes_romprops.error == MENU_ERR_NOIMPL && !strcmp((const char *)nes_romprops.error_param, "file size"), "short file");
  /* header */
  hdr(0, 2, 1, 8, 0);     expect_refused("four-screen");
  hdr(0, 2, 1, 0, 0); card_hdr[3] = 0; expect_refused("iNES header");
  hdr(0, 2, 1, 0, 8); card_hdr[9] = 0x01; expect_refused("NES 2.0");
  hdr(0, 2, 1, 0, 8); card_hdr[8] = 0x01; expect_refused("NES 2.0");
  /* a clean NES 2.0 header is taken (submapper ignored) */
  hdr(4, 16, 16, 0, 8); card_hdr[8] = 0x10; run(0);
  CHECK(nes_romprops.error == MENU_ERR_OK && nes_romprops.is_nes20, "NES 2.0 with a submapper");
  /* "DiskDude!" junk in bytes 7..15: only the low nibble of the mapper counts */
  hdr(1, 8, 0, 0, 0); memcpy(card_hdr + 7, "DiskDude!", 9); run(0);
  CHECK(nes_romprops.error == MENU_ERR_OK && nes_romprops.mapper_id == 1, "DiskDude: mapper %u", nes_romprops.mapper_id);
  /* ... while one stray byte in 15 keeps the high nibble */
  hdr(66, 8, 4, 0, 0); card_hdr[15] = '*'; run(0);
  CHECK(nes_romprops.error == MENU_ERR_OK && nes_romprops.mapper_id == 66, "stray byte: mapper %u", nes_romprops.mapper_id);

  /* staging: trainer, mirroring, PAL notice, the config block */
  hdr(4, 16, 32, 0x04 | 0x01 | 0x02, 0); card_hdr[9] = 1;   /* trainer, vertical, battery, PAL */
  run(0);
  CHECK(nes_romprops.error == MENU_ERR_OK, "staging case accepted");
  CHECK(nes_romprops.region == NES_REGION_PAL && nes_romprops.has_battery, "PAL / battery");
  memset(psram, 0x55, sizeof(psram));
  CFG.language = 1;
  {
    uint32_t n = nes_load_prg((uint8_t *)"game.nes");
    const uint8_t want[9] = { 'N', 'E', 'S', 0xA3, 4, 16, 32, 2, 1 };
    uint32_t i;
    int zero = 1;
    CHECK(n == 16 * 16384u + 32 * 8192u, "staged %u bytes", (unsigned)n);
    CHECK(lseek_to == 16 + 512, "body at %d (trainer)", lseek_to);
    CHECK(stream_addr == NESMK2_ROM_BASE && stream_size == n, "stream %x+%x", (unsigned)stream_addr, (unsigned)stream_size);
    CHECK(!memcmp(psram + NESMK2_CFG_ADDR, want, sizeof(want)), "config block");
    CHECK(!strcmp((const char *)psram + NESMK2_MSG_ADDR, "Jogo PAL: roda a 60 Hz"), "PAL notice in the menu's language");
    for(i = 0; i < NESAVE_WINDOW_SIZE; i++) if(psram[NESAVE_WINDOW_ADDR + i]) zero = 0;
    CHECK(zero, "PRG-RAM window cleared");
    CHECK(NESAVE_WINDOW_ADDR == NESMK2_ROM_BASE + NESMK2_IMG_MAX, "window right above the largest image");
  }
  /* horizontal mirroring, NTSC: no notice; the language falls back to English past the table */
  hdr(0, 2, 1, 0, 0); run(0);
  memset(psram, 0x55, sizeof(psram));
  nes_load_prg((uint8_t *)"game.nes");
  CHECK(psram[NESMK2_CFG_ADDR + 7] == 3 && psram[NESMK2_CFG_ADDR + 8] == 0, "NTSC, horizontal");
  CHECK(psram[NESMK2_MSG_ADDR] == 0x55, "no notice for an NTSC game");
  hdr(0, 2, 1, 0, 0); card_hdr[9] = 1; run(0); CFG.language = 9;
  nes_load_prg((uint8_t *)"game.nes");
  CHECK(!strcmp((const char *)psram + NESMK2_MSG_ADDR, "PAL game: runs at 60 Hz speed"), "English fallback");
  /* the largest image that fits */
  hdr(4, 32, 32, 0, 0); run(0);
  CHECK(nes_romprops.error == MENU_ERR_OK, "512 KB PRG + 256 KB CHR");

  printf("nesmk2: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
