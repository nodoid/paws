#!/usr/bin/env python3
"""Build a PAWS database image from the sample adventure on the A17C tape.

The tape that ships with PAWS (reference/paw_a17c_side1.tzx) carries the
editor plus the demonstration adventure, saved the way PAWS saves one: block
"START A" from $9300 and block "START B" at the top of memory.  Joining the
two where their headers say they belong gives the complete 27904-byte image,
which is exactly what the interpreter (and the Oric port) loads.

    python3 tools/pawsample.py reference/paw_a17c_side1.tzx build/sample.dat
"""
import sys

import tzx

MAINTOP = 0x9300
DB_LEN = 27904


def build(path):
    img = bytearray(DB_LEN)
    pending = None
    for bid, off, pause, data in tzx.parse(path):
        if not data:
            continue
        if data[0] == 0x00 and len(data) >= 19:      # header
            pending = [data[2:12].decode('latin1').strip(),
                       data[14] | (data[15] << 8)]
        elif data[0] == 0xFF and pending:            # payload: flag,data,crc
            name, start = pending
            body = data[1:-1]
            pending = None
            if not name.startswith('START'):
                continue
            at = start - MAINTOP
            img[at:at + len(body)] = body
    return img


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit('usage: pawsample.py <a17c tape.tzx> <out.dat>')
    image = build(sys.argv[1])
    open(sys.argv[2], 'wb').write(image)
    base = MAINTOP
    print('%s: %d locations, %d messages, %d system messages, %d processes'
          % (sys.argv[2], image[325], image[326], image[327], image[328]))
