/* Resident veneers of card overlay 4. */
#include <stddef.h>
#include "config.h"
#include "stub.h"
#include "memory.h"
#include "cheatedit.h"
#include "manual.h"
#include "igmenu.h"
#include "savestate.h"
#include "cheat.h"
#include "trainer.h"
#include "fpga_spi.h"

#define NI __attribute__((noinline))

NI int cheat_edit_serve(int in_game)
{
  int r;
  if(ovl_enter(M4)) { r = ((int (*)(int))E(0))(in_game); ovl_depth--; return r; }
  sram_writebyte(CHEAT_EDIT_RES_BADREQ, SRAM_CHEAT_EDIT_ADDR + CHEAT_EDIT_OFS_RESULT);
  return 0;
}
NI void manual_stage_s1page(uint8_t guide, uint16_t page)
{
  if(ovl_enter(M4)) { ((void (*)(uint8_t, uint16_t))E(1))(guide, page); ovl_depth--; return; }
  sram_writebyte(0, SRAM_MANUAL_S1META_ADDR);
  manual_invalidate_resident();
}
NI void manual_stage_zpage(uint8_t guide, uint16_t index, uint8_t mode)
{
  uint8_t f;
  if(ovl_enter(M4)) { ((void (*)(uint8_t, uint16_t, uint8_t))E(2))(guide, index, mode); ovl_depth--; return; }
  manual_invalidate_resident();
  f = sram_readbyte(SRAM_MANUAL_META_ADDR);
  sram_writebyte((uint8_t)((f & ~MAN_META_FLAG_ZREADY) | MAN_META_FLAG_ERROR), SRAM_MANUAL_META_ADDR);
}
NI void igmenu_stage(void)
{
  if(ovl_enter(M4)) { ((fv_t)E(3))(); ovl_depth--; return; }
  sram_memset(SRAM_IGMENU_ADDR, 8, 0);
  sram_writebyte(0, SRAM_IGMENU_GATE_ADDR);
}
NI void savestate_program(void)
{
  if(ovl_enter(M4)) { ((fv_t)E(4))(); ovl_depth--; return; }
  savestate_program_off();
}
#ifdef CONFIG_RA_SNAP
NI void ra_snap_reset(void)
{
  if(ovl_enter(M4)) { ((fv_t)E(5))(); ovl_depth--; return; }
  ra_off = 1;
  ra_hardcore = ra_hook_forced = ra_follow = 0;
}
#endif
NI int trainer_serve_request(void)
{
  int r;
  if(ovl_enter(M4)) { r = ((int (*)(void))E(6))(); ovl_depth--; return r; }
  if(sram_readbyte(SRAM_TRAINER_META_ADDR + offsetof(trainer_blk_t, req)) == TRAINER_REQ_APPLY)
    cheat_program();
  sram_writebyte(TRAINER_REQ_NONE, SRAM_TRAINER_META_ADDR + offsetof(trainer_blk_t, req));
  return 0;
}
/* (called only after a request the overlay served) */
NI void trainer_save_done(void)
{
  if(ovl_enter(M4)) { ((fv_t)E(7))(); ovl_depth--; return; }
  cheat_program();
}
NI void cheat_program(void)
{
  if(ovl_enter(M4)) { ((fv_t)E(8))(); ovl_depth--; return; }
  fpga_write_cheat(7, 0x3f00);
}
