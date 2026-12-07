/* Menu commands served from card overlay 6 (src/ovl/ovl6.mk): one-off actions of the user that
   need no other overlay (the switch of menuaux_cmd at the end lists them), each run once per
   action and never between two covers of the browser.  The firmware keeps one veneer for the
   lot (menuaux_cmd in ovl/stub6.c), which answers what a refused command answers when the
   overlay is missing. */
#include <string.h>
#include "config.h"
#include "uart.h"
#include "ff.h"
#include "fileops.h"
#include "diskio.h"   /* ff_sd_offload / sd_offload_tgt: the welcome clip and the language */
#include "filetypes.h"
#include "memory.h"
#include "fpga_spi.h"
#include "snes.h"
#include "cfg.h"
#include "fileman.h"
#include "menucmd.h"
#include "menuaux.h"
#include "scratch.h"
#include "bgaudio.h"

extern volatile cfg_t CFG;

#define NO_INLINE __attribute__((noinline))

/* Stage a whole file into PSRAM at `addr` with SD DMA (nothing may run from PSRAM
   meanwhile: the tour waits in WRAM, as does the menu for a language).  The magic word is
   zeroed first and again on a read error, so a missing, oversized or broken file leaves
   none behind. */
static void stage_file(const char *path, uint32_t addr, uint32_t max) {
  sram_writelong(0, addr);
  file_open((uint8_t*)path, FA_READ);
  if(file_res) return;
  if(file_handle.fsize >= 16 && file_handle.fsize <= max) {
    set_mcu_addr(addr);
    for(;;) {
      ff_sd_offload = 1;
      sd_offload_tgt = 0;
      if(!file_read() || file_res) break;
    }
    if(file_res) sram_writelong(0, addr);
  }
  file_close();
}

/* SNES_CMD_LOAD_LANG: stage /sd2snes/lang/<code>.bin (a CJK menu language, snes/cjk.a65)
   for the menu to copy into WRAM $7F.  The code is the two lowercase letters in MCU_PARAM;
   no magic (any failure) = the menu stays in English. */
static NO_INLINE void menu_stage_lang(void) {
  char path[] = "/sd2snes/lang/xx.bin";
  uint8_t code[2];
  sram_writelong(0, SRAM_LANG_STAGE_ADDR);
  snescmd_readblock(code, SNESCMD_MCU_PARAM, 2);
  if(code[0] < 'a' || code[0] > 'z' || code[1] < 'a' || code[1] > 'z') return;
  path[14] = code[0];
  path[15] = code[1];
  stage_file(path, SRAM_LANG_STAGE_ADDR, SRAM_LANG_STAGE_MAX);
}

/* The marked entries of the folder the browser shows become the clipboard.  The names come
   from the directory table the last READDIR left in PSRAM, in the same sorted order the
   menu's bit numbers follow.  noinline: the two buffers belong to this command only. */
static NO_INLINE void fm_clip(void) {
  uint8_t marks[64], ent[4];
  char name[256];
  uint8_t mode = snescmd_readbyte(SNESCMD_MCU_PARAM + 9);
  uint16_t n = snescmd_readshort(SNESCMD_MCU_PARAM + 10);
  uint32_t out = SRAM_FM_CLIP_ADDR + FM_CLIP_HDR;
  uint16_t count = 0;
  uint32_t i;

  fileman_forget();
  fm_clip_err = FM_ERR_NONE;
  if(n > FM_MARKS_BYTES * 8) n = FM_MARKS_BYTES * 8;
  /* the source folder, as the menu keeps it (FILESEL_CWD) */
  sram_readstrn(file_lfn, snes_get_mcu_param() & 0xffffff, 256);
  file_lfn[255] = 0;
  sram_writeblock(file_lfn, SRAM_FM_CLIP_ADDR + 4, 256);
  for(i = 0; i < n; i++) {
    if(!(i & 511)) sram_readblock(marks, SRAM_FM_MARKS_ADDR + (i >> 3), sizeof(marks));
    if(!(marks[(i & 511) >> 3] & (1 << (i & 7)))) continue;
    sram_readblock(ent, SRAM_DIR_ADDR + i * 4, 4);
    if(ent[3] == TYPE_PARENT) continue;
    uint32_t p = ent[0] | ((uint32_t)ent[1] << 8) | ((uint32_t)ent[2] << 16);
    sram_readstrn(name + 1, SRAM_MENU_ADDR + p + 6, sizeof(name) - 1);
    char *dot = strchr(name + 1, 1);          /* the hidden extension (get_selected_name) */
    if(dot) *dot = '.';
    uint16_t len = strlen(name + 1);
    if(!len) continue;
    name[0] = (ent[3] == TYPE_SUBDIR) ? FM_ENT_DIR : FM_ENT_FILE;
    if(out + len + 2 > SRAM_FM_CLIP_END) {
      fm_clip_err = FM_ERR_FULL;
      return;
    }
    sram_writeblock(name, out, len + 2);      /* type + name + NUL */
    out += len + 2;
    count++;
  }
  ent[0] = mode;
  ent[1] = 0;
  ent[2] = count & 0xff;
  ent[3] = count >> 8;
  sram_writeblock(ent, SRAM_FM_CLIP_ADDR, 4);
  if(count && (mode == FM_CLIP_COPY || mode == FM_CLIP_CUT)) {
    fm_clip_count = count;
    fm_clip_mode = mode;
  }
}

