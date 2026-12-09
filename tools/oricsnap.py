#!/usr/bin/env python3
"""Build an Oricutron .ort snapshot that boots straight into a program.

Used to exercise the Oric build in the emulator without typing: the memory
image contains the ROM, the PAWS program and the adventure database, and the
CPU is placed at the C startup entry.

Snapshot format: a sequence of blocks, each an 8-byte header (4-char id +
big-endian length) followed by the data.  A memory image is a separate
"DATA" block that must follow the block that refers to it.
"""
import struct
import sys

OSN, CPU, AY, VIA, TAP = b'OSN\x00', b'CPU\x00', b'AY\x00\x00', b'VIA\x00', b'TAP\x00'

MACH_ATMOS = 2
DRV_NONE = 0
DRV_JASMIN = 1
DRV_MICRODISC = 2
DRV_BD500 = 3
DRV_PRAVETZ = 4

STARTUP = 0x050D          # crt0 entry (STARTUP segment in build/paws.map)
MAINTOP = 0x9300
DB_BASE = 0x4700


def u8(v):
    return bytes([v & 0xFF])


def u16(v):
    return struct.pack('>H', v & 0xFFFF)


def u32(v):
    return struct.pack('>I', v & 0xFFFFFFFF)


def blk(tag, payload, data=None):
    out = tag + u32(len(payload)) + payload
    if data is not None:
        out += b'DATA' + u32(len(data)) + data
    return out


def build(rom, program, db, drv=DRV_NONE, font=b''):
    # Oricutron's machine memory is 80K: 64K of RAM followed by the 16K ROM.
    mem = bytearray(65536 + 16384)
    mem[0x10000:0x14000] = rom[:0x4000]
    mem[0xC000:0x10000] = rom[:0x4000]      # ROM image as seen by the CPU
    mem[0x0501:0x0501 + len(program)] = program
    if db:
        mem[DB_BASE:DB_BASE + len(db)] = db
    # In TEXT mode the ULA reads the character shapes from $B400, and it is the
    # ROM that puts them there at boot - which never happens on a snapshot
    # boot, so the font has to be part of the image.  It comes from a normal
    # boot of the local Oricutron build (PAWS_FONTDUMP=120:build/font.bin).
    if font:
        mem[0xB400:0xB400 + len(font)] = font

    osn = (u8(MACH_ATMOS) + u32(1) + u32(0) + u16(50) +
           u8(0) + u8(0) +            # romdis, romon
           u8(0) +                    # vsynchack
           u8(drv) +
           u8(1) +                    # tapeturbo
           u8(0) +                    # vid_mode
           u32(0))                    # keymap

    cpu = (u32(0) + u16(STARTUP) + u16(STARTUP) + u16(STARTUP) + u16(0) +
           u8(0) +                    # nmi
           u8(0) + u8(0) + u8(0) +    # a, x, y
           u8(0xFF) +                 # sp
           u8(0x24) +                 # flags
           u8(0) + u8(0) + u8(0))     # irq, nmicount, calcop

    ay = bytes(153)
    via = bytes(39)
    # tapebit, tapeout, tapeparity, then 7 u32 counters, 3 flags, 3 u32 = 46
    tap = (u8(0) * 3 + u32(0) * 7 + u8(0) * 3 + u32(0) * 3)

    return (blk(OSN, osn, bytes(mem)) + blk(CPU, cpu) +
            blk(AY, ay) + blk(VIA, via) + blk(TAP, tap))


if __name__ == '__main__':
    # usage: oricsnap.py rom program.bin database.dat|"-" out.ort [drivetype [font.bin]]
    rom = open(sys.argv[1], 'rb').read()
    prog = open(sys.argv[2], 'rb').read()
    if prog[:3] == b'\x16\x16\x16':
        prog = prog[24:]
    db = b'' if sys.argv[3] == '-' else open(sys.argv[3], 'rb').read()
    drv = int(sys.argv[5]) if len(sys.argv) > 5 else DRV_NONE
    font = open(sys.argv[6], 'rb').read() if len(sys.argv) > 6 else b''
    open(sys.argv[4], 'wb').write(build(rom, prog, db, drv, font))
    print('%s: program %d bytes at $0501, database %d at $%04X, drive %d, font %d'
          % (sys.argv[4], len(prog), len(db), DB_BASE, drv, len(font)))
