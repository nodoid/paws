#!/usr/bin/env python3
"""A small Z80 disassembler, enough to read 8-bit Spectrum game code.

    python3 tools/z80dis.py <binary> <load address hex> [start hex] [end hex]

Operands are consumed with a cursor, so immediates, 16-bit values and indexed
displacements land on the right bytes.  DD/FD re-run the instruction with
HL/H/L/(HL) replaced by IX/IY, as the chip does.
"""
import sys

R8 = ['B', 'C', 'D', 'E', 'H', 'L', '(HL)', 'A']
RP = ['BC', 'DE', 'HL', 'SP']
RP2 = ['BC', 'DE', 'HL', 'AF']
CC = ['NZ', 'Z', 'NC', 'C', 'PO', 'PE', 'P', 'M']
ALU = ['ADD A,', 'ADC A,', 'SUB ', 'SBC A,', 'AND ', 'XOR ', 'OR ', 'CP ']
ROT = ['RLC ', 'RRC ', 'RL ', 'RR ', 'SLA ', 'SRA ', 'SLL ', 'SRL ']
ED_SIMPLE = {
    0x44: 'NEG', 0x45: 'RETN', 0x4D: 'RETI', 0x47: 'LD I,A', 0x4F: 'LD R,A',
    0x57: 'LD A,I', 0x5F: 'LD A,R', 0x67: 'RRD', 0x6F: 'RLD',
    0xA0: 'LDI', 0xA1: 'CPI', 0xA2: 'INI', 0xA3: 'OUTI',
    0xA8: 'LDD', 0xA9: 'CPD', 0xAA: 'IND', 0xAB: 'OUTD',
    0xB0: 'LDIR', 0xB1: 'CPIR', 0xB2: 'INIR', 0xB3: 'OTIR',
    0xB8: 'LDDR', 0xB9: 'CPDR', 0xBA: 'INDR', 0xBB: 'OTDR',
}
ED_LD_MEM = {0x43: 0, 0x53: 1, 0x63: 2, 0x73: 3}
ED_LD_REG = {0x4B: 0, 0x5B: 1, 0x6B: 2, 0x7B: 3}


