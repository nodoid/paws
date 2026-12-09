#!/usr/bin/env python3
"""Build a blank Oric Microdisc MFM image, as Oricutron reads and writes it.

    python3 tools/mkmfm.py build/blank.mfm [tracks] [sectors]

Layout (see Oricutron disk.c):
    header  256 bytes, "MFM_DISK", sides at 8, tracks at 12, geometry=1 at 16
    tracks  6400 bytes each, 17 sectors of 256 bytes:
            A1 A1 A1 FE  track side sector N crc crc
            A1 A1 A1 FB  <256 bytes> crc crc
CRC bytes are not checked by Oricutron on read, so they are left as 0.
"""
import struct
import sys

MARK_ID = b"\xa1\xa1\xa1\xfe"
MARK_DATA = b"\xa1\xa1\xa1\xfb"


def track_image(t, sectors, size):
    out = bytearray()
    for s in range(sectors):
        out += MARK_ID
        out += bytes([t, 0, s + 1, 1, 0, 0])
        gap = (6400 // sectors) - len(MARK_ID) - 6 - len(MARK_DATA) - size - 2
        out += b"\x4e" * max(gap, 4)
        out += MARK_DATA
        out += bytes([0xE5]) * size
        out += b"\x00\x00"
    if len(out) < 6400:
        out += b"\x4e" * (6400 - len(out))
    return bytes(out[:6400])


def build(tracks=42, sectors=17, size=256):
    hdr = bytearray(256)
    hdr[0:8] = b"MFM_DISK"
    hdr[8:12] = struct.pack("<I", 1)         # sides
    hdr[12:16] = struct.pack("<I", tracks)   # tracks
    hdr[16:20] = struct.pack("<I", 1)        # geometry (1 = MFM)
    out = bytearray(hdr)
    for t in range(tracks):
        out += track_image(t, sectors, size)
    return bytes(out)


if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else "blank.mfm"
    tracks = int(sys.argv[2]) if len(sys.argv) > 2 else 42
    sectors = int(sys.argv[3]) if len(sys.argv) > 3 else 17
    data = build(tracks, sectors)
    with open(out, "wb") as f:
        f.write(data)
    print("%s: %d tracks, %d sectors, %d bytes"
          % (out, tracks, sectors, len(data)))
