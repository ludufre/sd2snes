/* Decision test for src/savetrack.h: the chunked autosave of the BS Memory Pack (slotted,
 * or the BS-X base unit's in the Town) and of the Sufami Turbo Slot B battery, and the flush
 * on reset.
 *
 * The driver below is the caller in snes.c / sufami.c: one chunk CRC'd per game-loop
 * pass, the decision at the end of each full scan, and the reset flush over the whole
 * image.  `busy` is the Town receiving a program (bsx_dl_receiving): the pass idles the
 * tracker instead of scanning.  The image is CHUNKS words, its "CRC" a fold over them; the card is a copy.
 * Every case ends with a reset and checks that the card holds the image, plus how many
 * writes it took.
 */

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "savetrack.h"

#define CHUNKS 16                 /* 1MB pack / SRAM_REGION_SIZE */

static uint32_t img[CHUNKS], card[CHUNKS];
static savetrack_t t;
static int write_ok, writes, fails, busy, crcs;

static uint32_t fold(uint32_t crc, uint32_t w) { return crc * 0x01000193u ^ (w + 1); }

static uint32_t crc_all(void) {
  uint32_t crc = 0;
  for(int i = 0; i < CHUNKS; i++) crc = fold(crc, img[i]);
  return crc;
}

/* save_mpk: compares with the card first; nothing differs = nothing written (noops) */
static int noops;
static uint8_t do_write(void) {
  if(write_ok && !memcmp(card, img, sizeof(card))) { noops++; return 1; }
  writes++;
  if(!write_ok) return 0;
  memcpy(card, img, sizeof(card));
  return 1;
}

/* a fresh game load: card and image agree, baseline seeded from the image */
static void load(void) {
  for(int i = 0; i < CHUNKS; i++) img[i] = card[i] = 0x1000 + i;
  savetrack_seed(&t, crc_all());
  write_ok = 1;
  writes = 0;
  noops = 0;
  crcs = 0;
  busy = 0;
}

/* one game-loop pass, autosave on (snes_main_loop / sufami_slotb_autosave) */
static void pass(void) {
  if(busy) { savetrack_idle(&t); return; }
  t.crc = fold(t.crc, img[t.offset]);
  t.offset++;
  if(t.offset >= CHUNKS && savetrack_scan_done(&t)) savetrack_written(&t, do_write());
}

static void scans(int n) { for(int i = 0; i < n * CHUNKS; i++) pass(); }

/* autosave off: the loop only idles the tracker */
static void idle_passes(int n) { for(int i = 0; i < n; i++) savetrack_idle(&t); }

/* prepare_reset (the pack): a change the scans already saw is written without the CRC of
   the whole image; otherwise the CRC decides.  `crcs` counts the full reads. */
static void reset(void) {
  if(savetrack_reset_known_dirty(&t)) {
    savetrack_reset_written_nocrc(&t, do_write());
    return;
  }
  uint32_t crc = crc_all();
  crcs++;
  if(savetrack_reset_dirty(&t, crc)) savetrack_reset_written(&t, crc, do_write());
}

/* sufami_slotb_flush_inreset: always the CRC */
static void reset_crc(void) {
  uint32_t crc = crc_all();
  crcs++;
  if(savetrack_reset_dirty(&t, crc)) savetrack_reset_written(&t, crc, do_write());
}

static void check_n(const char *what, int want_writes, int want_noops) {
  int synced = !memcmp(card, img, sizeof(card));
  if(!synced || writes != want_writes || noops != want_noops) {
    printf("  FAIL %s: card %s, %d write(s), want %d; %d compare-only, want %d\n", what,
           synced ? "in sync" : "STALE", writes, want_writes, noops, want_noops);
    fails++;
  }
}
static void check(const char *what, int want_writes) { check_n(what, want_writes, 0); }