/* FM_OP_NAMECHK: would the browser list FM_NAME in the folder it shows?  noinline: the
   name buffer belongs to this command only. */
static NO_INLINE void fm_namechk(void) {
  char name[FM_NAME_LEN];
  sram_readstrn(file_lfn, snes_get_mcu_param() & 0xffffff, 256);
  file_lfn[255] = 0;
  sram_readstrn(name, SRAM_FM_NAME_ADDR, sizeof(name));
  name[sizeof(name) - 1] = 0;
  fm_name_hidden = !file_name_shown(file_lfn, name);
}

/* SNES_CMD_SET_MENU_SPC: a .spc was picked in the browser (any visible folder) to become the
   menu background music. MCU_PARAM was set up like LOADROM (cwd + selected entry) so
   get_selected_name yields the full SD path; store it, enable music, and persist.  The
   caller reloads the menu (like SET_THEME): the cold reload re-syncs SRAM via
   cfg_load_to_menu and starts the new BGM cleanly on boot -- the only reliable way to
   (re)start the S-SMP (the in-place warm-reset path black-screened: the warm boot leaves
   NMI off).  SNES_CMD_CLR_MENU_SPC ("Restore music") drops the chosen .spc so the BGM falls
   back to /sd2snes/menu.spc. */
static void menu_spc_set(uint8_t clear) {
  if(clear) {
    CFG.bgm_name[0] = 0;
    cfg_save();
    browser_pos_save(NULL);
    return;
  }
  get_selected_name(file_lfn);
  /* strncpy for the zero padding: the whole cfg_t goes to the shared BSRAM,
     tail included (see CK_STR in cfg.c). */
  strncpy((char*)CFG.bgm_name, (char*)file_lfn, sizeof(CFG.bgm_name) - 1);
  CFG.bgm_name[sizeof(CFG.bgm_name) - 1] = 0;
  CFG.enable_menu_music = 1;
  /* the last choice counts: this .spc over the theme's music. Only the music: the
     theme's effects (theme_use_sound) stay, so the effects cache stays valid too. */
  CFG.theme_use_music = 0;
  /* Picking a track by hand has to turn shuffle OFF: the random draw overrides
     bgm_name on every BGM load, so leaving it on would silently ignore the choice
     the user just made from the very next boot onwards. */
  CFG.menu_music_random = 0;
  cfg_save();
  browser_pos_save((char*)file_lfn); /* come back to this .spc */
}

static void bg_hidext(char *name, char from, char to) {
  char *dot = strrchr(name, from);
  if(CFG.hide_extensions && dot) *dot = to;
}

typedef struct {
  char lfn[256];       /* FatFs's long name of the entry being read */
  char best[256];      /* the closest name after the current one so far */
} bgspc_leaf_t;
SCRATCH_FITS(bgspc_leaf_t, SCRATCH_LEAF_BYTES);

