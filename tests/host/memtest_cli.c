/* Host test of the memory test's cleanup (the card module memtest.bin: src/modules/memtest/mtmod.c, linked in as
 * the host builds of the firmware do, -DMODULE_HOST_LINKED).  The module runs on a fake firmware: RAM0 (the PSRAM)
 * and RAM1 (the SRAM) are arrays that behave as perfect memories unless a case breaks them, and the two SPI bursts
 * of the cell sweep (memtest_pass in the firmware) are re-done here over the array.
 *
 * What is checked is what the sweep leaves behind for the menu reload: bank $FF all zero but the result block,
 * the host's magics outside it zeroed, the firmware's half (sfx_forget) called once, after the clear and before
 * the result -- and, the other way round, that a run whose sweep did not happen touches none of it.
 *
 *   memtest_cli CASE CHIPS     CASE = clean | wirefail | nocore | badcell, CHIPS = 1 (Mk.II) or 2 (Mk.III)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "module.h"
#include "memtest.h"
#include "memmap.h"

extern const module_fns_t mtmod_fns;

#define RAM0_SIZE  0x1000000UL
#define RAM1_SIZE  0x80000UL
#define FILL       0xA5
#define BAD_ADDR   0x123456UL

static uint8_t ram0[RAM0_SIZE];
static uint8_t ram1[RAM1_SIZE];
static uint8_t unit;                  /* mt_select */
static int fail;
static int forgets;                   /* sfx_forget calls */
static int forget_saw_clean = -1;     /* bank $FF and the host's magics were zero when it was called */
static int stuck_d0;                  /* wirefail: data line D0 of RAM0 reads 0 */
static int bad_cell;                  /* badcell: one byte reads back wrong in the verify pass */

#define CHECK(c, ...) do { if(!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); fail = 1; } } while(0)

static uint8_t *cell(uint32_t addr)
{
  if(unit) return &ram1[addr & (RAM1_SIZE - 1)];
  return &ram0[addr & (RAM0_SIZE - 1)];
}
static uint8_t rd(uint32_t addr)
{
  uint8_t v = *cell(addr);
  if(!unit && stuck_d0 && !(addr & 1)) v &= ~1;
  return v;
}

static uint16_t f_sram_read(void *buf, uint32_t addr, uint16_t size)
{
  for(uint16_t i = 0; i < size; i++) ((uint8_t *)buf)[i] = rd(addr + i);
  return size;
}
static uint16_t f_sram_write(void *buf, uint32_t addr, uint16_t size)
{
  for(uint16_t i = 0; i < size; i++) *cell(addr + i) = ((uint8_t *)buf)[i];
  return size;
}
static void f_sram_memset(uint32_t addr, uint32_t len, uint8_t val)
{
  for(uint32_t i = 0; i < len; i++) *cell(addr + i) = val;
}
static uint8_t f_readbyte(uint32_t addr) { return rd(addr); }
static void f_writebyte(uint8_t v, uint32_t addr) { *cell(addr) = v; }
static uint16_t f_readshort(uint32_t addr) { return rd(addr) | rd(addr + 1) << 8; }
static void f_writeshort(uint16_t v, uint32_t addr) { *cell(addr) = v; *cell(addr + 1) = v >> 8; }

static int core_answer = 1;
static int f_mt_core(void) { return core_answer; }
static void f_mt_select(uint8_t u) { unit = u; }

/* memtest_pass (src/memtest.c) over the array: the pattern written, then read back and counted */
static void f_mt_pass(struct memtest_cell *cc, uint32_t len, uint8_t verify)
{
  for(uint32_t i = 0; i < len; i++) {
    if(!verify) { *cell(i) = MT_PATTERN(i); continue; }
    uint8_t d = rd(i);
    if(bad_cell && i == BAD_ADDR) d = ~d;
    if(d == MT_PATTERN(i)) continue;
    if(!cc->bad) { cc->addr = i; cc->got = d; }
    if(cc->bad < MEMTEST_CELL_BAD_MAX) cc->bad++;
  }
}
static void f_led(unsigned int on) { (void)on; }
static uint32_t f_ticks(void) { return 0; }

static int host_magics_zero(void)
{
  return !ram0[SRAM_CLOUDIDX_ADDR] && !ram0[SRAM_CLOUDIDX_ADDR + 1] && !ram0[SRAM_CLOUDIDX_ADDR + 2]
         && !ram0[SRAM_CLOUDIDX_ADDR + 3] && !ram0[SRAM_RALOOK_ADDR] && !ram0[SRAM_RALOOK_ADDR + 1]
         && !ram0[SRAM_RALIST_ADDR] && !ram0[SRAM_RALIST_ADDR + 1];
}
static uint32_t bank_nonzero(void)   /* bytes of bank $FF that are not 0, the result block included */
{
  uint32_t n = 0;
  for(uint32_t a = 0xFF0000; a < 0x1000000; a++) n += ram0[a] != 0;
  return n;
}
static void f_sfx_forget(void)
{
  forgets++;
  forget_saw_clean = unit == 0 && bank_nonzero() == 0 && host_magics_zero();
}

