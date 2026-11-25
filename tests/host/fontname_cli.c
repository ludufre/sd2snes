/* Host CLI for src/fontname.c (run_fontname.sh): one case per stdin line, one answer per line.
 *
 *   cp  <hex bytes of the name, FatFs's code page>  <cap>  ->  <hex out> <len>
 *   lfn <hex UTF-16 units, 4 digits each>           <cap>  ->  <hex out> <len> <changed> <unknown>
 *
 * dst is a heap block of exactly cap bytes, so ASan owns the bound; "-" is an empty name. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "fontname.h"

static void hexout(const uint8_t *b, int n) {
  if(!n) printf("-");
  for(int i = 0; i < n; i++) printf("%02x", b[i]);
}

int main(void) {
  char line[4096], mode[8], hex[2048];
  int cap;
  while(fgets(line, sizeof line, stdin)) {
    if(sscanf(line, "%7s %2047s %d", mode, hex, &cap) != 3 || cap < 1) {
      fprintf(stderr, "bad line: %s", line);
      return 2;
    }
    size_t hl = strcmp(hex, "-") ? strlen(hex) : 0;
    uint8_t *dst = malloc((size_t)cap);
    if(!strcmp(mode, "cp")) {
      char *src = malloc(hl / 2 + 1);
      for(size_t i = 0; i < hl / 2; i++) { unsigned v; sscanf(hex + 2 * i, "%2x", &v); src[i] = (char)v; }
      src[hl / 2] = 0;
      int n = fontname_cp(dst, cap, src);
      hexout(dst, n);
      printf(" %d %d\n", n, fontname_plain(src));
      if(dst[n] != 0) { fprintf(stderr, "no NUL at dst[%d]\n", n); return 3; }
      free(src);
    } else if(!strcmp(mode, "lfn")) {
      uint16_t *src = malloc((hl / 4 + 1) * sizeof(uint16_t));
      for(size_t i = 0; i < hl / 4; i++) { unsigned v; sscanf(hex + 4 * i, "%4x", &v); src[i] = (uint16_t)v; }
      src[hl / 4] = 0;
      int changed, unknown;
      int n = fontname_lfn(dst, cap, src, &changed, &unknown);
      hexout(dst, n);
      printf(" %d %d %d\n", n, changed, unknown);
      if(dst[n] != 0) { fprintf(stderr, "no NUL at dst[%d]\n", n); return 3; }
      free(src);
    } else {
      fprintf(stderr, "bad mode %s\n", mode);
      return 2;
    }
    free(dst);
  }
  return 0;
}
