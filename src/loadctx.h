#ifndef LOADCTX_H
#define LOADCTX_H
/* load_rom's phases (memory.c), between the resident skeleton and the cold phases that are
   the card overlay loadovl.c */
#include <stdint.h>
#include "ff.h"
#include "smc.h"

/* Per-load state shared by the phases below; a value only one phase touches stays a
   local there.  The three console filenames are NOT interchangeable: sgb/nes/a26 each
   capture the file the USER picked at a different point in the chain, before `filename`
   is reassigned to the SNES-side player -- saves, cheats and assets key off the original.
   Each phase mirrors the context fields it uses into locals and publishes at the end:
   the calls in between are opaque, so reading out of *c reloads after every one. */
typedef struct {
  uint8_t  *filename;       /* file being streamed; becomes the player/BIOS after a swap,
                               and is put back by load_setup_masks */
  uint8_t  *sgb_filename;
  uint8_t  *nes_filename;
  uint8_t  *a26_filename;
  DWORD     filesize;
  DWORD     sgb_filesize;
  uint32_t  file_offset;    /* combo slot for smc_id; cleared after an SMS/A26 swap */
  uint32_t  base_addr;
  uint8_t   flags;
  uint8_t   is_menu;
  uint8_t   is_sfrom;       /* the image is embedded in an SFROM container */
  uint16_t  fpga_features_preload;
  uint32_t  rammask;
} load_ctx_t;

/* resident helpers of memory.c the cold phases use; the two cores are of the image p (the
   load's romprops, or a room's look at its game), lp = it loads in the Link Play mode */
int file_exists(const char *path);
const uint8_t *load_base_core(const snes_romprops_t *p, uint8_t flags, uint8_t *filename);
const uint8_t *load_chip_core(const snes_romprops_t *p, uint8_t lp);
uint8_t bs_pack_exists(uint8_t *filename);
/* the image from the card into PSRAM (load_stream_res: 0 = ok); patchload.c streams a BPS's
   source in again after an apply that stopped half way */
void load_stream(const load_ctx_t *c);
int append_save_basename(char *buf, size_t buflen, uint8_t *filename, const char *ext);

/* the cold phases (loadovl.c, card overlay 5; veneers in ovl/stub5.c) */
uint32_t load_game_gate(uint8_t flags);        /* 0 = no overlay 5, NACKed */
uint32_t load_check_prereqs(load_ctx_t *c);   /* 0 = NACKed, 2 = ask about the experimental core */
void load_stage_bios(uint8_t *filename);
void load_bs_pack_slot(const load_ctx_t *c);
void load_saveram(const load_ctx_t *c);
/* the game's patch over its staged image (patchload.c; card overlay 8 on the Mk.II): patch_ok */
uint8_t load_apply_patch(const load_ctx_t *c);
uint8_t link_game_check(uint8_t *path, const snes_romprops_t *p, uint8_t cls);
/* what load_stage_bios has to do for this image: anything else needs no call */
#define LOAD_NEEDS_BIOS() (romprops.mapper_id == 3 || romprops.has_sufami || romprops.has_dspx \
                           || romprops.has_st0018 || romprops.has_xc)
#endif
