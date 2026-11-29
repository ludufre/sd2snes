#!/usr/bin/env bash
# Runs the Link Play map testbenches of the gsu core (tb_lp_window.v, tb_lp_main.v).
#
#   ./tb_lp_run.sh [quick|full] [jobs]
#
# BASE_REV = the commit before the map (default: the merge-base with master), the source of
# the "old core" copies (address_h/main_h/cheat_h/mcu_cmd_h) the equivalence checks run against.
# Needs iverilog >= 12 (-g2012).  Everything lands in $TB_BUILD (default: a temp dir, so it
# stays outside the source tree).
set -u
cd "$(dirname "$0")"
MODE="${1:-quick}"
JOBS="${2:-8}"
B="${TB_BUILD:-${TMPDIR:-/tmp}/tb_lp_gsu}"
mkdir -p "$B"
F=verilog/sd2snes_gsu
if [ -n "${OLD_CORE_READY:-}" ]; then
  # no git here (e.g. a copied tree without git): $B already holds address_h/cheat_h/mcu_cmd_h/main_h.v
  echo "== old core: the copies already in $B"
else
BASE_REV="${BASE_REV:-$(git merge-base HEAD master 2>/dev/null || echo HEAD)}"
echo "== old core from $BASE_REV"
git show "$BASE_REV:$F/address.v" | sed 's/^module address(/module address_h(/' > $B/address_h.v
git show "$BASE_REV:$F/cheat.v"   | sed 's/^module cheat(/module cheat_h(/' > $B/cheat_h.v
git show "$BASE_REV:$F/mcu_cmd.v" | sed 's/^module mcu_cmd(/module mcu_cmd_h(/' > $B/mcu_cmd_h.v
git show "$BASE_REV:$F/main.v" | sed -e 's/^module main(/module main_h(/' \
  -e 's/^address snes_addr(/address_h snes_addr(/' -e 's/^cheat snes_cheat(/cheat_h snes_cheat(/' \
  -e 's/^mcu_cmd snes_mcu_cmd(/mcu_cmd_h snes_mcu_cmd(/' > $B/main_h.v
fi
# spi.v assigns two flops with '=' inside always @(posedge clk): a simulation race (the reader
# may miss the pulse).  The simulation copy uses '<=' -- the same flops in synthesis.
sed -e 's/cmd_ready_r2 = byte/cmd_ready_r2 <= byte/' -e 's/param_ready_r2 = byte/param_ready_r2 <= byte/' spi.v > $B/spi_sim.v
# mutants (each must FAIL): mk_mut <name> <sed expr> <grep proof>
mk_mut() {
  sed -e "$2" main.v > $B/main_$1.v
  grep -qF "$3" $B/main_$1.v || { echo "mutant $1 not applied"; exit 1; }
}
GATE='wire snes_win_wr_ok = ~(GSU_ROM_HIT | MCU_HIT | bus_busy_d | bus_busy_d2);'
grep -qF "$GATE" main.v || { echo "gate line not found in main.v"; exit 1; }
# the write gate of R1.1 removed
mk_mut nogate 's/^wire snes_win_wr_ok = .*;/wire snes_win_wr_ok = 1'"'"'b1;/' "snes_win_wr_ok = 1'b1;"
# the gate with one stage only (R-3A.1): caught with the realistic pad skew of the gsulp fit
mk_mut nod2 's/^wire snes_win_wr_ok = .*;/wire snes_win_wr_ok = ~(GSU_ROM_HIT | MCU_HIT | bus_busy_d);/' "wire snes_win_wr_ok = ~(GSU_ROM_HIT | MCU_HIT | bus_busy_d);"
# no 16-cycle count (R-3A.6): the yield drops between window accesses
mk_mut nocnt 's/^assign gsu_hook_yield = snapshot_pause | IS_PATCH | lp_win_adr | gsu_hook_psram_r | (|lp_yield_cnt);/assign gsu_hook_yield = snapshot_pause | IS_PATCH | lp_win_adr | gsu_hook_psram_r;/' "assign gsu_hook_yield = snapshot_pause | IS_PATCH | lp_win_adr | gsu_hook_psram_r;"
# the yield and the count by IS_LPWIN, as before R-3A.3 (rd/wr picked by /WR)
mk_mut lpwin 's/^wire lp_win_adr = .*;/wire lp_win_adr = IS_LPWIN;/' "wire lp_win_adr = IS_LPWIN;"
# one Ex bit: the rd/wr pick follows /WR up as fast as down (the window closes under WE)
mk_mut wrsel 's/^wire SNES_WRITE_early = .*;/wire SNES_WRITE_early = SNES_WRITEr[1] \& SNES_WRITEr[0];/' "wire SNES_WRITE_early = SNES_WRITEr[1] & SNES_WRITEr[0];"
# one Ex bit: the SNES_cycle_start grants trust the /WR-dependent decode (PSRAM, GSU RAM)
mk_mut nogrant 's/free_strobe <= (~ROM_HIT | IS_SAVERAM) \& ~lp_win_1bit;/free_strobe <= (~ROM_HIT | IS_SAVERAM);/' "free_strobe <= (~ROM_HIT | IS_SAVERAM);"
mk_mut noramgrant 's/ram_free_strobe <= (~ROM_HIT | ~IS_SAVERAM) \& ~lp_win_1bit;/ram_free_strobe <= (~ROM_HIT | ~IS_SAVERAM);/' "ram_free_strobe <= (~ROM_HIT | ~IS_SAVERAM);"
# one Ex bit: WE does not wait the extra CLK2 after the /WR-picked translation (caught with pad skew)
mk_mut no1bitwe 's/^`define LP_WR_OK \& snes_win_wr_ok \& ~lp_1bit_wr_wait/`define LP_WR_OK \& snes_win_wr_ok \& 1'"'"'b1/' "snes_win_wr_ok & 1'b1"

