#!/usr/bin/env bash
# Decision test for the slotted BS Memory Pack erase (src/bserase.h): block 15 vs chip erase,
# and the fallback to the whole pack on a core that can't tell (see bserase_cli.c).
# bserase.h is dependency-free, so it compiles straight from src/.
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh   # ASAN_OPTIONS/UBSAN_OPTIONS + san_report(); see the file
mkdir -p build

$CC -O1 -Wall -Wextra -fsanitize=address,undefined -I ../../src \
    bserase_cli.c -o build/bserase_cli || exit 1
exec ./build/bserase_cli
