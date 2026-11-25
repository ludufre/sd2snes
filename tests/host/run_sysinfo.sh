#!/usr/bin/env bash
# The System Information block (src/sysinfo.c), its SD access time measurement
# (src/lpc175x/sdtacc.c) and the Super Game Boy BIOS check (src/sgbbios.c), all REAL, over the shims of shim_sysinfo/: see sysinfo_cli.c and sgbbios_cli.c for the cases.
# The two sources are copied into the build folder first, so that their quoted includes find the
# shims before the firmware's own headers next to them (sysinfo.h, cfg.h, memmap.h, netblk.h and
# msu1.h stay the real ones, through -I src).
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh
B=build/sysinfo
mkdir -p "$B"
rm -rf "$B"/*
S=../../src
cp "$S/sysinfo.c" "$S/sgbbios.c" "$S/lpc175x/sdtacc.c" "$B/" || exit 1
FLAGS="-O1 -g -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined -I $B -I shim_sysinfo -I $S"
$CC $FLAGS sysinfo_cli.c "$B/sysinfo.c" -o "$B/sysinfo_cli" 2> "$B/cc.log" || { cat "$B/cc.log"; exit 1; }
$CC $FLAGS sgbbios_cli.c "$B/sgbbios.c" -o "$B/sgbbios_cli" 2>> "$B/cc.log" || { cat "$B/cc.log"; exit 1; }
$CC $FLAGS -Wno-sign-compare sdtacc_cli.c "$B/sdtacc.c" -o "$B/sdtacc_cli" 2>> "$B/cc.log" || { cat "$B/cc.log"; exit 1; }
grep -q "warning" "$B/cc.log" && { cat "$B/cc.log"; exit 1; }
"./$B/sysinfo_cli" || exit 1
"./$B/sdtacc_cli" || exit 1
exec "./$B/sgbbios_cli"
