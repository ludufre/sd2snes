#!/usr/bin/env bash
# Conformance test for the USB server's file CRC (src/filecrc.c, the CRC opcode of usbinterface.c): the REAL
# filecrc.c and crc32.c over the REAL FatFs (src/ff.c + src/ccsbcs.c) on a RAM disk formatted by f_mkfs.  See
# filecrc_cli.c for the cases.  Build quirks as run_fileops.sh: FatFs' DWORD at its MCU width (integer.h),
# _WORD_ACCESS off (UBSan), and _USE_MKFS on in the build copy of ffconf.h (the firmware has no f_mkfs).
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh
B=build/filecrc
mkdir -p "$B"
rm -rf "$B"/*
S=../../src
for f in ff.c ff.h ffconf.h diskio.h filecrc.c filecrc.h crc32.c crc32.h; do cp "$S/$f" "$B/$f" || exit 1; done
sed 's|"\.\./ff\.h"|"ff.h"|' "$S/ccsbcs.c" > "$B/ccsbcs.c"
sed -i.bak -e 's/^#define _WORD_ACCESS[[:space:]]*1/#define _WORD_ACCESS 0/' \
           -e 's/^#define[[:space:]]*_USE_MKFS[[:space:]]*0/#define _USE_MKFS 1/' "$B/ffconf.h"
grep -q '^#define _WORD_ACCESS 0' "$B/ffconf.h" && grep -q '^#define _USE_MKFS 1' "$B/ffconf.h" \
  || { echo "!! could not set up ffconf.h" >&2; exit 1; }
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
$CC -O1 -g -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined \
    -I shim_filecrc -I "$B" -I shim_fileops -I "$S" \
    filecrc_cli.c "$B/filecrc.c" "$B/crc32.c" "$B/ff.c" "$B/ccsbcs.c" hexup_shim.c \
    -o "$B/filecrc_cli" 2> "$B/cc.log" || { cat "$B/cc.log"; exit 1; }
grep -v "ff.c\|ccsbcs.c" "$B/cc.log" | grep -q "warning" && { cat "$B/cc.log"; exit 1; }
exec "./$B/filecrc_cli"
