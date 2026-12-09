#!/usr/bin/env python3
"""Reclaim the dead bytes the editor leaves in a PAWS database image.

The editor does not rebuild its tables when a text grows or an entry is
inserted: it appends the new text and a copy of the affected table into the
free gap and repoints the header word.  The structures they replace stay
below the data end as unreferenced bytes, so the gap shrinks faster than the
live data grows (see docs/port.md, "Compaction stays on the host").

This tool rebuilds the data region from the bytes that are still reachable:

* it follows the header pointers ($FFD9..$FFF3), the four text tables, the
  connection index and its lists, the process array/tables/condact streams,
  the picture index and its drawstrings, the object byte tables, the
  vocabulary, the abbreviation dictionary and the fixed header's font and
  dictionary pointers;
* every reachable byte is marked, the marked runs are packed down from
  MAINTOP+334 in address order, and every pointer into the moved area is
  translated (text tables, connection index, process entries and their
  stream addresses, picture index entries and its end word, the header
  words, and the font/dictionary pointers);
* the graphics area above PTR_INICIOGRAFICOS is left where it is, exactly as
  `tools/compress.py` does, so drawstrings that already live there do not
  move.  A drawstring that an editor insert wrote into the data region is
  reachable through the picture index and moves with it.

The result is still a plain PAWS image: same length, same fixed header, all
pointers consistent, and `Free Memory` shows the larger gap afterwards.

Images with custom character sets (MAINTOP+329 non-zero) are refused: those
tables are not parsed or relocated here, and silently dropping them would
corrupt the image.

    tools/compact.py build/test.dat build/test-compact.dat
    make compact
"""
import bisect
import sys

try:
    from drawstring import nargs
    from pawdb import (CONDACTS, MAINTOP, OFF_ABBREV, OFF_FONTS, OFF_NUMFONTS,
                       PAWDB, PTR_CONEXIONES, PTR_FINDATOS, PTR_GRAPH,
                       PTR_GRAPHATTR, PTR_INICIOGRAFICOS, PTR_INITIALLYAT,
                       PTR_LOCALIDADES, PTR_MAINTOP, PTR_MENSAJES,
                       PTR_OBJETOS, PTR_OBJWEIGHT, PTR_OBJWORDS,
                       PTR_PROCESOS, PTR_SYSMENSAJES, PTR_VOCABULARIO)
except ImportError:                     # imported as tools.compact / from tests
    from tools.drawstring import nargs
    from tools.pawdb import (CONDACTS, MAINTOP, OFF_ABBREV, OFF_FONTS,
                             OFF_NUMFONTS, PAWDB, PTR_CONEXIONES,
                             PTR_FINDATOS, PTR_GRAPH, PTR_GRAPHATTR,
                             PTR_INICIOGRAFICOS, PTR_INITIALLYAT,
                             PTR_LOCALIDADES, PTR_MAINTOP, PTR_MENSAJES,
                             PTR_OBJETOS, PTR_OBJWEIGHT, PTR_OBJWORDS,
                             PTR_PROCESOS, PTR_SYSMENSAJES, PTR_VOCABULARIO)

T_END = 0xE0
HEADER_END = MAINTOP + 334              # data structures start here
GRAPH_TOP = 0xFFD3                      # last byte of the graphics area
WORD_PTRS = list(range(0xFFD9, 0xFFF4, 2))


def putw(mem, addr, value):
    mem[addr] = value & 0xFF
    mem[addr + 1] = (value >> 8) & 0xFF


