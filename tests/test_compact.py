#!/usr/bin/env python3
"""Tests for tools/compact.py.

A compacted image must read back identically - texts, vocabulary,
connections, processes and graphics - through the same PAWDB parser the rest
of the tools use.  Pristine images must come out byte-for-byte unchanged
(nothing to reclaim), and images with editor garbage must lose exactly the
dead bytes and get the gap back.
"""
import struct
import sys

sys.path.insert(0, 'tools')

import compact
from pawdb import (PAWDB, PTR_LOCALIDADES, PTR_MENSAJES, PTR_OBJETOS,
                   PTR_SYSMENSAJES)

O = compact.MAINTOP
TEXT_TABLES = ((PTR_OBJETOS, 'numobj'), (PTR_LOCALIDADES, 'numloc'),
               (PTR_MENSAJES, 'nummsg'), (PTR_SYSMENSAJES, 'numsys'))


def word(image, a):
    return image[a - O] | (image[a - O + 1] << 8)


def putw(image, a, v):
    image[a - O:a - O + 2] = struct.pack('<H', v)


def texts(db):
    out = []
    for tbl, count in TEXT_TABLES:
        base = db.word(tbl)
        for i in range(getattr(db, count)):
            out.append(db.text_bytes(db.word(base + 2 * i))[0])
    return out


def same(a, b):
    assert texts(a) == texts(b), 'texts differ'
    assert a.connections() == b.connections(), 'connections differ'
    assert [v[:3] for v in a.vocabulary()] == [v[:3] for v in b.vocabulary()], \
        'vocabulary differs'
    assert [[(v, n, c) for (v, n, _a, c) in es] for es in a.processes()] == \
           [[(v, n, c) for (v, n, _a, c) in es] for es in b.processes()], \
        'processes differ'
    assert a.graphics() == b.graphics(), 'graphics differ'
    for prop in ('numobj', 'numloc', 'nummsg', 'numsys', 'numpro'):
        assert getattr(a, prop) == getattr(b, prop), prop + ' changed'


def gap(db):
    return db.word(0xFFEF) - db.word(0xFFED)


def pristine(path):
    image = open(path, 'rb').read()
    out, st = compact.compact_image(image)
    assert len(out) == len(image), 'image length changed'
    assert out == image, path + ': pristine image changed'
    same(PAWDB(image), PAWDB(out))
    assert st['reclaimed'] == 0, (path, st)
    assert gap(PAWDB(out)) == gap(PAWDB(image)), path
    print('%s: %d bytes, reclaims 0' % (path, len(image)))


def junk():
    image = bytearray(open('build/test.dat', 'rb').read())
    f = word(image, 0xFFED)
    image[f - O:f - O + 20] = b'GARBAGE!' + b'\x00' * 12
    putw(image, 0xFFED, f + 20)
    out, st = compact.compact_image(bytes(image))
    assert st['reclaimed'] == 20, st
    assert word(out, 0xFFED) == f, 'data end not restored'
    same(PAWDB(open('build/test.dat', 'rb').read()), PAWDB(out))
    print('junk: reclaimed %d bytes' % st['reclaimed'])


def amend():
    """Mimic the editor: copy a text to the gap and repoint its table entry."""
    base_image = open('build/test.dat', 'rb').read()
    image = bytearray(base_image)
    tbl = word(image, PTR_LOCALIDADES)
    old = word(image, tbl)
    p = old
    while image[p - O] != 0xE0:
        p += 1
    n = p - old + 1
    f = word(image, 0xFFED)
    image[f - O:f - O + n] = image[old - O:old - O + n]
    putw(image, tbl, f)
    putw(image, 0xFFED, f + n)
    before = PAWDB(bytes(image))
    assert gap(before) < gap(PAWDB(base_image)), 'amend did not use the gap'
    out, st = compact.compact_image(bytes(image))
    assert st['reclaimed'] == n, (st, n)
    assert gap(PAWDB(out)) == gap(PAWDB(base_image)), 'gap not restored'
    same(PAWDB(base_image), PAWDB(out))
    print('amend: reclaimed %d bytes' % st['reclaimed'])


def compressed():
    image = open('build/test-c.dat', 'rb').read()
    out, st = compact.compact_image(image)
    a, b = PAWDB(image), PAWDB(out)
    same(a, b)
    assert a.abbreviations() == b.abbreviations(), 'dictionary changed'
    assert gap(b) >= gap(a), (gap(a), gap(b))
    print('compressed: reclaimed %d bytes, gap %d' % (st['reclaimed'], gap(b)))


def fonts_refused():
    image = bytearray(open('build/test.dat', 'rb').read())
    image[compact.OFF_NUMFONTS] = 1
    try:
        compact.compact_image(bytes(image))
    except SystemExit as e:
        assert 'character set' in str(e), e
    else:
        raise AssertionError('custom character sets were not refused')
    print('custom character sets refused')


def main():
    pristine('build/test.dat')
    pristine('examples/paws-sample.dat')
    junk()
    amend()
    compressed()
    fonts_refused()
    print('compact test OK')
    return 0


if __name__ == '__main__':
    sys.exit(main())
