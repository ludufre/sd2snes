/* Host harness for the IPS/BPS patch engine (src/patch.c, compiled UNMODIFIED
 * against the shim headers).
 *
 * Stages the patch path exactly like the firmware does (slot 1 of the SRAM
 * IPS list), loads a source ROM at SRAM_ROM_ADDR, runs the real entry point
 * and reports via exit code:
 *
 *   0   patcher succeeded (and the output matched <expected>, when given)
 *   1   patcher failed cleanly (returned 0)
 *   2   patcher "succeeded" but the output does not match <expected>
 *   3   kept using the FPGA window after the injected stall latched
 *   124 HANG: the watchdog fired (the forbidden MCU failure mode)
 *   125 OVERFLOW: bytes outside the legal window were written
 *
 * usage: harness apply <patch> <source_rom> [expected_target]
 *        harness probe <patch> <source_rom>
 *        harness staged <patch> <image_file> [expected_target]
 *
 * "staged" is bps_apply_staged: the image file (a copier header allowed) is staged
 * the way the loader stages a BIOS, away from SRAM_ROM_ADDR, and the patch is applied
 * only when it was made from that image -- or from the image a conversion patch in
 * conv/<CRC-32>.bps next to the patch makes of it.  A refusal (exit 1) must leave the
 * image as the file has it, whatever happened on the way: anything else is exit 2.
 *
 * env: HOST_STAGED_TAG=<xx>  the menu's language for the conversion's metadata ("en")
 *
 * env: HOST_FPGA_FAULT_AFTER=<n>  make the nth bounded MCU_RDY wait time out
 *      and stay timed out (a wedged core).  Every run prints "waits=<n> ...",
 *      so the next one can be aimed at a wait that exists.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>

#include "ff.h"
#include "fileops.h"
#include "memory.h"
#include "fpga_spi.h"
#include "host.h"
#include "patch.h"

#define CANARY 0xA5
#define WATCHDOG_SECS 10

/* "staged": where the image and its second copy go (the BS-X BIOS and the scratch the
   firmware gives bps_apply_staged; any two windows apart from each other would do) */
#define STAGED_IMAGE   0x800000u
#define STAGED_SCRATCH 0x600000u

static void on_alarm(int sig) {
  (void)sig;
  /* async-signal-safe exit: the patcher is wedged in an infinite loop */
  _exit(124);
}

static uint32_t load_file(const char *path, uint32_t addr) {
  FILE *fp = fopen(path, "rb");
  if (!fp) { fprintf(stderr, "cannot open %s\n", path); exit(99); }
  fseek(fp, 0, SEEK_END);
  long sz = ftell(fp);
  fseek(fp, 0, SEEK_SET);
  if (fread(host_sdram + addr, 1, (size_t)sz, fp) != (size_t)sz) exit(99);
  fclose(fp);
  return (uint32_t)sz;
}

/* The patcher may legally touch [SRAM_ROM_ADDR, SRAM_PATCH_TOP) (ROM image, BPS
 * source backup, probe scratch) and the two IPS list pages we staged. Anything
 * else it writes is region corruption (cheat records, the patch list's own text
 * half, the menu image, SaveRAM, cfg staging).  The ceiling is SRAM_PATCH_TOP
 * and not SRAM_SAVE_ADDR on purpose: everything from the cheat records upwards
 * is staging the patcher has no business in, and the patch list itself now sits
 * in there -- a bound that lets a patch overwrite its own path slot is not a
 * bound. */
static int region_is_legal(uint32_t a) {
  if (a < SRAM_PATCH_TOP) return 1;
  if (a >= SRAM_IPS_LIST_ADDR && a < SRAM_IPS_LIST_ADDR + IPS_LIST_SIZE) return 1;
  if (a >= SRAM_IPS_TEXT_ADDR && a < SRAM_IPS_TEXT_ADDR + IPS_TEXT_SIZE) return 1;
  return 0;
}

/* Every exit path reports the wait/stall counters: the total says where a
   fault can be injected, and any window traffic after the latch -- reads
   included -- is exit 3, not a clean failure. */
