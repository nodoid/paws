#!/usr/bin/env python3
"""Build a blank Microdisc .dsk image (CPCEMU format, as Oricutron writes).

    python3 tools/mkdsk.py build/blank.dsk [tracks] [sectors] [size]

Defaults match an Oric 3" Microdisc disk: 42 tracks, 17 sectors of 256 bytes.
"""
import struct
import sys


def build(tracks=42, sectors=17, size=256):
    # CPCEMU header (256 bytes), "MV - CPCEMU Disk-File\r\nDisk-Info\r\n"
    hdr = bytearray(256)
    hdr[0:8] = b"MV - CPC"
    hdr[8:24] = b"EMU Disk-File\r\n"
    hdr[0x22] = tracks
    hdr[0x23] = sectors
    hdr[0x30:0x32] = struct.pack("<H", size)

    track_size = 0x100 + sectors * (0x100 + size)
    packed = struct.pack("<H", track_size)
    hdr[0x32:0x34] = packed

    out = bytearray(hdr)
    for t in range(tracks):
        # "Track-Info\r\n"
        th = bytearray(256)
        th[0:12] = b"Track-Info\r\n"
        th[0x10] = t           # track
        th[0x11] = 0           # side
        th[0x14] = sectors
        th[0x15] = 0x4E        # N = 256 byte sectors
        th[0x16] = 0xE5        # filler
        for s in range(sectors):
            e = 0x18 + s * 8
            th[e] = t          # C
            th[e + 1] = 0      # H
            th[e + 2] = s + 1  # R
            th[e + 3] = 0x02   # N
            th[e + 4: e + 6] = b"\x00\x00"
            th[e + 6] = size & 0xFF
        out += th
        out += bytearray([0xE5]) * (sectors * size)
    return bytes(out)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "blank.dsk"
    tracks = int(sys.argv[2]) if len(sys.argv) > 2 else 42
    sectors = int(sys.argv[3]) if len(sys.argv) > 3 else 17
    size = int(sys.argv[4]) if len(sys.argv) > 4 else 256
    data = build(tracks, sectors, size)
    with open(out, "wb") as f:
        f.write(data)
    print("%s: %d tracks, %d sectors, %d bytes/sector, %d bytes"
          % (out, tracks, sectors, size, len(data)))


if __name__ == "__main__":
    main()
