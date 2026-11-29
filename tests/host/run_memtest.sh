#!/usr/bin/env bash
# Host test of what the memory test leaves behind: the card module memtest.bin (src/modules/memtest/mtmod.c,
# linked in as the host builds of the firmware do, -DMODULE_HOST_LINKED) over a fake 16 MB PSRAM and 512 KB SRAM.
# A sweep has to leave bank $FF zero but its result block, and call the firmware's half once, after that; a run
# without a sweep has to leave everything above the ROM area alone.  See memtest_cli.c.  ASan + UBSan.
set -u
export LC_ALL=C
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh
B=build/memtest
S=../../src
mkdir -p "$B"
rm -rf "$B"/*
for f in ff.h ffconf.h module.h link_abi.h memmap.h memtest.h; do cp "$S/$f" "$B/$f" || exit 1; done
cp "$S/modules/memtest/mtmod.c" "$B/" || exit 1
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
$CC -O1 -g -std=c99 -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined -DMODULE_HOST_LINKED -I "$B" \
    memtest_cli.c "$B/mtmod.c" -o "$B/memtest_cli" 2> "$B/cc.log" || { cat "$B/cc.log"; exit 1; }
grep -q "warning" "$B/cc.log" && { cat "$B/cc.log"; exit 1; }

fail=0
for chips in 1 2; do
  for c in clean badcell wirefail nocore; do
    "./$B/memtest_cli" "$c" "$chips" || fail=1
  done
done
[ $fail = 0 ] && echo "memtest: all ok"
exit $fail
