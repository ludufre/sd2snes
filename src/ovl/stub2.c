/* Resident veneers of card overlay 2 (src/ovl/ovl2.mk): patchui.c, patchmeta.c,
   patchexp.c, savesop.c, cloudidx.c,
   menuovl.c, cfglist.c, linkmenu.c, msupack.c.  Macros: stub.h. */
#include "config.h"
#include "stub.h"
#include "patchmeta.h"
#include "memory.h"
#include "patch.h"
#include "snes.h"
#include "menuovl.h"
#include "linkmenu.h"
#include "msupack.h"
#include "fileops.h"
#include <string.h>

/* no overlay: an empty list, so the dialog opens on "no patch" */
void query_ips_patches(void)
{
  if(ovl_enter(M2)) { ((fv_t)E(0))(); ovl_depth--; return; }
  current_ips_srm_source[0] = 0;
  current_ips_flags = 0;
  ips_scan_count = 0;
  msupack_count = 0;     /* and no MSU-1 pack list: the menu zeroed IPS_MSUPACKS */
  sram_writebyte(0, SRAM_IPS_LIST_ADDR);
  sram_writebyte(IPS_DLGMODE_PATCH, SRAM_IPS_LIST_ADDR + IPS_DLGMODE_OFFSET);
}
/* no overlay: the entry boots vanilla, cut to the base ROM path as load_rom wants it (a
   patched list launch never gets here without it: menucmd_launch_rom refuses it first) */
void stage_patch_from_entry(char *e)
{
  /* an entry with no "\t<patch>" tag (most of them) needs nothing from the overlay */
  char *t = strchr(e, '\t');
  if(t && ovl_enter(M2)) { ((void (*)(char *))E(1))(e); ovl_depth--; return; }
  ips_pending_index = 0;
  current_ips_srm_source[0] = 0;
  current_ips_flags = 0;
  if(t) *t = 0;
}
void patchmeta_save(const uint8_t *p, uint32_t a, uint8_t n)
{ V(M2, 2, void (*)(const uint8_t *, uint32_t, uint8_t), p, a, n); }
/* no overlay: the export reports a failure, a deleted ROM leaves its sidecars behind */
int patch_export_exists(const uint8_t *p)
{ int r; R(M2, 3, int (*)(const uint8_t *), 0, p); }
int patch_export_write(const uint8_t *p, uint32_t a, uint32_t n, const uint32_t *c)
{ int r; R(M2, 4, int (*)(const uint8_t *, uint32_t, uint32_t, const uint32_t *), 0, p, a, n, c); }
int patch_export_copy_assets(const uint8_t *s, const uint8_t *k)
{ int r; R(M2, 5, int (*)(const uint8_t *, const uint8_t *), 0, s, k); }
int patch_unlink_rom_assets(const uint8_t *p)
{ int r; R(M2, 6, int (*)(const uint8_t *), 0, p); }
/* no overlay: the screen still lists the saves, every action fails */
void saves_command(const char *s, uint8_t op, uint8_t kind, uint8_t slot, uint8_t dst)
{
  if(ovl_enter(M2)) {
    ((void (*)(const char *, uint8_t, uint8_t, uint8_t, uint8_t))E(7))(s, op, kind, slot, dst);
    ovl_depth--;
    return;
  }
  saves_stage(s, 1, op == SAVES_OP_INFO ? SAVES_RES_OK : SAVES_RES_FAIL);
}
/* no overlay: a delete NACKs (the menu skips its refresh); the rest just gets the $55 */
void menuovl_cmd(uint8_t c)
{
  if(ovl_enter(M2)) { ((void (*)(uint8_t))E(8))(c); ovl_depth--; return; }
  if(c == SNES_CMD_DELETE_FILE || c == SNES_CMD_DELETE_SRM
     || (c >= SNES_CMD_DELETE_FILE_FAV && c <= SNES_CMD_DELETE_SRM_RECENT))
    snescmd_writebyte(0xaa, SNESCMD_SNES_CMD);
}

/* no overlay: no answer, LR_G_PENDING stays as the menu left it -- its "older firmware" (a room
   says so in a popup, a context menu keeps its "Play online..." row as it ever was) */
void link_game_from(void)        { V(M2, 9, fv_t); }
void link_fp_from(uint8_t w)     { V(M2, 10, void (*)(uint8_t), w); }

/* no overlay: no pick to make (the query that offered one ran in the overlay) */
void msupack_pick(uint8_t i)
{
  file_buf[0] = 0;
  V(M2, 11, void (*)(uint8_t), i);
}