static int finish(int code) {
  unsigned w = host_fpga_writes_after_fault(), r = host_fpga_reads_after_fault();
  printf("waits=%u writes_after_fault=%u reads_after_fault=%u\n",
         host_fpga_wait_count(), w, r);
  if (w || r) {
    fprintf(stderr, "STALLED-IO: %u byte(s) written and %u read through the "
                    "window after the MCU_RDY stall latched\n", w, r);
    return 3;
  }
  return code;
}

static int finish(int code);

static int run_staged(const char *patch, const char *image, const char *expected) {
  uint32_t fsize = load_sram_offload((uint8_t *)image, STAGED_IMAGE, LOADRAM_AUTOSKIP_HEADER);
  if (!fsize) { fprintf(stderr, "cannot open %s\n", image); return 99; }
  uint32_t size = fsize - ((fsize & 0xffff) == 0x200 ? 0x200 : 0);
  uint8_t *orig = malloc(size);
  if (!orig) return 99;
  memcpy(orig, host_sdram + STAGED_IMAGE, size);

  for (uint32_t a = SRAM_PATCH_TOP; a < 0x1000000u; a++) host_sdram[a] = CANARY;

  signal(SIGALRM, on_alarm);
  alarm(WATCHDOG_SECS);
  /* the conversions sit in conv/ next to the patch, as on the card; the menu's language
     is "en" unless HOST_STAGED_TAG says otherwise */
  char conv[1024];
  const char *slash = strrchr(patch, '/');
  const char *tag = getenv("HOST_STAGED_TAG");
  snprintf(conv, sizeof(conv), "%.*sconv/XXXXXXXX.bps",
           slash ? (int)(slash - patch + 1) : 0, patch);
  uint8_t ret = bps_apply_staged((const uint8_t *)patch, (uint8_t *)image,
                                 STAGED_IMAGE, STAGED_SCRATCH, size,
                                 (uint8_t *)conv, (const uint8_t *)(tag ? tag : "en"));
  alarm(0);

  {  /* what the image is now, for the runs over the real BS-X BIOSes */
    uint32_t c = 0xFFFFFFFFu;
    for (uint32_t a = 0; a < size; a++) {
      c ^= host_sdram[STAGED_IMAGE + a];
      for (int b = 0; b < 8; b++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
    }
    printf("image crc32=%08X\n", c ^ 0xFFFFFFFFu);
  }

  /* only the image and the scratch may have been written */
  for (uint32_t a = 0; a < 0x1000000u; a++) {
    if (a >= STAGED_IMAGE && a < STAGED_IMAGE + size) continue;
    if (a >= STAGED_SCRATCH && a < STAGED_SCRATCH + size) continue;
    if (host_sdram[a] != (a < SRAM_PATCH_TOP ? 0 : CANARY)) {
      fprintf(stderr, "OVERFLOW: wrote outside the image and its scratch at 0x%06x\n", a);
      return 125;
    }
  }

  if (!ret) {
    if (memcmp(host_sdram + STAGED_IMAGE, orig, size) != 0) {
      fprintf(stderr, "REFUSED but the image is not the file's any more\n");
      return finish(2);
    }
    return finish(1);
  }
  if (expected) {
    FILE *fp = fopen(expected, "rb");
    if (!fp) { fprintf(stderr, "cannot open %s\n", expected); return 99; }
    uint8_t *want = malloc(size);
    if (!want || fread(want, 1, size, fp) != size) return 99;
    fclose(fp);
    if (memcmp(host_sdram + STAGED_IMAGE, want, size) != 0) {
      fprintf(stderr, "MISMATCH: the patched image is not the expected target\n");
      return finish(2);
    }
    free(want);
  }
  printf("ok: staged\n");
  return finish(0);
}

int main(int argc, char **argv) {
  if (argc < 4) {
    fprintf(stderr, "usage: %s apply|probe|copier|staged <patch> <source_rom> "
                    "[expected_target] [auto|on|off]\n", argv[0]);
    return 99;
  }
  const char *mode = argv[1], *patch = argv[2], *src = argv[3];
  const char *expected = (argc > 4) ? argv[4] : NULL;
  /* Optional 5th arg: header mode staged in the patch's flags byte, exactly as
     ips_find_patches + the patch dialog would.  Absent = auto = the historic
     behaviour, so every pre-existing case keeps its expectations. */
  const char *hmode = (argc > 5) ? argv[5] : "auto";

  host_sdram_init();

  {
    const char *f = getenv("HOST_FPGA_FAULT_AFTER");
    if (f) host_fpga_fault_after = (unsigned)strtoul(f, NULL, 10);
  }

  if (strcmp(mode, "staged") == 0) return run_staged(patch, src, expected);

  uint32_t romsize = load_file(src, SRAM_ROM_ADDR);

  /* stage the patch path in slot 1, like ips_find_patches would */
  size_t plen = strlen(patch) + 1;
  if (plen > IPS_PATH_LEN) { fprintf(stderr, "patch path too long\n"); return 99; }
  memcpy(host_sdram + SRAM_IPS_TEXT_ADDR + IPS_PATH_BASE, patch, plen);
  host_sdram[SRAM_IPS_LIST_ADDR + IPS_FLAGS_BASE] =
      (uint8_t)((!strcmp(hmode, "on")  ? PATCH_HDR_HEADERED :
                 !strcmp(hmode, "off") ? PATCH_HDR_HEADERLESS :
                                         PATCH_HDR_AUTO) << PATCH_FLAG_HDR_SHIFT);

  /* canary-fill every region the patcher must not touch */
  for (uint32_t a = SRAM_PATCH_TOP; a < 0x1000000u; a++)
    if (!region_is_legal(a)) host_sdram[a] = CANARY;

  signal(SIGALRM, on_alarm);
  alarm(WATCHDOG_SECS);

  uint32_t ret;
  if (strcmp(mode, "probe") == 0) {
    uint32_t scratch = 0;
    ret = bps_probe_header(SRAM_IPS_LIST_ADDR, 1, SRAM_ROM_ADDR, romsize,
                           PATCH_PROBE_HEADER_LIMIT, &scratch);
  } else if (strcmp(mode, "copier") == 0) {
    /* Copier mode: decode emits descriptors for SourceCopy/TargetCopy and only
       the source backup + TargetRead literals are written inline; replaying the
       descriptors over the fake SDRAM (like the live menu running the FPGA
       copier) must finalize a byte-identical image -> the [expected] check below
       proves the copier decomposition equals the byte-by-byte apply. */
    ret = patch_apply_copier(SRAM_IPS_LIST_ADDR, 1, SRAM_ROM_ADDR, romsize, 0, 0);
    if (ret) host_copier_replay();
  } else {
    ret = patch_apply(SRAM_IPS_LIST_ADDR, 1, SRAM_ROM_ADDR, romsize, 0, 0);
  }
  alarm(0);

  for (uint32_t a = SRAM_PATCH_TOP; a < 0x1000000u; a++) {
    if (!region_is_legal(a) && host_sdram[a] != CANARY) {
      fprintf(stderr, "OVERFLOW: wrote outside the ROM window at 0x%06x\n", a);
      return 125;
    }
  }

  if (ret == 0) return finish(1);  /* clean failure */

  if (expected) {
    FILE *fp = fopen(expected, "rb");
    if (!fp) { fprintf(stderr, "cannot open %s\n", expected); return 99; }
    fseek(fp, 0, SEEK_END);
    long esz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    uint8_t *want = malloc((size_t)esz);
    if (fread(want, 1, (size_t)esz, fp) != (size_t)esz) return 99;
    fclose(fp);
    if (memcmp(host_sdram + SRAM_ROM_ADDR, want, (size_t)esz) != 0) {
      for (long i = 0; i < esz; i++)
        if (host_sdram[SRAM_ROM_ADDR + i] != want[i]) {
          fprintf(stderr, "MISMATCH at +0x%lx: got %02x want %02x\n",
                  i, host_sdram[SRAM_ROM_ADDR + i], want[i]);
          break;
        }
      return finish(2);
    }
    free(want);
  }
  printf("ok: ret=0x%x\n", ret);
  return finish(0);
}
