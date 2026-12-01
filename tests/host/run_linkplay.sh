#!/usr/bin/env bash
# Decision test for the Link Play mode a USB host arms (src/linkplay.h, the LPARM block of
# src/netblk.h; see linkplay_cli.c).  Both headers are dependency-free and compile straight
# from src/; the firmware's own crc32.c is built from a copy, as run_crc32.sh does (its
# config.h is the shim's).
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh   # ASAN_OPTIONS/UBSAN_OPTIONS + san_report(); see the file
B=build/linkplay
mkdir -p "$B"
cp ../../src/crc32.c ../../src/crc32.h ../../src/linkplay.h ../../src/netblk.h ../../src/link_abi.h ../../src/memmap.h ../../src/xc.h "$B/" || exit 1
$CC -O1 -Wall -Wextra -fsanitize=address,undefined -I "$B" -I shim_fileops \
    linkplay_cli.c "$B/crc32.c" -o "$B/linkplay_cli" || exit 1
exec "./$B/linkplay_cli"
