#!/usr/bin/env bash
# Host test of the game SDK's gate (src/sdkgate.h, see sdk_cli.c): the decision at a load and the
# firmware's part of the mailbox header.  sdkgate.h is header-only, no firmware includes: compiled from src/.
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh   # ASAN_OPTIONS/UBSAN_OPTIONS + san_report(); see the file
mkdir -p build
$CC -O1 -g -Wall -Wextra -fsanitize=address,undefined -I ../../src \
    sdk_cli.c -o build/sdk_cli || exit 1
out=$(./build/sdk_cli 2>&1); r=$?
echo "$out"
if [ $r -ne 0 ] || san_report "$out"; then exit 1; fi