COMMON="cheat.v mcu_cmd.v $B/spi_sim.v sd_dma.v dac.v msu.v regshadow.v tb_lp_stubs.v"
fail=0

build() {  # <out> <defines...> -- <files>
  local out="$1"; shift
  local defs=() files=()
  while [ "$1" != "--" ]; do defs+=("$1"); shift; done; shift
  files=("$@")
  iverilog -g2012 -I. "${defs[@]}" -o "$out" "${files[@]}" 2> "$out.log" || { echo "COMPILE FAIL $out"; cat "$out.log"; return 1; }
}

echo "== tb_lp_window (exhaustive 24-bit)"
build $B/w_mk3     -DMK3                    -- address.v $B/address_h.v tb_lp_window.v || fail=1
build $B/w_mk3_lp  -DMK3 -DLPMAP            -- address.v $B/address_h.v tb_lp_window.v || fail=1
build $B/w_mk2     -DMK2                    -- address.v $B/address_h.v tb_lp_window.v || fail=1
build $B/w_mk2_lp  -DMK2 -DLPMAP            -- address.v $B/address_h.v tb_lp_window.v || fail=1
build $B/w_mk2_glp -DMK2 -DLPMAP -DGSU_LP   -- address.v $B/address_h.v tb_lp_window.v || fail=1
# the gsu3 variant must refuse LPMAP at compile time
if iverilog -g2012 -I. -DMK3 -DGSU3 -DLPMAP -o $B/w_gsu3 address.v $B/address_h.v tb_lp_window.v 2>/dev/null; then
  echo "FAIL: GSU3 + LPMAP compiled"; fail=1
else echo "  GSU3 + LPMAP refused at compile time: ok"; fi
wpids=""
for w in w_mk3 w_mk3_lp w_mk2 w_mk2_lp w_mk2_glp; do
  vvp -n $B/$w > $B/$w.out 2>&1 &
  wpids="$wpids $!"
done
for p in $wpids; do wait $p; done
for w in w_mk3 w_mk3_lp w_mk2 w_mk2_lp w_mk2_glp; do
  echo "  $w: $(grep -E '^(PASS|FAIL)' $B/$w.out)"
  grep -q '^PASS' $B/$w.out || { echo "  -> $w did not pass"; fail=1; }
done