static NO_INLINE uint32_t bgspc_next(char *path) {
  bgspc_leaf_t *w;
  DIR dir;
  FILINFO fno;
  char *cur = strrchr(path, '/'), *fn;
  uint32_t found = 0;
  uint8_t seen = 0;
  size_t n;

  if(!cur || !scratch_leaf_take(SCR_BGSPC)) return 0;
  w = SCRATCH_LEAF(bgspc_leaf_t);
  *cur++ = 0;
  bg_hidext(cur, '.', 1);
  fno.lfsize = sizeof(w->lfn) - 1;
  fno.lfname = (TCHAR*)w->lfn;
  if(f_opendir(&dir, (const TCHAR*)(path[0] ? path : "/")) == FR_OK) {
    while(f_readdir(&dir, &fno) == FR_OK && fno.fname[0]) {
      if(fno.fattrib & (AM_DIR | AM_HID | AM_SYS)) continue;
      fn = *fno.lfname ? fno.lfname : fno.fname;
      if(fn[0] == '.' || determine_filetype(fno) != TYPE_SPC) continue;
      bg_hidext(fn, '.', 1);
      if(!CFG.sort_directories) {              /* the card's order: the first one after it */
        if(seen) { found = 1; memcpy(w->best, fn, strlen(fn) + 1); break; }
        seen = !strcmp(fn, cur);
      } else if(strcasecmp(fn, cur) > 0 && (!found || strcasecmp(fn, w->best) < 0)) {
        found = 1;
        memcpy(w->best, fn, strlen(fn) + 1);
      }
    }
    f_closedir(&dir);
  }
  bg_hidext(cur, 1, '.');
  cur[-1] = '/';
  if(found) {
    bg_hidext(w->best, 1, '.');
    n = strlen(w->best);
    if((size_t)(cur - path) + n < BGPLAY_PATH_LEN) memcpy(cur, w->best, n + 1);
    else found = 0;
  }
  scratch_leaf_drop();
  return found;
}

static NO_INLINE uint32_t bgspc_len(void) {
  uint8_t m[11], t[9];                         /* t: $A9 time (3), $AC fade (5 / 4), $B0 artist */
  unsigned i, n, secs = 0, fade = 0;
  sram_readblock(m, SRAM_SPC_HEADER_ADDR, sizeof(m));
  if(memcmp(m, "SNES-SPC700", sizeof(m))) return BGSPC_BAD;
  if(sram_readbyte(SRAM_SPC_HEADER_ADDR + 0x23) != 0x1a) return 0;
  sram_readblock(t, SRAM_SPC_HEADER_ADDR + 0xa9, sizeof(t));
  for(n = 0; n < 3 && t[n] - '0' < 10u; n++) secs = secs * 10 + t[n] - '0';
  if(n == 1 && (t[7] || !t[8])) secs = 0;
  if(secs && secs < 0x1fff) {
    for(n = 0; n < 5 && t[3 + n] - '0' < 10u; n++);
    for(i = 0; i + 3 < n; i++) fade = fade * 10 + t[3 + i] - '0';
    for(; i < n; i++) if(t[3 + i] != '0') { fade++; break; }
  } else {
    uint32_t ms = t[3] | t[4] << 8 | (uint32_t)t[5] << 16 | (uint32_t)t[6] << 24;
    secs = t[0] | t[1] << 8;
    if(secs >= 0x1fff) return 0;
    if(ms <= 99999) fade = (ms + 999) / 1000;
  }
  return secs ? secs + fade : 0;
}

uint32_t bgspc_aux(uint8_t *path, uint8_t op) {
  return op == BGSPC_NEXT ? bgspc_next((char*)path) : bgspc_len();
}

void menuaux_cmd(uint8_t cmd) {
  switch(cmd) {
    case SNES_CMD_LOAD_LANG:           menu_stage_lang(); break;
    case SNES_CMD_ONB_WELCOME:         /* the STAGE op only: the menu's own clip format "SWV1" */
      stage_file(ONB_WELCOME_FMV, SRAM_ONB_WELCOME_ADDR, SRAM_ONB_WELCOME_MAX);
      break;
    case SNES_CMD_FM:                  /* FM_OP_CLIP / FM_OP_NAMECHK (fileman_command) */
      if(snescmd_readbyte(SNESCMD_MCU_PARAM + 8) == FM_OP_CLIP) fm_clip();
      else fm_namechk();
      break;
    case SNES_CMD_SET_MENU_SPC:        menu_spc_set(0); break;
    case SNES_CMD_CLR_MENU_SPC:        menu_spc_set(1); break;
  }
}