class Disasm:
    def __init__(self, code, base):
        self.code = code
        self.base = base

    def at(self, i):
        return self.code[i] if 0 <= i < len(self.code) else 0

    def one(self, i, ix=None):
        """Decode the instruction whose opcode is at i -> (length, text)."""
        op = self.at(i)
        x, y, z = op >> 6, (op >> 3) & 7, op & 7
        p, q = y >> 1, y & 1
        k = [i + 1]                 # operand cursor
        disp = [None]               # index of the displacement byte

        def take():
            v = self.at(k[0])
            k[0] += 1
            return v

        def take16():
            v = self.at(k[0]) | (self.at(k[0] + 1) << 8)
            k[0] += 2
            return v

        def reg(n):
            if ix and n == 6:
                if disp[0] is None:
                    disp[0] = k[0]
                    k[0] += 1
                return '(%s@)' % ix
            if ix and n == 4:
                return ix + 'H'
            if ix and n == 5:
                return ix + 'L'
            return R8[n]

        def rel():
            d = take()
            d = d - 256 if d > 127 else d
            return '%04X' % ((self.base + i + k[0] - i + d) & 0xFFFF)

        def out(txt):
            if disp[0] is None:
                return k[0] - i, txt
            off = self.at(disp[0])
            off = off - 256 if off > 127 else off
            return k[0] - i, txt.replace('@', '%+d' % off)

        if op == 0xCB:
            b = take()
            tgt = reg(b & 7)
            if b < 0x40:
                return out('%s%s' % (ROT[(b >> 3) & 7], tgt))
            if b < 0x80:
                return out('BIT %d,%s' % ((b >> 3) & 7, tgt))
            if b < 0xC0:
                return out('RES %d,%s' % ((b >> 3) & 7, tgt))
            return out('SET %d,%s' % ((b >> 3) & 7, tgt))

        hl = ix or 'HL'
        rp = ['BC', 'DE', hl, 'SP']

        if op == 0xED:
            b = take()
            if b in ED_SIMPLE:
                return out(ED_SIMPLE[b])
            if b in ED_LD_MEM:
                return out('LD (%04X),%s' % (take16(), RP[ED_LD_MEM[b]]))
            if b in ED_LD_REG:
                return out('LD %s,(%04X)' % (RP[ED_LD_REG[b]], take16()))
            if b in (0x4A, 0x5A, 0x6A, 0x7A):
                return out('ADC HL,%s' % RP[(b >> 4) & 3])
            if b in (0x42, 0x52, 0x62, 0x72):
                return out('SBC HL,%s' % RP[(b >> 4) & 3])
            if b in (0x40, 0x48, 0x50, 0x58, 0x60, 0x68, 0x70, 0x78):
                return out('IN %s,(C)' % R8[(b >> 3) & 7])
            if b in (0x41, 0x49, 0x51, 0x59, 0x61, 0x69, 0x71, 0x79):
                return out('OUT (C),%s' % R8[(b >> 3) & 7])
            if b in (0x46, 0x4E, 0x66, 0x6E):
                return out('IM %d' % ((b >> 3) & 3))
            return out('DB ED %02X' % b)

        if x == 0:
            if z == 0:
                if y == 0:
                    return out('NOP')
                if y == 1:
                    return out("EX AF,AF'")
                if y == 2:
                    return out('DJNZ %s' % rel())
                if y == 3:
                    return out('JR %s' % rel())
                return out('JR %s,%s' % (CC[y - 4], rel()))
            if z == 1:
                if q == 0:
                    return out('LD %s,%04X' % (rp[p], take16()))
                return out('ADD %s,%s' % (hl, rp[p]))
            if z == 2:
                if q == 0:
                    if p == 0:
                        return out('LD (BC),A')
                    if p == 1:
                        return out('LD (DE),A')
                    if p == 2:
                        return out('LD (%04X),%s' % (take16(), hl))
                    return out('LD (%04X),A' % take16())
                if p == 0:
                    return out('LD A,(BC)')
                if p == 1:
                    return out('LD A,(DE)')
                if p == 2:
                    return out('LD %s,(%04X)' % (hl, take16()))
                return out('LD A,(%04X)' % take16())
            if z == 3:
                return out('%s %s' % ('INC' if q == 0 else 'DEC', rp[p]))
            if z == 4:
                return out('INC %s' % reg(y))
            if z == 5:
                return out('DEC %s' % reg(y))
            if z == 6:
                tgt = reg(y)
                return out('LD %s,%02X' % (tgt, take()))
            return out(['RLCA', 'RRCA', 'RLA', 'RRA', 'DAA', 'CPL', 'SCF', 'CCF'][y])

        if x == 1:
            if y == 6 and z == 6:
                return out('HALT')
            return out('LD %s,%s' % (reg(y), reg(z)))

        if x == 2:
            return out('%s%s' % (ALU[y], reg(z)))

        if z == 0:
            return out('RET %s' % CC[y])
        if z == 1:
            if q == 0:
                return out('POP %s' % RP2[p])
            if p == 0:
                return out('RET')
            if p == 1:
                return out('EXX')
            if p == 2:
                return out('JP (%s)' % hl)
            return out('LD SP,%s' % hl)
        if z == 2:
            return out('JP %s,%04X' % (CC[y], take16()))
        if z == 3:
            if y == 0:
                return out('JP %04X' % take16())
            if y == 2:
                return out('OUT (%02X),A' % take())
            if y == 3:
                return out('IN A,(%02X)' % take())
            if y == 4:
                return out('EX (SP),%s' % hl)
            if y == 5:
                return out('EX DE,HL')
            if y == 6:
                return out('DI')
            return out('EI')
        if z == 4:
            return out('CALL %s,%04X' % (CC[y], take16()))
        if z == 5:
            if q == 0:
                return out('PUSH %s' % RP2[p])
            if p == 0:
                return out('CALL %04X' % take16())
            return out('DB %02X' % op)
        if z == 6:
            return out('%s%02X' % (ALU[y], take()))
        return out('RST %02X' % (y * 8))

    def prefix(self, i, ix):
        """Decode an instruction hanging off a DD/FD prefix."""
        if self.at(i) == 0xCB:
            # DD CB d op
            d = self.at(i + 1)
            d = d - 256 if d > 127 else d
            b = self.at(i + 2)
            tgt = '(%s%+d)' % (ix, d)
            if b < 0x40:
                txt = '%s%s' % (ROT[(b >> 3) & 7], tgt)
            elif b < 0x80:
                txt = 'BIT %d,%s' % ((b >> 3) & 7, tgt)
            elif b < 0xC0:
                txt = 'RES %d,%s' % ((b >> 3) & 7, tgt)
            else:
                txt = 'SET %d,%s' % ((b >> 3) & 7, tgt)
            return 4, txt
        n, txt = self.one(i, ix)
        if ix not in txt:
            n, txt = self.one(i, None)      # the chip ignores the prefix
        return n + 1, txt


def disassemble(code, base, lo, hi):
    d = Disasm(code, base)
    i = lo - base
    end = min(hi - base, len(code))
    lines = []
    while i < end:
        if d.at(i) in (0xDD, 0xFD):
            n, txt = d.prefix(i + 1, 'IX' if d.at(i) == 0xDD else 'IY')
        else:
            n, txt = d.one(i)
        raw = ' '.join('%02X' % d.at(i + k) for k in range(n))
        lines.append('%04X  %-11s %s' % ((base + i) & 0xFFFF, raw, txt))
        i += n
    return lines


if __name__ == '__main__':
    data = open(sys.argv[1], 'rb').read()
    base = int(sys.argv[2], 16)
    lo = int(sys.argv[3], 16) if len(sys.argv) > 3 else base
    hi = int(sys.argv[4], 16) if len(sys.argv) > 4 else base + len(data)
    for line in disassemble(data, base, lo, hi):
        print(line)