echo "== tb_lp_main builds"
MAINSRC="address.v main.v $COMMON tb_lp_main.v"
build $B/m_mk3_lp  -DMK3 -DLPMAP           -- $MAINSRC || fail=1
build $B/m_mk2_lp  -DMK2 -DLPMAP           -- $MAINSRC || fail=1
build $B/m_mk2_glp -DMK2 -DLPMAP -DGSU_LP  -- $MAINSRC || fail=1
# the plain Mk.II core (no map): the MCU write's address setup and the PSRAM refresh watch
build $B/m_mk2     -DMK2                   -- $MAINSRC || fail=1
EQSRC="address.v main.v $COMMON $B/address_h.v $B/cheat_h.v $B/mcu_cmd_h.v $B/main_h.v tb_lp_main.v"
build $B/e_mk3_lp  -DMK3 -DLPMAP -DEQUIV_BUILD -- $EQSRC || fail=1
build $B/e_mk2_lp  -DMK2 -DLPMAP -DEQUIV_BUILD -- $EQSRC || fail=1
build $B/e_mk3     -DMK3 -DEQUIV_BUILD         -- $EQSRC || fail=1
build $B/e_mk2     -DMK2 -DEQUIV_BUILD         -- $EQSRC || fail=1
# the same on the GSU RAM side (Ex_rd only)
mk_mut noram1bitwe 's/^`define LP_RAM_WR_OK \& ~lp_1bit_wr_wait/`define LP_RAM_WR_OK \& 1'"'"'b1/' "LP_RAM_WR_OK & 1'b1"
# the MCU write slot drops WE with its address again (tAS = 0, the ROM corruption seen on hardware)
mk_mut nomcuwe 's/^`define LP_MCU_WE_OK \& mcu_we_dly\[1\]/`define LP_MCU_WE_OK \& 1'"'"'b1/' "LP_MCU_WE_OK & 1'b1"
# the MCU byte on ROM_DATA from the slot's start again (bus fight with the PSRAM before WE falls)
mk_mut mcufight 's/MCU_WR_HIT `LP_MCU_WE_OK ? MCU_DOUT/MCU_WR_HIT ? MCU_DOUT/' "MCU_WR_HIT ? MCU_DOUT"
# one Ex bit (Ex_rd only): the SNES byte on RAM_DATA a CLK2 before RAM_WE
mk_mut ramfight 's/~GSU_RANr `LP_DATA_ON `LP_RAM_WR_OK) ? SNES_DATA/~GSU_RANr `LP_DATA_ON) ? SNES_DATA/' "~GSU_RANr \`LP_DATA_ON) ? SNES_DATA"
# the SNES byte on ROM_DATA with /WR alone again (a CLK2 before WE when /WR comes with PHI2)
mk_mut snesfight 's/(IS_PATCH \& ~SNES_WRITE `LP_DATA_ON `LP_WR_OK)/(IS_PATCH \& ~SNES_WRITE `LP_WR_OK)/' "(IS_PATCH & ~SNES_WRITE \`LP_WR_OK)"
MUTANTS="nogate nod2 nocnt lpwin wrsel nogrant noramgrant no1bitwe noram1bitwe nomcuwe mcufight ramfight snesfight"
# the refresh watch (plain Mk.II core): a slot granted while CE is high, the pulse taken with a
# request pending, no pulse at all, and the MCU write's WE back on the address edge
mk_mut rfnohold 's/if((free_slot | SNES_DEADr) \& ~rfsh_ce_r) begin/if(free_slot | SNES_DEADr) begin/' "if(free_slot | SNES_DEADr) begin   // no slot"
mk_mut rfnopend 's/^             \& ~GSU_ROM_RD_PENDr \& ~MCU_RD_PENDr \& ~MCU_WR_PENDr;/             ;/' "             ;"
mk_mut rfnoce 's/^assign ROM_CE = rfsh_ce_r \& ~SD_DMA_TO_ROM;/assign ROM_CE = 1'"'"'b0 \& SD_DMA_TO_ROM;/' "assign ROM_CE = 1'b0 & SD_DMA_TO_ROM;"
RFMUTANTS="rfnohold rfnopend rfnoce nomcuwe"
for mu in $RFMUTANTS; do
  build $B/y_mk2_$mu -DMK2 -- address.v $B/main_$mu.v $COMMON tb_lp_main.v || fail=1
done
for mu in $MUTANTS; do
  build $B/x_mk3_$mu -DMK3 -DLPMAP -- address.v $B/main_$mu.v $COMMON tb_lp_main.v || fail=1
  build $B/x_mk2_$mu -DMK2 -DLPMAP -- address.v $B/main_$mu.v $COMMON tb_lp_main.v || fail=1
done

# the sweep: phase of CLK2 vs the SNES, address delay, PHI2 low phase, /WR delay, data delay, drift
if [ "$MODE" = full ]; then
  PHASES="0 1 2 3 4 5 6 7 8 9 10 11"; TADS="5 15 30"; LO8S="3 4 5"; WRDS="0 10 25"; WDATS="5 30"; PPMS="0 1500"
