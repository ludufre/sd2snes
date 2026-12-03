#!/usr/bin/env python3
"""Check the in-game hook stub and the routines the menu copies to WRAM/BRAM, after the link.

Nothing else notices when one of these moves: a byte more or less in snes/nmihook.a65 links
clean and breaks every game that runs with the hook, and a routine that outgrows the byte
count main.a65 copies runs off its end in WRAM.  What is checked (the $(MAP) rule of
snes/Makefile runs this on every build):

 - the FPGA's side (verilog/<core>/address.v and cheat.v): it serves fixed bytes in place of
   the stub's three `bra -` and of the low byte of its `jmp ($ff77)`, at fixed BRAM addresses,
   and the branch offsets it serves are fixed distances to the stub's labels.  FPGA_SITES and
   FPGA_OFFSETS below are that contract; tests/test_hook_contract.py checks them against the
   RTL of every core in verilog/.
 - the firmware's side: the stub is copied to BRAM_PAYLOAD (BRAM_SIZE bytes, src/snes.c), the
   reset hook is entered at BRAM_RESET_HOOK, EnableIngamePad2 rewrites the pad store at
   HOOK_PADSTORE_OFF (src/snes.c), and the WRAM cheats start at NMI_WRAM_CHEATS.
 - main.a65: store_wram_routines and store_blockram_routine copy fixed byte counts (the mvn's
   A + 1) to fixed WRAM/BRAM addresses.  Each routine has to fit its count (its *_end label)
   and the slots must not overlap; data.a65's variables have to end below WINDOW_STACK_BASE.

Usage: hookcheck.py <snes dir>   (its nmihook.map, main.map, data.map, memmap.i65, main.a65,
                                  and ../src/snes.c)
"""
import re
import sys
from pathlib import Path

# The BRAM address of the byte the FPGA serves for each label's instruction operand
# (verilog/<core>/address.v: branch1/2/3_enable, return_vector_enable).
FPGA_SITES = {"nmi_branch1": 0x2A1F, "nmi_branch2": 0x2A59, "nmi_branch3": 0x2A5E,
              "nmi_retvec": 0x2A6C}
# branchN -> {offset the FPGA serves (cheat.v branchN_offset): the label it must land on}
FPGA_OFFSETS = {
    1: {0x00: "nmi_manual_read", 0x30: "nmi_echocmd", 0x3A: "nmi_patches",
        0x3F: "nmi_savestate", 0x43: "nmi_exit"},
    2: {0x00: "nmi_patches", 0x05: "nmi_savestate", 0x09: "nmi_exit", 0x14: "nmi_stop"},
    3: {0x00: "nmi_savestate", 0x04: "nmi_exit"},
}
# routine copied by main.a65 -> the label right after its last byte
COPY_END = {
    "wram_routine_src": "wram_routine_end",
    "store_blockram_routine_src": "store_blockram_routine_end",
    "fadeloop": "fadeloop_copy_end",
    "wram_wait_mcu_src": "wram_wait_mcu_end",
    "wram_load_ultra16_cfg_src": "wram_load_ultra16_cfg_end",
    "WRAM_FADELOOP": "fadeloop_copy_end",   # store_blockram_routine: the fadeloop, again
}
COPY_START = {"WRAM_FADELOOP": "fadeloop"}


def read_map(path: Path) -> dict:
    labels = {}
    for line in path.read_text(errors="replace").splitlines():
        m = re.match(r"\s*([0-9A-Fa-f]{6})\s+(\w+)\s*$", line)
        if m:
            labels[m.group(2)] = int(m.group(1), 16)
    return labels


def read_defines(path: Path) -> dict:
    out = {}
    for line in path.read_text(errors="replace").splitlines():
        m = re.match(r"#define\s+(\w+)\s+\$([0-9A-Fa-f]+)\b", line)
        if m:
            out[m.group(1)] = int(m.group(2), 16)
    return out


