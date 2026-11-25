/* sd2snes - autosave bookkeeping for a save area scanned in chunks
 *
 * The BS Memory Pack (1MB: slotted, or the BS-X base unit's in the Town) and the Sufami
 * Turbo Slot B battery are too big to CRC in one game-loop pass, so the loop CRCs
 * SRAM_REGION_SIZE per pass and decides at the end of each full scan.  A changed image is
 * written once it stays the same for SAVETRACK_STABLE scans, or anyway after
 * SAVETRACK_FORCE scans that keep changing (or keep failing to write).
 *
 * crc_old is the CRC of the PREVIOUS scan, not of the last write: the end of every scan
 * moves it on, written or not.  What is not on the card yet is `diff`, cleared only by a
 * successful write.  The reset flush therefore writes when the image differs from the
 * last scan OR diff is set -- comparing against crc_old alone lost a change that a scan
 * had already seen but the stable count had not written yet (a reset within ~6 scans of
 * the change).
 *
 * Dependency-free, so tests/host/run_savetrack.sh compiles it as is.
 */

#ifndef SAVETRACK_H
#define SAVETRACK_H

#include <stdint.h>

#define SAVETRACK_STABLE  5   /* unchanged scans before a changed image is written */
#define SAVETRACK_FORCE  50   /* scans without a write before writing anyway */
#define SAVETRACK_RETRY  25   /* after a failed write: retry in FORCE-RETRY scans, not at every
                                 scan (each attempt holds the Town's SoundLink) */

typedef struct {
  uint32_t crc_old;    /* CRC of the last full scan (at load: of the image as loaded) */
  uint32_t crc;        /* running CRC of the scan in progress */
  uint32_t offset;     /* bytes covered by the scan in progress */
  uint8_t  diff;       /* changed since the last successful write */
  uint8_t  same;       /* full scans the changed image stayed unchanged */
  uint8_t  didnotsave; /* full scans without a write while changed or failing */
  uint8_t  failed;     /* the last write failed */
  uint8_t  stale;      /* crc_old does not describe the card: a flush wrote without a CRC */
} savetrack_t;

/* at load, over the image just staged: it is what the card holds */
static inline void savetrack_seed(savetrack_t *t, uint32_t crc) {
  t->crc_old = crc;
  t->crc = t->offset = 0;
  t->diff = t->same = t->didnotsave = t->failed = t->stale = 0;
}

/* drop the scan in progress (an unreliable read proves nothing) */
static inline void savetrack_restart(savetrack_t *t) {
  t->offset = 0;
  t->crc = 0;
}

/* autosave off, or the Town receiving a program into the pack (bsx_dl_receiving): no scan,
   but keep crc_old and diff -- the reset flush compares against them.  The stable count
   starts over, so nothing is written until the image settled after it. */
static inline void savetrack_idle(savetrack_t *t) {
  savetrack_restart(t);
  t->same = 0;
  t->didnotsave = 0;
}

/* a full scan just ended with t->crc.  Starts the next one; returns 1 = write now (then
   report the outcome with savetrack_written). */
static inline uint8_t savetrack_scan_done(savetrack_t *t) {
  uint32_t crc = t->crc;
  if(t->failed) t->didnotsave++;
  if(crc != t->crc_old) {
    t->diff = 1;
    t->same = 0;
    t->didnotsave++;
  } else if(t->diff) {
    t->same++;
  }
  t->crc_old = crc;
  savetrack_restart(t);
  return (t->diff && !t->failed && t->same >= SAVETRACK_STABLE) || t->didnotsave > SAVETRACK_FORCE;
}

/* outcome of the write savetrack_scan_done asked for */
static inline void savetrack_written(savetrack_t *t, uint8_t ok) {
  t->failed = !ok;
  if(ok) {
    t->diff = 0;
    t->same = 0;
    t->didnotsave = 0;
  } else {
    t->didnotsave = SAVETRACK_RETRY;
  }
}

/* reset flush, with the SNES held in reset and `crc` read over the whole image: does the
   card miss anything? */
static inline uint8_t savetrack_reset_dirty(const savetrack_t *t, uint32_t crc) {
  return crc != t->crc_old || t->diff || t->stale;
}

/* reset flush, before the CRC: a change a scan already saw (diff) is known to be missing from
   the card, so the flush can write without reading the whole image first -- for the 1 MB pack
   that read is ~1.5-2 s of the way back to the menu, and the write (save_mpk) compares with the
   card anyway, writing only the blocks that differ.  After a flush written this way crc_old
   does not follow the image (stale): a later flush writes again rather than trust it. */
static inline uint8_t savetrack_reset_known_dirty(const savetrack_t *t) {
  return t->diff || t->stale;
}

/* outcome of a flush written without a CRC (savetrack_reset_known_dirty) */
static inline void savetrack_reset_written_nocrc(savetrack_t *t, uint8_t ok) {
  savetrack_written(t, ok);
  if(ok) t->stale = 1;
  savetrack_restart(t);
}

/* outcome of the reset flush.  A failed write leaves crc_old (and diff) alone, so the
   image stays dirty and the next flush -- or the autosave, if the game goes on -- tries
   again.  The scan in progress straddles the reset, so it starts over. */
static inline void savetrack_reset_written(savetrack_t *t, uint32_t crc, uint8_t ok) {
  savetrack_written(t, ok);
  if(ok) {
    t->crc_old = crc;
    t->stale = 0;
  }
  savetrack_restart(t);
}

#endif
