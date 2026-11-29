/* Resident veneers of card overlay 7 (src/ovl/ovl7.mk, Mk.II with CONFIG_FDS): fdsmk2.c, the Famicom Disk
   System.  Macros: stub.h. */
#include "config.h"
#include "stub.h"
#include "filetypes.h"
#include "memory.h"
#include "module.h"
#include "nes.h"
#include "snes.h"
#include "util.h"
#include "fdsmk2.h"

/* noinline: like the load veneers of ovl/stub5.c (load_rom must not become an entry into an
   overlay for the link check) */
#define NI __attribute__((noinline))

/* Every load comes here (load_stage_consoles, after nes_id cleared the record), the menu's own included: only a
   .fds enters the overlay.  No overlay: the .fds is refused like a .nes without overlay 3, the popup names the
   missing file. */
NI uint8_t *fds_id(uint8_t *f)
{
  if(!fds_is(f)) return f;
  ovl_retry(7);   /* a file put back since the menu load counts: a game load is worth a read */
  if(ovl_enter(M7)) { f = ((uint8_t *(*)(uint8_t *))E(0))(f); ovl_depth--; return f; }
  nes_romprops.has_nes = 1;
  nes_romprops.error = ovl_err ? ovl_err : OVL_ERR_REFUSED;
  nes_romprops.error_param = (const uint8_t *)path_leaf(ovl_file(7));
  return f;
}
/* Every load comes here too (load_setup_masks): only an armed .fds enters the overlay, and once its disk is staged
   the game gets its session module, the disk save.  No overlay: nothing staged (the game boots the player on an
   empty drive, as a failed read would); no module: the game runs without its save. */
NI uint8_t fds_load_prg(uint8_t *f)
{
  uint8_t r = 0;
  if(!fds_on) return 0;
  if(ovl_enter(M7)) { r = ((uint8_t (*)(uint8_t *))E(1))(f); ovl_depth--; }
  if(r) module_session(MODULE_ID_FDS, (const char *)f);
  return r;
}
