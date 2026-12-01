#!/usr/bin/env bash
# Conformance test for the check that decides whether a picked .thm/.sfn is stored at all
# (src/themereg.c: theme_open, theme_open_toc; src/theme.c: theme_is_sfn, theme_sfn_ok; theme_pick and theme_info
# refuse what it refuses, theme_apply bails on the same file).  A file that passes here must be
# one theme_apply / theme_font_file applies whole, and one that fails must not reach
# CFG.skin_name / CFG.font_name: before the check an official firmware's .skin or a truncated
# .thm was stored, the theme in use was lost and the menu came up in the built-in look.
#
# Extracted by awk from the REAL theme.c and themereg.c (the rest drives the menu image); the
# file reads go to the host file system.  misc/classic.thm is checked too, and THEME_DIR=<dir>
# checks every .thm in a directory (a theme gallery, say).
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh   # ASAN_OPTIONS/UBSAN_OPTIONS + san_report(); see the file
B=build/themechk
mkdir -p "$B"
# a definition starts with its signature and '{' on the line (a prototype ends in ';')
fn() { RE="$1" awk '$0 ~ ENVIRON["RE"] {p=1} p{print} p&&/^}/{p=0}' "$2"; }
{
  grep -E '^static const char SFN_MAGIC\[8\]' ../../src/theme.c
  grep -E '^const char THEME_MAGIC\[8\]' ../../src/themereg.c
  # the value only: a trailing comment may run on to the next line
  grep -E '^#define (SFN_VERSION|SFN_HDR_LEN|THEME_FONT_LEN) ' ../../src/theme.c | sed 's|/[*].*||'
  grep -E '^#define (THEME_VERSION|THEME_NREGIONS) ' ../../src/theme.h | sed 's|/[*].*||'
  fn '^uint32_t theme_toc_len\(.*\{$' ../../src/themereg.c
  fn '^__attribute__\(\(noinline\)\) int theme_open\(' ../../src/themereg.c
  fn '^__attribute__\(\(noinline\)\) uint8_t theme_open_toc\(.*\{$' ../../src/themereg.c
  fn '^static int theme_is_sfn\(.*\{$' ../../src/theme.c
  fn '^static int theme_sfn_ok\(.*\{$' ../../src/theme.c
} > "$B/themechk_under_test.c"
for f in theme_toc_len theme_open theme_open_toc theme_is_sfn theme_sfn_ok; do
  grep -q " $f(" "$B/themechk_under_test.c" || { echo "!! extraction failed: $f" >&2; exit 1; }
done
grep -q 'SFN_MAGIC\[8\]' "$B/themechk_under_test.c" && grep -q 'define THEME_FONT_LEN' "$B/themechk_under_test.c" \
  || { echo "!! extraction failed: constants" >&2; exit 1; }

$CC -O1 -Wall -Wextra -Wno-unused-function -fsanitize=address,undefined -I shim -I "$B" \
    themechk_cli.c -o "$B/themechk_cli" || exit 1
set -- ../../misc/classic.thm
if [ -n "${THEME_DIR:-}" ]; then
  for f in "$THEME_DIR"/*.thm; do [ -f "$f" ] && set -- "$@" "$f"; done
fi
exec "./$B/themechk_cli" "$@"
