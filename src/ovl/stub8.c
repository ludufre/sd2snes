/* Resident veneers of card overlay 8. */
#include <stddef.h>
#include "config.h"
#include "stub.h"
#include "patch.h"
#include "loadctx.h"
#include "smc.h"
#include "memory.h"
#include "sufami.h"
#include "xc.h"

/* noinline: like the load veneers of ovl/stub5.c */
#define NI __attribute__((noinline))

NI uint8_t load_apply_patch(const load_ctx_t *c)
{
  uint8_t r;
  if(ovl_enter(M8)) { r = ((uint8_t (*)(const load_ctx_t *))E(0))(c); ovl_depth--; return r; }
  ips_pending_index = 0;
  patch_last_ok = 0;
  return 0;
}
NI uint32_t bps_probe_header(uint32_t a, uint8_t i, uint32_t b, uint32_t s, uint32_t l, uint32_t *o)
{ uint32_t r; R(M8, 1, uint32_t (*)(uint32_t, uint8_t, uint32_t, uint32_t, uint32_t, uint32_t *), 0, a, i, b, s, l, o); }
NI uint8_t bps_apply_staged(const uint8_t *p, uint8_t *im, uint32_t ia, uint32_t sa, uint32_t sz,
                            uint8_t *cv, const uint8_t *tag)
{
  uint8_t r;
  R(M8, 2, uint8_t (*)(const uint8_t *, uint8_t *, uint32_t, uint32_t, uint32_t, uint8_t *, const uint8_t *),
    0, p, im, ia, sa, sz, cv, tag);
}
NI void load_saveram(const load_ctx_t *c)
{
  if(ovl_enter(M8)) { ((void (*)(const load_ctx_t *))E(3))(c); ovl_depth--; return; }
  if(romprops.ramsize_bytes) sram_memset(SRAM_SAVE_ADDR, romprops.ramsize_bytes, romprops.has_gsu ? 0x00 : 0xFF);
  romprops.sramsize_bytes = 0;
  sufami_slotb_ramsize = 0;
}
NI uint8_t xc_load_image(void)
{
  uint8_t r;
  if(ovl_enter(M8)) { r = ((uint8_t (*)(void))E(4))(); ovl_depth--; return r; }
  xc_lp_ready = 0;                 /* no Link Play hook in an image that was not built */
  return 0;
}
