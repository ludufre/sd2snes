/* Resident veneers of card overlay 3 (src/ovl/ovl3.mk, Mk.II only): nesmk2.c, the NES of the
   Mk.II.  Macros: stub.h. */
#include <string.h>
#include "config.h"
#include "stub.h"
#include "filetypes.h"
#include "memory.h"
#include "nes.h"
#include "snes.h"
#include "util.h"

/* noinline: like the load veneers of ovl/stub5.c (load_rom must not become an entry into an
   overlay for the link check) */
#define NI __attribute__((noinline))

/* Only a .nes enters the overlay (every load of the console comes here, the menu's own
   included).  No overlay: the .nes is refused, the popup names the missing file. */
NI void nes_id(nes_romprops_t *p, uint8_t *f)
{
  memset(p, 0, sizeof(*p));
  if(filetype_by_ext((const char *)f) != TYPE_NES) return;
  ovl_retry(3);   /* a file put back since the menu load counts: a game load is worth a read */
  if(ovl_enter(M3)) { ((void (*)(nes_romprops_t *, uint8_t *))E(0))(p, f); ovl_depth--; return; }
  p->has_nes = 1;
  p->error = ovl_err ? ovl_err : OVL_ERR_REFUSED;
  p->error_param = (const uint8_t *)path_leaf(ovl_file(3));
}
/* Every load comes here too (load_setup_masks): only a .nes enters the overlay.  No overlay:
   nothing staged (the load goes on as for a failed read, like the Mk.III's). */
NI uint32_t nes_load_prg(uint8_t *f)
{
  uint32_t r;
  if(!nes_romprops.has_nes) return 0;
  R(M3, 1, uint32_t (*)(uint8_t *), 0, f);
}
