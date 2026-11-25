#!/usr/bin/env bash
# Conformance test for src/fontname.c: a card name (FatFs's CP1252 bytes, or its UTF-16 long name)
# as the menu's font shows it.  Built against the REAL pieces it leans on:
#   - FatFs's code page table and ff_convert (src/ccsbcs.c, with src/ffconf.h's _CODE_PAGE);
#   - the Ficha's code point -> font table (gi_font_latin1 / gi_font_cyrillic / gi_fb_*,
#     gi_cp_emit, gameinfo_font_cp), pulled out of src/gameinfo.c the way run_bucket.sh pulls
#     path_bucket2 out of fileops.c;
# and checked against the menu generator's own table (snes/utils/build_const.py ENCODE = ACCENTS +
# HOMOGLYPHS), which is what the font draws.  Every case runs with a heap block of exactly cap
# bytes under ASan/UBSan.
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh
B=build/fontname
mkdir -p "$B"
S=../../src
for f in ff.h ffconf.h fontname.c fontname.h; do cp "$S/$f" "$B/$f" || exit 1; done
sed 's|"\.\./ff\.h"|"ff.h"|' "$S/ccsbcs.c" > "$B/ccsbcs.c"
cat > "$B/integer.h" <<'EOF'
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
EOF
{
  printf '#include <stdint.h>\n#include <string.h>\n#define IN_AHBRAM\n'
  grep '^#define GI_CJK_MAX' "$S/gameinfo_int.h"
  awk '/^#define GI_FONT_LATIN1_BASE/{p=1} p; /^int gameinfo_font_cp/{q=1} q && /^}/{exit}' "$S/gameinfo.c"
} > "$B/gameinfo_table.c"
grep -q '^int gameinfo_font_cp' "$B/gameinfo_table.c" && grep -q 'gi_font_cyrillic\[' "$B/gameinfo_table.c" || {
  echo "!! extraction failed -- did the font tables or gameinfo_font_cp move in gameinfo.c?" >&2; exit 1; }

$CC -std=c99 -O1 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unknown-warning-option -Wno-unterminated-string-initialization -fsanitize=address,undefined -I "$B" \
    fontname_cli.c "$B/fontname.c" "$B/ccsbcs.c" "$B/gameinfo_table.c" -o "$B/cli" || exit 1

python3 - "$B/cli" <<'PY'
import subprocess, sys
sys.path.insert(0, "../../snes/utils")
import build_const as bc

cli = sys.argv[1]
cases = []          # (line, expected answer, what)

def h(bs):
    return bs.hex() if bs else "-"

def cp_case(raw, cap, out, what, plain=None):
    if plain is None:
        plain = int(all(b < 0x80 and b != 0x3b for b in raw))
    cases.append((f"cp {h(raw)} {cap}", f"{h(out)} {len(out)} {plain}", what))

def lfn_case(text, cap, out, changed, unknown, what, units=None):
    u = units if units is not None else text.encode("utf-16-be")
    cases.append((f"lfn {u.hex() if u else '-'} {cap}", f"{h(out)} {len(out)} {changed} {unknown}", what))

# 1. every character the font draws (ENCODE), on both roads: the long name, and CP1252 when it has it
for ch, code in sorted(bc.ENCODE.items()):
    lfn_case(ch, 4, bytes([code]), 1, 0, f"ENCODE {ch!r} from the long name")
    try:
        raw = ch.encode("cp1252")
    except UnicodeEncodeError:
        continue
    cp_case(raw, 4, bytes([code]), f"ENCODE {ch!r} from CP1252")

