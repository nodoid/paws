#!/usr/bin/env python3
"""A Z80 interpreter, used to run tape loaders that decrypt or decompress
game data.

    python3 tools/z80run.py --load 6057:file.bin --load 7566:other.bin \
        --pc 6056 --sp 5FF0 --steps 5000000 --dump 6057:b800:dumped.bin

Only what 8-bit Spectrum loader code needs is implemented: the documented
instruction set, IM 1, 64K of RAM, and no ROM.  I/O writes are recorded so a
loader's border effects can be ignored.
"""
import argparse
import sys

SZP = [1 if bin(i).count('1') % 2 == 0 else 0 for i in range(256)]
PAR = SZP


class Z80:
    def __init__(self, mem=None):
        self.m = bytearray(mem or bytes(65536))
        self.a = self.f = self.b = self.c = self.d = self.e = self.h = self.l = 0
        self.a2 = self.f2 = self.b2 = self.c2 = self.d2 = self.e2 = self.h2 = self.l2 = 0
        self.ix = self.iy = self.sp = self.pc = 0
        self.i = self.r = 0
        self.iff1 = self.iff2 = 0
        self.im = 1
        self.halted = False
        self.steps = 0
        self.out_log = []

    # ---- memory
    def rd(self, a):
        return self.m[a & 0xFFFF]

    def wr(self, a, v):
        self.m[a & 0xFFFF] = v & 0xFF

    def rd16(self, a):
        return self.rd(a) | (self.rd(a + 1) << 8)

    def wr16(self, a, v):
        self.wr(a, v & 0xFF)
        self.wr(a + 1, (v >> 8) & 0xFF)

    # ---- registers by index
    def get_r(self, n, ix=None):
        if n == 0:
            return self.b
        if n == 1:
            return self.c
        if n == 2:
            return self.d
        if n == 3:
            return self.e
        if n == 4:
            return (ix >> 8) & 0xFF if ix is not None else self.h
        if n == 5:
            return ix & 0xFF if ix is not None else self.l
        if n == 6:
            return self.rd(ix if ix is not None else self.get_ix())
        return self.a

    def set_r(self, n, v, ix=None):
        v &= 0xFF
        if n == 0:
            self.b = v
        elif n == 1:
            self.c = v
        elif n == 2:
            self.d = v
        elif n == 3:
            self.e = v
        elif n == 4:
            if ix is not None:
                self.set_ix((ix & 0xFF) | (v << 8))
            else:
                self.h = v
        elif n == 5:
            if ix is not None:
                self.set_ix((ix & 0xFF00) | v)
            else:
                self.l = v
        elif n == 6:
            self.wr(ix if ix is not None else self.get_ix(), v)
        else:
            self.a = v

    def get_ix(self):
        return (self.h << 8) | self.l

    def set_ix(self, v):
        self.h = (v >> 8) & 0xFF
        self.l = v & 0xFF

    def get_iy(self):
        return self.iy

    def get_ixr(self):
        return self.ixr

    # ---- flags
    def fset(self, mask, on):
        if on:
            self.f |= mask
        else:
            self.f &= ~mask & 0xFF

    def szp(self, v):
        v &= 0xFF
        self.fset(0x80, v & 0x80)
        self.fset(0x40, v == 0)
        self.fset(0x04, PAR[v])

    def add8(self, v, carry=0):
        r = self.a + v + carry
        res = r & 0xFF
        self.f = 0
        self.fset(0x80, res & 0x80)
        self.fset(0x40, res == 0)
        self.fset(0x20, (self.a ^ v ^ res) & 0x10)
        self.fset(0x10, (self.a & 0xF) + (v & 0xF) + carry > 0xF)
        self.fset(0x04, (self.a ^ ~v & 0xFF) & (self.a ^ res) & 0x80)
        self.fset(0x01, r > 0xFF)
        self.a = res

    def sub8(self, v, carry=0):
        r = self.a - v - carry
        res = r & 0xFF
        self.f = 0x02
        self.fset(0x80, res & 0x80)
        self.fset(0x40, res == 0)
        self.fset(0x20, (self.a ^ v ^ res) & 0x10)
        self.fset(0x10, (self.a & 0xF) - (v & 0xF) - carry < 0)
        self.fset(0x04, (self.a ^ v) & (self.a ^ res) & 0x80)
        self.fset(0x01, r < 0)
        self.a = res

    def and8(self, v):
        self.a &= v
        self.f = 0x10
        self.szp(self.a)

    def or8(self, v):
        self.a |= v
        self.f = 0
        self.szp(self.a)

    def xor8(self, v):
        self.a ^= v
        self.f = 0
        self.szp(self.a)

    def cp8(self, v):
        r = self.a - v
        res = r & 0xFF
        self.f = 0x02
        self.fset(0x80, res & 0x80)
        self.fset(0x40, res == 0)
        self.fset(0x20, (self.a ^ v ^ res) & 0x10)
        self.fset(0x10, (self.a & 0xF) - (v & 0xF) < 0)
        self.fset(0x04, (self.a ^ v) & (self.a ^ res) & 0x80)
        self.fset(0x01, r < 0)

    def inc8(self, v):
        r = (v + 1) & 0xFF
        self.fset(0x20, (v ^ r) & 0x10)
        self.fset(0x10, (v & 0xF) == 0xF)
        self.fset(0x80, r & 0x80)
        self.fset(0x40, r == 0)
        self.fset(0x04, v == 0x7F)
        return r

    def dec8(self, v):
        r = (v - 1) & 0xFF
        self.fset(0x20, (v ^ r) & 0x10)
        self.fset(0x10, (v & 0xF) == 0)
        self.fset(0x80, r & 0x80)
        self.fset(0x40, r == 0)
        self.fset(0x04, v == 0x80)
        return r

    def cond(self, n):
        return [not self.f & 0x40, bool(self.f & 0x40), not self.f & 0x01,
                bool(self.f & 0x01), not self.f & 0x04, bool(self.f & 0x04),
                not self.f & 0x80, bool(self.f & 0x80)][n]

    # ---- one instruction
    def step(self):
        self.steps += 1
        self.r = (self.r + 1) & 0x7F
        op = self.rd(self.pc)
        self.pc = (self.pc + 1) & 0xFFFF
        self.exec_op(op)

    def exec_op(self, op, ix=None):
        x, y, z = op >> 6, (op >> 3) & 7, op & 7
        p, q = y >> 1, y & 1

        if op == 0xDD:
            self.exec_prefix(self.ix, setter=lambda v: setattr(self, 'ix', v),
                             getter=lambda: self.ix)
            return
        if op == 0xFD:
            self.exec_prefix(self.iy, setter=lambda v: setattr(self, 'iy', v),
                             getter=lambda: self.iy)
            return
        if op == 0xCB:
            self.exec_cb()
            return
        if op == 0xED:
            self.exec_ed()
            return

        if x == 0:
            if z == 0:
                if y == 0:
                    return
                if y == 1:
                    self.a, self.a2 = self.a2, self.a
                    self.f, self.f2 = self.f2, self.f
                    return
                if y == 2:
                    d = self.rd(self.pc)
                    self.pc = (self.pc + 1) & 0xFFFF
                    self.b = (self.b - 1) & 0xFF
                    if self.b:
                        self.pc = (self.pc + (d - 256 if d > 127 else d)) & 0xFFFF
                    return
                if y == 3:
                    d = self.rd(self.pc)
                    self.pc = (self.pc + 1) & 0xFFFF
                    self.pc = (self.pc + (d - 256 if d > 127 else d)) & 0xFFFF
                    return
                d = self.rd(self.pc)
                self.pc = (self.pc + 1) & 0xFFFF
                if self.cond(y - 4):
                    self.pc = (self.pc + (d - 256 if d > 127 else d)) & 0xFFFF
                return
            if z == 1:
                if q == 0:
                    v = self.rd16(self.pc) if p != 2 or ix is None else None
                    if p == 0:
                        self.bc_set(self.rd16(self.pc))
                    elif p == 1:
                        self.de_set(self.rd16(self.pc))
                    elif p == 2:
                        hl = self.reg16(ix, lambda v: self.set16(p, v, ix))
                        hl(self.rd16(self.pc))
                    else:
                        self.sp = self.rd16(self.pc)
                    self.pc = (self.pc + 2) & 0xFFFF
                    return
                v = self.get16(p, ix)
                hl = self.get16(2, ix)
                self.add16(hl, v, ix)
                return
            if z == 2:
                if q == 0:
                    if p == 0:
                        self.wr(self.bc_get(), self.a)
                    elif p == 1:
                        self.wr(self.de_get(), self.a)
                    elif p == 2:
                        self.set16(2, self.rd16(self.pc), ix) if False else None
                        self.wr16(self.rd16(self.pc), self.get16(2, ix))
                    else:
                        self.wr(self.rd16(self.pc), self.a)
                    self.pc = (self.pc + 2) & 0xFFFF if p >= 2 else self.pc
                    return
                if p == 0:
                    self.a = self.rd(self.bc_get())
                elif p == 1:
                    self.a = self.rd(self.de_get())
                elif p == 2:
                    self.set16(2, self.rd16(self.pc), ix)
                    self.pc = (self.pc + 2) & 0xFFFF
                else:
                    self.a = self.rd(self.rd16(self.pc))
                    self.pc = (self.pc + 2) & 0xFFFF
                return
            if z == 3:
                if q == 0:
                    self.set16(p, (self.get16(p, ix) + 1) & 0xFFFF, ix)
                else:
                    self.set16(p, (self.get16(p, ix) - 1) & 0xFFFF, ix)
                return
            if z == 4:
                tgt = ix if (ix is not None and y == 6) else None
                self.set_r(y, self.inc8(self.get_r(y, tgt)), tgt)
                return
            if z == 5:
                tgt = ix if (ix is not None and y == 6) else None
                self.set_r(y, self.dec8(self.get_r(y, tgt)), tgt)
                return
            if z == 6:
                tgt = ix if (ix is not None and y == 6) else None
                self.set_r(y, self.rd(self.pc), tgt)
                self.pc = (self.pc + 1) & 0xFFFF
                return
            self.f &= 0xFE
            if y == 0:
                c = (self.a >> 7) & 1
                self.a = ((self.a << 1) | c) & 0xFF
                self.fset(0x01, c)
                self.f &= 0xEC
                self.fset(0x20, 0)
            elif y == 1:
                c = self.a & 1
                self.a = ((self.a >> 1) | (c << 7)) & 0xFF
                self.f = (self.f & 0xEC) | c
            elif y == 2:
                c = (self.a >> 7) & 1
                self.a = ((self.a << 1) | (self.f & 1)) & 0xFF
                self.f = (self.f & 0xEC) | c
            elif y == 3:
                c = self.a & 1
                self.a = ((self.a >> 1) | ((self.f & 1) << 7)) & 0xFF
                self.f = (self.f & 0xEC) | c
            elif y == 4:
                self.daa()
            elif y == 5:
                self.a ^= 0xFF
                self.f = (self.f & 0xED) | 0x12
            elif y == 6:
                self.f = (self.f & 0xEC) | 0x01
            else:
                c = self.f & 1
                self.f = (self.f & 0xEC) | (c ^ 1)
            return

        if x == 1:
            if y == 6 and z == 6:
                self.halted = True
                return
            tgt = ix if (ix is not None and (y == 6 or z == 6)) else None
            self.set_r(y, self.get_r(z, tgt), tgt)
            return

        if x == 2:
            tgt = ix if (ix is not None and z == 6) else None
            v = self.get_r(z, tgt)
            [self.add8, self.add8_cy, self.sub8, self.sub8_cy,
             self.and8, self.xor8, self.or8, self.cp8][y](v)
            return

        # x == 3
        if z == 0:
            if self.cond(y):
                self.pc = self.rd16(self.sp)
                self.sp = (self.sp + 2) & 0xFFFF
            return
        if z == 1:
            if q == 0:
                v = self.pop()
                if p == 0:
                    self.bc_set(v)
                elif p == 1:
                    self.de_set(v)
                elif p == 2:
                    self.set16(2, v, ix)
                else:
                    self.a = (v >> 8) & 0xFF
                    self.f = v & 0xFF
                return
            if p == 0:
                self.pc = self.rd16(self.sp)
                self.sp = (self.sp + 2) & 0xFFFF
            elif p == 1:
                self.b, self.b2 = self.b2, self.b
                self.c, self.c2 = self.c2, self.c
                self.d, self.d2 = self.d2, self.d
                self.e, self.e2 = self.e2, self.e
                self.h, self.h2 = self.h2, self.h
                self.l, self.l2 = self.l2, self.l
            elif p == 2:
                self.pc = self.get16(2, ix)
            else:
                self.sp = self.get16(2, ix)
            return
        if z == 2:
            v = self.rd16(self.pc)
            self.pc = (self.pc + 2) & 0xFFFF
            if self.cond(y):
                self.pc = v
            return
        if z == 3:
            if y == 0:
                self.pc = self.rd16(self.pc)
            elif y == 2:
                self.out_log.append((self.rd(self.pc), self.a))
                self.pc = (self.pc + 1) & 0xFFFF
            elif y == 3:
                self.pc = (self.pc + 1) & 0xFFFF
            elif y == 4:
                v = self.rd16(self.sp)
                self.wr16(self.sp, self.get16(2, ix))
                self.set16(2, v, ix)
            elif y == 5:
                self.d, self.h = self.h, self.d
                self.e, self.l = self.l, self.e
            elif y == 6:
                self.iff1 = self.iff2 = 0
            else:
                self.iff1 = self.iff2 = 1
            return
        if z == 4:
            v = self.rd16(self.pc)
            self.pc = (self.pc + 2) & 0xFFFF
            if self.cond(y):
                self.push(self.pc)
                self.pc = v
            return
        if z == 5:
            if q == 0:
                v = self.get16(2, ix) if p == 2 else self.get16(p, ix)
                if p == 3:
                    v = (self.a << 8) | self.f
                self.push(v)
                return
            if p == 0:
                v = self.rd16(self.pc)
                self.pc = (self.pc + 2) & 0xFFFF
                self.push(self.pc)
                self.pc = v
                return
            return
        if z == 6:
            [self.add8, self.add8_cy, self.sub8, self.sub8_cy,
             self.and8, self.xor8, self.or8, self.cp8][y](self.rd(self.pc))
            self.pc = (self.pc + 1) & 0xFFFF
            return
        self.push(self.pc)
        self.pc = y * 8

    def add8_cy(self, v):
        self.add8(v, self.f & 1)

    def sub8_cy(self, v):
        self.sub8(v, self.f & 1)

    def bc_get(self):
        return (self.b << 8) | self.c

    def bc_set(self, v):
        self.b = (v >> 8) & 0xFF
        self.c = v & 0xFF

    def de_get(self):
        return (self.d << 8) | self.e

    def de_set(self, v):
        self.d = (v >> 8) & 0xFF
        self.e = v & 0xFF

    def get16(self, p, ix=None):
        if p == 0:
            return self.bc_get()
        if p == 1:
            return self.de_get()
        if p == 2:
            return (ix & 0xFFFF) if ix is not None else self.get_ix()
        return self.sp

    def set16(self, p, v, ix=None):
        if p == 0:
            self.bc_set(v)
        elif p == 1:
            self.de_set(v)
        elif p == 2:
            if ix is not None:
                if ix == self.ix:
                    self.ix = v & 0xFFFF
                else:
                    self.iy = v & 0xFFFF
            else:
                self.set_ix(v)
        else:
            self.sp = v & 0xFFFF

    def reg16(self, ix, setter):
        def inner(v):
            setter(v & 0xFFFF)
        return inner

    def add16(self, a, b, ix=None):
        r = a + b
        res = r & 0xFFFF
        self.fset(0x20, (a ^ b ^ res) & 0x1000)
        self.fset(0x10, (a & 0xFFF) + (b & 0xFFF) > 0xFFF)
        self.fset(0x01, r > 0xFFFF)
        self.f &= ~0x02
        if ix is not None:
            if ix == self.ix:
                self.ix = res
            else:
                self.iy = res
        else:
            self.set_ix(res)

    def push(self, v):
        self.sp = (self.sp - 2) & 0xFFFF
        self.wr16(self.sp, v)

    def pop(self):
        v = self.rd16(self.sp)
        self.sp = (self.sp + 2) & 0xFFFF
        return v

    def daa(self):
        a = self.a
        adjust = 0
        carry = self.f & 1
        if self.f & 0x10 or (a & 0x0F) > 9:
            adjust |= 0x06
        if carry or a > 0x99:
            adjust |= 0x60
            carry = 1
        if self.f & 0x02:
            a = (a - adjust) & 0xFF
        else:
            a = (a + adjust) & 0xFF
        self.fset(0x10, (self.a ^ a) & 0x10)
        self.fset(0x01, carry)
        self.a = a
        self.fset(0x80, a & 0x80)
        self.fset(0x40, a == 0)
        self.fset(0x04, PAR[a])

    def exec_prefix(self, reg, setter, getter):
        op = self.rd(self.pc)
        self.pc = (self.pc + 1) & 0xFFFF
        if op == 0xCB:
            self.exec_ddcb(getter, setter)
            return
        ix = getter()
        # displacement, if the opcode uses (IX+d)
        x, y, z = op >> 6, (op >> 3) & 7, op & 7
        uses_disp = (x == 1 and (y == 6 or z == 6)) or (x == 2 and z == 6) or \
                    (x == 0 and z in (4, 5, 6) and y == 6)
        self.pc_before = self.pc
        if uses_disp:
            d = self.rd(self.pc)
            self.pc = (self.pc + 1) & 0xFFFF
            ix = (ix + (d - 256 if d > 127 else d)) & 0xFFFF
            self.tmp_ix = ix
            self.exec_op(op, ix=ix)
        else:
            if op in (0xE1, 0xE5, 0xE3, 0xE9, 0xF9) or x == 1 or (x == 2 and z != 6) \
               or (x == 0 and z == 1 and q) or (x == 0 and z == 3) \
               or (x == 3 and p == 2):
                self.exec_op(op, ix=ix)
            else:
                self.exec_op(op)

    def exec_ddcb(self, getter, setter):
        d = self.rd(self.pc)
        self.pc = (self.pc + 1) & 0xFFFF
        op = self.rd(self.pc)
        self.pc = (self.pc + 1) & 0xFFFF
        addr = (getter() + (d - 256 if d > 127 else d)) & 0xFFFF
        v = self.rd(addr)
        b = op
        if b < 0x40:
            self.wr(addr, self.rot((b >> 3) & 7, v))
        elif b < 0x80:
            self.bit((b >> 3) & 7, v)
        elif b < 0xC0:
            self.wr(addr, v & ~(1 << ((b >> 3) & 7)) & 0xFF)
        else:
            self.wr(addr, v | (1 << ((b >> 3) & 7)) & 0xFF)

    def exec_cb(self):
        op = self.rd(self.pc)
        self.pc = (self.pc + 1) & 0xFFFF
        b, y, z = op >> 6, (op >> 3) & 7, op & 7
        v = self.get_r(z)
        if b == 0:
            self.set_r(z, self.rot(y, v))
        elif b == 1:
            self.bit(y, v)
        elif b == 2:
            self.set_r(z, v & ~(1 << y) & 0xFF)
        else:
            self.set_r(z, v | (1 << y))

    def rot(self, kind, v):
        c = self.f & 1
        if kind == 0:
            nc = (v >> 7) & 1
            r = ((v << 1) | nc) & 0xFF
        elif kind == 1:
            nc = v & 1
            r = (v >> 1) | (nc << 7)
        elif kind == 2:
            nc = (v >> 7) & 1
            r = ((v << 1) | c) & 0xFF
        elif kind == 3:
            nc = v & 1
            r = (v >> 1) | (c << 7)
        elif kind == 4:
            nc = (v >> 7) & 1
            r = (v << 1) & 0xFF
        elif kind == 5:
            nc = v & 1
            r = (v >> 1) | (v & 0x80)
        elif kind == 6:
            nc = (v >> 7) & 1
            r = ((v << 1) | 1) & 0xFF
        else:
            nc = v & 1
            r = v >> 1
        self.f = nc
        self.szp(r)
        return r

    def bit(self, n, v):
        self.fset(0x40, not (v >> n) & 1)
        self.fset(0x20, 1)
        self.f &= ~0x80
        self.fset(0x10, (v >> n) & 1 and n == 3)

    def exec_ed(self):
        op = self.rd(self.pc)
        self.pc = (self.pc + 1) & 0xFFFF
        if op in (0xB0, 0xB1, 0xB2, 0xA0, 0xA1, 0xA2, 0xA3, 0xB3,
                  0xB8, 0xB9, 0xBA, 0xA8, 0xA9, 0xAA, 0xAB, 0xBB,
                  0xB4, 0xB5, 0xB6, 0xBC, 0xBD, 0xBE):
            self.block(op)
            return
        if op == 0x44:
            v = self.a
            self.a = 0
            self.sub8(v)
            return
        if op in (0x45, 0x4D):
            self.pc = self.rd16(self.sp)
            self.sp = (self.sp + 2) & 0xFFFF
            return
        if op == 0x47:
            self.i = self.a
            return
        if op == 0x4F:
            self.r = self.a
            return
        if op in (0x57, 0x5F):
            self.f = (self.f & 0xFE) | (self.iff2 and 1)
            self.szp(self.i if op == 0x57 else self.r)
            return
        if op == 0x67:
            v = self.a
            self.a = ((v >> 4) | (self.rd(self.get_ix()) << 4)) & 0xFF
            self.wr(self.get_ix(), (self.wr(self.get_ix()) >> 4) | (v << 4) & 0xFF)
            return
        if op == 0x6F:
            v = self.a
            self.a = ((v << 4) | (self.rd(self.get_ix()) >> 4)) & 0xFF
            self.wr(self.get_ix(), ((self.rd(self.get_ix()) << 4) | (v & 0x0F)) & 0xFF)
            return
        if 0x40 <= op <= 0x7F and (op & 7) in (0, 1, 2, 3) and op >= 0x40:
            pass
        if (op & 0xC7) == 0x40:
            r = (op >> 3) & 7
            self.set_r(r, self.io_in(self.bc_get()))
            return
        if (op & 0xC7) == 0x41:
            r = (op >> 3) & 7
            self.io_out(self.bc_get(), self.get_r(r))
            return
        if (op & 0xCF) == 0x42:
            p = (op >> 4) & 3
            hl = self.get16(2)
            v = self.get16(p)
            self.fset(0x01, 0)
            self.sub16(hl, v, p)
            return
        if (op & 0xCF) == 0x4A:
            p = (op >> 4) & 3
            self.add16(self.get16(2), self.get16(p), self.ix)
            return
        if (op & 0xCF) == 0x43:
            p = (op >> 4) & 3
            self.wr16(self.rd16(self.pc), self.get16(p) if p != 2 else self.get_ix())
            self.pc = (self.pc + 2) & 0xFFFF
            return
        if (op & 0xCF) == 0x4B:
            p = (op >> 4) & 3
            v = self.rd16(self.pc)
            self.pc = (self.pc + 2) & 0xFFFF
            if p == 2:
                self.set_ix(v)
            else:
                self.set16(p, v)
            return
        if (op & 0xC7) == 0x46:
            self.im = [0, 0, 1, 2, 0, 0, 1, 2][(op >> 3) & 7]
            return
        # anything else: ignore

    def sub16(self, a, b, p):
        r = a - b
        res = r & 0xFFFF
        self.f = 0x02
        self.fset(0x80, res & 0x8000)
        self.fset(0x40, res == 0)
        self.fset(0x10, (a & 0xFFF) - (b & 0xFFF) < 0)
        self.fset(0x04, ((a ^ b) & (a ^ res)) & 0x8000)
        self.fset(0x01, r < 0)
        if p == 2:
            self.set_ix(res)

    def block(self, op):
        ldir = op in (0xB0, 0xB1, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6)
        dec = op in (0xA8, 0xA9, 0xAA, 0xAB, 0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE)
        step = -1 if dec else 1
        hl, de, bc = self.get_ix(), self.de_get(), self.bc_get()
        which = op & 0xF8
        if which == 0xA0 or which == 0xA8:      # LDI/LDD
            self.wr(de, self.rd(hl))
            hl = (hl + step) & 0xFFFF
            de = (de + step) & 0xFFFF
            bc = (bc - 1) & 0xFFFF
        elif which == 0xA1 or which == 0xA9:    # CPI/CPD
            self.cp8(self.rd(hl))
            hl = (hl + step) & 0xFFFF
            bc = (bc - 1) & 0xFFFF
        elif which == 0xA2 or which == 0xAA:    # INI/IND
            self.wr(hl, self.io_in(self.bc_get()))
            self.b = (self.b - 1) & 0xFF
            hl = (hl + step) & 0xFFFF
        elif which == 0xA3 or which == 0xAB:    # OUTI/OUTD
            self.io_out(self.bc_get(), self.rd(hl))
            self.b = (self.b - 1) & 0xFF
            hl = (hl + step) & 0xFFFF
        self.set_ix(hl)
        self.de_set(de)
        self.bc_set(bc)
        self.fset(0x04, bc != 0)
        self.fset(0x20, 0)
        self.fset(0x10, 0)
        if bc and ldir:
            self.pc = (self.pc - 2) & 0xFFFF

    def io_in(self, port):
        return 0xFF

    def io_out(self, port, v):
        self.out_log.append((port, v))


