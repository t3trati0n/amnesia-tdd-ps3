#!/usr/bin/env python3
"""Find fragment programs where cgcomp let two values share a register.

On the RSX, R<n> and H<2n>/H<2n+1> are the same storage. cgcomp expands POW
with a temporary of its own and can put it on top of a live half register; the
later read then gets float bits (stripes that follow depth). This reports every
read of a half (or full) register whose storage was last written as the other
kind. usage: check_fp_registers.py <program.bin>... (exit 1 if any is bad)"""
import struct, sys

ONE = {0x01, 0x17, 0x1a, 0x1b, 0x1c, 0x1d, 0x39}
THREE = {0x04, 0x1f}
SCALAR = {0x1a, 0x1b, 0x1c, 0x1d}
READS = {0x05: 3, 0x06: 4, 0x38: 2, 0x39: 3, 0x17: 2}

def slots(half, reg, c):
    # 16-bit units: a full component covers two of them.
    if half: return [(reg >> 1, (reg & 1) * 4 + c)]
    return [(reg, c * 2), (reg, c * 2 + 1)]

def check(path):
    b = open(path, 'rb').read()
    if b[:2] != b'FP': return []
    num, off = struct.unpack('>H', b[10:12])[0], struct.unpack('>I', b[20:24])[0]
    ops = struct.unpack('>%dI' % ((len(b) - off) // 4), b[off:len(b) - (len(b) - off) % 4])
    owner, bad, i, line = {}, [], 0, 0
    while i + 4 <= len(ops):
        w = [((x & 0xffff) << 16) | (x >> 16) for x in ops[i:i + 4]]
        i += 4
        op, half, reg = (w[0] >> 24) & 63, (w[0] >> 7) & 1, (w[0] >> 1) & 63
        mask = (w[0] >> 9) & 15
        const = False
        for k in range(1 if op in ONE else 3 if op in THREE else 2):
            s = w[1 + k]
            if s & 3 == 2: const = True
            if s & 3 or op == 0: continue
            sh, sr = (s >> 8) & 1, (s >> 2) & 63
            lanes = range(1) if op in SCALAR else range(READS[op]) if op in READS \
                else [c for c in range(4) if mask >> c & 1]
            for c in lanes:
                for u in slots(sh, sr, (s >> (9 + 2 * c)) & 3):
                    if u in owner and owner[u][:2] != (sh, sr):
                        o = owner[u]
                        bad.append('%d reads %s%d, last written as %s%d by %d' % (
                            line, 'RH'[sh], sr, 'RH'[o[0]], o[1], o[2]))
        if not (w[0] >> 30) & 1 and op:
            for c in range(4):
                if mask >> c & 1:
                    for u in slots(half, reg, c): owner[u] = (half, reg, line)
        if const: i += 4
        line += 1
        if w[0] & 1: break
    return sorted(set(bad), key=lambda t: int(t.split()[0]))

failed = 0
for p in sys.argv[1:]:
    r = check(p)
    if r:
        failed += 1
        print('%s: %s' % (p.split('/')[-1], '; '.join(r[:3])))
print('register check: %d of %d programs bad' % (failed, len(sys.argv) - 1))
sys.exit(1 if failed else 0)
