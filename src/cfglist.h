#ifndef CFGLIST_H
#define CFGLIST_H
/* The stream-rewrite helpers of the Recents / Favorites list functions (cfg.c), shared with
   the menu-only edits in cfglist.c.  Needs ff.h. */
#include <stdint.h>
#include <stddef.h>
int listed_game_cap(const uint8_t *listfilename);
void listed_game_tmp_path(const uint8_t *listfilename, TCHAR *out, size_t outsz);
int listed_game_commit(const uint8_t *listfilename, const TCHAR *tmppath, FIL *dst);
#endif
