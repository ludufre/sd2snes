/* sd2snes - small string/path helpers shared across the firmware */

#ifndef UTIL_H
#define UTIL_H

#include <stdint.h>
#include <stddef.h>

/* Bounded copy that ALWAYS terminates: at most dstsz-1 bytes of src plus the NUL.
 * dstsz == 0 touches nothing. Returns strlen(src) (the BSD contract), so `>= dstsz`
 * means it truncated. src MUST be NUL-terminated: unlike strncpy it is scanned to
 * its end even when dst fills up first.
 *
 * NOT a drop-in for every strncpy: strncpy pads the rest of dst with NULs, this does
 * not. Where the WHOLE buffer travels somewhere -- a struct blitted to the shared
 * BSRAM, a block pushed over USB, a buffer compared with memcmp -- that padding is
 * load-bearing; keep strncpy, or zero the buffer first. */
size_t strlcpy_nul(char *dst, const char *src, size_t dstsz);

/* Last path component: everything after the final '/', or the whole string when there
 * is none.  Callers that want the SLASH itself (to cut a directory prefix, to compare
 * parents) keep their own strrchr -- this returns the leaf only. */
const char *path_leaf(const char *path);

/* Length of a file name's stem: everything before its LAST '.', or the whole name when
 * there is none. */
size_t name_stem_len(const char *name);

/* MSU-1 alternative pack (msupackname.c, card overlay 2): does the folder `dir` belong to
 * the ROM whose stem is the first stem_len characters of `rom`?  Its name starts with that stem, case-insensitively (the
 * same prefix rule as the patches of a ROM), and it is not a dot folder.  Unlike a patch,
 * a folder named exactly the stem counts: there is no extension to tell the two apart and
 * nothing is ever exported under a folder's name.  1 = it does. */
int msupack_dir_matches(const char *dir, const char *rom, size_t stem_len);

/* What tells a pack apart from its ROM: `name` past the first stem_len characters, with
 * the separators that follow a stem ("_ - . ( " and space) skipped.  A name that is
 * nothing but the stem (and separators) gives the whole name back, so a row is never
 * empty.  Points INTO name. */
const char *msupack_label(const char *name, size_t stem_len);

#endif
