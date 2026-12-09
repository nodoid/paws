#!/usr/bin/env python3
"""Round-trip test for tools/compress.py.

Builds a database with a realistic amount of text, compresses it with the
PAWS-format compressor, and checks that every table reads back the same:
texts (after expanding the tokens through the dictionary the compressor
wrote), connections, vocabulary and process condacts.  Also checks that the
free gap actually grows on a database with enough text, and that applying
the compressor to the demo database keeps its texts.
"""
import sys

sys.path.insert(0, 'tools')

import compress
import mkdb
from pawdb import PAWDB, PTR_LOCALIDADES, PTR_MENSAJES, PTR_OBJETOS, PTR_SYSMENSAJES

TEXT_TABLES = [PTR_OBJETOS, PTR_LOCALIDADES, PTR_MENSAJES, PTR_SYSMENSAJES]


def expand(db, raw):
    ab = db.abbreviations()
    out = []
    for c in raw:
        if c > 164 and ab and c in ab:
            out.append(ab[c].decode('latin-1'))
        elif 32 <= c < 127:
            out.append(chr(c))
        else:
            out.append(chr(c))
    return ''.join(out)


def texts(db):
    """[ (table index, entry index, expanded text) ] in table order."""
    counts = [db.numobj, db.numloc, db.nummsg, db.numsys]
    out = []
    for ti, (tbl, count) in enumerate(zip(TEXT_TABLES, counts)):
        base = db.ptr(tbl)
        for i in range(count):
            a = db.word(base + 2 * i)
            raw, _ = db.text_bytes(a)
            out.append((ti, i, expand(db, raw)))
    return out


def check_same(before, after):
    assert texts(before) == texts(after), 'texts differ'
    assert before.connections() == after.connections(), 'connections differ'
    assert [v[:3] for v in before.vocabulary()] == \
           [v[:3] for v in after.vocabulary()], 'vocabulary differs'
    pb = [[(v, n, c) for (v, n, _a, c) in es] for es in before.processes()]
    pa = [[(v, n, c) for (v, n, _a, c) in es] for es in after.processes()]
    assert pb == pa, 'processes differ'


def build_big():
    sentence = ('THE OLD HOUSE STANDS AT THE END OF THE NARROW ROAD AND '
                'THERE IS A SMALL GARDEN IN FRONT OF IT WITH A STONE WALL '
                'AND A WOODEN GATE THAT CREAKS IN THE WIND. ')
    other = ('YOU CAN SEE A TABLE AND A CHAIR AND A LAMP ON THE TABLE, '
             'AND THE WINDOW LOOKS OUT OVER THE GARDEN AND THE HILLS. ')
    db = mkdb.DB()
    db.word(1, mkdb.VERB, '*').word(255, mkdb.VERB, '_')
    db.word(14, mkdb.VERB, 'NORTH').word(15, mkdb.VERB, 'SOUTH')
    db.word(30, mkdb.VERB, 'LOOK').word(40, mkdb.VERB, 'TAKE')
    db.word(100, mkdb.NOUN, 'LAMP')
    for i in range(120):
        db.location(('LOCATION NUMBER %d. ' % i) + (sentence if i % 2 else other))
    for i in range(60):
        db.message('MESSAGE NUMBER %d. THE THING YOU WANTED IS NOT HERE. ' % i)
    db.sysmessage(0, 'IT IS TOO DARK TO SEE ANYTHING IN THIS PLACE. ')
    for i in range(20):
        db.obj('OBJECT %d' % i, noun=100, adj=0, start=0)
    for i in range(120):
        if i < 119:
            db.connect(i, 14, i + 1)
            db.connect(i, 15, i - 1 if i else 0)
    db.process([(30, 0, [('MESSAGE', 0)])])
    db.process([])
    return db.build()


def check_big():
    image = build_big()
    before = PAWDB(image)
    gap_before = before.word(0xFFEF) - before.word(0xFFED)
    out = compress.compress_image(image)
    assert len(out) == len(image), 'image size changed'
    after = PAWDB(out)
    check_same(before, after)
    gap_after = after.word(0xFFEF) - after.word(0xFFED)
    assert after.abbreviations() is not None, 'no dictionary written'
    dic = after.abbreviations()
    assert len(dic) == 91, len(dic)
    assert gap_after > gap_before, (gap_before, gap_after)
    print('big database: gap %d -> %d (+%d)' % (gap_before, gap_after,
                                                gap_after - gap_before))


def check_demo(path='build/test.dat'):
    image = open(path, 'rb').read()
    before = PAWDB(image)
    after = PAWDB(compress.compress_image(image))
    check_same(before, after)
    print('demo database: %s round-trips' % path)


def main():
    check_big()
    check_demo()
    print('compress test OK')
    return 0


if __name__ == '__main__':
    sys.exit(main())
