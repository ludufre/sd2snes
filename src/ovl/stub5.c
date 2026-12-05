/* Resident veneers of card overlay 5 (src/ovl/ovl5.mk): smcid.c, bootleg.c, loadovl.c,
   a26id.c -- what only a game load runs.  The menu load never comes here (smc_id_menu, smc.c).  Macros: stub.h. */
#include "config.h"
#include "stub.h"
#include "smc.h"
#include "memory.h"
#include "util.h"
#include "loadctx.h"
#include "atari.h"
#include "snes.h"

/* noinline: inlined into load_rom, a veneer would make load_rom itself an entry into an
   overlay for the link check, which lets the USB server and the game loops reach load_rom
   only because load_rom is where they leave the game (ovlreach.py, GAME_EXIT) */
#define NI __attribute__((noinline))

/* no overlay: an image with nothing identified (every flag clear), what the game options
   screen can go on with; a game load asks smc_id_game, which refuses */
NI void smc_id(snes_romprops_t *p, uint32_t o)
{
  if(ovl_enter(M5)) { ((void (*)(snes_romprops_t *, uint32_t))E(0))(p, o); ovl_depth--; return; }
  smc_id_clear(p);
}
/* no overlay (a recore check; in an SPC7110 game, after the RTC module took the block):
   the patched image is taken for the cartridge type the load already has */
NI void smc_id_sdram_window(snes_romprops_t *p, uint32_t b, uint32_t s, uint32_t v)
{
  if(ovl_enter(M5)) {
    ((void (*)(snes_romprops_t *, uint32_t, uint32_t, uint32_t))E(1))(p, b, s, v);
    ovl_depth--;
    return;
  }
  if(p != &romprops) *p = romprops;
}

/* The overlay is checked once per game load, up front (load_game_gate, the first veneer a
   game load meets): the ones after it find it in the block or reload it, so their answers
   without it are only a safe floor -- never a game booted on half an identification. */
NI uint32_t load_game_gate(uint8_t f)
{
  uint32_t r;
  ovl_retry(5);   /* a file put back since the menu load counts: a game load is worth a read */
  if(ovl_enter(M5)) { r = ((uint32_t (*)(uint8_t))E(2))(f); ovl_depth--; return r; }
  return load_abort_missing(f, ovl_err ? ovl_err : OVL_ERR_REFUSED, path_leaf(ovl_file(5)));
}
/* no overlay: NACKed like a missing file */
NI uint32_t load_check_prereqs(load_ctx_t *c)
{
  uint32_t r;
  if(ovl_enter(M5)) { r = ((uint32_t (*)(load_ctx_t *))E(3))(c); ovl_depth--; return r; }
  return load_abort_missing(c->flags, ovl_err ? ovl_err : OVL_ERR_REFUSED, path_leaf(ovl_file(5)));
}
/* no overlay: the BIOS is not staged (the game was let go already: nothing to refuse) */
NI void load_stage_bios(uint8_t *f)
{ V(M5, 4, void (*)(uint8_t *), f); }
/* no overlay: no pack in the slot, the game boots standalone */
NI void load_bs_pack_slot(const load_ctx_t *c)
{ V(M5, 5, void (*)(const load_ctx_t *), c); }
/* no overlay: refused as an image the core cannot map (load_stage_consoles NACKs it) */
NI void a26_id_scan(a26_romprops_t *p)
{
  if(ovl_enter(M5)) { ((void (*)(a26_romprops_t *))E(6))(p); ovl_depth--; return; }
  p->error = MENU_ERR_NOIMPL;
  p->error_param = (const uint8_t *)"";
}
NI uint8_t link_game_check(uint8_t *path, const snes_romprops_t *p, uint8_t c)
{ uint8_t r; R(M5, 7, uint8_t (*)(uint8_t *, const snes_romprops_t *, uint8_t), 0, path, p, c); }
