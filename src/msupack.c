/* MSU-1 packs: a game whose ROM has its .msu next to it may also have ALTERNATIVE packs,
   each in a folder beside the ROM whose name starts with the ROM's stem (the patches' prefix
   rule, msupack_dir_matches) and that holds a .msu with its -<n>.pcm tracks.  When there is
   at least one, the pre-boot dialog (snes/patch.a65: the patch dialog, IPS_DLGMODE_MSU)
   lists them after the patch dialog, row 0 being the pack next to the ROM, and the pick goes
   to msu1_check through SRAM_MSU_PACK_ADDR (msu1.c).

   The list is made by the SAME query as the patches (SNES_CMD_QUERY_IPS_PATCHES) and
   published apart from them, in SNES-readable PSRAM of its own (SRAM_MSUPACK_LIST_ADDR):
   the menu shows it once the patch dialog is done with the patch list, by pointing the
   dialog at it (snes/stdlg.a65), so no second command and no second "Loading" window.
   IPS_MSUPACKS (IPS_LIST+2) = how many rows it has past row 0, 0 = no list.

   A folder that opens as its MSU-1 game (its one ROM, OpenMsuFolders) gets the same list
   for that ROM: its packs are the prefixed folders inside it, next to the ROM.

   Menu-only, card overlay 2 (ovl/ovl2.mk), next to the patch dialog it follows. */

#include "config.h"
#include "uart.h"
#include "ff.h"
#include "fileops.h"
#include "memory.h"
#include "snes.h"
#include "util.h"
#include "patch.h"
#include "msu1.h"
#include "msupack.h"

#include <string.h>


/* SRAM_MSUPACK_LIST_ADDR (layout MSUPACK_* in msupack.h): the dialog's title, row 0 and
   rows (SNES-read), the display order, then one MSUPACK_SLOT per entry in ARRIVAL order:
   +MP_LABEL the row's text, +MP_PATH the pack base ("<dir>/<folder>/<msu stem>"). */
#define MSUPACK_SLOT 512
#define MP_LABEL     1
#define MP_PATH      128

_Static_assert(MSUPACK_NAMES + MSUPACK_MAX * IPS_NAME_LEN <= MSUPACK_ORDER
               && MSUPACK_ORDER + MSUPACK_MAX <= MSUPACK_SLOTS
               && MSUPACK_SLOTS + MSUPACK_MAX * MSUPACK_SLOT <= 0x8000,
               "the pack list fits its 32 KB (memmap.h)");
_Static_assert(MP_LABEL + IPS_NAME_LEN <= MP_PATH && MP_PATH + 256 <= MSUPACK_SLOT,
               "a slot holds a dialog row and a full path");
_Static_assert(MSUPACK_MAX <= IPS_MAX_PATCHES, "the dialog takes that many rows");

static uint32_t mp_slot(uint8_t j) {
  return SRAM_MSUPACK_LIST_ADDR + MSUPACK_SLOTS + (uint32_t)j * MSUPACK_SLOT;
}