class Marker:
    """One bit per image byte, for the data region only."""

    def __init__(self, db):
        self.db = db
        self.end = db.word(PTR_FINDATOS)
        self.bits = bytearray(self.end - MAINTOP)

    def w(self, a):
        return self.db.word(a)

    def b(self, a):
        return self.db.b(a)

    def require_region(self, a, what):
        if MAINTOP <= a < HEADER_END:
            raise SystemExit('%s at $%04X overlaps the fixed header' % (what, a))
        if a < MAINTOP or a > GRAPH_TOP:
            raise SystemExit('%s at $%04X is outside the image' % (what, a))

    def mark(self, lo, hi):
        lo = max(lo, HEADER_END)
        hi = min(hi, self.end)
        if hi > lo:
            self.bits[lo - MAINTOP:hi - MAINTOP] = b'\x01' * (hi - lo)

    # -- individual structures ---------------------------------------
    def text(self, a):
        p = a
        while self.b(p) != T_END:
            p += 1
        self.mark(a, p + 1)

    def condacts(self, a):
        p = a
        while self.b(p) != 255:
            code = self.b(p)
            if code not in CONDACTS:
                raise SystemExit('unknown condact %d at $%04X' % (code, p))
            p += 1 + CONDACTS[code][1]
        self.mark(a, p + 1)

    def process_table(self, t):
        q = t
        while True:
            verb, noun = self.b(q), self.b(q + 1)
            self.condacts(self.w(q + 2))
            q += 4
            if verb == 0 and noun == 0:
                break
        self.mark(t, q)

    def connection_list(self, p):
        q = p
        while self.b(q) != 255:
            q += 2
        self.mark(p, q + 1)

    def drawstring(self, a):
        p = a
        while True:
            n = nargs(self.b(p))
            if n < 0:
                break
            p += 1 + n
        self.mark(a, p + 1)

    def dictionary(self, a):
        if self.b(a) == 255:
            self.mark(a, a + 1)
            return
        p = a
        for _ in range(91):             # 164..254, the dummy included
            while not (self.b(p) & 0x80):
                p += 1
            p += 1
        self.mark(a, p)

    def everything(self):
        db = self.db
        if db.b(MAINTOP + OFF_NUMFONTS):
            raise SystemExit('image has %d custom character set(s); '
                             'compaction does not relocate them'
                             % db.b(MAINTOP + OFF_NUMFONTS))

        for what, a in (('vocabulary', db.word(PTR_VOCABULARIO)),
                        ('object texts', db.word(PTR_OBJETOS)),
                        ('location texts', db.word(PTR_LOCALIDADES)),
                        ('message texts', db.word(PTR_MENSAJES)),
                        ('system texts', db.word(PTR_SYSMENSAJES)),
                        ('connections', db.word(PTR_CONEXIONES)),
                        ('processes', db.word(PTR_PROCESOS)),
                        ('initially-at', db.word(PTR_INITIALLYAT)),
                        ('object words', db.word(PTR_OBJWORDS)),
                        ('object weights', db.word(PTR_OBJWEIGHT)),
                        ('picture index', db.word(PTR_GRAPH)),
                        ('picture colours', db.word(PTR_GRAPHATTR))):
            self.require_region(a, what)

        # vocabulary: 7-byte records, then the seven zero bytes
        p = db.word(PTR_VOCABULARIO)
        while not (self.b(p) == 0 and self.b(p + 1) == 0):
            p += 7
        self.mark(db.word(PTR_VOCABULARIO), p + 7)

        # object byte tables (each has its one/two-byte pad except the
        # weight table's pad, which sits at FINDATOS and is not part of the
        # saved data)
        n = db.numobj
        init = db.word(PTR_INITIALLYAT)
        self.mark(init, init + n + 1)
        words = db.word(PTR_OBJWORDS)
        self.mark(words, words + 2 * n + 2)
        wgt = db.word(PTR_OBJWEIGHT)
        self.mark(wgt, wgt + n)

        # four text tables and the texts they point at
        for tbl, count in ((PTR_OBJETOS, db.numobj),
                           (PTR_LOCALIDADES, db.numloc),
                           (PTR_MENSAJES, db.nummsg),
                           (PTR_SYSMENSAJES, db.numsys)):
            base = db.word(tbl)
            self.mark(base, base + 2 * count)
            for i in range(count):
                self.text(db.word(base + 2 * i))

        # connection index and each per-location list
        con = db.word(PTR_CONEXIONES)
        self.mark(con, con + 2 * db.numloc)
        for i in range(db.numloc):
            self.connection_list(db.word(con + 2 * i))

        # process pointer array, entry tables and condact streams
        arr = db.word(PTR_PROCESOS)
        self.mark(arr, arr + 2 * db.numpro)
        for i in range(db.numpro):
            self.process_table(db.word(arr + 2 * i))

        # picture index (n pointers + end word + $FF,$FF), its drawstrings
        # and the colour bytes.  The index may be in the graphics area in a
        # pristine image - then it is above FINDATOS and cannot move.
        idx = db.word(PTR_GRAPH)
        self.mark(idx, idx + 2 * db.numloc + 4)
        for i in range(db.numloc):
            self.drawstring(db.word(idx + 2 * i))
        attr = db.word(PTR_GRAPHATTR)
        self.mark(attr, attr + db.numloc + 1)

        # abbreviation dictionary (a lone $FF means uncompressed)
        self.dictionary(db.word(MAINTOP + OFF_ABBREV))
        self.require_region(db.word(MAINTOP + OFF_FONTS), 'font pointer')


