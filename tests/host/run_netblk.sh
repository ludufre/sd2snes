#!/usr/bin/env bash
# Host test of the REAL src/netblk.c (see netblk_cli.c): the Link Play map of the core a load
# configured (lp_core_now / linkplay_core, map 3's unlock and XCCRC), NB_CAP2_LPGSU (nb_caps) and NB_CAP2_PAL (nb_cap2_pal,
# netblk_pal_refresh, netblk_room_game, netblk_wifi_req).  netblk.c and the self-contained headers it
# includes are copied to build/netblk so that their own includes resolve there or in shim_netblk/
# (the hardware's headers: config.h, memory.h, fpga_spi.h, fileops.h, timer.h...), never next to the
# real sources.  Built for both boards: lp_core_now's list and nb_caps differ.
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh   # ASAN_OPTIONS/UBSAN_OPTIONS + san_report(); see the file
B=build/netblk
rm -rf "$B"; mkdir -p "$B"
for f in netblk.h linkplay.h link_abi.h sdk_abi.h sdkgate.h memmap.h crc32.h crc32.c smc.h sgb.h snes.h cfg.h cic.h fpga.h radio.h msu1.h util.h xc.h; do
  cp "../../src/$f" "$B/" || exit 1
done
cp ../../src/netblk.c "$B/netblk_under_test.c" || exit 1
rc=0
for b in MK2 MK3; do
  $CC -O1 -g -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined -DCONFIG_$b -I shim_netblk -I "$B" \
      netblk_cli.c "$B/netblk_under_test.c" "$B/crc32.c" -o "$B/netblk_cli_$b" || exit 1
  out=$("./$B/netblk_cli_$b" 2>&1); r=$?
  echo "$out"
  if [ $r -ne 0 ] || san_report "$out"; then rc=1; fi
done
exit $rc
