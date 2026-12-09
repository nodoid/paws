#!/usr/bin/env python3
"""Compress the text in a PAWS database, the way PAWS' own compressor does.

Format (see reference/paw_technical_guide.txt, "Compress Text"):

* a 222-byte expansion dictionary is added to the database and the word at
  MAINTOP+332 is pointed at it;
* the text of every location, message, system message and object is scanned
  and 90 common letter groupings are replaced by single-byte tokens;
* in an uncompressed database text bytes 165-255 expand to the Spectrum
  keywords (or nothing, in this port); in a compressed one they expand to
  the groupings stored in the dictionary.

The dictionary layout is the one the interpreter walks (src/paw.c,
paw_print_abbr): entries follow each other, a character with bit 7 set ends
an entry, and entry 0 is a dummy because token codes start at 165 and the
interpreter indexes entries 1..90.  The dictionary is plain ASCII; the text
itself stays XOR 0xFF as PAWS stores it, and a token is stored as
(255 - code).

Nothing is invented about the *file*: any set of 90 groupings is valid,
because the dictionary needed to expand them travels in the same file (that
is what makes a compressed Spectrum database readable by the Spectrum
interpreter, and by this port's).

The image is compacted: the texts are rewritten shorter, everything above
them moves down by the bytes saved, and every pointer into the moved region
is relocated - the four text tables, the graphics drawstring table and the
header words.  The dictionary goes into the free gap, so the editor's
"Free Memory" shows what is actually left.
"""
import sys

from pawdb import (MAINTOP, PAWDB, PTR_CONEXIONES, PTR_LOCALIDADES, PTR_MENSAJES,
                   PTR_OBJETOS, PTR_PROCESOS, PTR_SYSMENSAJES, load_dat)

# The fixed part of the header at the top of the image: $FFD4 upwards does not
# move (the graphics block ends at $FFD3, and the words PAWS reads live at
# fixed addresses $FFD9..$FFFD).
TOP_FIXED = 0xFFD4
OFF_ABBREV = 332
PTR_FINDATOS = 0xFFED

# Common English letter groupings, most useful first.  Ninety are taken
# within 221 bytes, so the dictionary plus its dummy entry is the 222 bytes
# PAWS uses.
_CANDIDATES = [
    b'THE', b'ING', b'TION', b'AND', b'ION', b'ENT', b'HER', b'THAT', b'TH',
    b'HE', b'IN', b'ER', b'AN', b'RE', b'ON', b'ST', b'EN', b'AT', b'ES',
    b'OR', b'TE', b'OF', b'ED', b'IS', b'IT', b'AL', b'AR', b'ND', b'TO',
    b'NT', b'NG', b'SE', b'HA', b'AS', b'OU', b'IO', b'LE', b'VE', b'CO',
    b'ME', b'DE', b'RI', b'RO', b'IC', b'NE', b'EA', b'RA', b'CE', b'LI',
    b'CH', b'BE', b'MA', b'SI', b'OM', b'UR', b'CA', b'EL', b'TA', b'LA',
    b'NS', b'RS', b'LL', b'OU', b'OO', b'EE', b'TT', b'SS', b'FF', b'PP',
    b' A', b' E', b' T', b' S', b' D', b' N', b' R', b' O', b' Y', b' F',
    b' H', b' L', b' M', b' W', b' U', b' C', b' G', b' P', b' B', b' K',
    b' I', b' V', b'ER ', b'LY', b'ED ', b'NG ', b'ST ', b' T', b'TH',
    b'IN ', b'ON ', b'AN ', b'RE ', b'HE ', b'E ', b'T ', b'S ', b'D ',
    b'N ', b'R ', b'O ', b'Y ', b'F ', b'H ', b'L ', b'M ', b'W ', b'U ',
    b'C ', b'G ', b'P ', b'B ', b'K ', b'I ', b'A ', b'V ', b'. ',
]

GROUPS = []
_total = 0
for _g in _CANDIDATES:
    if len(GROUPS) == 90:
        break
    if _g not in GROUPS and _total + len(_g) <= 221:
        GROUPS.append(_g)
        _total += len(_g)
if len(GROUPS) < 90:
    for _c in range(65, 91):
        for _d in range(65, 91):
            _g = bytes([_c, _d])
            if len(GROUPS) == 90:
                break
            if _g not in GROUPS and _total + 2 <= 221:
                GROUPS.append(_g)
                _total += 2
assert len(GROUPS) == 90, len(GROUPS)
assert _total <= 221, _total


def dictionary(groups):
    """Dictionary bytes: dummy entry, then one entry per grouping."""
    out = bytearray(b'\x80')
    for g in groups:
        out += g[:-1] + bytes([g[-1] | 0x80])
    return bytes(out)


