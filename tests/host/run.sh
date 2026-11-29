#!/usr/bin/env bash
# Build the host harness against the REAL src/patch.c, generate the corpus and
# run every case. Exit codes from the harness:
#   0 ok / 1 clean failure / 2 wrong output / 3 wrote after an injected stall /
#   124 HANG / 125 region OVERFLOW
#
# A case may carry an XFAIL=<code> marker: a known bug makes it currently exit
# <code> instead of the wanted code. XFAIL cases don't fail the suite; once the
# bug is fixed the case starts PASSing and the marker should be removed.
set -u
cd "$(dirname "$0")"
CC="${CC:-cc}"
. ./sanitizers.sh   # ASAN_OPTIONS/UBSAN_OPTIONS + san_report(); see the file

echo "== build =="
# Quoted #includes resolve in the includer's own directory first, which would
# pull the REAL firmware headers next to src/patch.c. Compiling a byte-exact
# copy from build/ makes the shim headers win while patch.c stays unmodified.
mkdir -p build
cp ../../src/patch.c build/patch_under_test.c
$CC -O1 -g -fsanitize=address,undefined -I shim -I ../../src \
    shim.c harness.c build/patch_under_test.c -o harness || exit 1

echo "== corpus =="
python3 gen_corpus.py corpus || exit 1

pass=0; fail=0; xfail=0; xpass=0

run_case() { # <name> <want> <xfail-code|-> <mode> <patch> <rom> [expected_target] [hdrmode]
  local name=$1 want=$2 xf=$3 mode=$4 patch=$5 rom=$6 tgt=${7:-} hm=${8:-}
  local out rc
  out=$(./harness "$mode" "corpus/$patch" "corpus/$rom" ${tgt:+corpus/$tgt} ${hm:+$hm} 2>&1)
  rc=$?
  # ASan exits 1 by default and 1 is a WANTED code here, so a sanitizer report
  # has to be its own verdict, before the exit code is consulted.
  if san_report "$out"; then
    echo "FAIL  $name: sanitizer report (exit $rc)"
    echo "$out" | grep -E "Sanitizer|runtime error:" | sed 's/^/      /' | head -3
    fail=$((fail+1))
    return
  fi
  if [ "$rc" -eq "$want" ]; then
    if [ "$xf" != "-" ]; then
      echo "XPASS $name (exit $rc) -- bug fixed, remove the XFAIL marker"
      xpass=$((xpass+1))
    else
      echo "PASS  $name (exit $rc)"
    fi
    pass=$((pass+1))
  elif [ "$xf" != "-" ] && [ "$rc" -eq "$xf" ]; then
    echo "XFAIL $name (exit $rc, want $want) -- known bug"
    xfail=$((xfail+1))
  else
    echo "FAIL  $name: exit $rc, want $want"
    echo "$out" | sed 's/^/      /' | head -5
    fail=$((fail+1))
  fi
}

echo "== run =="
#        name                want xfail  mode   patch                  rom        [target]
run_case ok-small-bps        0    -      apply  ok-small.bps           rom4k.bin  ok-small.bps.target
run_case huge-target         1    -      apply  huge-target.bps        rom4k.bin
run_case overflow-window     1    -      apply  overflow-window.bps    rom7m.bin
run_case target-overrun      1    -      apply  target-overrun.bps     rom4k.bin
run_case source-oob          1    -      apply  source-oob.bps         rom4k.bin
run_case tiny-truncated      1    -      apply  tiny-truncated.bps     rom4k.bin
run_case vli-straddles-eof   1    -      apply  vli-straddles-eof.bps  rom4k.bin
run_case probe-tiny          1    -      probe  tiny-truncated.bps     rom4k.bin
run_case ok-small-ips        0    -      apply  ok-small.ips           rom4k.bin  ok-small.ips.target
run_case ips-oob-offset      1    -      apply  oob-offset.ips         rom4k.bin
run_case ips-truncated-noeof 1    -      apply  truncated-noeof.ips    rom4k.bin
# Per-patch copier-header override (PATCH_HDR_*): the SAME headered-convention
# patch must land differently under "on" and "off", and the default (auto) must
# keep behaving exactly as it did before the override existed.
run_case ips-hdr-forced-on   0    -      apply  headered.ips           rom4k.bin  ok-small.ips.target     on
run_case ips-hdr-forced-off  0    -      apply  headered.ips           rom4k.bin  headered.ips.literal    off
run_case ips-hdr-auto-literal 0   -      apply  headered.ips           rom4k.bin  headered.ips.literal    auto
# BPS copier mode: descriptors for SourceCopy/TargetCopy must rebuild the exact
# same image as the byte-by-byte apply (compared against the known-good target).
run_case copier-ok-bps       0    -      copier ok-small.bps           rom4k.bin  ok-small.bps.target

