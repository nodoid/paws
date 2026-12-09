#!/usr/bin/env python3
"""CPCEMU/extended DSK reader + +3DOS (CP/M-style) file extractor.

Used to pull the PAWS program files off the original +3 disk release so the
memory map and file format can be confirmed against the tape version.
"""
import os
import struct
import sys


class DSK:
    def __init__(self, path):
        self.raw = open(path, 'rb').read()
        assert self.raw[:8] == b'EXTENDED' or self.raw[:8] == b'MV - CPC'
        self.extended = self.raw[:8] == b'EXTENDED'
        self.tracks = self.raw[0x30]
        self.sides = self.raw[0x31]
        self.track_sizes = list(self.raw[0x34:0x34 + self.tracks * self.sides])
        self.track_data = []
        off = 0x100
        for size in self.track_sizes:
            if off + 0x100 > len(self.raw):
                break
            self.track_data.append((off, size * 256))
            off += size * 256

    def sectors(self, track, side):
        base = (track * self.sides + side) if self.sides > 1 else track
        if base >= len(self.track_data):
            return []
        off, _ = self.track_data[base]
        assert self.raw[off:off + 12] == b'Track-Info\r\n'
        h = off + 0x18
        seclen = self.raw[off + 0x14]  # N
        n = self.raw[off + 0x15]
        body = off + 0x100
        out = []
        for i in range(n):
            e = h + 8 * i
            c, hh, r, nn = self.raw[e], self.raw[e + 1], self.raw[e + 2], self.raw[e + 3]
            st1, st2 = self.raw[e + 4], self.raw[e + 5]
            ln = struct.unpack_from('<H', self.raw, e + 6)[0]
            out.append((r, self.raw[body:body + ln]))
            body += ln
        return out

    def read_block(self, block, n=1024):
        # +3DOS: 42 tracks, 9 sectors of 512; block k covers sectors 2k, 2k+1
        out = b''
        return out


def all_sectors(dsk):
    secs = {}
    for t in range(dsk.tracks):
        for s in range(dsk.sides):
            for r, data in dsk.sectors(t, s):
                secs[(t, s, r)] = data
    return secs


def logical_sectors(dsk):
    """+3DOS logical sector order: track 0 sectors 1..9, then track 1..."""
    out = []
    for t in range(dsk.tracks):
        for r, data in sorted(dsk.sectors(t, 0)):
            out.append(data)
    return out


def p3dos_files(dsk):
    secs = logical_sectors(dsk)
    # directory occupies the first 4 sectors of the disk (track 0, sec 1-4)
    dirsec = b''.join(secs[0:4])
    files = []
    for i in range(0, len(dirsec), 32):
        e = dirsec[i:i + 32]
        if len(e) < 32:
            break
        if e[0] == 0:            # deleted
            continue
        name = e[1:9].decode('ascii', 'replace').rstrip()
        ext = e[9:12].decode('ascii', 'replace').rstrip()
        if not name:
            continue
        ex, s1, s2, rc = e[12], e[13], e[14], e[15]
        blocks = list(e[16:32])
        files.append(dict(pos=i // 32, name=name, ext=ext, ex=ex, s1=s1, s2=s2,
                          rc=rc, blocks=blocks, raw=e))
    return files


def read_file(dsk, ent, secs):
    out = b''
    for b in ent['blocks']:
        if b == 0:
            continue
        out += secs[b * 2] + secs[b * 2 + 1]
    return out[:ent['rc'] * 128]


if __name__ == '__main__':
    for path in sys.argv[1:]:
        print('=' * 70)
        print(path)
        d = DSK(path)
        print('tracks', d.tracks, 'sides', d.sides, 'sizes', d.track_sizes[:4])
        secs = logical_sectors(d)
        print('logical sectors', len(secs))
        for f in p3dos_files(d):
            print('%2d %-8s %-3s ex=%d s1=%d s2=%d rc=%3d blocks=%s'
                  % (f['pos'], f['name'], f['ext'], f['ex'], f['s1'], f['s2'],
                     f['rc'], f['blocks'][:12]))