def run(mem, pc, sp, steps, stop_pc=None):
    z = Z80(mem)
    z.pc = pc & 0xFFFF
    z.sp = sp & 0xFFFF
    z.iy = 0x5C3A
    z.ix = 0x5C3A
    last = []
    while z.steps < steps and not z.halted:
        try:
            z.step()
        except Exception as e:                       # keep going: log and stop
            return z, 'stopped at $%04X: %s' % (z.pc, e)
        if z.pc == last[-1] if last else False:
            same = getattr(z, '_same', 1) + 1
            z._same = same
            if same > 400:
                return z, 'loop at $%04X' % z.pc
        else:
            z._same = 0
        last.append(z.pc)
        if len(last) > 8:
            last.pop(0)
    return z, 'halted' if z.halted else 'steps exhausted'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--load', action='append', default=[])
    ap.add_argument('--pc', default='6056')
    ap.add_argument('--sp', default='5FF0')
    ap.add_argument('--steps', type=int, default=2000000)
    ap.add_argument('--dump', action='append', default=[])
    a = ap.parse_args()
    mem = bytearray(65536)
    for spec in a.load:
        addr, path = spec.split(':', 1)
        data = open(path, 'rb').read()
        addr = int(addr, 16)
        mem[addr:addr + len(data)] = data
        print('loaded %d bytes at $%04X' % (len(data), addr))
    z, why = run(mem, int(a.pc, 16), int(a.sp, 16), a.steps)
    print('%s after %d instructions, PC=$%04X SP=$%04X HL=$%04X DE=$%04X BC=$%04X'
          % (why, z.steps, z.pc, z.sp, z.get_ix(), z.de_get(), z.bc_get()))
    for spec in a.dump:
        start, end, path = spec.split(':')
        open(path, 'wb').write(bytes(mem[int(start, 16):int(end, 16)]))
        print('dumped $%s-$%s to %s' % (start, end, path))


if __name__ == '__main__':
    main()
