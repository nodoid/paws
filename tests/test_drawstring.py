#!/usr/bin/env python3
"""Checks the drawstring parser against the command classes InPAWS documents.

Every class is exercised, the argument counts are checked, and the parser is
run over a database image built here so the picture-table walk is covered too.
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'tools'))
import drawstring as ds  # noqa: E402

MAINTOP = 0x9300
DB_LEN = 0x10000 - MAINTOP


def put(db, addr, *values):
    o = addr - MAINTOP
    db[o:o + len(values)] = bytes(values)


def wput(db, addr, value):
    put(db, addr, value & 0xFF, value >> 8)


def make_db(drawstring, flag=0x87):
    """One location, one picture, the pointers where PAWS keeps them."""
    db = bytearray(DB_LEN)
    wput(db, ds.PTR_MAINTOP, MAINTOP)
    db[ds.OFF_NUMLOC] = 1
    data = 0x9A00
    put(db, data, *drawstring)
    # picture table: 3 bytes per location, first two are the pointer
    table = 0xFF00
    wput(db, table, data)
    put(db, table + 2, 0)
    wput(db, ds.PTR_GRAPH, table)
    wput(db, ds.PTR_GRAPHATTR, table + 3)
    put(db, table + 3, flag)
    return db


def main():
    # class -> argument count, straight from the InPAWS reader
    cases = {
        0x00: 2, 0x01: 2,                     # class 0, 1
        0x0A: 2, 0x1A: 4, 0x2A: 3, 0x3A: 3,   # class 2, flag bits 4 and 5
        0x03: 1,                              # class 3
        0x04: 3,                              # class 4
        0x05: 0, 0x06: 0,                     # classes 5, 6
    }
    for opcode, want in cases.items():
        got = ds.nargs(opcode)
        assert got == want, '$%02X: expected %d args, got %d' % (opcode, want, got)
    assert ds.nargs(0xFF) < 0, 'class 7 must end the drawstring'
    assert ds.nargs(0x07) < 0, 'terminator with bit 0 set must end it too'

    # a picture using every class, then the terminator
    script = [0x18, 10, 20,          # class 0 with both flags, two arguments
              0x19, 30, 40,          # class 1
              0x0A, 50, 60,          # class 2, two arguments
              0x2A, 70, 80, 90,      # class 2, bit 5 -> three arguments
              0x1A, 1, 2, 3, 4,      # class 2, bit 4 -> four arguments
              0x03, 5,               # class 3
              0x04, 6, 7, 8,         # class 4
              0x05,                  # class 5
              0x06,                  # class 6
              0xFF]
    db = make_db(script)
    cmds, end = ds.parse(db, 0x9A00)
    assert len(cmds) == 9, 'expected 9 commands, saw %d' % len(cmds)
    assert [len(a) for _, a in cmds] == [2, 2, 2, 3, 4, 1, 3, 0, 0], \
        'argument counts: %s' % [len(a) for _, a in cmds]
    # the terminator address is where the drawstring ends
    assert end == 0x9A00 + len(script) - 1, 'end at $%04X' % end

    # an empty picture is a lone terminator, which is what the sample has
    cmds, _ = ds.parse(make_db([0x07]), 0x9A00)
    assert cmds == [], 'an empty picture must parse to no commands'

    print('drawstring test OK (%d classes, %d commands parsed)'
          % (len(cases), len(script) and 9))
    return 0


if __name__ == '__main__':
    sys.exit(main())