def make_codes(groups):
    """First token code for each grouping: 165, 166, ..."""
    return {g: 165 + i for i, g in enumerate(groups)}


class Encoder:
    """Longest-match tokeniser: groupings by first character, then code."""

    def __init__(self, groups):
        self.groups = groups
        self.codes = {g: 165 + i for i, g in enumerate(groups)}
        self.by_first = {}
        for g in groups:
            self.by_first.setdefault(g[0], []).append(g)

    def text(self, text):
        out = bytearray()
        i = 0
        n = len(text)
        while i < n:
            c = text[i]
            best = None
            best_len = 0
            if 32 <= c < 127:
                for g in self.by_first.get(c, ()):
                    if len(g) > best_len and text.startswith(g, i):
                        best, best_len = g, len(g)
            if best is not None:
                out.append(self.codes[best] ^ 0xFF)
                i += best_len
            else:
                out.append(c ^ 0xFF)
                i += 1
        return bytes(out)


def texts_of(db):
    """(table pointer word address, count) for the four text tables."""
    return [
        (PTR_OBJETOS, db.numobj),
        (PTR_LOCALIDADES, db.numloc),
        (PTR_MENSAJES, db.nummsg),
        (PTR_SYSMENSAJES, db.numsys),
    ]


def read_texts(db):
    """{address: raw decoded text} for every text entry."""
    out = {}
    for tbl, count in texts_of(db):
        base = db.ptr(tbl)
        for i in range(count):
            a = db.word(base + 2 * i)
            raw, _ = db.text_bytes(a)
            out[a] = raw
    return out


class Relocator:
    """Old address -> new address, for one moved region."""

    def __init__(self, chunks):
        self.chunks = chunks            # (old_start, old_len, new_start)
        self.starts = [c[0] for c in chunks]

    def __call__(self, addr):
        import bisect
        i = bisect.bisect_right(self.starts, addr) - 1
        if i < 0:
            return addr
        old, length, new = self.chunks[i]
        if addr >= old + length:
            return addr
        return new + (addr - old)


def compress_image(image, groups=GROUPS):
    db = load_dat_bytes(image)
    mem = db.mem

    if mem[db.word(MAINTOP + OFF_ABBREV)] != 255:
        raise SystemExit('database is already compressed')

    texts = read_texts(db)
    if not texts:
        raise SystemExit('database has no text')

    enc = Encoder(groups)
    new_text = {a: enc.text(t) + b'\xE0' for a, t in texts.items()}
    for a, t in new_text.items():
        if len(t) > len(texts[a]) + 1:   # +1 for the terminator
            raise AssertionError('text grew at %04X' % a)

    first = min(texts)
    # Only the data region moves.  The graphics area grows down from a fixed
    # top ($FFD3) and the free gap is between it and the end of the data, so
    # compacting the data *grows* the gap and leaves the graphics in place.
    end_of_data = db.word(PTR_FINDATOS)
    chunks = []
    pos = first
    for a in sorted(texts):
        if a < pos:
            raise AssertionError('overlapping texts at %04X' % a)
        if a > pos:
            chunks.append((pos, a - pos, bytes(mem[pos:a]), True))
        chunks.append((a, len(texts[a]) + 1, new_text[a], False))
        pos = a + len(texts[a]) + 1    # +1: the $E0 terminator
    if pos < end_of_data:
        chunks.append((pos, end_of_data - pos, bytes(mem[pos:end_of_data]), True))

    # New addresses, in order.
    out = bytearray(mem)
    newpos = first
    plan = []
    for old, length, data, verbatim in chunks:
        plan.append((old, length, newpos, data, verbatim))
        newpos += len(data)
    new_end = newpos
    reloc = Relocator([(old, length, new) for old, length, new, _, _ in plan])

    # Write the moved region, then clear what is now free space.
    for old, length, new, data, verbatim in plan:
        out[new:new + len(data)] = data
    for a in range(new_end, end_of_data):
        out[a] = 0

    # The dictionary goes at the end of the data; PAWS' free gap starts after
    # it, and the header word points at it.
    dic = dictionary(groups)
    if new_end + len(dic) > db.word(PTR_GRAPH_START):
        raise SystemExit('no room for the dictionary (%d bytes)' % len(dic))
    out[new_end:new_end + len(dic)] = dic
    putw(out, MAINTOP + OFF_ABBREV, new_end)

    # Header words that point into the moved region.
    for a in range(0xFFD9, 0xFFF6, 2):
        v = out[a] | (out[a + 1] << 8)
        if first <= v < end_of_data:
            putw(out, a, reloc(v))

    # Text pointer tables: they moved, and their entries point at moved text.
    for tbl, count in texts_of(db):
        base_old = db.ptr(tbl)
        base_new = reloc(base_old)
        for i in range(count):
            a_old = db.word(base_old + 2 * i)
            putw(out, base_new + 2 * i, reloc(a_old))

    # Connection streams: the per-location pointer table moved, and each
    # entry points at a stream that moved too.
    con_old = db.ptr(PTR_CONEXIONES)
    con_new = reloc(con_old)
    for i in range(db.numloc):
        putw(out, con_new + 2 * i, reloc(db.word(con_old + 2 * i)))

    # Process tables: the header points at an array of `numpro` table
    # addresses; each table holds (verb, noun, address) entries terminated by
    # 0, 0.  Both the array and the entry addresses can point into the moved
    # region.
    arr_old = db.ptr(PTR_PROCESOS)
    arr_new = reloc(arr_old)
    for i in range(db.numpro):
        tbl_old = db.word(arr_old + 2 * i)
        putw(out, arr_new + 2 * i, reloc(tbl_old))
        tbl_new = reloc(tbl_old)
        q_old, q_new = tbl_old, tbl_new
        while True:
            verb = db.b(q_old)
            noun = db.b(q_old + 1)
            putw(out, q_new + 2, reloc(db.word(q_old + 2)))
            if verb == 0 and noun == 0:
                break
            q_old += 4
            q_new += 4

    # Graphics are untouched: they live above the free gap, which now starts
    # earlier, so the picture table and drawstrings do not move.

    # Free gap start: after the dictionary.
    putw(out, PTR_FINDATOS, new_end + len(dic))

    return bytes(out[MAINTOP:MAINTOP + len(image)])


