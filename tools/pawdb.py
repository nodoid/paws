#!/usr/bin/env python3
"""PAWS (Professional Adventure Writer) database reader/writer.

The database is a ZX Spectrum 48K memory image with its base at MAINTOP
(0x9300 for every PAWS adventure) and its tables growing upwards from
MAINTOP+334.  Absolute pointers to each table live in the top 22 bytes of
memory (0xFFD9..0xFFFD).  All of this was verified against InPAWS 1.0
(sources in reference/upstream_inpaws) and against a real PAWS game.

Text bytes in the database are stored complemented (byte = ch XOR 0xFF) and
terminated by 0xE0 (31 XOR 0xFF).
"""
import struct

MAINTOP = 0x9300
T_END = 0xE0          # terminator, stored complemented (31)

PTR_PROCESOS = 0xFFD9
PTR_OBJETOS = 0xFFDB
PTR_LOCALIDADES = 0xFFDD
PTR_MENSAJES = 0xFFDF
PTR_SYSMENSAJES = 0xFFE1
PTR_CONEXIONES = 0xFFE3
PTR_VOCABULARIO = 0xFFE5
PTR_INITIALLYAT = 0xFFE7
PTR_OBJWORDS = 0xFFE9
PTR_OBJWEIGHT = 0xFFEB
PTR_FINDATOS = 0xFFED
PTR_INICIOGRAFICOS = 0xFFEF
PTR_GRAPH = 0xFFF1
PTR_GRAPHATTR = 0xFFF3
PTR_MAINTOP = 0xFFFD

OFF_NUMOBJ = 324
OFF_NUMLOC = 325
OFF_MENSAJES = 326
OFF_SYSMENS = 327
OFF_NUMPRO = 328
OFF_NUMFONTS = 329
OFF_FONTS = 330       # word: pointer to charsets
OFF_ABBREV = 332      # word: pointer to abbreviation dictionary
OFF_MAINATTR = 311
OFF_DEF_CHARSET = 281

# condact opcode -> (name, nparams)  (InPAWS PawCondacts.cpp)
CONDACTS = {
    0: ("AT", 1), 1: ("NOTAT", 1), 2: ("ATGT", 1), 3: ("ATLT", 1),
    4: ("PRESENT", 1), 5: ("ABSENT", 1), 6: ("WORN", 1), 7: ("NOTWORN", 1),
    8: ("CARRIED", 1), 9: ("NOTCARR", 1), 10: ("CHANCE", 1),
    11: ("ZERO", 1), 12: ("NOTZERO", 1), 13: ("EQ", 2), 14: ("GT", 2),
    15: ("LT", 2), 16: ("ADJECT1", 1), 17: ("ADVERB", 1), 18: ("INVEN", 0),
    19: ("DESC", 0), 20: ("QUIT", 0), 21: ("END", 0), 22: ("DONE", 0),
    23: ("OK", 0), 24: ("ANYKEY", 0), 25: ("SAVE", 0), 26: ("LOAD", 0),
    27: ("TURNS", 0), 28: ("SCORE", 0), 29: ("CLS", 0), 30: ("DROPALL", 0),
    31: ("AUTOG", 0), 32: ("AUTOD", 0), 33: ("AUTOW", 0), 34: ("AUTOR", 0),
    35: ("PAUSE", 1), 36: ("TIMEOUT", 0), 37: ("GOTO", 1), 38: ("MESSAGE", 1),
    39: ("REMOVE", 1), 40: ("GET", 1), 41: ("DROP", 1), 42: ("WEAR", 1),
    43: ("DESTROY", 1), 44: ("CREATE", 1), 45: ("SWAP", 2), 46: ("PLACE", 2),
    47: ("SET", 1), 48: ("CLEAR", 1), 49: ("PLUS", 2), 50: ("MINUS", 2),
    51: ("LET", 2), 52: ("NEWLINE", 0), 53: ("PRINT", 1), 54: ("SYSMESS", 1),
    55: ("ISAT", 2), 56: ("COPYOF", 2), 57: ("COPYOO", 2), 58: ("COPYFO", 2),
    59: ("COPYFF", 2), 60: ("LISTOBJ", 0), 61: ("EXTERN", 1), 62: ("RAMSAVE", 0),
    63: ("RAMLOAD", 1), 64: ("BEEP", 2), 65: ("PAPER", 1), 66: ("INK", 1),
    67: ("BORDER", 1), 68: ("PREP", 1), 69: ("NOUN2", 1), 70: ("ADJECT2", 1),
    71: ("ADD", 2), 72: ("SUB", 2), 73: ("PARSE", 0), 74: ("LISTAT", 1),
    75: ("PROCESS", 1), 76: ("SAME", 2), 77: ("MES", 1), 78: ("CHARSET", 1),
    79: ("NOTEQ", 2), 80: ("NOTSAME", 2), 81: ("MODE", 2), 82: ("LINE", 1),
    83: ("TIME", 2), 84: ("PICTURE", 1), 85: ("DOALL", 1), 86: ("PROMPT", 1),
    87: ("GRAPHIC", 1), 88: ("ISNOTAT", 2), 89: ("WEIGH", 2), 90: ("PUTIN", 2),
    91: ("TAKEOUT", 2), 92: ("NEWTEXT", 0), 93: ("ABILITY", 2), 94: ("WEIGHT", 1),
    95: ("RANDOM", 1), 96: ("INPUT", 1), 97: ("SAVEAT", 0), 98: ("BACKAT", 0),
    99: ("PRINTAT", 2), 100: ("WHATO", 0), 101: ("RESET", 1), 102: ("PUTO", 1),
    103: ("NOTDONE", 0), 104: ("AUTOP", 1), 105: ("AUTOT", 1), 106: ("MOVE", 1),
    107: ("PROTECT", 0),
}
COND_NAME = {v[0]: k for k, v in CONDACTS.items()}


