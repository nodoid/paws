#!/usr/bin/env python3
"""Parse the drawstrings in a PAWS database image.

    python3 tools/drawstring.py <db image> [location ...]

The command layout comes from InPAWS (`src/Graficos.cpp`), whose commented-out
reader documents how many argument bytes follow each command:

    class = byte & 7
      0, 1  -> 2 arguments
      2     -> 2, 3 or 4 arguments, chosen by bits 4 and 5 of the byte:
               neither -> 2, bit 5 only -> 3, both -> 3, bit 4 only -> 4
      3     -> 1 argument
      4     -> 3 arguments
      5, 6  -> no arguments
      7     -> end of the drawstring

The class bytes line up with the sizes the technical guide gives for the
editor commands (INK/PAPER/FLASH/BRIGHT/INVERSE/OVER 1 byte, GOSUB 2, the
moves, plots, lines and fills 3, SHADE and TEXT 4, BLOCK 5), but which class is
which drawing operation is not recorded anywhere in the sources at hand - so
this tool reports classes and operands rather than names.
"""
import sys

MAINTOP = 0x9300
PTR_GRAPH = 0xFFF1
PTR_GRAPHATTR = 0xFFF3
PTR_MAINTOP = 0xFFFD
OFF_NUMLOC = 325


def word(db, addr):
    o = addr - MAINTOP
    return db[o] | (db[o + 1] << 8)


def nargs(cmd):
    cls = cmd & 7
    if cls in (0, 1):
        return 2
    if cls == 2:
        if cmd & 0x10 and cmd & 0x20:
            return 3
        if cmd & 0x10:
            return 4
        if cmd & 0x20:
            return 3
        return 2
    if cls == 3:
        return 1
    if cls == 4:
        return 3
    if cls in (5, 6):
        return 0
    return -1                      # class 7: end of drawstring


def parse(db, start):
    """Return (commands, end address); a command is (opcode, [args])."""
    out = []
    p = start - MAINTOP
    while 0 <= p < len(db):
        op = db[p]
        n = nargs(op)
        if n < 0:
            return out, MAINTOP + p
        args = [db[p + 1 + i] for i in range(n)]
        out.append((op, args))
        p += 1 + n
    return out, None


def main():
    db = open(sys.argv[1], 'rb').read()
    maintop = word(db, PTR_MAINTOP) if len(db) > PTR_MAINTOP - MAINTOP + 1 else 0
    if maintop != MAINTOP:
        print('not a PAWS image: MAINTOP reads $%04X' % maintop)
        return 1
    top = word(db, PTR_GRAPH)
    attrs = word(db, PTR_GRAPHATTR)
    nloc = db[OFF_NUMLOC]
    print('%d locations, picture table at $%04X, flags at $%04X'
          % (nloc, top, attrs))

    want = [int(a) for a in sys.argv[2:]] or range(nloc)
    for loc in want:
        if loc >= nloc:
            continue
        entry = top + 3 * loc
        ptr = word(db, entry)
        flag = db[attrs + loc - MAINTOP] if attrs + loc - MAINTOP < len(db) else 0
        cmds, end = parse(db, ptr)
        size = (end - ptr) if end else 0
        print('\nlocation %d: flag $%02X (%s), drawstring at $%04X, %d bytes'
              % (loc, flag,
                 'drawn on arrival' if flag & 0x80 else 'subroutine',
                 ptr, size))
        if not cmds:
            print('  (empty)')
        for op, args in cmds:
            flags = []
            # bits 3 and 4 carry the editor's two drawing flags (inverse and
            # over, in an order the sources here do not pin down)
            if op & 0x08:
                flags.append('flag3')
            if op & 0x10:
                flags.append('flag4')
            print('  %02X  class %d  args %-8s %s'
                  % (op, op & 7, ' '.join('%02X' % a for a in args),
                     ','.join(flags)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
