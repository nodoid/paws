#!/usr/bin/env python3
"""Build a PAWS database image (the 27904-byte $9300..$FFFF layout).

Table order, encodings and the header signature follow InPAWS 1.0
(reference/upstream_inpaws), which produces databases that load in the real
Spectrum PAWS.  The image covers MAINTOP..$FFFF because PAWS keeps its table
pointers in the last 44 bytes of memory ($FFD9..$FFFD), above the graphics
area which ends at DIR_FINGRAFICOS = $FFD3.

On tape PAWS writes two blocks:
    A = MAINTOP .. PTR_FINDATOS-1      (everything up to the free space)
    B = PTR_INICIOGRAFICOS .. $FFFF    (graphics + pointers)
The region between the two is free memory and is not part of either block.
"""
import struct

MAINTOP = 0x9300
DIR_FINGRAFICOS = 0xFFD3        # last byte of the graphics area
IMAGE_LEN = 0x10000 - MAINTOP   # 27904

VERB, ADVERB, NOUN, ADJECTIVE, PREPOSITION, CONJUNCTION, PRONOUN = range(7)
ANY = 1        # word value of '*' - matches anything in PAWS tables
NOWORD = 255   # word value of '_'

# condact opcode -> number of parameters (InPAWS PawCondacts.cpp)
COND_NPARAM = {
    'AT':1,'NOTAT':1,'ATGT':1,'ATLT':1,'PRESENT':1,'ABSENT':1,'WORN':1,
    'NOTWORN':1,'CARRIED':1,'NOTCARR':1,'CHANCE':1,'ZERO':1,'NOTZERO':1,
    'EQ':2,'GT':2,'LT':2,'ADJECT1':1,'ADVERB':1,'INVEN':0,'DESC':0,'QUIT':0,
    'END':0,'DONE':0,'OK':0,'ANYKEY':0,'SAVE':0,'LOAD':0,'TURNS':0,'SCORE':0,
    'CLS':0,'DROPALL':0,'AUTOG':0,'AUTOD':0,'AUTOW':0,'AUTOR':0,'PAUSE':1,
    'TIMEOUT':0,'GOTO':1,'MESSAGE':1,'REMOVE':1,'GET':1,'DROP':1,'WEAR':1,
    'DESTROY':1,'CREATE':1,'SWAP':2,'PLACE':2,'SET':1,'CLEAR':1,'PLUS':2,
    'MINUS':2,'LET':2,'NEWLINE':0,'PRINT':1,'SYSMESS':1,'ISAT':2,'COPYOF':2,
    'COPYOO':2,'COPYFO':2,'COPYFF':2,'LISTOBJ':0,'EXTERN':1,'RAMSAVE':0,
    'RAMLOAD':1,'BEEP':2,'PAPER':1,'INK':1,'BORDER':1,'PREP':1,'NOUN2':1,
    'ADJECT2':1,'ADD':2,'SUB':2,'PARSE':0,'LISTAT':1,'PROCESS':1,'SAME':2,
    'MES':1,'CHARSET':1,'NOTEQ':2,'NOTSAME':2,'MODE':2,'LINE':1,'TIME':2,
    'PICTURE':1,'DOALL':1,'PROMPT':1,'GRAPHIC':1,'ISNOTAT':2,'WEIGH':2,
    'PUTIN':2,'TAKEOUT':2,'NEWTEXT':0,'ABILITY':2,'WEIGHT':1,'RANDOM':1,
    'INPUT':1,'SAVEAT':0,'BACKAT':0,'PRINTAT':2,'WHATO':0,'RESET':1,
    'PUTO':1,'NOTDONE':0,'AUTOP':1,'AUTOT':1,'MOVE':1,'PROTECT':0,
}
COND_CODE = {name: code for code, name in enumerate(COND_NPARAM)}