else
  PHASES="0 4 8"; TADS="5 30"; LO8S="3 5"; WRDS="0 25"; WDATS="20"; PPMS="0 1500"
fi
LIST=$B/runs.txt; : > $LIST
seed=1
for bin in m_mk3_lp m_mk2_lp m_mk2_glp; do
  for p in $PHASES; do for t in $TADS; do for l in $LO8S; do for w in $WRDS; do for d in $WDATS; do for z in $PPMS; do
    echo "$bin +n=40 +phase=$p +tad=$t +lo8=$l +lo6=$(( (seed % 2) + 2 )) +wrd=$w +wdat=$d +ppm=$z +seed=$seed" >> $LIST
    seed=$((seed + 1))
  done; done; done; done; done; done
done
for bin in e_mk3_lp e_mk2_lp e_mk3 e_mk2; do
  for p in 0 3 6 9; do for t in 5 30; do for l in 3 5; do
    echo "$bin +equiv=1 +n=30 +phase=$p +tad=$t +lo8=$l +wrd=0 +seed=$seed" >> $LIST; seed=$((seed + 1))
  done; done; done
done
# the plain Mk.II core: ROM reads checked, MCU reads and writes, GSU reads, SNES dead and at one
# address (+rfsh=1), and the hook window writes of the equivalence scenario with the refresh
# watch running (+equiv=1 +rfsh=1: the pin compare is off, the new core differs by design)
for p in 0 3 6 9; do for t in 5 30; do for l in 3 5; do
  echo "m_mk2 +rfsh=1 +n=20 +phase=$p +tad=$t +lo8=$l +lo6=$(( (seed % 2) + 2 )) +seed=$seed" >> $LIST; seed=$((seed + 1))
  echo "e_mk2 +equiv=1 +rfsh=1 +n=30 +phase=$p +tad=$t +lo8=$l +wrd=0 +seed=$seed" >> $LIST; seed=$((seed + 1))
done; done; done
# pin/board delays at the pessimistic end (the GSU's own slot allows tout + tin <= 23 ns)
if [ "$MODE" = full ]; then
  for bin in m_mk3_lp m_mk2_lp m_mk2_glp; do
    for p in $PHASES; do for t in 5 30; do for l in 3 5; do for w in 0 25; do
      echo "$bin +n=40 +tout=12 +tin=10 +tls=20 +phase=$p +tad=$t +lo8=$l +wrd=$w +ppm=$(( (seed % 2) * 1500 )) +seed=$seed" >> $LIST
      seed=$((seed + 1))
    done; done; done; done
  done
fi
# pad skew between ROM_WE and the address pins (R-3A.1): the gsulp fit has the address out up
# to 20.1 ns after STATE and WE from 11.7 ns after bus_busy_d, ~8.4 ns of skew at the gate
# opening (tout=20 for the address, tin=3 so the GSU's own slot still fits).  The core passes
# with margin to spare, the one-stage gate does not (mutants below).
if [ "$MODE" = full ]; then SKEWS="4 8 8.4 12 16"; else SKEWS="8 12"; fi
for bin in m_mk3_lp m_mk2_lp m_mk2_glp; do
  for k in $SKEWS; do for p in 0 4 8; do for l in 3 5; do
    echo "$bin +n=40 +tout=20 +tin=3 +tskew=$k +phase=$p +tad=30 +lo8=$l +wrd=0 +seed=$seed" >> $LIST; seed=$((seed + 1))
  done; done; done
