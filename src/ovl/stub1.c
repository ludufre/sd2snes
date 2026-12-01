/* Resident veneers of card overlay 1 (src/ovl/ovl1.mk): theme.c, sysinfo.c, cover.c,
   spcload.c, giload.c and the System Information helpers.  Macros: stub.h. */
#include "config.h"
#include "stub.h"
#include "theme.h"
#include "sysinfo.h"
#include "cover.h"
#include "memory.h"
#include "gameinfo.h"

void theme_apply(void)           { V(M1, 0, fv_t); }
int  theme_font_edges_stale(void){ int r; R(M1, 1, int (*)(void), 0); }
void theme_font_edges(void)      { V(M1, 2, fv_t); }
void theme_font_file(void)       { V(M1, 3, fv_t); }
void font_select(const char *n)  { V(M1, 4, fs_t, n); }
void theme_clear(int f)          { V(M1, 5, void (*)(int), f); }
/* no overlay: nothing stored, and the menu reloads as it did before the check */
int  theme_pick(const char *n)   { int r; R(M1, 6, int (*)(const char *), 0, n); }
void theme_select(const char *n) { V(M1, 7, fs_t, n); }
/* no overlay: a block that only says so (every other field zero, the header written
   last), so the menu names ovl1 instead of asking for a firmware update; 0 = no passes */
int sysinfo_open(void)
{
  static const uint8_t hdr[4] = { SYSINFO_MAGIC0, SYSINFO_MAGIC1, SYSINFO_VERSION,
                                  SYSINFO_FLAG_NOOVL };
  int r;
  if(ovl_enter(M1)) { r = ((int (*)(void))E(8))(); ovl_depth--; return r; }
  sram_memset(SRAM_SYSINFO_ADDR, sizeof(sysinfo_blk_t), 0);
  sram_writeblock((void *)hdr, SRAM_SYSINFO_ADDR, sizeof(hdr));
  return 0;
}
/* no overlay: "no cover", what the real ones mark before anything else (left alone, the
   menu would show the previous game's cover) */
static int cover_none(uint32_t a)
{
  sram_writebyte(COVER_STATUS_NONE, a + COVER_OFF_STATUS);
  return 0;
}
int load_cover(const uint8_t *p, uint32_t a)
{ int r; R(M1, 9, int (*)(const uint8_t *, uint32_t), cover_none(a), p, a); }
int load_cover_path(const char *p, uint32_t a)
{ int r; R(M1, 10, int (*)(const char *, uint32_t), cover_none(a), p, a); }
int  sysinfo_pass(int m)         { int r; R(M1, 11, int (*)(int), m, m); }
uint32_t load_spc(uint8_t *f, uint32_t d, uint32_t h)
{ uint32_t r; R(M1, 12, uint32_t (*)(uint8_t *, uint32_t, uint32_t), 0, f, d, h); }
int menu_spc_pick_random(uint8_t *o, int n)
{ int r; R(M1, 13, int (*)(uint8_t *, int), 0, o, n); }
/* no overlay: the info screen is skipped (status NONE), the game boots straight away */
void gameinfo_load(uint8_t *p)
{
  uint8_t none[3] = { GAMEINFO_MAGIC0, GAMEINFO_MAGIC1, GAMEINFO_STATUS_NONE };
  if(ovl_enter(M1)) { ((void (*)(uint8_t *))E(14))(p); ovl_depth--; return; }
  gameinfo_fmv_stop();
  sram_writeblock(none, SRAM_GAMEINFO_ADDR, sizeof(none));
}
/* no overlay: the full text stays invalid, the screen keeps its 256-character copy */
void gameinfo_desc_full(void)
{
  if(ovl_enter(M1)) { ((fv_t)E(15))(); ovl_depth--; return; }
  sram_writebyte(0, SRAM_GAMEINFO_DESCEXT_ADDR);
}
/* no overlay: the menu's music, and a box with nothing to offer */
int theme_music_load(void)       { int r; R(M1, 16, int (*)(void), 0); }
void theme_info(const char *p)
{
  if(ovl_enter(M1)) { ((fs_t)E(17))(p); ovl_depth--; return; }
  sram_writebyte(0, SRAM_COVER_ADDR + THEME_INFO_OFF);
  sram_writebyte(0, SRAM_COVER_ADDR + COVER_OFF_STATUS);
}
