#!/usr/bin/env bash
# Conformance test for the savestate fix records (src/savestate.c, savestate_parse_yaml_fix and
# savestate_write_fix_code), compiled from the REAL source.
#
# A record is  DST,SRC[OPERATION][;PCADDR,PATCH]  (savestate/savestate_fixes.yml). The optional
# ";PCADDR,PATCH" tail patches one byte of the loaded ROM. Nothing on the console tells a ROM
# patch that never applied from one that did, so the cases here pin it, including every record
# of the shipped savestate_fixes.yml that carries one.
#
# The two functions are static and the rest of savestate.c needs the whole firmware, so they are
# extracted by awk (same spirit as run_bucket.sh) and compiled over a recording sram_write*.
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh   # ASAN_OPTIONS/UBSAN_OPTIONS + san_report(); see the file
mkdir -p build/ssfix

SRC=${SSFIX_SRC:-../../src/savestate.c}
{
  awk '/^static int savestate_parse_yaml_fix\(/{p=1} p{print} p&&/^}/{p=0}' "$SRC"
  awk '/^static int savestate_write_fix_code\(/{p=1} p{print} p&&/^}/{p=0}' "$SRC"
} > build/ssfix/ssfix_under_test.c
if ! grep -q '^static int savestate_parse_yaml_fix' build/ssfix/ssfix_under_test.c \
   || ! grep -q '^static int savestate_write_fix_code' build/ssfix/ssfix_under_test.c; then
  echo "!! extraction failed -- did savestate_parse_yaml_fix/savestate_write_fix_code move in savestate.c?" >&2
  exit 1
fi
# the record type and the opcodes, from the REAL headers
{
  grep -E '^#define ASM_(LDA_IMM|LDA_ABSLONG|STA_ABSLONG|ORA_IMM|AND_IMM|EOR_IMM) ' ../../src/snes.h
  awk '/^typedef enum \{/{p=1} p{print} p&&/\} ss_op;/{p=0}' ../../src/savestate.h
  awk '/^typedef struct __attribute__ \(\(__packed__\)\) _ssfix_record/{p=1} p{print} p&&/\} ssfix_record_t;/{p=0}' ../../src/savestate.h
} > build/ssfix/ssfix_types.h
grep -q 'ssfix_record_t;' build/ssfix/ssfix_types.h || { echo "!! ssfix_record_t not found in savestate.h" >&2; exit 1; }
cp ../../src/yaml.h build/ssfix/yaml.h || exit 1

$CC -O1 -Wall -Wextra -fsanitize=address,undefined \
    -I shim -I build/ssfix \
    ssfix_cli.c -o build/ssfix/ssfix_cli || exit 1
exec ./build/ssfix/ssfix_cli ../../savestate/savestate_fixes.yml