def main() -> int:
    snes = Path(sys.argv[1] if len(sys.argv) > 1 else ".")
    bad = []
    hook = read_map(snes / "nmihook.map")
    main_map = read_map(snes / "main.map")
    data_map = read_map(snes / "data.map")
    mm = read_defines(snes / "memmap.i65")
    snes_c = (snes / "../src/snes.c").read_text(errors="replace")

    def need(table, label, where):
        if label not in table:
            bad.append(f"{label}: not in {where}")
            return None
        return table[label]

    base = need(hook, "nmihook", "nmihook.map")
    if base is None:
        print("hookcheck: " + "; ".join(bad))
        return 1
    payload = mm["BRAM_PAYLOAD"]

    def bram(label):
        a = need(hook, label, "nmihook.map")
        return None if a is None else payload + (a - base)

    # the FPGA's bytes: each site is the operand byte, right after the opcode at the label
    for label, site in FPGA_SITES.items():
        a = bram(label)
        if a is not None and a + 1 != site:
            bad.append(f"{label}: its operand is at ${a + 1:04X}, the FPGA serves ${site:04X}")
    for n, offsets in FPGA_OFFSETS.items():
        site = bram(f"nmi_branch{n}")
        if site is None:
            continue
        for off, target in offsets.items():
            t = bram(target)
            if t is not None and t - (site + 2) != off:
                bad.append(f"branch{n} -> {target}: distance ${t - (site + 2):02X}, "
                           f"cheat.v serves ${off:02X}")

    # the firmware's offsets
    reset = bram("resethook")
    if reset is not None and reset != mm["BRAM_RESET_HOOK"]:
        bad.append(f"resethook at ${reset:04X}, BRAM_RESET_HOOK is ${mm['BRAM_RESET_HOOK']:04X}")
    end = bram("nmihook_end")
    m = re.search(r"#define\s+BRAM_SIZE\s+\(256 - \(SNESCMD_INGAME_HOOK - SNESCMD_MCU_CMD\)\)", snes_c)
    bram_size = 256 - (mm["BRAM_PAYLOAD"] - mm["MCU_CMD"]) if m else None
    if bram_size is None:
        bad.append("src/snes.c: BRAM_SIZE is no longer 256 - (SNESCMD_INGAME_HOOK - SNESCMD_MCU_CMD)")
    if end is not None:
        if end > mm["NMI_WRAM_CHEATS"]:
            bad.append(f"the stub ends at ${end:04X}, past NMI_WRAM_CHEATS ${mm['NMI_WRAM_CHEATS']:04X}")
        if bram_size is not None and end - payload > bram_size:
            bad.append(f"the stub is {end - payload} B, the firmware copies {bram_size} (BRAM_SIZE)")
    m = re.search(r"#define\s+HOOK_PADSTORE_OFF\s+\(?(\d+)\)?", snes_c)
    pad = bram("nmi_padstore")
    if not m:
        bad.append("src/snes.c: HOOK_PADSTORE_OFF not found")
    elif pad is not None and pad - payload != int(m.group(1)):
        bad.append(f"the pad store is at offset {pad - payload}, HOOK_PADSTORE_OFF is {m.group(1)}")

    # the late-NMI check: where the firmware reads it in the menu image, how much it copies,
    # where it runs (past the longest WRAM chain, below the command bytes), and the fixed
    # BRAM addresses it goes back to (branch1) and restores (the pad store)
    m_off = re.search(r"#define\s+HOOK_LATE_SRC_OFF\s+\(?(0x[0-9a-fA-F]+|\d+)\)?", snes_c)
    m_len = re.search(r"#define\s+HOOK_LATE_SIZE\s+\(?(\d+)\)?", snes_c)
    ext = need(hook, "nmi_late_ext", "nmihook.map")
    ext_end = need(hook, "nmi_late_ext_end", "nmihook.map")
    if not (m_off and m_len):
        bad.append("src/snes.c: HOOK_LATE_SRC_OFF / HOOK_LATE_SIZE not found")
    elif ext is not None and ext_end is not None:
        if ext - base != int(m_off.group(1), 0):
            bad.append(f"nmi_late_ext is at offset ${ext - base:02X}, HOOK_LATE_SRC_OFF is {m_off.group(1)}")
        if ext_end - ext != int(m_len.group(1)):
            bad.append(f"nmi_late_ext is {ext_end - ext} B, HOOK_LATE_SIZE is {m_len.group(1)}")
        br1 = bram("nmi_branch1")
        if br1 is not None and mm.get("NMI_BRANCH1") != br1:
            bad.append(f"NMI_BRANCH1 is ${mm.get('NMI_BRANCH1', 0):04X}, the stub's branch1 is at ${br1:04X}")
        m_max = re.search(r"#define\s+CHEAT_WRAM_MAX\s+\(?(\d+)\)?",
                          (snes / "../src/cheat.h").read_text(errors="replace"))
        top = mm["NMI_WRAM_CHEATS"] + 6 * (int(m_max.group(1)) if m_max else 99) + 1
        if mm["NMI_LATE_EXT"] < top or mm["NMI_LATE_EXT"] + (ext_end - ext) > 0x2BA0:
            bad.append(f"NMI_LATE_EXT ${mm['NMI_LATE_EXT']:04X}+{ext_end - ext} is not inside ${top:04X}-$2B9F")
        if mm.get("NMI_PAD") != 0x2BF0:
            bad.append("nmi_late_irq puts back `sta @$002BF0` (lda #$f08f): NMI_PAD moved")
        if pad is not None and mm["NMI_PADSTORE"] != pad:
            bad.append(f"NMI_PADSTORE is ${mm['NMI_PADSTORE']:04X}, the stub's pad store is at ${pad:04X}")

    # main.a65's copies: lda #count-1 / ldx #!source / ldy #!destination / [phb] / mvn
    src = (snes / "main.a65").read_text(errors="replace")
    copies = re.findall(r"lda #\$([0-9a-fA-F]{4})\s*\n\s*ldx #!(\w+)\s*\n\s*ldy #!(\w+)\s*\n"
                        r"(?:\s*phb\s*\n)?\s*mvn", src)
    if len(copies) < 6:
        bad.append(f"main.a65: {len(copies)} of the 6 routine copies found (the copy loop changed shape?)")
    slots = []
    for count, source, dest in copies:
        n = int(count, 16) + 1
        start = need(main_map, COPY_START.get(source, source), "main.map")
        stop_label = COPY_END.get(source)
        if stop_label is None:
            bad.append(f"main.a65 copies {source}: hookcheck.py has no end label for it")
            continue
        stop = need(main_map, stop_label, "main.map")
        if start is not None and stop is not None and stop - start > n:
            bad.append(f"{source}: {stop - start} B, main.a65 copies {n}")
        if dest not in mm:
            bad.append(f"{dest}: not a #define of memmap.i65")
            continue
        slots.append((mm[dest], n, dest))
    wram = sorted(s for s in slots if s[0] >= 0x7E0000)
    for (a, n, name), (b, _, nxt) in zip(wram, wram[1:]):
        if a + n > b:
            bad.append(f"{name} (${a:06X} + {n}) runs into {nxt} (${b:06X})")
    for a, n, name in slots:
        if a < 0x7E0000 and a + n > 0x2C00:
            bad.append(f"{name} (${a:04X} + {n}) runs past the BRAM ($2BFF)")

    data_end = need(data_map, "_END", "data.map")
    if data_end is not None and "WINDOW_STACK_BASE" in mm and data_end > mm["WINDOW_STACK_BASE"]:
        bad.append(f"data.a65 ends at ${data_end:06X}, past WINDOW_STACK_BASE ${mm['WINDOW_STACK_BASE']:06X}")

    if bad:
        print("hookcheck: the hook stub or a copied routine moved:\n  " + "\n  ".join(bad))
        return 1
    print(f"hookcheck: hook stub {end - payload if end else '?'} B, offsets ok; {len(copies)} routine copies fit")
    return 0


if __name__ == "__main__":
    sys.exit(main())