int main(void) {
  char name[96];

  /* untouched pack: no write at all, with or without scans */
  load(); reset(); check("unchanged, reset at once", 0);
  load(); scans(3); pass(); reset(); check("unchanged, reset mid-scan", 0);
  load(); scans(60); reset(); check("unchanged, after 60 scans", 0);

  /* changed, then reset after k full scans and p passes into the next one: the card must
     have the change whatever the timing.  k = 1..5 is the window the old flush lost (the
     scan had seen the change, the stable count had not written it yet). */
  for(int k = 0; k <= 8; k++) {
    for(int p = 0; p < CHUNKS; p += 5) {
      load();
      scans(2);
      img[7] = 0xE5;               /* an erased byte, a saved game ... */
      scans(k);
      for(int i = 0; i < p; i++) pass();
      reset();
      snprintf(name, sizeof(name), "change, reset after %d scans + %d passes", k, p);
      /* from k = 6 on the autosave already wrote it (5 stable scans after the one that
         saw it): one write, and the reset must not write it again */
      check(name, 1);
    }
  }

  /* change inside a chunk the running scan already covered: only the reset can tell */
  load(); for(int i = 0; i < 10; i++) pass(); img[2] ^= 1; for(int i = 0; i < 3; i++) pass();
  reset(); check("change behind the running scan", 1);

  /* autosave wrote, then a second change just before the reset */
  load(); img[1] = 7; scans(8); img[9] = 8; scans(2); reset();
  check("written, changed again, reset inside the window", 2);

  /* the reset write fails: still dirty, the next reset writes */
  load(); img[3] = 9; scans(1); write_ok = 0; reset(); write_ok = 1;
  if(!memcmp(card, img, sizeof(card))) { printf("  FAIL failed write left the card in sync?\n"); fails++; }
  reset(); check("reset write failed, next reset retries", 2);
  /* the second flush wrote without a CRC: the third one compares with the card again (the
     write's own compare), and writes nothing */
  reset(); check_n("... and a third reset does not rewrite", 2, 1);

  /* the reset write fails and the game goes on: the autosave picks it up */
  load(); img[3] = 9; write_ok = 0; reset(); write_ok = 1; scans(SAVETRACK_FORCE - SAVETRACK_RETRY + 2); reset();
  check("reset write failed, autosave retries", 2);

  /* the autosave write fails: the reset writes */
  load(); img[4] = 1; write_ok = 0; scans(7); write_ok = 1;
  int before = writes;
  reset(); check("autosave write failed, reset writes", before + 1);

  /* autosave off: no scan, the reset still compares against the load baseline */
  load(); img[5] = 2; idle_passes(100); reset(); check("autosave off, changed", 1);
  load(); idle_passes(100); reset(); check("autosave off, unchanged", 0);

  /* autosave turned off after a scan saw the change but before it was written */
  load(); img[6] = 3; scans(2); idle_passes(10); reset(); check("autosave turned off mid-window", 1);

  /* an image that never settles is written anyway every SAVETRACK_FORCE scans */
  load();
  for(int s = 0; s < 120; s++) { img[0] = 0x5000 + s; scans(1); }
  if(writes < 2) { printf("  FAIL never-settling image: %d periodic write(s)\n", writes); fails++; }
  before = writes; reset(); check("never-settling image, reset", before + 1);

  /* ---- the BS-X Town (base unit pack) ---- */

  /* a download: the Town writes the program over many passes while tuned to the armed
     channel (busy), the pack then stays the same for a while before it leaves the channel
     (the result screen); nothing is written before it leaves, then once */
  load();
  busy = 1;
  for(int i = 0; i < 40 * CHUNKS; i++) {
    if(i < 10 * CHUNKS && i % 37 == 0) img[(i / 37) % CHUNKS] = 0x7000 + i;  /* program bytes landing */
    pass();
  }
  if(writes) { printf("  FAIL download: %d write(s) while receiving\n", writes); fails++; }
  busy = 0;
  scans(SAVETRACK_STABLE);
  if(writes) { printf("  FAIL download: written before %d stable scans\n", SAVETRACK_STABLE); fails++; }
  scans(2);
  check("download, stable after it", 1);
  scans(20); reset(); check("download, no rewrite afterwards nor on reset", 1);

  /* a change seen and nearly stable when a download starts: the stable count starts over */
  load(); img[2] = 0x11; scans(4); busy = 1; for(int i = 0; i < 30 * CHUNKS; i++) pass();
  if(writes) { printf("  FAIL pending change: written during the download\n"); fails++; }
  busy = 0; img[12] = 0x22; scans(7); check("pending change + download, one write", 1);

  /* the Town tunes in and out of the armed channel (the Directory, a retry) */
  load(); img[8] = 0x33;
  for(int r = 0; r < 6; r++) { busy = r & 1; scans(3); }
  busy = 0; scans(7); check("in and out of the armed channel", 1);

  /* deleting a file: a few bytes of the directory change, written once */
  load(); img[0] ^= 0x05; scans(SAVETRACK_STABLE + 2); check("delete a file", 1);
  scans(10); check("delete a file, no rewrite", 1);

  /* the write fails: the autosave tries again, spaced (each attempt pauses the Town's
     SoundLink), and the card ends up with the pack */
  load(); img[10] = 0x44; write_ok = 0; scans(SAVETRACK_STABLE + 2);
  if(writes != 1) { printf("  FAIL failing write: %d attempt(s) in the first scans, want 1\n", writes); fails++; }
  scans(SAVETRACK_FORCE - SAVETRACK_RETRY - 5);
  if(writes != 1) { printf("  FAIL failing write retried too soon (%d attempts)\n", writes); fails++; }
  write_ok = 1;
  before = writes;
  scans(10);
  check("write failed, autosave retries", writes);
  if(writes != before + 1) { printf("  FAIL retry: %d write(s) after the failure, want 1\n", writes - before); fails++; }

  /* the download ends and the console resets before the pack is stable: the flush has it */
  load(); busy = 1; img[5] = 0x55; img[6] = 0x66; for(int i = 0; i < 20 * CHUNKS; i++) pass();
  busy = 0; scans(1); pass(); reset(); check("download, reset right after", 1);

  /* a reset while receiving: the flush writes what the Town left (as before this autosave) */
  load(); busy = 1; img[9] = 0x77; for(int i = 0; i < 3 * CHUNKS; i++) pass(); reset();
  check("reset while receiving", 1);

  /* the reset flush only reads the whole image (~1.5-2 s for the 1 MB pack) when it must */
  load(); scans(3); reset(); check("unchanged: one full read at the reset", 0);
  if(crcs != 1) { printf("  FAIL unchanged pack: %d full reads at the reset, want 1\n", crcs); fails++; }
  load(); scans(2); img[5] = 1; scans(1); reset(); check("change a scan saw: written at the reset", 1);
  if(crcs != 0) { printf("  FAIL change a scan saw: %d full reads at the reset, want 0\n", crcs); fails++; }
  load(); scans(2); for(int i = 0; i < 9; i++) pass(); img[3] = 4; reset();
  check("change no scan saw yet: the CRC finds it", 1);
  if(crcs != 1) { printf("  FAIL change no scan saw: %d full reads, want 1\n", crcs); fails++; }

  /* after a flush written without the CRC, a later change still reaches the card */
  load(); img[4] = 2; scans(1); reset(); img[11] = 3; reset();
  check("written without the CRC, changed again, reset", 2);

  /* the Sufami Slot B flush keeps the CRC-first order (sufami_slotb_flush_inreset) */
  load(); img[6] = 5; scans(1); reset_crc(); check("Slot B: change written at the reset", 1);
  load(); scans(1); reset_crc(); check("Slot B: unchanged, nothing written", 0);

  printf("savetrack: %s (%d failure%s)\n", fails ? "FAIL" : "ok", fails, fails == 1 ? "" : "s");
  return fails ? 1 : 0;
}
