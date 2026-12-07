/* Resident veneers of card overlay 6 (src/ovl/ovl6.mk): menuaux.c, cfgload.c.  Macros: stub.h. */
#include "config.h"
#include "stub.h"
#include "memory.h"
#include "snes.h"
#include "fileman.h"
#include "menucmd.h"
#include "menuaux.h"
#include "cfg.h"
#include "bgaudio.h"

/* no overlay: each command answers what it answers when it fails */
void menuaux_cmd(uint8_t c)
{
  if(ovl_enter(M6)) { ((void (*)(uint8_t))E(0))(c); ovl_depth--; return; }
  if(c == SNES_CMD_LOAD_LANG)
    sram_writelong(0, SRAM_LANG_STAGE_ADDR);         /* no magic: the menu stays in English */
  else if(c == SNES_CMD_ONB_WELCOME)
    sram_writelong(0, SRAM_ONB_WELCOME_ADDR);        /* no magic: the tour skips its clip */
  else if(c == SNES_CMD_FM)
    fileman_forget();                                /* an empty clipboard */
  else if(c == SNES_CMD_SET_MENU_SPC || c == SNES_CMD_CLR_MENU_SPC)
    browser_pos_save(NULL);   /* the reload that follows changes nothing else */
}
/* no overlay: the defaults, and config.yml is left alone for the whole session */
int cfg_load(void)
{
  int r;
  if(ovl_enter(M6)) {
    r = ((int (*)(void))E(1))(); ovl_depth--;
    cfg_load_err = 0;
    return r;
  }
  cfg_load_err = ovl_err ? ovl_err : OVL_ERR_REFUSED;
  cfg_load_failed();
  return -1;
}
/* no overlay: no track after this one and no length (a background .spc plays until something
   stops it) */
uint32_t bgspc_aux(uint8_t *p, uint8_t op)
{ uint32_t r; R(M6, 2, uint32_t (*)(uint8_t *, uint8_t), 0, p, op); }