done
# the equivalence runs without LPMAP compare the new source with the old one: identical by
# construction, and the R1.1 race of the hook window shows up there as NOTE lines (expected)
# FastROM, informative only (the margin the map does NOT have at 6 clocks)
echo "m_mk3_lp +n=20 +fast=1 +tad=30 +lo6=2 +seed=999" >> $LIST
echo "m_mk2_lp +n=20 +fast=1 +tad=30 +lo6=2 +seed=998" >> $LIST
echo "== $(wc -l < $LIST | tr -d ' ') runs, $JOBS in parallel"
: > $B/results.txt
cat > $B/one.sh <<'ONE'
#!/usr/bin/env bash
b=$1; shift
r=$(vvp -n "$TB_DIR/$b" "$@" 2>&1 | tail -40)
echo "$b $* :: $(echo "$r" | grep -E '^RESULT') :: $(echo "$r" | grep -E '^(PASS|FAIL)$')"
if echo "$r" | grep -q '^FAIL$'; then echo "$r" | grep ERROR | head -5 | sed 's/^/    /'; fi
ONE
TB_DIR="$B" xargs -P "$JOBS" -L 1 bash $B/one.sh < $LIST >> $B/results.txt
npass=$(grep -c ':: PASS$' $B/results.txt); nfail=$(grep -c ':: FAIL$' $B/results.txt); ntot=$(wc -l < $LIST | tr -d ' ')
echo "  sweep: $npass PASS, $nfail FAIL of $ntot"
# the two FastROM runs are informative (the map is SlowROM only): their FAIL does not count
nfail_real=$(grep ':: FAIL$' $B/results.txt | grep -vc 'fast=1')
[ "$nfail_real" = 0 ] && [ $((npass + nfail - nfail_real)) = "$ntot" ] || { fail=1; grep -A5 ':: FAIL$' $B/results.txt | grep -v 'fast=1' | head -40; }
# worst read setup margin over the slow-cycle runs, and the cases where the gate held a write
awk -F'min setup win ' '/^m_/ && !/fast=1/ && !/tout=/ {split($2,a," "); if (min=="" || a[1]+0 < min) {min=a[1]+0}} END {print "  worst window read setup (8 clocks), default delays: " min " ns"}' $B/results.txt
awk -F'min setup win ' '/^m_/ && /tout=12/ {split($2,a," "); if (min=="" || a[1]+0 < min) {min=a[1]+0}} END {if (min != "") print "  worst window read setup (8 clocks), pessimistic delays: " min " ns"}' $B/results.txt
awk -F'writes held ' '/^m_/ {split($2,a,","); s+=a[1]} END {print "  window writes held back by the gate: " s}' $B/results.txt
awk -F'min tas ' '/^m_/ && !/tskew=/ {split($2,a," "); if (min=="" || a[1]+0 < min) {min=a[1]+0}} END {print "  worst address setup before WE (non-MCU writes), no skew: " min " ns"}' $B/results.txt
for k in $SKEWS; do
  awk -v k="$k" -F'min tas ' '/^m_/ && $0 ~ ("tskew=" k " ") {split($2,a," "); if (min=="" || a[1]+0 < min) {min=a[1]+0}} END {print "  worst address setup before WE, tskew=" k ": " min " ns"}' $B/results.txt
done
awk -F'gsu slots/cycle win max ' '/^m_/ && !/fast=1/ {split($2,a," "); if (a[1]+0 > mx) mx=a[1]+0; split($2,b,"gap "); split(b[2],c," "); if (c[1]+0 > g) g=c[1]+0; split($2,d,"free max "); split(d[2],e," "); if (fmin=="" || e[1]+0 < fmin) fmin=e[1]+0} END {print "  GSU slots per SNES cycle under window code: max " mx ", longest gap " g " cycles; after the count: min of the max " fmin}' $B/results.txt
grep 'fast=1' $B/results.txt | sed -E 's/.*min setup win [^ ]+ bram [^ ]+ fast ([^ ]+).*errors ([0-9]+).*/  FastROM (informative): min setup \1 ns, \2 errors/'