# --- injected FPGA stall (patch_io_err) ----------------------------------
# HOST_FPGA_FAULT_AFTER=<n> makes the nth bounded SDRAM wait time out and STAY
# timed out. The wait count is read from a clean run rather than pinned here, so
# the aim survives a corpus change. n=1 stalls the address wait, n=2 the first
# byte of the read loop -- different guards, both needed. The interior probes are
# SEVENTHS: the per-byte loops alternate read/write in file_buf-sized (512) runs,
# so a probe spaced by a power of two keeps landing in the same phase.
# Wanted at every point: exit 1, i.e. the patcher REFUSED. Not 124 (wedged), not
# 125 (ran off the region), not 3 (kept moving bytes), and no sanitizer report.
run_fault_cases() { # <label> <patch> <rom> [mode]
  local label=$1 patch=$2 rom=$3 mode=${4:-apply}
  local out rc total n k probes

  out=$(./harness "$mode" "corpus/$patch" "corpus/$rom" 2>&1)
  rc=$?
  total=$(printf '%s\n' "$out" | sed -n 's/^waits=\([0-9][0-9]*\).*/\1/p')
  if san_report "$out"; then
    echo "FAIL  stall-$label: sanitizer report on the clean baseline run"
    echo "$out" | grep -E "Sanitizer|runtime error:" | sed 's/^/      /' | head -3
    fail=$((fail+1))
    return
  fi
  if [ "$rc" -ne 0 ] || [ -z "$total" ] || [ "$total" -lt 8 ]; then
    echo "FAIL  stall-$label: clean run exit $rc, waits='$total' (need a passing apply with >= 8 waits)"
    fail=$((fail+1))
    return
  fi

  probes="1 2"
  for k in 1 2 3 4 5 6; do probes="$probes $((total * k / 7))"; done
  probes="$probes $((total - 1))"

  for n in $probes; do
    out=$(HOST_FPGA_FAULT_AFTER=$n ./harness "$mode" "corpus/$patch" "corpus/$rom" 2>&1)
    rc=$?
    if san_report "$out"; then
      echo "FAIL  stall-$label@$n/$total: sanitizer report (exit $rc)"
      echo "$out" | grep -E "Sanitizer|runtime error:" | sed 's/^/      /' | head -3
      fail=$((fail+1))
      continue
    fi
    if [ "$rc" -eq 1 ]; then
      echo "PASS  stall-$label@$n/$total (exit $rc)"
      pass=$((pass+1))
    else
      echo "FAIL  stall-$label@$n/$total: exit $rc, want 1"
      echo "$out" | sed 's/^/      /' | head -5
      fail=$((fail+1))
    fi
  done
}

run_fault_cases ips ok-small.ips rom4k.bin
run_fault_cases bps ok-small.bps rom4k.bin