static int mp_icmp(const char *a, const char *b) {
  while(*a && *b) {
    char ca = *a, cb = *b;
    if(ca >= 'a' && ca <= 'z') ca -= 32;
    if(cb >= 'a' && cb <= 'z') cb -= 32;
    if(ca != cb) return (int)(unsigned char)ca - (int)(unsigned char)cb;
    a++; b++;
  }
  return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

/* The first .msu file of the folder `sub` (opened by the caller), its stem appended to
   path at `at` (the caller has put "<dir>/<folder>" there).  0 = none, or no room. */
static int mp_find_msu(DIR *sub, FILINFO *fno, char *path, size_t at) {
  int ok = 0;
  for(;;) {
    if(f_readdir(sub, fno) != FR_OK || !fno->fname[0]) break;
    if(fno->fattrib & (AM_DIR | AM_HID | AM_SYS)) continue;
    const char *ext = strrchr(fno->fname, '.');           /* the 8.3 name, as scan_dir */
    if(!ext || strcasecmp(ext + 1, "MSU")) continue;
    const char *fn = *fno->lfname ? fno->lfname : fno->fname;
    size_t n = name_stem_len(fn);
    if(fn[0] == '.' || !n || at + 1 + n > MSU_PACK_BASE_MAX) continue;
    path[at] = '/';
    memcpy(path + at + 1, fn, n);
    path[at + 1 + n] = 0;
    ok = 1;
    break;
  }
  f_closedir(sub);
  return ok;
}

/* Walk the ROM's directory for its pack folders, staged in arrival order with `order`
   (display order, by label) built as they come -- an insertion sort that moves index
   bytes only.  Its own frame (a path, two DIRs, the labels) so it never sits under the
   publish step. */
__attribute__((noinline))
static uint8_t mp_scan(const char *rom, uint8_t *order) {
  const char *leaf = path_leaf(rom);
  size_t stem_len = name_stem_len(leaf);
  size_t dirlen = (size_t)(leaf - rom);                    /* with the trailing '/' */
  char path[256], label[IPS_NAME_LEN], cmp[IPS_NAME_LEN];
  DIR dir, sub;
  FILINFO fno;
  uint8_t count = 0;

  if(!stem_len || !dirlen || dirlen + stem_len + 4 >= sizeof(path)) return 0;
  /* The list is a choice of packs, so the ROM must have one of its own: <dir>/<stem>.msu */
  memcpy(path, rom, dirlen + stem_len);
  strcpy(path + dirlen + stem_len, ".msu");
  if(f_stat(path, NULL) != FR_OK) return 0;
  dirlen--;                                                /* now without the '/' (0 = root) */
  path[dirlen ? dirlen : 1] = 0;                           /* the directory, "/" for the root */
  if(f_opendir(&dir, path) != FR_OK) return 0;

  fno.lfsize = 255;
  fno.lfname = (TCHAR*)file_lfn;
  while(count < MSUPACK_MAX) {
    size_t n;
    if(f_readdir(&dir, &fno) != FR_OK || !fno.fname[0]) break;
    if((fno.fattrib & (AM_DIR | AM_HID | AM_SYS)) != AM_DIR) continue;
    const char *fn = *fno.lfname ? fno.lfname : fno.fname;
    if(!msupack_dir_matches(fn, leaf, stem_len)) continue;   /* also drops the dot folders */
    n = strlen(fn);
    if(dirlen + 1 + n >= sizeof(path)) continue;
    path[dirlen] = '/';
    memcpy(path + dirlen + 1, fn, n + 1);
    strlcpy_nul(label, msupack_label(fn, stem_len), sizeof(label));
    /* opened by its cluster: by path the walk of this folder would restart from the top */
    if(f_opendir_at(&sub, &dir, fno.fclust) != FR_OK
       || !mp_find_msu(&sub, &fno, path, dirlen + 1 + n)) continue;
    uint32_t slot = mp_slot(count);
    sram_writeblock(label, slot + MP_LABEL, (uint16_t)(strlen(label) + 1));
    sram_writeblock(path, slot + MP_PATH, (uint16_t)(strlen(path) + 1));
    uint8_t lo = 0, hi = count;
    while(lo < hi) {
      uint8_t mid = (uint8_t)((lo + hi) / 2);
      sram_readstrn(cmp, mp_slot(order[mid]) + MP_LABEL, sizeof(cmp));
      if(mp_icmp(cmp, label) > 0) hi = mid;
      else                        lo = (uint8_t)(mid + 1);
    }
    memmove(order + lo + 1, order + lo, (size_t)(count - lo));
    order[lo] = count;
    count++;
  }
  f_closedir(&dir);
  return count;
}

/* The dialog's title, row 0 (the ROM's own pack: its name), rows in display order, and
   the order the launch maps the pick through.  The title is the format's name, the same in
   every language, so the menu needs no string of its own for it. */
__attribute__((noinline))
static void mp_publish(const char *leaf, const uint8_t *order, uint8_t count) {
  char name[IPS_NAME_LEN];
  size_t n = name_stem_len(leaf);
  sram_writeblock("MSU-1", SRAM_MSUPACK_LIST_ADDR + MSUPACK_TITLE, 6);
  if(n > sizeof(name) - 1) n = sizeof(name) - 1;
  memcpy(name, leaf, n);
  name[n] = 0;
  sram_writeblock(name, SRAM_MSUPACK_LIST_ADDR + MSUPACK_ROW0, (uint16_t)(n + 1));
  for(uint8_t i = 0; i < count; i++) {
    memset(name, 0, sizeof(name));
    sram_readstrn(name, mp_slot(order[i]) + MP_LABEL, sizeof(name) - 1);
    sram_writeblock(name, SRAM_MSUPACK_LIST_ADDR + MSUPACK_NAMES + (uint32_t)i * IPS_NAME_LEN,
                    sizeof(name));
  }
  sram_writeblock((void*)order, SRAM_MSUPACK_LIST_ADDR + MSUPACK_ORDER, count);
}

/* Part of SNES_CMD_QUERY_IPS_PATCHES, after the patch scan: the list of the selected
   ROM's MSU-1 packs.  Always answers, 0 included, and always clears the pick byte
   (MCU_PARAM+8): a menu that does not know the list never writes it, so a stale byte from
   an earlier command must not reach LOADROM as a pick. */
void msupack_scan(const uint8_t *rom) {
  uint8_t order[MSUPACK_MAX];
  uint8_t count;

  msupack_count = 0;
  snescmd_writebyte(0, SNESCMD_MCU_PARAM + 8);
  sram_writebyte(0, SRAM_IPS_LIST_ADDR + IPS_MSUPACKS_OFFSET);
  count = mp_scan((const char*)rom, order);
  if(!count) return;
  mp_publish(path_leaf((const char*)rom), order, count);
  msupack_count = count;
  msupack_rom = msu_pack_hash((const char*)rom);
  sram_writebyte(count, SRAM_IPS_LIST_ADDR + IPS_MSUPACKS_OFFSET);
  printf("msu packs: %d alternative(s) for %s\n", count, rom);
}

/* Arm the pack at base (file_buf) for the ROM `rom`: msu1_check reads it. */
static void mp_arm(const char *rom) {
  sram_writeblock(file_buf, SRAM_MSU_PACK_ADDR, (uint16_t)(strlen((char*)file_buf) + 1));
  msu_pack_key = msu_pack_hash(rom);
  printf("msu pack: %s\n", file_buf);
}

/* LOADROM with pick 1..msupack_count (file_lfn = the selected ROM): the pack is armed and
   its Recents tag ("<folder>/<msu stem>", relative to the ROM's directory) left in file_buf. */
void msupack_pick(uint8_t idx) {
  uint32_t slot = mp_slot(sram_readbyte(SRAM_MSUPACK_LIST_ADDR + MSUPACK_ORDER + idx - 1));
  char *buf = (char*)file_buf;

  sram_readstrn(buf, slot + MP_PATH, MSU_PACK_BASE_MAX + 1);
  buf[MSU_PACK_BASE_MAX] = 0;
  mp_arm((const char*)file_lfn);
  size_t dirlen = (size_t)(path_leaf((const char*)file_lfn) - (const char*)file_lfn);
  memmove(buf, buf + dirlen, strlen(buf + dirlen) + 1);
}

/* A Recents/Favorites/autoboot entry's pack tag, for its ROM `rom`: armed when the pack is
   still there, the pack next to the ROM otherwise (as a deleted patch boots vanilla). */
void msupack_stage(const char *rom, const char *tag) {
  char *buf = (char*)file_buf;
  size_t dirlen = (size_t)(path_leaf(rom) - rom), n = strlen(tag);
  if(dirlen + n + 4 > MSU_PACK_BASE_MAX || strchr(tag, '\t')) return;
  memcpy(buf, rom, dirlen);
  memcpy(buf + dirlen, tag, n);
  strcpy(buf + dirlen + n, ".msu");
  if(f_stat(buf, NULL) != FR_OK) {
    printf("msu pack gone (%s): the ROM's own\n", buf);
    return;
  }
  buf[dirlen + n] = 0;
  mp_arm(rom);
}