def enc_text(s):
    """Text is stored complemented; 31 ($E0 stored) terminates it.

    A '^' is PAWS' hard line break: the editor stores byte 7, and the
    interpreter prints it as a newline.
    """
    return bytes((7 if c == '^' else ord(c)) ^ 0xFF for c in s) + b'\xe0'


class DB:
    def __init__(self):
        self.mem = bytearray(65536)
        self.vocab = []
        self.locations = []
        self.messages = []
        self.sysmessages = []
        self.objects = []
        self.connections = []
        self.processes = []
        self.pictures = {}              # location -> encoded drawstring
        self.ink, self.paper = 7, 0
        self.char_set = 0

    # -------------------------------------------------------------- API
    def word(self, code, kind, text):
        self.vocab.append((code, kind, text))
        return self

    def location(self, text):
        self.locations.append(text)
        return self

    def message(self, text):
        self.messages.append(text)
        return self

    def sysmessage(self, index, text):
        while len(self.sysmessages) <= index:
            self.sysmessages.append('')
        self.sysmessages[index] = text
        return self

    def obj(self, text, noun=NOWORD, adj=NOWORD, start=252, weight=1,
            container=False, wearable=False):
        self.objects.append(dict(text=text, noun=noun, adj=adj, start=start,
                                 weight=weight, container=container,
                                 wearable=wearable))
        return self

    def connect(self, loc, verb, dest):
        while len(self.connections) <= loc:
            self.connections.append([])
        self.connections[loc].append((verb, dest))
        return self

    def process(self, entries):
        self.processes.append(entries)
        return self

    def picture(self, loc, data):
        """Attach an encoded drawstring (one that ends $07) to a location.

        The bytes are the PAWS picture commands: class = op & 7, with the
        argument counts documented in docs/port.md.  This only writes the
        drawstring; the picture index and the colour byte follow from it.
        """
        data = bytes(data)
        if not data or (data[-1] & 7) != 7:
            raise SystemExit('picture %d does not end with a terminator' % loc)
        self.pictures[loc] = data
        return self

    # --------------------------------------------------------- building
    def build(self):
        mem = self.mem
        p = MAINTOP + 334

        def putw(addr, v):
            mem[addr:addr + 2] = struct.pack('<H', v)

        def put_text_table(items):
            """Texts first, then the index of pointers to them."""
            nonlocal p
            ptrs = []
            for s in items:
                ptrs.append(p)
                e = enc_text(s)
                mem[p:p + len(e)] = e
                p += len(e)
            idx = p
            for q in ptrs:
                putw(p, q)
                p += 2
            return idx

        # --- characters (OFF_FONTS) and abbreviations -----------------
        # No custom charsets and no compression is the common case.
        putw(MAINTOP + 330, p)          # fonts (empty)
        putw(MAINTOP + 332, p)          # abbreviations
        mem[p] = 255                    # "not compressed"
        p += 1

        # --- process table -------------------------------------------
        # Per process: entry code blocks, a 255 list terminator, the
        # (verb, noun, address) index, then a 0,0,<terminator> entry.
        proc_index = []
        for entries in self.processes:
            entry_list = []
            for verb, noun, condacts in entries:
                entry_list.append((verb, noun, p))
                for name, *args in condacts:
                    mem[p] = COND_CODE[name]
                    p += 1
                    for a in args:
                        mem[p] = a & 0xFF
                        p += 1
                mem[p] = 255            # end of this entry's condacts
                p += 1
            end_of_entries = p
            mem[p] = 255                # end of the entry list
            p += 1
            table = p
            for verb, noun, addr in entry_list:
                mem[p] = verb
                mem[p + 1] = noun
                putw(p + 2, addr)
                p += 4
            mem[p] = 0
            mem[p + 1] = 0
            putw(p + 2, end_of_entries)
            p += 4
            proc_index.append(table)
        ptr_procesos = p
        for a in proc_index:
            putw(p, a)
            p += 2

        # --- objects, locations, messages, system messages ------------
        mem[65530] = len(self.objects)          # editor's own copies
        mem[65531] = len(self.locations)
        mem[65528] = len(self.messages)
        mem[65529] = len(self.sysmessages)
        ptr_obj = put_text_table([o['text'] for o in self.objects])
        ptr_loc = put_text_table(self.locations)
        ptr_msg = put_text_table(self.messages)
        ptr_sys = put_text_table(self.sysmessages)

        # --- connections ---------------------------------------------
        conn_addrs = []
        for i in range(len(self.locations)):
            conn_addrs.append(p)
            moves = self.connections[i] if i < len(self.connections) else []
            for verb, dest in moves:
                mem[p] = verb
                mem[p + 1] = dest
                p += 2
            mem[p] = 255
            p += 1
        ptr_con = p
        for a in conn_addrs:
            putw(p, a)
            p += 2

        # --- vocabulary ----------------------------------------------
        ptr_voc = p
        for code, kind, text in sorted(self.vocab,
                                       key=lambda v: (v[0], v[2])):
            w = (text.upper() + '     ')[:5]
            for k in range(5):
                mem[p + k] = ord(w[k]) ^ 0xFF
            mem[p + 5] = code
            mem[p + 6] = kind
            p += 7
        mem[p:p + 7] = b'\0' * 7        # end of vocabulary
        p += 7

        # --- object tables -------------------------------------------
        # Each list ends with one padding entry (255 for InitiallyAt).
        ptr_init = p
        for o in self.objects:
            mem[p] = o['start']
            p += 1
        mem[p] = 255
        p += 1

        ptr_ow = p
        for o in self.objects:
            mem[p] = o['noun']
            mem[p + 1] = o['adj']
            p += 2
        mem[p] = 0
        mem[p + 1] = 0
        p += 2

        ptr_owt = p
        for o in self.objects:
            v = (o['weight'] & 0x3F)
            if o['container']:
                v |= 0x40
            if o['wearable']:
                v |= 0x80
            mem[p] = v
            p += 1
        mem[p] = 0
        findatos = p                    # block A ends at findatos-1
        p += 1

        # --- graphics, growing down from $FFD3 -----------------------
        # A null picture is a single byte with the low three bits set (7).
        n = max(len(self.locations), 1)
        pics = [self.pictures.get(i, b'\x07') for i in range(n)]
        gdata = b''.join(pics)
        size = len(gdata) + 2 * n + 4 + n
        gstart = DIR_FINGRAFICOS - size + 1
        mem[gstart:gstart + len(gdata)] = gdata
        gidx = gstart + len(gdata)
        at = gstart
        for i in range(n):
            putw(gidx + 2 * i, at)
            at += len(pics[i])
        putw(gidx + 2 * n, gidx)
        mem[gidx + 2 * n + 2] = 255
        mem[gidx + 2 * n + 3] = 255
        gattr = gidx + 2 * n + 4
        for i in range(n):
            mem[gattr + i] = 0
        mem[DIR_FINGRAFICOS + 1] = 255          # $FFD4, always 255
        if gstart < p:
            raise SystemExit('database overflow: data %04X >= graphics %04X'
                             % (p, gstart))

        # --- header / defaults ---------------------------------------
        mem[MAINTOP + 280] = 20
        mem[MAINTOP + 281] = self.char_set
        ma = MAINTOP + 311
        mem[ma + 0] = 16                # INK marker (PAWS signature)
        mem[ma + 1] = self.ink
        mem[ma + 2] = 17                # PAPER
        mem[ma + 3] = self.paper
        mem[ma + 4] = 18                # FLASH
        mem[ma + 5] = 0
        mem[ma + 6] = 19                # BRIGHT
        mem[ma + 7] = 0
        mem[ma + 8] = 20                # INVERSE
        mem[ma + 9] = 0
        mem[ma + 10] = 21               # OVER
        mem[ma + 11] = 0
        mem[ma + 12] = 0                # BORDER

        # 128K page table: 48K adventure, as written by PAWS itself
        pages = (255, 1, 255, 3, 255, 4, 255, 6, 255, 7, 255, 255)
        mem[MAINTOP + 298:MAINTOP + 310] = bytes(pages)
        mem[MAINTOP + 284:MAINTOP + 296] = bytes(pages)

        # counts, duplicated in the header for the editor
        mem[MAINTOP + 324] = len(self.objects)
        mem[MAINTOP + 325] = len(self.locations)
        mem[MAINTOP + 326] = len(self.messages)
        mem[MAINTOP + 327] = len(self.sysmessages)
        mem[MAINTOP + 328] = len(self.processes)
        mem[MAINTOP + 329] = 0
        mem[65528] = len(self.messages)
        mem[65529] = len(self.sysmessages)
        mem[65530] = len(self.objects)
        mem[65531] = len(self.locations)
        mem[65532] = len(self.processes)
        mem[65527] = 0                  # compiled by InPAWS (version 0)
        mem[65525] = 212                # fixed editor signature bytes
        mem[65526] = 255

        # --- table pointers ------------------------------------------
        putw(0xFFD9, ptr_procesos)
        putw(0xFFDB, ptr_obj)
        putw(0xFFDD, ptr_loc)
        putw(0xFFDF, ptr_msg)
        putw(0xFFE1, ptr_sys)
        putw(0xFFE3, ptr_con)
        putw(0xFFE5, ptr_voc)
        putw(0xFFE7, ptr_init)
        putw(0xFFE9, ptr_ow)
        putw(0xFFEB, ptr_owt)
        putw(0xFFED, findatos)
        putw(0xFFEF, gstart)
        putw(0xFFF1, gidx)
        putw(0xFFF3, gattr)
        putw(0xFFFD, MAINTOP)

        return bytes(mem[MAINTOP:0x10000])