static const uint8_t bases[2] = { 0, 2 };
static module_api_t api = {
  .sram_read = f_sram_read, .sram_write = f_sram_write, .sram_memset = f_sram_memset,
  .sram_readbyte = f_readbyte, .sram_writebyte = f_writebyte,
  .sram_readshort = f_readshort, .sram_writeshort = f_writeshort,
  .mt_core = f_mt_core, .mt_select = f_mt_select, .mt_pass = f_mt_pass, .led = f_led, .ticks = f_ticks,
  .sfx_forget = f_sfx_forget,
  .cpu_hz = 96000000, .ram0_base = bases, .mt_iterations = 4,
};

int main(int argc, char **argv)
{
  if(argc != 3) { fprintf(stderr, "usage: memtest_cli clean|wirefail|nocore|badcell 1|2\n"); return 2; }
  const char *c = argv[1];
  api.ram0_chips = (uint8_t)atoi(argv[2]);
  api.ram0_second = api.ram0_chips > 1 ? 4 : 2;
  if(!strcmp(c, "wirefail")) stuck_d0 = 1;
  else if(!strcmp(c, "nocore")) core_answer = 0;
  else if(!strcmp(c, "badcell")) bad_cell = 1;
  else if(strcmp(c, "clean")) { fprintf(stderr, "unknown case %s\n", c); return 2; }

  /* a PSRAM in use: every byte the same, which is neither zero nor the pattern */
  memset(ram0, FILL, sizeof(ram0));
  memset(ram1, FILL, sizeof(ram1));

  static uint8_t state[64];
  int r = mtmod_fns.start(state, &api, NULL);
  int swept = !strcmp(c, "clean") || !strcmp(c, "badcell");
  const uint8_t *b = ram0 + SRAM_MEMTEST_ADDR;
  uint32_t a;

  CHECK(unit == 0, "the window is left on RAM%u", unit);
  CHECK(b[0] == MEMTEST_MAGIC0 && b[1] == MEMTEST_MAGIC1 && b[2] == MEMTEST_VERSION, "no result block");
  if(!strcmp(c, "nocore")) {
    CHECK(r == 0, "nocore: start answered %d", r);
    CHECK(b[3] == MEMTEST_STATE_NOCORE, "nocore: state %u", b[3]);
  } else {
    CHECK(r == 1, "start answered %d", r);
    CHECK(b[3] == MEMTEST_STATE_DONE, "state %u", b[3]);
    CHECK(b[5] == api.ram0_chips, "chips %u", b[5]);
  }

  if(swept) {
    uint32_t extra = 0;
    CHECK(forgets == 1, "sfx_forget called %d times", forgets);
    CHECK(forget_saw_clean == 1, "sfx_forget called before bank $FF and the host's magics were clean");
    for(a = 0xFF0000; a < 0x1000000; a++) {
      if(a >= SRAM_MEMTEST_ADDR && a < SRAM_MEMTEST_ADDR + sizeof(memtest_blk_t)) continue;
      if(ram0[a]) extra++;
    }
    CHECK(extra == 0, "%u bytes of bank $FF outside the result block are not zero", extra);
    CHECK(host_magics_zero(), "CLOUDIDX / RALOOK / RALIST magics not zeroed");
    /* below bank $FF the sweep's own pattern stays, the host's magics aside: the reload restages what it needs */
    CHECK(ram0[0xCF0000] == MT_PATTERN(0xCF0000UL), "the SFX window does not hold the pattern");
    CHECK(ram1[0x3FFFF] == MT_PATTERN(0x3FFFFUL), "RAM1 was not swept");
    CHECK(b[63] & MEMTEST_CELL_RAN, "cell_info without RAN");
    CHECK(!(b[63] & MEMTEST_CELL_SKIPPED), "cell sweep skipped");
    if(bad_cell) {
      uint32_t at = b[60] | b[61] << 8 | (uint32_t)b[62] << 16;
      CHECK(b[4] & MEMTEST_FLAG_FAIL, "badcell: no FAIL flag");
      CHECK(b[56] == 1 && !b[57] && !b[58], "badcell: %u bad cells", b[56]);
      CHECK(at == BAD_ADDR, "badcell: first bad cell at %06x", at);
    } else {
      CHECK(!b[4] && !b[6], "clean: flags %02x, %u findings", b[4], b[6]);
    }
  } else {
    /* no sweep: the walks write only a handful of cells in the ROM area, so nothing above it may change */
    uint32_t touched = 0;
    CHECK(forgets == 0, "sfx_forget called %d times without a sweep", forgets);
    for(a = 0x900000; a < RAM0_SIZE; a++) {
      if(a >= SRAM_MEMTEST_ADDR && a < SRAM_MEMTEST_ADDR + sizeof(memtest_blk_t)) continue;
      if(ram0[a] != FILL) touched++;
    }
    CHECK(touched == 0, "%u bytes from $900000 up changed without a sweep", touched);
    if(stuck_d0) {
      CHECK(b[4] & MEMTEST_FLAG_FAIL, "wirefail: no FAIL flag");
      CHECK(b[6] > 0, "wirefail: no findings");
      CHECK((b[63] & (MEMTEST_CELL_RAN | MEMTEST_CELL_SKIPPED)) == (MEMTEST_CELL_RAN | MEMTEST_CELL_SKIPPED),
            "wirefail: cell_info %02x", b[63]);
    }
  }
  if(!fail) printf("memtest %s %s: ok\n", c, argv[2]);
  return fail;
}
