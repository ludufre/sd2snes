/* The SD access time measurement (src/lpc175x/sdtacc.c, REAL) called the way the System
   Information screen calls it, once a pass, over a fake card and USB server (run_sysinfo.sh):
   - a host that has its next command queued at every pass (a Link plugged in: the screen serves
     one a pass) still lets the measurement finish, SDT_CHUNK reads a pass;
   - a host command, card or memory, pauses it, never starts it over;
   - the card taken out, or the screen left, starts it over.
   Exit 0 = every case passed. */
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "diskio.h"
#include "sdnative.h"
#include "snes.h"
#include "timer.h"

volatile enum diskstates disk_state = DISK_OK;
int sd_offload, sd_offload_tgt;
diskinfo0_t di = { 0, 0, 0, 2, 16384u * 64 };
host_rit_t host_rit;
static int queued, reads, cmd = SNES_CMD_SYSINFO;

void sdn_checkinit(BYTE drv) { (void)drv; }
int sdn_read(uint8_t drv, uint8_t *b, uint32_t s, unsigned int n) {
  (void)drv; (void)b; (void)s; (void)n;
  reads++;
  host_rit.RICOUNTER += 96 * 300;     /* every read: 300 us more on the counter */
  return 0;
}
uint8_t snes_get_mcu_cmd(void) { return cmd; }
int usbint_server_busy(void) { return queued; }
int usbint_server_card_busy(void) { return queued; }   /* the worst: every command a card one */

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

/* passes until the measurement gives its result (max 0 = not given), at most `limit` */
static int passes_to_result(int limit) {
  uint32_t mx = 0, avg = 0;
  for (int p = 1; p <= limit; p++) {
    sdn_gettacc(&mx, &avg);
    if (mx) return p;
  }
  return 0;
}

int main(void) {
  int p;
  /* no host: one pass */
  sdn_tacc_restart();
  queued = 0;
  p = passes_to_result(10);
  CHECK(p == 1, "no host: %d passes", p);

  /* a command queued at every pass: 16384 reads at 256 a pass = 64 passes */
  sdn_tacc_restart();
  queued = 1;
  p = passes_to_result(200);
  CHECK(p && p <= 65, "a command queued at every pass: %d passes (0 = never)", p);

  /* the card taken out half way: started over */
  sdn_tacc_restart();
  queued = 1;
  p = passes_to_result(30);
  CHECK(!p, "finished in 30 passes with a command queued");
  disk_state = DISK_REMOVED;
  p = passes_to_result(1);
  disk_state = DISK_OK;
  reads = 0;
  p = passes_to_result(200);
  CHECK(p >= 64, "after the card came back it went on from before: %d passes", p);
  CHECK(reads >= 2 * 16384 + 256, "after the card came back not a whole new run: %d reads", reads);

  /* the screen left half way: started over */
  sdn_tacc_restart();
  queued = 1;
  p = passes_to_result(30);
  cmd = 0;
  p = passes_to_result(1);
  cmd = SNES_CMD_SYSINFO;
  p = passes_to_result(200);
  CHECK(p >= 64, "after the screen was left it went on from before: %d passes", p);

  printf(fails ? "sdtacc: %d FAILED\n" : "sdtacc: ok\n", fails);
  return fails ? 1 : 0;
}