if __name__ == '__main__':
    import sys
    db = (DB()
          .word(1, VERB, '*').word(255, VERB, '_')
          .word(14, VERB, 'NORTH').word(15, VERB, 'SOUTH')
          .word(30, VERB, 'LOOK').word(40, VERB, 'TAKE')
          .word(100, NOUN, 'LAMP').word(5, ADJECTIVE, 'BRASS')
          .location('You are in a small dusty room. A brass lamp is '
                    'standing on a table in the corner.')
          .location('A narrow corridor running north and south.')
          .message('Taken.')
          .sysmessage(0, 'It is too dark to see anything.')
          .obj('lamp', noun=100, adj=5, start=0)
          # A picture for the first room, so the demo shows one: a frame, a
          # diagonal, a solid block and a letter, all built from the same
          # opcodes the PAWS editor writes.
          .picture(0, [0x18, 2, 2,            # ABS MOVE to (2,2)
                       0x01, 27, 0,           # LINE to (29,2)
                       0x01, 0, 18,           # LINE to (29,20)
                       0x01, 229, 0,          # LINE to (2,20)
                       0x01, 0, 238,          # LINE back to (2,2)
                       0x18, 2, 2,            # ABS MOVE to (2,2)
                       0x01, 27, 18,          # LINE to (29,20)
                       0x12, 12, 8, 19, 12,   # BLOCK (12,8)-(19,12)
                       0x18, 14, 16,          # ABS MOVE to (14,16)
                       0x04, 14, 16, 65,      # TEXT 'A' at (14,16)
                       0x07])                 # end
          .connect(0, 14, 1)
          .connect(1, 15, 0)
          .process([(30, 0, [('MESSAGE', 0)])])
          .process([])
          .process([]))
    out = sys.argv[1] if len(sys.argv) > 1 else 'build/test.dat'
    data = db.build()
    open(out, 'wb').write(data)
    print('written %s (%d bytes)' % (out, len(data)))