class PAWDB:
    def __init__(self, image):
        if len(image) == 65536:
            self.mem = bytearray(image)
        else:
            # image starts at MAINTOP
            self.mem = bytearray(65536)
            self.mem[MAINTOP:MAINTOP + len(image)] = image
        self.maintop = self.word(PTR_MAINTOP) or MAINTOP

    # ---- raw access -------------------------------------------------
    def b(self, a):
        return self.mem[a]

    def word(self, a):
        return self.mem[a] | (self.mem[a + 1] << 8)

    def ptr(self, a):
        return self.word(a)

    # ---- counts -----------------------------------------------------
    @property
    def numobj(self):
        return self.b(self.maintop + OFF_NUMOBJ)

    @property
    def numloc(self):
        return self.b(self.maintop + OFF_NUMLOC)

    @property
    def nummsg(self):
        return self.b(self.maintop + OFF_MENSAJES)

    @property
    def numsys(self):
        return self.b(self.maintop + OFF_SYSMENS)

    @property
    def numpro(self):
        return self.b(self.maintop + OFF_NUMPRO)

    @property
    def numfonts(self):
        return self.b(self.maintop + OFF_NUMFONTS)

    # ---- vocabulary ------------------------------------------------
    def vocabulary(self):
        p = self.ptr(PTR_VOCABULARIO)
        out = []
        while True:
            raw = self.mem[p:p + 5]
            if raw[0] == 0 and raw[1] == 0:
                break
            word = bytes(x ^ 0xFF for x in raw).decode('latin-1')
            out.append((word, self.b(p + 5), self.b(p + 6), p))
            p += 7
        return out

    # ---- text ------------------------------------------------------
    def text_bytes(self, addr):
        out = bytearray()
        while self.mem[addr] != T_END:
            out.append(self.mem[addr] ^ 0xFF)
            addr += 1
        return bytes(out), addr + 1

    def abbreviations(self):
        p = self.ptr(self.maintop + OFF_ABBREV)
        if self.b(p) == 255:
            return None
        ab = {}
        for code in range(164, 255):
            s = bytearray()
            while True:
                c = self.b(p)
                p += 1
                if c & 0x80:
                    s.append(c & 0x7F)
                    break
                s.append(c)
            ab[code] = bytes(s)
        return ab

    def text_table(self, ptr_index, count):
        base = self.ptr(ptr_index)
        return [self.text_bytes(self.word(base + 2 * i))[0] for i in range(count)]

    def expand(self, raw, ab):
        """raw PAWS bytes -> printable string (control codes kept as tokens)."""
        out = []
        i = 0
        while i < len(raw):
            c = raw[i]
            if c > 164 and ab and c in ab:
                out.append(ab[c].decode('latin-1'))
            elif 16 <= c <= 21:
                out.append('{%d}' % c)
            elif c in (22, 23):
                out.append(' ')
                if i + 2 < len(raw):
                    out.append('{%d}{%d}' % (raw[i + 1], raw[i + 2]))
                i += 2
            elif c == 7:
                out.append('^')
            else:
                out.append(chr(c))
            i += 1
        return ''.join(out)

    # ---- objects / connections / processes -------------------------
    def objects(self):
        words = self.ptr(PTR_OBJWORDS)
        init = self.ptr(PTR_INITIALLYAT)
        wgt = self.ptr(PTR_OBJWEIGHT)
        return [(self.b(init + i), self.b(words + 2 * i), self.b(words + 2 * i + 1),
                 self.b(wgt + i)) for i in range(self.numobj)]

    def connections(self):
        base = self.ptr(PTR_CONEXIONES)
        out = []
        for loc in range(self.numloc):
            p = self.word(base + 2 * loc)
            moves = []
            while self.b(p) != 255:
                moves.append((self.b(p), self.b(p + 1)))
                p += 2
            out.append(moves)
        return out

    def entry_condacts(self, p):
        out = []
        while self.b(p) != 255:
            code = self.b(p)
            name, n = CONDACTS[code]
            args = [self.b(p + 1 + k) for k in range(n)]
            out.append((code, args))
            p += 1 + n
        return out, p + 1

    def processes(self):
        base = self.ptr(PTR_PROCESOS)
        out = []
        for proc in range(self.numpro):
            p = self.word(base + 2 * proc)
            entries = []
            while self.b(p) != 0:
                verb, noun, eaddr = self.b(p), self.b(p + 1), self.word(p + 2)
                conds, _ = self.entry_condacts(eaddr)
                entries.append((verb, noun, eaddr, conds))
                p += 4
            out.append(entries)
        return out

    # ---- graphics --------------------------------------------------
    def graphics(self):
        idx = self.ptr(PTR_GRAPH)
        attr = self.ptr(PTR_GRAPHATTR)
        data_start = self.word(idx)
        locs = []
        for i in range(self.numloc):
            p = self.word(idx + 2 * i)
            nxt = self.word(idx + 2 * (i + 1)) if i < self.numloc - 1 else data_start
            locs.append(self.mem[p:nxt])
        attrs = [self.b(attr + i) for i in range(self.numloc)]
        return locs, attrs


def load_dat(path):
    d = open(path, 'rb').read()
    return PAWDB(d)


if __name__ == '__main__':
    import sys
    db = load_dat(sys.argv[1])
    print('maintop %04X  locs %d objs %d msgs %d sys %d procs %d fonts %d'
          % (db.maintop, db.numloc, db.numobj, db.nummsg, db.numsys, db.numpro, db.numfonts))
    print('vocab %d words' % len(db.vocabulary()))
    ab = db.abbreviations()
    print('compressed:', ab is not None)
    lt = db.text_table(PTR_LOCALIDADES, db.numloc)
    print('loc0:', db.expand(lt[0], ab))
    for i, m in enumerate(db.connections()[:4]):
        print('conn', i, m)
    procs = db.processes()
    for pi, ents in enumerate(procs):
        print('process', pi, 'entries', len(ents))
        for (v, n, a, conds) in ents[:3]:
            print('   %d %d ->' % (v, n), ' '.join(
                CONDACTS[c][0] + (' ' + ' '.join(map(str, args)) if args else '')
                for c, args in conds))
