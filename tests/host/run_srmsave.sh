#!/usr/bin/env bash
# Power cut during a battery save: the REAL save_sram_mode + sram_to_file (src/memory.c) and
# file_close_size (src/fileops.c), extracted by name, over the REAL FatFs (src/ff.c) on a RAM
# disk formatted by FatFs itself, reading a fake PSRAM (shim_srmsave/srm_shim.h).  For every
# point at which the card can stop taking writes, the old FA_CREATE_ALWAYS save must be seen
# losing the file and the in-place one must always leave a whole .srm (srmsave_cli.c).
#
# Host build quirks (as in run_fileops.sh): integer.h at the MCU widths, _WORD_ACCESS off,
# and _USE_MKFS on in the build copy of ffconf.h.
#
# SRM_MUTANT=<name> applies one deliberate defect; the suite must FAIL on each (bottom).
set -u
SELF="$(cd "$(dirname "$0")" && pwd)/$(basename "$0")"   # the mutant runs below re-invoke it after the cd
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh
B="${SRM_BUILD:-build/srmsave}"
mkdir -p "$B"
find "$B" -type f -delete

S=../../src
for f in ff.c ff.h ffconf.h diskio.h; do cp "$S/$f" "$B/$f" || exit 1; done
sed 's|"\.\./ff\.h"|"ff.h"|' "$S/ccsbcs.c" > "$B/ccsbcs.c"
sed -i.bak 's/^#define _WORD_ACCESS[[:space:]]*1/#define _WORD_ACCESS 0/; s/^#define[[:space:]]*_USE_MKFS[[:space:]]*0/#define _USE_MKFS 1/' "$B/ffconf.h"
grep -q '^#define _WORD_ACCESS 0' "$B/ffconf.h" && grep -q '^#define _USE_MKFS 1' "$B/ffconf.h" \
  || { echo "!! could not patch the ffconf.h copy" >&2; exit 1; }
cat > "$B/integer.h" <<'EOT'
/* host: FatFs' integer types at their MCU widths */
#ifndef _INTEGER
#define _INTEGER
#include <stdint.h>
typedef int INT;
typedef unsigned int UINT;
typedef char CHAR;
typedef unsigned char UCHAR;
typedef unsigned char BYTE;
typedef short SHORT;
typedef unsigned short USHORT;
typedef unsigned short WORD;
typedef unsigned short WCHAR;
typedef int32_t LONG;
typedef uint32_t ULONG;
typedef uint32_t DWORD;
#endif
EOT

# the save modes in the shim are the firmware's
for m in SAVE_NEW SAVE_INPLACE; do
  a=$(awk -v m=$m '$1=="#define" && $2==m {print $3}' "$S/memory.h")
  b=$(awk -v m=$m '$1=="#define" && $2==m {print $3}' shim_srmsave/srm_shim.h)
  [ -n "$a" ] && [ "$a" = "$b" ] || { echo "!! $m: memory.h '$a' vs shim '$b'" >&2; exit 1; }
done

U="$B/save_under_test.c"
{
  printf '#include "srm_shim.h"\n'
  printf 'static int sram_to_file(uint32_t base_addr, uint32_t sram_size);\n'
  awk '/^int save_sram_mode\(/{p=1} p{print} p&&/^}/{exit}' "$S/memory.c"
  awk '/^static int sram_to_file\(uint32_t base_addr, uint32_t sram_size\) \{/{p=1} p{print} p&&/^}/{exit}' "$S/memory.c"
  awk '/^void file_close_size\(/{p=1} p{print} p&&/^}/{exit}' "$S/fileops.c"
} > "$U"
for fn in "int save_sram_mode(" "static int sram_to_file(uint32_t base_addr, uint32_t sram_size) {" "void file_close_size("; do
  grep -qF "$fn" "$U" || { echo "!! extraction failed: $fn -- did it move or get renamed?" >&2; exit 1; }
done

case "${SRM_MUTANT:-}" in
  "") ;;
  createalways) perl -0pi -e 's/file_open\(filename, mode \| FA_WRITE\);/file_open(filename, FA_CREATE_ALWAYS | FA_WRITE);/' "$U" ;;
  nocut)        perl -0pi -e 's/if\(!r && f_size\(&file_handle\) > size\)/if(0)/' "$U" ;;
  *) echo "unknown mutant $SRM_MUTANT" >&2; exit 2 ;;
esac
if [ -n "${SRM_MUTANT:-}" ] && ! grep -q 'FA_CREATE_ALWAYS | FA_WRITE\|if(0)' "$U"; then
  echo "mutant $SRM_MUTANT did not change the source" >&2; exit 2
fi

$CC -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -fsanitize=address,undefined \
    -I "$B" -I shim_srmsave -I shim_fileops -I "$S" \
    srmsave_cli.c "$U" "$B/ff.c" "$B/ccsbcs.c" hexup_shim.c -o "$B/srmsave_cli" 2> "$B/cc.log" || { cat "$B/cc.log"; exit 1; }
grep -v "ff.c\|ccsbcs.c" "$B/cc.log" | grep -q "warning" && { cat "$B/cc.log"; exit 1; }

if [ -n "${SRM_MUTANT:-}" ]; then exec "./$B/srmsave_cli"; fi
"./$B/srmsave_cli" || exit 1
rc=0
for m in createalways nocut; do
  out=$(SRM_MUTANT=$m SRM_BUILD="$B-mut" bash "$SELF" 2>&1); r=$?
  # killed = the suite ran and reported a FAIL; one that does not build proves nothing
  if [ $r -eq 0 ]; then echo "SURVIVED: mutant $m"; rc=1
  elif printf '%s\n' "$out" | grep -q 'FAIL line'; then echo "killed:   mutant $m"
  else echo "INVALID:  mutant $m"; printf '%s\n' "$out" | tail -5; rc=1; fi
done
exit $rc

# Mutants (each must FAIL): createalways (the battery save truncates first again), nocut (a
# longer old file keeps its tail)
