#!/usr/bin/env bash
# Host test of the search on the card's ROM index: the card module romidx.bin (src/modules/romidx/rixmod.c, linked
# in as the host builds of the firmware do, -DMODULE_HOST_LINKED) over the reader src/romidx_rd.c, on indexes that
# gen_rix.py writes in the layout of src/romidx_fmt.h (a master and its parts).  See romidx_cli.c for the fake firmware.  ASan + UBSan.
set -u
export LC_ALL=C
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh
B=build/romidx
S=../../src
mkdir -p "$B"
rm -rf "$B"/*
for f in ff.h ffconf.h module.h link_abi.h memmap.h romsrch.h romidx_fmt.h romidx_rd.c romidx_rd.h; do cp "$S/$f" "$B/$f" || exit 1; done
cp "$S/modules/romidx/rixmod.c" "$B/" || exit 1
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
    romidx_cli.c "$B/rixmod.c" "$B/romidx_rd.c" -o "$B/romidx_cli" 2> "$B/cc.log" || { cat "$B/cc.log"; exit 1; }
grep -q "warning" "$B/cc.log" && { cat "$B/cc.log"; exit 1; }

fail=0
R="$B/card"
mkdir -p "$R/sd2snes" "$R/SNES/RPG" "$R/GB"
touch "$R/Root Game.sfc" "$R/SNES/RPG/Star Saga_II (Europe).smc" "$R/GB/Pocket Monster.gb"
LIST="$B/list.txt"
{
  printf '/Root Game.sfc\t1048576\n'
  printf '/SNES/RPG/Pok\351mon Quest (USA).sfc\t2097664\tA1B2C3D4\n'
  printf '/SNES/RPG/Star Saga_II (Europe).smc\t1048576\n'
  printf '/GB/Pocket Monster.gb\t524288\n'
  printf '/SNES/Gone Away.sfc\t524288\n'
  printf '/SNES/%s.sfc\t524288\n' "A Very Long Name That Does Not Fit In The Row Of The Menu At All (USA) (Rev 1)"
  printf '/SNES/sfc lookalike.nes\t40976\n'
} > "$LIST"
python3 gen_rix.py "$R/sd2snes/romindex.rix" < "$LIST" 2> /dev/null || exit 1
run() { ASAN_OPTIONS="$ASAN_OPTIONS" "./$B/romidx_cli" "$R" "$@" 2>&1; }
expect() {   # expect NAME PATTERN OUTPUT
  if ! printf '%s\n' "$3" | grep -qF -- "$2"; then echo "FAIL $1: no '$2' in:"; printf '%s\n' "$3"; fail=1; fi
}
reject() {
  if printf '%s\n' "$3" | grep -qF -- "$2"; then echo "FAIL $1: '$2' in:"; printf '%s\n' "$3"; fail=1; fi
}

o=$(run info); expect info "state IDLE gen 7 built 1763856000 files 7 dirs 4 hflags 1" "$o"
# the fold: an accented letter is its base letter, any case, '_' is a blank
o=$(run search "POKEMON"); expect fold "row Pok$(printf '\351')mon Quest (USA).sfc | /SNES/RPG | /SNES/RPG/Pok$(printf '\351')mon Quest (USA).sfc | con 1 leaf 10 size 2097664" "$o"
expect fold "state DONE count 1 flags 0 pct 100" "$o"
o=$(run search "saga ii"); expect underscore "Star Saga_II (Europe).smc" "$o"; expect underscore "count 1 " "$o"
# every word, any order
o=$(run search "quest pok"); expect words "count 1 " "$o"
o=$(run search "quest star"); expect words2 "count 0 " "$o"
# the extension is not part of the name
o=$(run search "sfc"); expect ext "row sfc lookalike.nes" "$o"; expect ext "count 1 " "$o"
# the root: "/<name>", the description "/"
o=$(run search "root"); expect root "row Root Game.sfc | / | /Root Game.sfc | con 1 leaf 1 " "$o"
# a long name: cut with the ellipsis at 46 columns
o=$(run search "very long"); expect cut "row A Very Long Name That Does Not Fit In The Ro$(printf '\177\200') |" "$o"
# the consoles' mask: bit 6 = RIX_C_GB
o=$(run search "po" 64); expect mask "row Pocket Monster.gb" "$o"; expect mask "count 1 " "$o"
o=$(run search ""); expect all "count 7 " "$o"
# PICK: a file on the card -> its folder and name; one that is not there any more -> GONE
o=$(run pick "star saga" 0); expect pick "pick 1 dir \"/SNES/RPG\" file \"Star Saga_II (Europe).smc\"" "$o"
o=$(run pick "root" 0); expect pickroot "pick 1 dir \"/\" file \"Root Game.sfc\"" "$o"
o=$(run pick "gone" 0); expect gone "pick 2 " "$o"
o=$(run pick "gone" 3); expect badidx "pick 3 " "$o"
# an index of minor 1 with a quick key in every record (romidx_fmt.h THE QUICK KEY): the search reads it as before,
# the same rows for the same words (the module never decides with RIX_E_CRC or the minor)
keyless=""
for q in POKEMON "saga ii" sfc root "very long" ""; do keyless="$keyless$(run search "$q" | grep -v '^reads')"; done
python3 gen_rix.py "$R/sd2snes/romindex.rix" --keys < "$LIST" 2> /dev/null || exit 1
[ "$(od -An -tu1 -j5 -N1 "$R/sd2snes/romindex.rix" | tr -d ' ')" = 1 ] || { echo "FAIL keys: the master's minor is not 1"; fail=1; }
o=$(run info); expect keys "state IDLE gen 7 built 1763856000 files 7 dirs 4 hflags 1" "$o"
keyed=""
for q in POKEMON "saga ii" sfc root "very long" ""; do keyed="$keyed$(run search "$q" | grep -v '^reads')"; done
[ -n "$keyless" ] && [ "$keyed" = "$keyless" ] || { echo "FAIL keys: other rows with the keys"; printf '%s\n' "$keyed"; fail=1; }
o=$(run pick "star saga" 0); expect keyspick "pick 1 dir \"/SNES/RPG\" file \"Star Saga_II (Europe).smc\"" "$o"
python3 gen_rix.py "$R/sd2snes/romindex.rix" < "$LIST" 2> /dev/null || exit 1
# more than RIXS_MAX matches: 120 rows and the flag
python3 - "$B/many.txt" <<'EOT'
import sys
open(sys.argv[1], "w").write("".join(f"/Many/Game {i:03d}.sfc\t524288\n" for i in range(130)))
EOT
python3 gen_rix.py "$R/sd2snes/romindex.rix" < "$B/many.txt" 2> /dev/null || exit 1
o=$(run search "game"); expect max "state DONE count 120 flags 1 pct 100" "$o"; expect max "row Game 119.sfc" "$o"
reject max "row Game 120.sfc" "$o"
# the index in parts (a small budget: a few files a part): the rows in name order across the parts
python3 - "$B/parts.txt" <<'EOT'
import sys
open(sys.argv[1], "w").write("".join(f"/P{(i * 37) % 130 // 10}/Game {(i * 37) % 130:03d}.sfc\t524288\n" for i in range(130)))
EOT
python3 gen_rix.py "$R/sd2snes/romindex.rix" --budget 400 < "$B/parts.txt" 2> "$B/gen.log" || exit 1
grep -q "in 1[0-9] part" "$B/gen.log" || { echo "FAIL parts: $(cat "$B/gen.log")"; fail=1; }
o=$(run search "game"); expect parts "state DONE count 120 flags 1 pct 100" "$o"
rows=$(printf '%s\n' "$o" | sed -n 's/^row \(Game [0-9]*\.sfc\) .*/\1/p' | tr '\n' ',')
want=$(python3 -c 'print("".join(f"Game {i:03d}.sfc," for i in range(120)))')
[ "$rows" = "$want" ] || { echo "FAIL parts order: $rows"; fail=1; }
o=$(run search "game 12"); expect parts2 "state DONE count 12 flags 0 pct 100" "$o"
o=$(run pick "game 12" 3); expect partspick "pick 2 " "$o"
# a part missing, or of another generation: not this index (BAD), never a search that stops half way as done
python3 gen_rix.py "$R/sd2snes/romindex.rix" --budget 400 --drop-part 3 < "$B/parts.txt" 2> /dev/null || exit 1
o=$(run search "game"); expect droppart "state BAD count 0 " "$o"
python3 gen_rix.py "$R/sd2snes/romindex.rix" --budget 400 --part-gen 5 < "$B/parts.txt" 2> /dev/null || exit 1
o=$(run search "game"); expect partgen "state BAD count 0 " "$o"
# not sorted: the walk's order, every match all the same
python3 gen_rix.py "$R/sd2snes/romindex.rix" --unsorted < "$LIST" 2> /dev/null || exit 1
o=$(run search "o"); expect unsorted "state DONE count 7 " "$o"
# a damaged header, a file cut short, no file
python3 gen_rix.py "$R/sd2snes/romindex.rix" --bad-hcrc < "$LIST" 2> /dev/null || exit 1
o=$(run info); expect badcrc "state BAD " "$o"
o=$(run search "o"); expect badcrc2 "state BAD count 0 " "$o"
python3 gen_rix.py "$R/sd2snes/romindex.rix" --truncate 1500 < "$LIST" 2> /dev/null || exit 1
o=$(run search "o"); reject trunc "state DONE" "$o"; reject trunc "state BUSY" "$o"
rm -f "$R/sd2snes/romindex.rix"
o=$(run info); expect noindex "state NOINDEX gen 0" "$o"
o=$(run search "x"); expect noindex2 "state NOINDEX count 0 " "$o"
# a big index: 10,000 ROMs in 500 folders; reads stay a few per sector
python3 - "$B/big.txt" <<'EOT'
import sys, random
random.seed(5)
w = ["Super", "Mega", "Quest", "Racing", "Dragon", "Star", "Pocket", "Fighter", "Island", "Legend", "World"]
open(sys.argv[1], "w").write("".join(
    f"/Lib/F{i % 500:03d}/{' '.join(random.choice(w) for _ in range(3))} {i} (USA).sfc\t{524288 * (1 + i % 8)}\n"
    for i in range(10000)))
EOT
python3 gen_rix.py "$R/sd2snes/romindex.rix" < "$B/big.txt" 2> /dev/null || exit 1
o=$(run search "zzz"); expect big "state DONE count 0 flags 0 pct 100" "$o"
o=$(run search "dragon island legend"); expect big2 "state DONE" "$o"
echo "$o" | grep '^reads'
[ $fail = 0 ] && echo "romidx: all ok"
exit $fail
