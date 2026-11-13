#!/usr/bin/env python3
"""Bank $C4's free end back to $FF filler.

The menu's code in $C4 has to end below $C47000 (the guide viewer writes the rest of the
bank in menu mode), and bankcheck.py proves it by wanting $FF, the Makefile's own padding,
from $C47000 up: a table of zeros linked there must not pass for filler.  Since the image
has a bank after $C4 the linker fills $C4's free end with $00 instead.  The bank's last
object is c4end.a65, a mark; what follows the mark is the linker's fill and nothing else,
so it is checked to be all one filler byte and rewritten as $FF.  A bank without the mark,
or with anything but filler after it (an object linked after c4end.o65 in O65), fails the
build.
"""
import sys
from pathlib import Path

MARK = b"C4END\xa5\x5a\xc4"
BANK = 0x40000


def main() -> int:
    path = Path(sys.argv[1])
    img = bytearray(path.read_bytes())
    bank = img[BANK:BANK + 0x10000]
    at = bank.rfind(MARK)
    if at < 0:
        print("*** bank $C4 has no end mark: c4end.o65 must be linked (last of the bank's objects in O65)")
        return 1
    end = at + len(MARK)
    rest = bank[end:]
    if any(v not in (0x00, 0xFF) for v in rest) or (0x00 in rest and 0xFF in rest):
        first = next(i for i, v in enumerate(rest) if v not in (0x00, 0xFF)) if any(
            v not in (0x00, 0xFF) for v in rest) else 0
        print(f"*** bank $C4: bytes linked after the end mark (at $C4{end + first:04X}): "
              f"c4end.o65 must be the last of the bank's objects in O65")
        return 1
    img[BANK + end:BANK + 0x10000] = b"\xff" * len(rest)
    path.write_bytes(bytes(img))
    return 0


if __name__ == "__main__":
    sys.exit(main())
