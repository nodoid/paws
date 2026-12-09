#!/usr/bin/env python3
"""Fail a PAWS build when its BSS leaves too little room below $4700.

The linker only complains once BSS runs into the database at $4700.  Both
builds are close enough to that ceiling that a small feature can eat the last
few bytes silently, so this guard reserves a minimum amount of headroom.
"""
import re
import sys

TOP = 0x4700


def main():
    if len(sys.argv) < 2:
        sys.exit("usage: check_mem.py <map> [minimum-free-bytes] [label]")
    mapfile = sys.argv[1]
    label = sys.argv[3] if len(sys.argv) > 3 else "BSS"
    try:
        minimum = int(sys.argv[2], 0) if len(sys.argv) > 2 else 32
    except ValueError:
        sys.exit("memory guard: minimum must be decimal or 0x...")

    start = end = None
    with open(mapfile, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = re.match(r"^BSS\s+([0-9A-Fa-f]+)\s+([0-9A-Fa-f]+)", line)
            if m:
                start = int(m.group(1), 16)
                end = int(m.group(2), 16)

    if end is None:
        sys.exit("memory guard: no BSS segment in %s" % mapfile)

    # The editor puts BSS above the database, below its 192-byte C stack at
    # $BAC0.  The game and test builds keep BSS below the image.
    top = 0xBAC0 if start is not None and start >= 0xB800 else TOP
    free = top - end
    if free < minimum:
        sys.exit("memory guard: %s BSS ends at $%04X; %d bytes free, "
                 "minimum is %d" % (label, end, free, minimum))
    print("memory guard: %s BSS ends at $%04X, %d bytes free "
          "(minimum %d)" % (label, end, free, minimum))


if __name__ == "__main__":
    main()