def putw(mem, a, v):
    mem[a] = v & 0xFF
    mem[a + 1] = (v >> 8) & 0xFF


PTR_GRAPH = 0xFFF1
PTR_GRAPH_START = 0xFFEF


def load_dat_bytes(image):
    return PAWDB(image)


def main(argv):
    if len(argv) < 2:
        print('usage: tools/compress.py in.dat [out.dat]', file=sys.stderr)
        return 2
    src = argv[1]
    dst = argv[2] if len(argv) > 2 else src.replace('.dat', '-compressed.dat')
    image = open(src, 'rb').read()
    if len(image) != 27904:
        print('%s: not a 27904-byte PAWS image' % src, file=sys.stderr)
        return 2

    before = load_dat_bytes(image)
    texts_before = read_texts(before)
    gap_before = before.word(PTR_GRAPH_START) - before.word(PTR_FINDATOS)
    out = compress_image(image)
    after = PAWDB(out)
    texts_after = read_texts(after)
    gap_after = after.word(PTR_GRAPH_START) - after.word(PTR_FINDATOS)

    if len(texts_before) != len(texts_after):
        raise AssertionError('text count changed')
    # Addresses moved, so compare in table order, and after expanding the
    # tokens: the stored bytes are meant to differ, the text they describe is
    # not.
    ab = after.abbreviations()
    if ab is None:
        raise AssertionError('compressed image has no dictionary')

    def expand(raw):
        s = []
        for c in raw:
            if c > 164 and c in ab:
                s.append(ab[c].decode('latin-1'))
            else:
                s.append(chr(c))
        return ''.join(s)

    for (tbl, count) in texts_of(before):
        base = before.ptr(tbl)
        base2 = after.ptr(tbl)
        for i in range(count):
            a = before.word(base + 2 * i)
            b = after.word(base2 + 2 * i)
            if expand(texts_before[a]) != expand(texts_after[b]):
                raise AssertionError('text %04X changed: %r -> %r'
                                     % (a, expand(texts_before[a]),
                                        expand(texts_after[b])))

    if before.connections() != after.connections():
        raise AssertionError('connections changed')
    if [v[:3] for v in before.vocabulary()] != [v[:3] for v in after.vocabulary()]:
        raise AssertionError('vocabulary changed')
    # Condacts are (opcode, args); the entry address travels with them and is
    # expected to move.
    pb = [[(v, n, c) for (v, n, _a, c) in es] for es in before.processes()]
    pa = [[(v, n, c) for (v, n, _a, c) in es] for es in after.processes()]
    if pb != pa:
        raise AssertionError('process tables changed')

    open(dst, 'wb').write(out)
    print('%s -> %s' % (src, dst))
    print('  texts %d, gap %d -> %d bytes (%+d)'
          % (len(texts_before), gap_before, gap_after, gap_after - gap_before))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
