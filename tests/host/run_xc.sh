#!/usr/bin/env bash
# Host test of the REAL src/xc.c (see xc_cli.c): the Link Play hook of the xc core at the load, at
# every session reset (written again when something undid it) and in the game loop's look, and the
# image a USB host may not write (xc_image_hit).  xc.c and the self-contained headers it includes are
# copied to build/xc; the hardware's headers are shim_xc/'s.  Built for both boards (the MK2P table is
# the Mk.II's alone).
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh   # ASAN_OPTIONS/UBSAN_OPTIONS + san_report(); see the file
B=build/xc
rm -rf "$B"; mkdir -p "$B"
for f in xc.c xc.h ff.h ffconf.h integer.h smc.h msu1.h crc32.h crc32.c scratch.h netblk.h link_abi.h memmap.h; do
  cp "../../src/$f" "$B/" || exit 1
done
rc=0
for b in MK2 MK3; do
  $CC -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-format -fsanitize=address,undefined -DCONFIG_$b -I shim_xc -I "$B" \
      xc_cli.c "$B/xc.c" "$B/crc32.c" -o "$B/xc_cli_$b" || exit 1
  out=$("./$B/xc_cli_$b" 2>&1); r=$?
  echo "$out" | grep -v "^XC: " | sed "s/^/[$b] /"
  if [ $r -ne 0 ] || san_report "$out"; then rc=1; fi
done
exit $rc
