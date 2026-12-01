#!/usr/bin/env bash
# Conformance test for the cheat list's .yml load and save (src/cheat.c: cheat_yaml_load,
# cheat_yaml_write, cheat_yaml_save, cheat_toggle_flag), compiled from the REAL source with the
# REAL yaml.c / yamlw.c / cheatcode.c / strutil.c over a fake 16 MB PSRAM and a modelled FatFs
# (cheatyml_cli.c).  What it pins has no hardware symptom beyond a wrong cheat list:
#   - a key that is missing in one item does not inherit the previous item's value
#     (Enabled), and a missing or empty Code does not become a code;
#   - a Name the save writes back always fits the parser's line, so load -> save -> load is
#     stable at the boundary (and the entity expansion of '"' and '&' counts);
#   - a write that fails (an error, or a full card) is reported, not taken as saved;
#   - closing the list without a change does not rewrite the file.
#
# The cheat.c functions are extracted by awk (the rest of cheat.c drives the FPGA and the
# hooks); same spirit as run_bucket.sh.  build/cheatyml/ holds copies of the REAL headers next
# to the extracted code, with a host config.h that does NOT neutralize __attribute__ (the cheat
# record's layout depends on __packed__).
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh   # ASAN_OPTIONS/UBSAN_OPTIONS + san_report(); see the file
B=build/cheatyml
mkdir -p "$B"

SRC=${CHEATYML_SRC:-../../src/cheat.c}
fn() { RE="$1" awk '$0 ~ ENVIRON["RE"] {p=1} p{print} p&&/^}/{p=0}' "$SRC"; }
{
  fn '^static uint8_t cheat_is_wram_cheat\('
  fn '^void cheat_write_code_string\('
  fn '^int cheat_read_code_string\('
  fn '^void cheat_load_to_menu\('
  fn '^void cheat_save_from_menu\('
  fn '^static void cheat_yaml_title_and_open\('
  grep -E '^static uint8_t cheat_yml_dirty;|^#define CHEAT_NAME_SAVE_MAX ' "$SRC"
  fn '^void cheat_yaml_load\('
  fn '^void cheat_toggle_flag\('
  fn '^static int __attribute__\(\(noinline\)\) cheat_yaml_write\('
  fn '^(void|int) cheat_yaml_save\('
  fn '^int __attribute__\(\(noinline\)\) cheat_yaml_save_current\('
} > "$B/cheatyml_under_test.c"
for f in cheat_is_wram_cheat cheat_write_code_string cheat_read_code_string cheat_load_to_menu \
         cheat_save_from_menu cheat_yaml_title_and_open cheat_yaml_load cheat_toggle_flag \
         cheat_yaml_write cheat_yaml_save cheat_yaml_save_current; do
  grep -q "^[a-z].* $f(" "$B/cheatyml_under_test.c" \
    || grep -q "^[a-z].*) $f(" "$B/cheatyml_under_test.c" \
    || { echo "!! extraction failed: $f -- did it move or get renamed in cheat.c?" >&2; exit 1; }
done
[ -n "${CHEATYML_SRC:-}" ] || grep -q 'cheat_yml_dirty;' "$B/cheatyml_under_test.c" \
  || { echo "!! extraction failed: cheat_yml_dirty" >&2; exit 1; }

for h in cheat.h cheatcode.h yaml.h yamlw.h; do cp "../../src/$h" "$B/$h" || exit 1; done
cp ../../src/yaml.c      "$B/yaml_under_test.c"      || exit 1
cp ../../src/yamlw.c     "$B/yamlw_under_test.c"     || exit 1
cp ../../src/cheatcode.c "$B/cheatcode_under_test.c" || exit 1
cp shim_cheatedit/memory.h "$B/memory.h"             || exit 1
cat > "$B/config.h" <<'EOF'
/* host config for run_cheatyml.sh: system headers only.  Unlike shim/config.h it keeps
   __attribute__, because cheat_record_t's layout depends on __packed__. */
#ifndef HOST_CHEATYML_CONFIG_H
#define HOST_CHEATYML_CONFIG_H
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define IN_AHBRAM
#endif
EOF

# -Wno-format: yaml.c and cheat.c print uint32_t with %ld/%lX, right on the LPC175x
$CC -O1 -Wall -Wextra -Wno-format -fsanitize=address,undefined \
    -DCONFIG_MCU_H='"config.h"' -I "$B" -I shim -I ../../src \
    cheatyml_cli.c "$B/yaml_under_test.c" "$B/yamlw_under_test.c" "$B/cheatcode_under_test.c" \
    ../../src/strutil.c -o "$B/cheatyml_cli" || exit 1
exec "./$B/cheatyml_cli"
