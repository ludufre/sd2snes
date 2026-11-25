#!/usr/bin/env bash
# Host gate for the Mk.II NES loader (src/nesmk2.c: iNES header check, mapper -> core, PRG/CHR
# staging), compiled against the REAL source with -DCONFIG_MK2 over a fake card and PSRAM
# (nesmk2_cli.c).  Copies go into build/nesmk2/ so the shim headers win over the REAL firmware
# headers that sit next to src/nesmk2.c (quoted #includes search the including file's directory
# first); the headers the test means to exercise (nes.h, nesmk2.h, nesave.h) are copied too.
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh
B=build/nesmk2
mkdir -p "$B"
find "$B" -type f -delete
for f in nesmk2.c nes.h nesmk2.h nesave.h psram_io.h util.h; do cp "../../src/$f" "$B/$f" || exit 1; done
$CC -O1 -Wall -Wextra -fsanitize=address,undefined -I shim_nesmk2 -I "$B" \
    nesmk2_cli.c "$B/nesmk2.c" ../../src/strutil.c -o "$B/nesmk2_cli" || exit 1
"$B/nesmk2_cli"
