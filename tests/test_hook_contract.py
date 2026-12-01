#!/usr/bin/env python3
"""The in-game hook contract of snes/utils/hookcheck.py against the RTL of every core.

hookcheck.py checks the menu's hook stub (snes/nmihook.a65) after each link against two
tables, FPGA_SITES (the BRAM addresses where the FPGA serves its bytes) and FPGA_OFFSETS
(the branch offsets it serves, and the labels they land on).  This checks the tables against
verilog/<core>/address.v (branch1/2/3_enable, return_vector_enable) and cheat.v
(branchN_offset = 8'hXX, with the label named in its comment): a core whose RTL serves an
address or an offset the tables do not have fails here, and so would the stub in that core.

Cores without the hook (sgb, gbc) have neither and are skipped.  Run: python3 tests/test_hook_contract.py
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "snes" / "utils"))
import hookcheck  # noqa: E402

SITE_OF = {"branch1_enable": "nmi_branch1", "branch2_enable": "nmi_branch2",
           "branch3_enable": "nmi_branch3", "return_vector_enable": "nmi_retvec"}
# cheat.v's comment for the offset that falls through to the manual pad read
COMMENT_ALIAS = {"continue": "nmi_manual_read"}


def main() -> int:
    bad, cores = [], 0
    for core in sorted((ROOT / "verilog").glob("sd2snes_*")):
        addr, cheat = core / "address.v", core / "cheat.v"
        sites = {}
        if addr.exists():
            for m in re.finditer(r"assign\s+(\w+_enable)\s*=\s*\(SNES_ADDR\s*==\s*24'h([0-9A-Fa-f]{6})\)",
                                 addr.read_text(errors="replace")):
                if m.group(1) in SITE_OF:
                    sites[SITE_OF[m.group(1)]] = int(m.group(2), 16)
        offsets = []
        if cheat.exists():
            for m in re.finditer(r"branch([123])_offset\s*=\s*8'h([0-9A-Fa-f]{2})\s*;\s*(?://\s*(\w+))?",
                                 cheat.read_text(errors="replace")):
                offsets.append((int(m.group(1)), int(m.group(2), 16), m.group(3)))
        if not sites and not offsets:
            continue
        cores += 1
        for label, a in sites.items():
            if hookcheck.FPGA_SITES[label] != a:
                bad.append(f"{core.name}: {label} served at ${a:04X}, hookcheck.py has "
                           f"${hookcheck.FPGA_SITES[label]:04X}")
        for n, off, comment in offsets:
            target = hookcheck.FPGA_OFFSETS[n].get(off)
            if target is None:
                bad.append(f"{core.name}: branch{n}_offset 8'h{off:02x} is not in hookcheck.py")
            elif comment and COMMENT_ALIAS.get(comment, comment) != target:
                bad.append(f"{core.name}: branch{n}_offset 8'h{off:02x} says {comment}, "
                           f"hookcheck.py lands it on {target}")
    if not cores:
        print("FAIL no core with the hook under verilog/")
        return 1
    if bad:
        print("FAIL the hook contract:\n  " + "\n  ".join(bad))
        return 1
    print(f"PASS hook contract: {cores} cores serve what hookcheck.py checks the stub against")
    return 0


if __name__ == "__main__":
    sys.exit(main())
