/* The saves screen's actions (copy, delete, the slot a game starts with, a slot's card path
   for the cloud copy's delete), its Link Play save's row and its cloud column: menu-only, card overlay code (see
   ovl.h).  Moved out of memory.c to go to the card; the block the screen draws from
   (saves_stage) stays resident, the in-game SAVES tab uses it too. */
#include <string.h>
#include "config.h"
#include "ff.h"
#include "fileops.h"
#include "memory.h"
#include "cfg.h"
#include "gameopt.h"
#include "patch.h"
#include "netblk.h"
#include "cloudidx.h"
#include "savestate.h"

extern cfg_t CFG;

/* A slot of `kind`: 0..3, and the battery saves' Link Play save (SAVES_SLOT_LP). */
static uint8_t saves_slot_ok(uint8_t kind, uint8_t slot) {
  return slot < SAVES_SLOTS || (slot == SAVES_SLOT_LP && kind == SAVES_KIND_SRM);
}

/* The saves screen's actions on slot `slot` of `kind` (SAVES_OP_*): make it the slot the
   game starts with, copy it over slot `dst`, delete it, or hand its card path to the host's
   request queue (the cloud copy's delete, netblk.h).  The Link Play save copies, is copied
   onto and deletes like a slot; no game starts with it.  Returns SAVES_RES_*. */
static __attribute__((noinline)) uint8_t saves_do(const char *src, uint8_t op, uint8_t kind, uint8_t slot, uint8_t dst) {
  char path[256];
  uint8_t srm, ss;
  if(kind > SAVES_KIND_STATE || !saves_slot_ok(kind, slot)) return SAVES_RES_FAIL;
  if(op == SAVES_OP_USE) {
    if(slot == SAVES_SLOT_LP || !(kind == SAVES_KIND_SRM ? CFG.enable_sram_slots : CFG.enable_savestate_slots))
      return SAVES_RES_FAIL;
    gameopt_slots(src, &srm, &ss);
    if(kind == SAVES_KIND_SRM) srm = slot; else ss = slot;
    return gameopt_slots_set(src, srm, ss) ? SAVES_RES_OK : SAVES_RES_FAIL;
  }
  if(saves_path(path, sizeof(path), src, kind, slot) < 0) return SAVES_RES_FAIL;
  if(op == SAVES_OP_CLOUDPATH) {
    size_t n = strlen(path);
    if(n >= WQ_REQ_LEN) return SAVES_RES_FAIL;
    sram_writeblock(path, SRAM_WIFI_ADDR + WQ_REQ, n + 1);
    return SAVES_RES_OK;
  }
  if(op == SAVES_OP_DELETE)
    return f_unlink((TCHAR *)path) == FR_OK ? SAVES_RES_OK : SAVES_RES_FAIL;
  if(op != SAVES_OP_COPY || !saves_slot_ok(kind, dst) || dst == slot) return SAVES_RES_FAIL;
  file_open((uint8_t *)path, FA_READ);
  if(file_res) { file_res = 0; return SAVES_RES_FAIL; }
  /* the source is open: its name is dead, build the destination over it */
  if(saves_path(path, sizeof(path), src, kind, dst) < 0) {
    file_close();
    file_res = 0;
    return SAVES_RES_FAIL;
  }
  path_asset_mkdir(path);
  if(!patch_copy_to(path)) return SAVES_RES_FAIL;
  /* a new save on the card, like the game's own: the host backs it up now */
  netblk_saved(kind == SAVES_KIND_SRM ? NB_SAVE_SRM : NB_SAVE_STATE, dst + 1, path);
  return SAVES_RES_OK;
}

/* The Link Play save's entry (SAVES_LP_INDEX, after saves_stage's) and SAVES_HF_LP when the file is
   on the card: the screen has a row for it once a session made it (the first one starts from the
   active slot by itself), and none for the games that never went online. */
static __attribute__((noinline)) void saves_lp(const char *src) {
  uint32_t a = SRAM_SAVES_ADDR + SAVES_HDR_SIZE + SAVES_LP_INDEX * SAVES_ENTRY_SIZE;
  saves_entry(src, SAVES_KIND_SRM, SAVES_SLOT_LP, 1);
  if(sram_readbyte(a + SAVES_E_FLAGS) & SAVES_EF_EXISTS)
    sram_writebyte(sram_readbyte(SRAM_SAVES_ADDR + SAVES_H_FLAGS) | SAVES_HF_LP,
                   SRAM_SAVES_ADDR + SAVES_H_FLAGS);
}

/* The cloud column: each slot of the block saves_stage just wrote against the host's
   CLOUDIDX (netblk.h), SAVES_E_CLOUD per entry and SAVES_HF_CLOUD in the header.  No valid
   index from a paired host: the flag stays off and the menu shows no column. */
static __attribute__((noinline)) void saves_cloud(const char *src) {
  char path[256];
  uint8_t e[SAVES_ENTRY_SIZE], partial;
  int n = cloudidx_open(&partial);
  if(n < 0) return;
  for(uint8_t i = 0; i < SAVES_ENTRIES; i++) {
    uint32_t a = SRAM_SAVES_ADDR + SAVES_HDR_SIZE + i * SAVES_ENTRY_SIZE;
    sram_readblock(e, a, sizeof(e));
    /* the stamp, laid out like an index entry's +4..+11: the exact size (SRAM_SAVES_FSIZE_ADDR)
       over the entry's +24..+27 (the tail of the size text and the cloud byte, not needed
       here), right in front of its fdate / ftime */
    sram_readblock(e + SAVES_E_FDATE - 4, SRAM_SAVES_FSIZE_ADDR + i * 4, 4);
    uint8_t c = SAVES_CLOUD_NONE;
    uint8_t kind = i == SAVES_LP_INDEX ? SAVES_KIND_SRM : i / SAVES_SLOTS;
    if(saves_path(path, sizeof(path), src, kind, i == SAVES_LP_INDEX ? SAVES_SLOT_LP : i % SAVES_SLOTS) >= 0)
      c = cloudidx_cell(n, partial, path, e[SAVES_E_FLAGS] & SAVES_EF_EXISTS, e + SAVES_E_FDATE - 4);
    sram_writebyte(c, a + SAVES_E_CLOUD);
  }
  sram_writebyte(sram_readbyte(SRAM_SAVES_ADDR + SAVES_H_FLAGS) | SAVES_HF_CLOUD,
                 SRAM_SAVES_ADDR + SAVES_H_FLAGS);
}

void saves_command(const char *src, uint8_t op, uint8_t kind, uint8_t slot, uint8_t dst) {
  uint8_t res = op == SAVES_OP_INFO ? SAVES_RES_OK : saves_do(src, op, kind, slot, dst);
  ssthumb_stage(src);
  saves_stage(src, 1, res);
  saves_lp(src);
  saves_cloud(src);
}
