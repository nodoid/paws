#!/usr/bin/env python3
"""Build an Oric .tap file.

An Oric "fast" tape block is:
    0x16 x 3          leader
    0x24              block marker
    00 00 00 00       4 bytes, always zero in cc65/ROM output
    end   (big endian) last byte of the loaded range
    start (big endian) first byte
    00                autostart flag
    name, NUL terminated
    data
This is exactly the layout cc65 emits for the atmos target and the layout
Oricutron scans for (see tape.c: tape_setup_header).

The program and the database go on the tape as ONE block from $0501 to the
end of the image.  Oric BASIC's CLOAD"" loads the first block and then keeps
searching the tape; a following block (under any name) is found, printed as
"Found .." and skipped, leaving the tape at its end, so the database would
never arrive.  A single block puts the image at $4700 because that is simply
where it sits after the program, and RUN then has both halves in memory with
no second load.
"""
import sys


def block(name, start, data, autostart=0):
    # The Oric ROM works with fixed 10-character tape names; cc65 pads the
    # same way, so do that here to keep CLOAD's name search happy.
    name = name.ljust(10)
    end = start + len(data) - 1
    out = bytearray(b'\x16\x16\x16\x24')
    out += b'\x00\x00\x00\x00'
    out += bytes([(end >> 8) & 0xFF, end & 0xFF])
    out += bytes([(start >> 8) & 0xFF, start & 0xFF])
    out += bytes([autostart])
    out += name.encode('ascii') + b'\x00'
    out += data
    return bytes(out)


DB_BASE = 0x4700          # where the Oric port keeps the image


LOAD_BASE = 0x0501        # where cc65's atmos program starts
TEST_END = 0x46FF         # last byte of the program area below the image


def build_test(program):
    """A program-only block that fills $0501..$46FF and is named PAWS TEST.

    Test Adventure loads this over the editor while keeping the database at
    $4700.  The zero padding covers the game's BSS, so the interpreter starts
    exactly as it does after a normal CLOAD.
    """
    size = TEST_END - LOAD_BASE + 1
    if len(program) > size:
        raise SystemExit('test program is %d bytes; only %d fit below $4700'
                         % (len(program), size))
    data = program + b'\x00' * (size - len(program))
    return block('PAWS TEST', LOAD_BASE, data)


def build(program, db, base=DB_BASE):
    """program: bytes for $0501.  db: the 27904-byte PAWS image.

    The image content is exactly the Spectrum layout; only its position in
    memory differs, because the Oric keeps the database at DB_BASE instead
    of $9300.  The gap between the program and the image is the program's
    zeroed bss, which is inert on tape.  Pass base=0x9300 for a
    Spectrum-format test tape.
    """
    gap = b'\x00' * (base - (LOAD_BASE + len(program)))
    return block('PAWS', LOAD_BASE, program + gap + db)


if __name__ == '__main__':
    if len(sys.argv) == 5 and sys.argv[1] == '--module':
        name = sys.argv[2]
        prog = open(sys.argv[3], 'rb').read()
        if prog[:3] == b'\x16\x16\x16':
            prog = prog[24:]
        size = TEST_END - LOAD_BASE + 1
        if len(prog) > size:
            raise SystemExit('module is %d bytes; only %d fit below $4700'
                             % (len(prog), size))
        data = prog + b'\x00' * (size - len(prog))
        out = block(name, LOAD_BASE, data)
        open(sys.argv[4], 'wb').write(out)
        print('%s: module %d, padded %d, total %d'
              % (sys.argv[4], len(prog), size, len(out)))
        raise SystemExit(0)
    if len(sys.argv) == 4 and sys.argv[1] == '--test':
        prog = open(sys.argv[2], 'rb').read()
        if prog[:3] == b'\x16\x16\x16':
            prog = prog[24:]
        out = build_test(prog)
        open(sys.argv[3], 'wb').write(out)
        print('%s: program %d, padded %d, total %d'
              % (sys.argv[3], len(prog), TEST_END - LOAD_BASE + 1, len(out)))
        raise SystemExit(0)
    if len(sys.argv) != 4:
        print('usage: orictap.py program.bin database.dat|"-" out.tap')
        print('       orictap.py --test program.bin out.tap')
        raise SystemExit(2)
    prog = open(sys.argv[1], 'rb').read()
    # cc65's TAP starts with a 24-byte tape header; the payload follows.
    if prog[:3] == b'\x16\x16\x16':
        prog = prog[24:]
    if sys.argv[2] == '-':                      # program only
        out = block('PAWS', 0x0501, prog)
        open(sys.argv[3], 'wb').write(out)
        print('%s: program %d, total %d' % (sys.argv[3], len(prog), len(out)))
        raise SystemExit(0)
    db = open(sys.argv[2], 'rb').read()
    out = build(prog, db)
    open(sys.argv[3], 'wb').write(out)
    print('%s: program %d, database %d, total %d'
          % (sys.argv[3], len(prog), len(db), len(out)))
