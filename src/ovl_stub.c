/* The common part of the card overlays' resident veneers (see ovl.h): the veneers
   themselves are one file per overlay, src/ovl/stub<N>.c. */
#include "config.h"
#include "ovl.h"

/* overlay `id` is loaded and ovl_depth counts the running call */
int ovl_enter(uint8_t id)
{
  if(!ovl_ensure(id)) return 0;
  ovl_depth++;
  return 1;
}

/* the overlays' .bss lives here (zeroed at reset, kept across reloads): OVL<N>_BSS bytes of
   each built overlay, in id order (src/ovl/ovl<N>.mk; the Makefile links each overlay into
   its slice and passes the total) */
#ifndef OVL_BSS_TOTAL
#error "ovl: OVL_BSS_TOTAL not defined (src/Makefile passes it)"
#endif
uint32_t ovl_bss[(OVL_BSS_TOTAL) / 4];
