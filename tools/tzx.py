#!/usr/bin/env python3
"""Minimal TZX reader: lists blocks and extracts the data payloads.

Supports the block types used by PAWS (0x10 standard, 0x11 turbo, 0x12 pure
tone, 0x13 pulse sequence, 0x14 pure data, 0x15 direct recording, 0x19
generalised data, 0x20 pause, 0x21 group start, 0x22 group end, 0x23 jump,
0x24 loop start, 0x25 loop end, 0x2A, 0x30 text, 0x31 message, 0x32 archive).
Anything else aborts with the block id so nothing is silently skipped.
"""
import struct
import sys


def parse(path):
    d = open(path, 'rb').read()
    assert d[:7] in (b'ZXTape!', b'ZXTape\x1a'), d[:8]
    assert d[7] == 0x1A
    i = 10
    blocks = []
    while i < len(d):
        bid = d[i]
        off = i
        i += 1
        if bid == 0x10:
            pause = struct.unpack_from('<H', d, i)[0]; i += 2
            n = struct.unpack_from('<H', d, i)[0]; i += 2
            blocks.append((bid, off, pause, d[i:i + n])); i += n
        elif bid == 0x11:
            tp, sp, tps, last, tpb, nb = struct.unpack_from('<HHBBB', d, i); i += 8
            n = struct.unpack_from('<H', d, i)[0]; i += 2
            blocks.append((bid, off, last, d[i:i + n])); i += n
        elif bid == 0x12:
            i += 2
        elif bid == 0x13:
            n = d[i]; i += 1 + 2 * n
        elif bid == 0x14:
            tps, tpb, last = struct.unpack_from('<HHB', d, i); i += 5
            n = struct.unpack_from('<I', d, i)[0]; i += 4
            blocks.append((bid, off, last, d[i:i + n])); i += n
        elif bid == 0x15:
            tps, tpb, last = struct.unpack_from('<HHB', d, i); i += 5
            n = struct.unpack_from('<I', d, i)[0]; i += 4
            blocks.append((bid, off, last, d[i:i + n])); i += n
        elif bid == 0x19:
            n = struct.unpack_from('<I', d, i)[0]; i += 4
            blocks.append((bid, off, None, d[i:i + n])); i += n
        elif bid == 0x20:
            i += 2
        elif bid == 0x32:
            n = struct.unpack_from('<H', d, i)[0]; i += 2 + n
        elif bid == 0x26:
            n = struct.unpack_from('<H', d, i)[0]; i += 2 + 3 * n
        elif bid == 0x27:
            i += 1
        elif bid == 0x28:
            n = struct.unpack_from('<H', d, i)[0]; i += 2 + n
        elif bid == 0x2B:
            i += 5
        elif bid == 0x30:
            n = d[i]; i += 1 + n
        elif bid == 0x31:
            n = d[i]; i += 2 + n
        elif bid == 0x33:
            n = d[i]; i += 1 + 3 * n
        elif bid == 0x35:
            n = struct.unpack_from('<I', d, i)[0]; i += 4 + 2 + n
        elif bid == 0x5A:
            i += 9
        else:
            raise SystemExit('unsupported TZX block 0x%02X at %d' % (bid, off))
    return blocks


if __name__ == '__main__':
    for path in sys.argv[1:]:
        print('=' * 70)
        print(path)
        tot = 0
        for k, (bid, off, flag, data) in enumerate(parse(path)):
            tot += len(data)
            head = data[:18].hex()
            print('%2d  id=%02X off=%6d len=%5d %s %s'
                  % (k, bid, off, len(data), ('last=%d' % flag) if flag is not None else '        ', head))
        print('total payload bytes:', tot)