# --- bps_apply_staged: a patch for an image staged from its own file --------
# Exit 1 here also asserts the image is still what the file has (the harness turns a
# refusal that left anything else behind into exit 2): "not applied" and "applied half
# way, then put back" are the same thing to the caller.
run_case staged-ok            0    -      staged staged-ok.bps          image64k.bin        staged-ok.bps.target
run_case staged-ok-headered   0    -      staged staged-ok.bps          image64k.smc        staged-ok.bps.target
run_case staged-no-patch      1    -      staged no-such-file.bps       image64k.bin
run_case staged-other-image   1    -      staged staged-ok.bps          image64k-other.bin
run_case staged-other-source  1    -      staged staged-othersrc.bps    image64k.bin
run_case staged-patched-twice 1    -      staged staged-ok.bps          staged-ok.bps.target
run_case staged-bad-crc       1    -      staged staged-badcrc.bps      image64k.bin
run_case staged-truncated     1    -      staged staged-truncated.bps   image64k.bin
run_case staged-grow          1    -      staged staged-grow.bps        image64k.bin
run_case staged-not-bps       1    -      staged ok-small.ips           image64k.bin
run_case staged-wrong-size    1    -      staged ok-small.bps           image64k.bin
run_case staged-mid-fail      1    -      staged staged-midfail.bps     image64k.bin
run_case staged-short         1    -      staged staged-short.bps       image64k.bin
run_fault_cases staged staged-ok.bps image64k.bin staged
# another version of the image: corpus/conv/<its CRC-32>.bps takes it to the patch's source
# first (the harness's menu language is "en")
run_case staged-conv-ok          0  -  staged staged-ok.bps   image64k-conv.bin           staged-ok.bps.target
run_case staged-conv-headered    0  -  staged staged-ok.bps   image64k-conv.smc           staged-ok.bps.target
run_case staged-conv-missing     1  -  staged staged-ok.bps   image64k-other.bin
run_case staged-conv-same-lang   1  -  staged staged-ok.bps   image64k-conv-same.bin
run_case staged-conv-bad-crc     1  -  staged staged-ok.bps   image64k-conv-bad.bin
run_case staged-conv-elsewhere   1  -  staged staged-ok.bps   image64k-conv-elsewhere.bin
run_case staged-conv-backcopy    1  -  staged staged-ok.bps   image64k-conv-back.bin
run_case staged-conv-mid-fail    1  -  staged staged-midfail.bps image64k-conv.bin
run_case staged-conv-short       1  -  staged staged-short.bps   image64k-conv.bin
run_fault_cases staged-conv staged-ok.bps image64k-conv.bin staged

# The real BS-X BIOSes, when a folder with them is given (they are never part of this
# repository): BSX_BIOS_DIR holds the four versions as <CRC-32>.sfc and BSX_PATCH_DIR the
# card's bsx/ folder (<code>.bps + conv/).  Every version + every language must come out
# as the language patch's own target, an English BIOS with "en" stays as it is.
if [ -n "${BSX_BIOS_DIR:-}" ] && [ -n "${BSX_PATCH_DIR:-}" ]; then
  for bios in "$BSX_BIOS_DIR"/*.sfc; do
    for lp in "$BSX_PATCH_DIR"/*.bps; do
      code=$(basename "$lp" .bps)
      tgt=$(python3 -c 'import sys;p=open(sys.argv[1],"rb").read();print("%08X"%int.from_bytes(p[-8:-4],"little"))' "$lp")
      crc=$(basename "$bios" .sfc)
      want=0
      if [ "$code" = en ] && { [ "$crc" = E5A91AD4 ] || [ "$crc" = 8ECC1963 ]; }; then want=1; fi
      out=$(HOST_STAGED_TAG=$code ./harness staged "$lp" "$bios" 2>&1); rc=$?
      got=$(printf '%s\n' "$out" | sed -n 's/^image crc32=\([0-9A-F]*\)$/\1/p')
      [ "$want" -eq 0 ] && wcrc=$tgt || wcrc=$crc
      if [ "$rc" -eq "$want" ] && [ "$got" = "$wcrc" ]; then
        echo "PASS  bsx-real $crc+$code (exit $rc)"; pass=$((pass+1))
      else
        echo "FAIL  bsx-real $crc+$code: exit $rc crc $got, want $want crc $wcrc"; echo "$out" | head -3 | sed 's/^/      /'
        fail=$((fail+1))
      fi
    done
  done
fi

echo "== summary: $pass pass, $fail fail, $xfail xfail, $xpass xpass =="
[ "$fail" -eq 0 ] || exit 1
