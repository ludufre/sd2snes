#!/usr/bin/env bash
# Host test of src/fds_disco.c (the FDS disk side stretched for the drive, and back for the save), compiled from the
# REAL source twice: through fds_io_t (the session module fdsdisk.bin) and with FDS_IO_FIXED (card overlay 7).
# Synthetic sides only (fds_cli.c, fdsmod_cli.c): no BIOS, no game.  Then the disk save module on a fake api.  src/fds_disco.c needs only the C library.
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh   # ASAN_OPTIONS/UBSAN_OPTIONS + san_report(); see the file
mkdir -p build
rc=0
for mode in ptr fixed; do
  def=; [ $mode = fixed ] && def=-DFDS_IO_FIXED
  $CC -O1 -Wall -Wextra $def -fsanitize=address,undefined -I ../../src \
      fds_cli.c ../../src/fds_disco.c -o build/fds_cli_$mode || exit 1
  ./build/fds_cli_$mode || rc=1
done
# the session module itself (src/modules/fdsdisk/fdsmod.c, the disk save) on a fake api: fdsmod_cli.c
$CC -O1 -Wall -Wextra -DMODULE_HOST_LINKED -fsanitize=address,undefined -I ../../src \
    fdsmod_cli.c ../../src/modules/fdsdisk/fdsmod.c ../../src/fds_disco.c -o build/fdsmod_cli || exit 1
./build/fdsmod_cli || rc=1
# ... and three mutants of it that the test has to catch: no save from the game loop, no wait for a still
# stamp, no save from the reset flush
i=0
while IFS= read -r m; do
  i=$((i + 1))
  sed "$m" ../../src/modules/fdsdisk/fdsmod.c > build/fdsmod_mut.c
  if cmp -s build/fdsmod_mut.c ../../src/modules/fdsdisk/fdsmod.c; then echo "FAIL mutant $i no longer applies: $m"; rc=1; continue; fi
  $CC -O1 -DMODULE_HOST_LINKED -I ../../src fdsmod_cli.c build/fdsmod_mut.c ../../src/fds_disco.c \
      -o build/fdsmod_mut 2>/dev/null || { echo "FAIL mutant $i does not build"; rc=1; continue; }
  if ./build/fdsmod_mut >/dev/null; then echo "FAIL mutant $i survived: $m"; rc=1; else echo "mutant $i killed"; fi
done <<'EOM'
s/if(fd_save_by(m, 1)) m->saved = v;/if(0 \&\& fd_save_by(m, 1)) m->saved = v;/
s/>= (int32_t)FDS_T(FDSMK2_QUIET_MS)/>= 0/
s/if(v != m->saved \&\& fd_save_by(m, 2))/if(0)/
EOM
exit $rc
