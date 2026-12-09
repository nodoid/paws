#!/usr/bin/env python3
"""Render the Spectrum screen held in a .sna snapshot to a PNG.

The first 48K of a .sna file is the Spectrum's memory from $4000, so the
screen bitmap ($4000-$57FF) and its attributes ($5800-$5AFF) are the first
6912 bytes of the file.  This draws them with the standard Spectrum palette so
a snapshot can be inspected without starting an emulator.
"""
import struct
import sys
import zlib

# Normal-bright Spectrum palette, 8 colours.
PAL = [
    (0, 0, 0), (0, 0, 205), (205, 0, 0), (205, 0, 205),
    (0, 205, 0), (0, 205, 205), (205, 205, 0), (205, 205, 205),
]


def render(sna):
    bitmap = sna[0:6144]
    attrs = sna[6144:6912]
    w, h = 256, 192
    px = bytearray(w * h * 3)

    for cy in range(24):
        for cx in range(32):
            attr = attrs[cy * 32 + cx]
            ink = PAL[attr & 7]
            paper = PAL[(attr >> 3) & 7]
            if attr & 0x40:                     # bright: same hues, brighter
                ink = tuple(min(255, c + 50) for c in ink)
                paper = tuple(min(255, c + 50) for c in paper)
            if attr & 0x80:                     # flash: draw the inverted phase
                ink, paper = paper, ink
            for row in range(8):
                # Spectrum bitmap addressing for pixel line y:
                #   ((y & 0xC0) << 5) | ((y & 7) << 8) | ((y & 0x38) << 2)
                y = cy * 8 + row
                addr = (((y & 0xC0) << 5) | ((y & 0x07) << 8) | ((y & 0x38) << 2))
                bits = bitmap[addr + cx]
                for bit in range(8):
                    on = bits & (0x80 >> bit)
                    colour = ink if on else paper
                    o = ((cy * 8 + row) * w + cx * 8 + bit) * 3
                    px[o:o + 3] = bytes(colour)
    return w, h, bytes(px)


def write_png(path, w, h, rgb):
    raw = b''.join(b'\x00' + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(tag, data):
        c = tag + data
        return struct.pack('>I', len(data)) + c + struct.pack('>I', zlib.crc32(c) & 0xFFFFFFFF)

    png = (b'\x89PNG\r\n\x1a\n'
           + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
           + chunk(b'IDAT', zlib.compress(raw, 9))
           + chunk(b'IEND', b''))
    open(path, 'wb').write(png)


def main():
    if len(sys.argv) < 2:
        print('usage: snascreen.py <file.sna> [out.png]')
        return 2
    sna = open(sys.argv[1], 'rb').read()
    if len(sna) < 6912:
        print('not a snapshot: %d bytes' % len(sna))
        return 1
    w, h, rgb = render(sna)
    write_png(sys.argv[2] if len(sys.argv) > 2 else 'screen.png', w, h, rgb)
    print('wrote %s (%dx%d)' % (sys.argv[2] if len(sys.argv) > 2 else 'screen.png', w, h))
    return 0


if __name__ == '__main__':
    sys.exit(main())
