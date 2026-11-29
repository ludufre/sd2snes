#!/usr/bin/env bash
# Conformance test for THE bucket rule of the two-letter SD layout (firmware 2.15+).
#
# WHY THIS EXISTS: the rule is implemented twice -- here in the firmware (which READS the paths)
# and in the Web Manager's core/sd-layout.ts (which WRITES them). If the two ever disagree the
# device looks in a different directory than the Manager created, and the user sees saves, cheats
# and covers "disappear". The Manager's vitest spec uses the SAME case table as bucket_cli.c.
#
# path_bucket2/path_asset are pure string functions, so rather than shim the whole of fileops.c
# (FATFS, f_mount, ...) this extracts just those two from the REAL source at build time -- same
# spirit as run.sh copying patch.c into build/. They are never duplicated.  The save slots' names
# (saves_path, memory.c) are a third mirror, of the Manager's saveSlotPath: same table there.
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh   # ASAN_OPTIONS/UBSAN_OPTIONS + san_report(); see the file
mkdir -p build

awk '/^void path_bucket2/{p=1} /^\/\* mkdir -p of the directory portion/{p=0} p' \
    ../../src/fileops.c > build/bucket_under_test.c
if ! grep -q "^int path_asset" build/bucket_under_test.c; then
  echo "!! extraction failed -- did path_bucket2/path_asset move or get renamed in fileops.c?" >&2
  exit 1
fi
printf '#include <string.h>\n' | cat - build/bucket_under_test.c > build/.t && mv build/.t build/bucket_under_test.c
# the save slots' names (memory.c): srm_slot_ext() and saves_path(), pure string functions over
# path_asset, extracted the same way, with the four constants they name
{
  printf '#include <stdint.h>\n#include <stddef.h>\n#include <string.h>\n'
  grep -E '^#define (SAVE_BASEDIR|SAVES_KIND_SRM|SRM_SLOT_LP) ' ../../src/memory.h
  grep -E '^#define SS_BASEDIR ' ../../src/savestate.h
  echo 'int path_asset(char *buf, int buflen, const char *root, const char *src, const char *ext);'
  awk '/^void srm_slot_ext\(/{p=1} p{print} p&&/^}/{p=0}' ../../src/memory.c
  awk '/^int saves_path\(/{p=1} p{print} p&&/^}/{p=0}' ../../src/memory.c
} > build/slots_under_test.c
if ! grep -q "^int saves_path" build/slots_under_test.c || ! grep -q "^void srm_slot_ext" build/slots_under_test.c; then
  echo "!! extraction failed -- did saves_path/srm_slot_ext move or get renamed in memory.c?" >&2
  exit 1
fi

# twice: as the Mk.III builds it, and with CONFIG_FDS as the Mk.II does (the fds/ namespace, config-mk2)
rc=0
for fds in "" -DCONFIG_FDS; do
  $CC -O1 -Wall -Wextra $fds -fsanitize=address,undefined \
      bucket_cli.c build/bucket_under_test.c build/slots_under_test.c -o build/bucket_cli || exit 1
  ./build/bucket_cli || rc=1
done
exit $rc