def regions(marker):
    """Reachable runs below FINDATOS, as (start, end) with end exclusive."""
    out = []
    i = 0
    bits = marker.bits
    while i < len(bits):
        if bits[i]:
            j = i
            while j < len(bits) and bits[j]:
                j += 1
            out.append((MAINTOP + i, MAINTOP + j))
            i = j
        else:
            i += 1
    return out


def compact_image(image):
    db = PAWDB(image)
    mem = db.mem
    findatos = db.word(PTR_FINDATOS)
    graph_start = db.word(PTR_INICIOGRAFICOS)
    used_before = findatos - MAINTOP

    marker = Marker(db)
    marker.everything()
    runs = regions(marker)

    out = bytearray(mem)
    plan = []
    newpos = HEADER_END
    for start, end in runs:
        size = end - start
        out[newpos:newpos + size] = mem[start:end]
        plan.append((start, end, newpos))
        newpos += size
    new_end = newpos
    for a in range(new_end, findatos):
        out[a] = 0

    starts = [p[0] for p in plan]

    def reloc(a):
        if a < MAINTOP or a >= findatos:
            return a
        i = bisect.bisect_right(starts, a) - 1
        if i < 0:
            return a
        s, e, new = plan[i]
        return new + (a - s) if a < e else a

    # Header words that point into the data region.  FINDATOS and the
    # graphics start are set from the new layout; the graphics area itself
    # does not move.
    for a in WORD_PTRS:
        if a in (PTR_FINDATOS, PTR_INICIOGRAFICOS):
            continue
        putw(out, a, reloc(db.word(a)))
    putw(out, MAINTOP + OFF_FONTS, reloc(db.word(MAINTOP + OFF_FONTS)))
    putw(out, MAINTOP + OFF_ABBREV, reloc(db.word(MAINTOP + OFF_ABBREV)))

    # Four text tables: the table moved, and its entries point at texts.
    for tbl, count in ((PTR_OBJETOS, db.numobj),
                       (PTR_LOCALIDADES, db.numloc),
                       (PTR_MENSAJES, db.nummsg),
                       (PTR_SYSMENSAJES, db.numsys)):
        base_old = db.word(tbl)
        base_new = reloc(base_old)
        for i in range(count):
            putw(out, base_new + 2 * i, reloc(db.word(base_old + 2 * i)))

    # Connection index and its list pointers.
    con_old = db.word(PTR_CONEXIONES)
    con_new = reloc(con_old)
    for i in range(db.numloc):
        putw(out, con_new + 2 * i, reloc(db.word(con_old + 2 * i)))

    # Process array, entry tables and each entry's condact stream.
    arr_old = db.word(PTR_PROCESOS)
    arr_new = reloc(arr_old)
    for i in range(db.numpro):
        tbl_old = db.word(arr_old + 2 * i)
        putw(out, arr_new + 2 * i, reloc(tbl_old))
        tbl_new = reloc(tbl_old)
        q_old, q_new = tbl_old, tbl_new
        while True:
            verb, noun = db.b(q_old), db.b(q_old + 1)
            putw(out, q_new + 2, reloc(db.word(q_old + 2)))
            q_old += 4
            q_new += 4
            if verb == 0 and noun == 0:
                break

    # Picture index: drawstring pointers and the end-of-picture-data word.
    idx_old = db.word(PTR_GRAPH)
    idx_new = reloc(idx_old)
    for i in range(db.numloc):
        putw(out, idx_new + 2 * i, reloc(db.word(idx_old + 2 * i)))
    end_old = db.word(idx_old + 2 * db.numloc)
    putw(out, idx_new + 2 * db.numloc, reloc(end_old))

    putw(out, PTR_FINDATOS, new_end)

    used_after = new_end - MAINTOP
    stats = {
        'used_before': used_before,
        'used_after': used_after,
        'reclaimed': used_before - used_after,
        'gap_before': graph_start - findatos,
        'gap_after': graph_start - new_end,
    }
    return bytes(out[MAINTOP:MAINTOP + len(image)]), stats


def main(argv):
    if len(argv) != 3:
        print(__doc__.strip().splitlines()[-1], file=sys.stderr)
        print('usage: compact.py <in.dat> <out.dat>', file=sys.stderr)
        return 2
    image = open(argv[1], 'rb').read()
    out, st = compact_image(image)
    open(argv[2], 'wb').write(out)
    print('%s -> %s' % (argv[1], argv[2]))
    print('  used %d -> %d bytes (reclaimed %d)'
          % (st['used_before'], st['used_after'], st['reclaimed']))
    print('  gap  %d -> %d bytes' % (st['gap_before'], st['gap_after']))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
