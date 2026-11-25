#!/usr/bin/env bash
# Decision test for the chunked autosave + reset flush of the slotted BS Memory Pack and
# the Sufami Turbo Slot B battery (src/savetrack.h; see savetrack_cli.c).
# savetrack.h is dependency-free, so it compiles straight from src/.
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh   # ASAN_OPTIONS/UBSAN_OPTIONS + san_report(); see the file
mkdir -p build

$CC -O1 -Wall -Wextra -fsanitize=address,undefined -I ../../src \
    savetrack_cli.c -o build/savetrack_cli || exit 1
exec ./build/savetrack_cli