echo "== mutants (each must FAIL)"
mut_runs() {  # the plusarg sets each mutant runs with
  case $1 in
    nogate) echo "+tad=30 +lo8=3 +wrd=0 +phase=0|+tad=30 +lo8=3 +wrd=0 +phase=6|+tad=15 +lo8=4 +phase=3" ;;
    nod2)   echo "+tout=20 +tin=3 +tskew=8 +tad=30 +lo8=3 +wrd=0 +phase=0|+tout=20 +tin=3 +tskew=8 +tad=30 +lo8=5 +wrd=0 +phase=4|+tout=20 +tin=3 +tskew=8 +tad=15 +lo8=4 +phase=8" ;;
    nocnt)  echo "+tad=30 +lo8=3 +wrd=0 +phase=0|+tad=5 +lo8=5 +wrd=25 +phase=4|+tad=15 +lo8=4 +phase=8" ;;
    lpwin)  echo "+tad=30 +lo8=5 +wrd=25 +phase=0|+tad=30 +lo8=5 +wrd=25 +phase=6|+tad=15 +lo8=4 +wrd=10 +phase=3" ;;
    wrsel)  echo "+tad=30 +lo8=3 +wrd=0 +phase=0|+tad=5 +lo8=5 +wrd=25 +phase=9|+tad=15 +lo8=4 +phase=3" ;;
    nogrant) echo "+tad=5 +lo8=5 +wrd=25 +phase=9 +seed=28|+tad=5 +lo8=5 +wrd=25 +phase=6 +seed=6|+tad=15 +lo8=4 +wrd=25 +phase=3 +seed=3" ;;
    no1bitwe) echo "+tout=20 +tin=3 +tskew=8 +tad=30 +lo8=3 +wrd=0 +phase=0|+tout=20 +tin=3 +tskew=8 +tad=5 +lo8=5 +wrd=25 +phase=4|+tout=20 +tin=3 +tskew=8 +tad=15 +lo8=4 +wrd=10 +phase=8" ;;
    noram1bitwe) echo "+tout=20 +tin=3 +tskew=8 +tad=30 +lo8=3 +wrd=0 +phase=0|+tout=20 +tin=3 +tskew=8 +tad=5 +lo8=5 +wrd=25 +phase=4|+tout=20 +tin=3 +tskew=8 +tad=15 +lo8=4 +wrd=10 +phase=8" ;;
    nomcuwe) echo "+tad=30 +lo8=3 +wrd=0 +seed=5|+tout=20 +tin=3 +tskew=8 +tad=30 +lo8=5 +wrd=0 +seed=7|+tad=15 +lo8=4 +phase=3" ;;
    mcufight) echo "+tad=30 +lo8=3 +wrd=0 +seed=5|+tad=5 +lo8=5 +wrd=25 +seed=6|+tad=15 +lo8=4 +phase=3" ;;
    snesfight) echo "+tad=30 +lo8=3 +wrd=0 +seed=5|+tad=5 +lo8=5 +wrd=0 +phase=4 +seed=16|+tad=15 +lo8=4 +wrd=0 +phase=3" ;;
    ramfight) echo "+tad=5 +lo8=5 +wrd=25 +seed=6|+tad=5 +lo8=5 +wrd=25 +phase=4 +seed=16|+tad=15 +lo8=5 +wrd=25 +seed=26" ;;
    noramgrant) echo "+tad=5 +lo8=5 +wrd=25 +seed=6|+tad=5 +lo8=5 +wrd=25 +phase=4 +seed=16|+tad=15 +lo8=5 +wrd=25 +seed=26" ;;
  esac
}
for mu in $MUTANTS; do
  for brd in mk3 mk2; do
    x=x_${brd}_$mu; bad=0; : > $B/$x.first
    IFS='|' read -r -a sets <<< "$(mut_runs $mu)"
    for a in "${sets[@]}"; do
      # shellcheck disable=SC2086
      vvp -n $B/$x +n=40 $a > $B/$x.out 2>&1
      if grep -q '^FAIL$' $B/$x.out; then bad=$((bad + 1)); [ -s $B/$x.first ] || grep -m1 ERROR $B/$x.out > $B/$x.first; fi
    done
    if [ $bad -gt 0 ]; then echo "  $x: caught in $bad of ${#sets[@]} ($(cut -c1-120 $B/$x.first))"
    else echo "  $x: NOT caught"; fail=1; fi
  done
done

echo "== refresh watch mutants (plain Mk.II core, each must FAIL)"
for mu in $RFMUTANTS; do
  x=y_mk2_$mu; bad=0; : > $B/$x.first
  for a in "+phase=0 +tad=30 +lo8=3 +seed=5" "+phase=4 +tad=5 +lo8=5 +seed=6" "+phase=8 +tad=15 +lo8=4 +seed=7"; do
    # shellcheck disable=SC2086
    vvp -n $B/$x +rfsh=1 +n=20 $a > $B/$x.out 2>&1
    if grep -q '^FAIL$' $B/$x.out; then bad=$((bad + 1)); [ -s $B/$x.first ] || grep -m1 ERROR $B/$x.out > $B/$x.first; fi
  done
  if [ $bad -gt 0 ]; then echo "  $x: caught in $bad of 3 ($(cut -c1-120 $B/$x.first))"
  else echo "  $x: NOT caught"; fail=1; fi
done
awk '/^m_mk2 / {n++} END {print "  plain Mk.II runs: " n}' $B/results.txt

[ $fail = 0 ] && echo "ALL PASS" || echo "SOMETHING FAILED (see the lines above)"
exit $fail