# 2. names
cafe = "Café.sfc"
cp_case(cafe.encode("cp1252"), 64, b"Caf" + bytes([bc.ENCODE["é"]]) + b".sfc", "Café from CP1252")
lfn_case(cafe, 64, b"Caf" + bytes([bc.ENCODE["é"]]) + b".sfc", 1, 0, "Café from the long name")
lfn_case("Café.sfc", 64, b"Cafe.sfc", 1, 0, "a decomposed accent (macOS NFD): the letter bare")
ru = "Игра"
lfn_case(ru, 64, bytes(bc.ENCODE[c] for c in ru), 4, 0, "Cyrillic, with homoglyphs")
lfn_case("ドラクエ", 64, b"????", 4, 4, "Japanese: no glyph, one '?' a character")
lfn_case("a;b", 64, b"a,b", 1, 0, "';' has no glyph: ','")
cp_case(b"a;b", 64, b"a,b", "';' has no glyph: ',' (CP1252)")
lfn_case("Æon", 64, b"AEon", 1, 0, "Æ spelled AE")
lfn_case("Æ", 2, b"", 1, 0, "AE does not fit cap 2: nothing, never half")
lfn_case("xÆ", 3, b"x", 1, 0, "AE does not fit after x at cap 3")
lfn_case("xÆ", 4, b"xAE", 1, 0, "AE fits at cap 4")
lfn_case("Mario…", 64, b"Mario...", 1, 0, "the ellipsis spelled ...")
lfn_case("", 8, b"", 0, 0, "an empty name")
lfn_case("\U0001F600x", 64, b"?x", 1, 1, "a character past U+FFFF (surrogate pair): one '?'",
         units="\U0001F600x".encode("utf-16-be"))
lfn_case("", 64, b"?x", 1, 1, "a stray low surrogate: '?'", units=bytes.fromhex("dc00") + b"\x00x")
lfn_case("", 64, b"??", 2, 2, "two high surrogates in a row: two '?'", units=bytes.fromhex("d800d800"))
cp_case(b"Game\x01sfc", 64, b"Game\x01sfc", "the hidden extension's mark passes")
cp_case(b"\x81", 8, b"?", "a hole in CP1252 (0x81): '?'")
cp_case(b"Super Mario World.sfc", 64, b"Super Mario World.sfc", "ASCII as it is")
cp_case(b"Super Mario World.sfc", 6, b"Super", "ASCII cut at cap - 1")
cp_case(b"", 1, b"", "an empty name at cap 1")
lfn_case("ok", 1, b"", 0, 0, "cap 1: only the NUL")

# 3. the two roads agree for every CP1252 byte (FatFs gives one or the other for the same name)
for b in range(0x80, 0x100):
    try:
        ch = bytes([b]).decode("cp1252")
    except UnicodeDecodeError:
        continue
    cases.append((f"cp {b:02x} 8", None, f"CP1252 {b:#04x}"))
    cases.append((f"lfn {ch.encode('utf-16-be').hex()} 8", None, f"U+{ord(ch):04X}"))

inp = "".join(c[0] + "\n" for c in cases)
r = subprocess.run([cli], input=inp, capture_output=True, text=True)
if r.returncode != 0:
    print(r.stderr); print(f"FAIL  the CLI exited {r.returncode}"); sys.exit(1)
out = r.stdout.splitlines()
assert len(out) == len(cases), (len(out), len(cases))
fail = 0
for (line, want, what), got in zip(cases, out):
    if want is not None and got != want:
        print(f"FAIL  {what}: {line} -> {got}, want {want}"); fail += 1
# the roads: the bytes of each "cp" answer == those of the "lfn" answer right after it
pairs = [(i, cases[i][2]) for i in range(len(cases)) if cases[i][1] is None and cases[i][0].startswith("cp ")]
for i, what in pairs:
    a = out[i].split()[0]; b = out[i + 1].split()[0]
    if a != b:
        print(f"FAIL  {what}: CP1252 road {a}, long-name road {b}"); fail += 1
checked = sum(1 for c in cases if c[1] is not None)
print(f"{'FAIL' if fail else 'PASS'}  {checked} cases, {len(pairs)} CP1252 bytes on both roads, {fail} failures")
sys.exit(1 if fail else 0)
PY
