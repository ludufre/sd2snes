/* The edits of the Recents / Favorites lists and of autoboot.cfg that only a menu action
   makes (remove an entry, set the autoboot ROM): card overlay code (see ovl.h).  The list
   reads, the dump, the add that a launch and a USB boot make and the validity pass stay
   resident in cfg.c, with the stream-rewrite helpers this file shares. */
#include <string.h>
#include "config.h"
#include "ff.h"
#include "fileops.h"
#include "cfg.h"
#include "cfglist.h"
#include "util.h"

int cfg_remove_listed_game(const uint8_t *listfilename, uint8_t index_to_remove) {
  int cap = listed_game_cap(listfilename);
  int index = 0, written = 0;
  TCHAR entry[256];
  TCHAR tmppath[80];
  FIL dst;

  /* Stream all valid entries except the one at file index `index_to_remove`
     (the caller already mapped any displayed/sorted position to the file index
     via listed_game_resolve_index) into a temp file, then swap it in.  Garbage
     entries are dropped (self-heal). */
  listed_game_tmp_path(listfilename, tmppath, sizeof(tmppath));
  if(f_open(&dst, tmppath, FA_CREATE_ALWAYS | FA_WRITE) != FR_OK) return -1;
  file_open(listfilename, FA_READ);
  if(file_status != FILE_ERR) {
    while(written < cap) {
      f_gets(entry, 255, &file_handle);
      if(*entry == 0) break;
      if(*entry != '/') continue;                 /* skip garbage */
      if(index++ == index_to_remove) continue;    /* drop the entry being removed */
      f_puts(entry, &dst);
      f_putc(0, &dst);
      written++;
    }
  }
  file_close();
  return listed_game_commit(listfilename, tmppath, &dst);
}

int cfg_set_autoboot_rom(const uint8_t *fn) {
  int err = 0;
  TCHAR fqfn[256];
  fqfn[0] = 0;
  if(fn[0] != '/') {
    strlcpy_nul(fqfn, (const char*)file_path, sizeof(fqfn));
  }
  strncat(fqfn, (const char*)fn, 256 - strlen(fqfn) - 1);
  file_open(AUTOBOOT_FILE, FA_CREATE_ALWAYS | FA_WRITE);
  err = f_puts((const TCHAR*)fqfn, &file_handle);
  err |= (f_putc(0, &file_handle) == EOF) ? 1 : 0;
  file_close();
  return err;
}

