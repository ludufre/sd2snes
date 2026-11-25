/* sd2snes - the MSU-1 pack list's folder rule (msupack.c), on its own because it is pure:
 * tests/host/run_strutil.sh compiles it straight from src/ with strutil.c, and the firmware
 * builds it into card overlay 2 with its only caller.  Declared in util.h. */

#include <stddef.h>
#include "util.h"

int msupack_dir_matches(const char *dir, const char *rom, size_t stem_len) {
  size_t i;
  if(!stem_len || dir[0] == '.') return 0;
  for(i = 0; i < stem_len; i++) {
    char a = dir[i], b = rom[i];
    if(!a) return 0;                     /* shorter than the stem */
    if(a >= 'a' && a <= 'z') a -= 32;
    if(b >= 'a' && b <= 'z') b -= 32;
    if(a != b) return 0;
  }
  return 1;
}
