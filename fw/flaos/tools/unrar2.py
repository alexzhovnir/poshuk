#!/usr/bin/env python3
"""Unpacks old RAR 2.0 archives, which bsdtar cannot read: unrar2.py file.rar folder
Every file is checked with its CRC."""
import os, struct, sys, zlib

LB = [0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 16, 20, 24, 28, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224]
LX = [0] * 8 + [i for i in range(1, 6) for _ in range(4)]
DX = [0, 0, 0, 0] + [i for i in range(1, 15) for _ in range(2)] + [15, 15] + [16] * 14
DB = [0]
for x in DX[:-1]: DB.append(DB[-1] + (1 << x))
SB, SX = [0, 4, 8, 16, 32, 64, 128, 192], [2, 2, 3, 4, 5, 6, 6, 6]


def huffman(lens):
    """Table for 15 bits -> (letter, length)."""
    t = []
    for n in range(1, 16):
        for i, l in enumerate(lens):
            if l == n: t += [(i, n)] * (1 << 15 - n)
    return (t + [(0, 1)] * 32768)[:32768]


class Unpack:
    def __init__(s):
        s.out, s.old, s.oldp, s.last = bytearray(), [0] * 4, 0, (0, 0)
        s.lens, s.ready, s.audio = [0] * 1028, False, False
        s.channels, s.ch, s.delta = 1, 0, 0
        s.av = [dict(k=[0] * 5, d=[0] * 4, ld=0, lc=0, n=0, dif=[0] * 11) for _ in range(4)]

    def peek(s, n):
        return int.from_bytes(s.data[s.p >> 3:(s.p >> 3) + 5].ljust(5, b'\0'), 'big') >> 40 - n - (s.p & 7) & (1 << n) - 1

    def bits(s, n):
        v = s.peek(n)
        s.p += n
        return v

    def sym(s, t):
        v, n = t[s.peek(15)]
        s.p += n
        return v

    def tables(s):
        s.audio = s.bits(1)
        if not s.bits(1): s.lens = [0] * 1028
        size = 374
        if s.audio:
            s.channels = s.bits(2) + 1
            if s.ch >= s.channels: s.ch = 0
            size = 257 * s.channels
        b, t = huffman([s.bits(4) for _ in range(19)]), []
        while len(t) < size:
            v = s.sym(b)
            if v < 16: t.append(v + s.lens[len(t)] & 15)
            elif v == 16: t += [t[-1]] * (s.bits(2) + 3)
            else: t += [0] * (s.bits(3) + 3 if v == 17 else s.bits(7) + 11)
        t = t[:size]
        s.lens[:size] = t
        if s.audio: s.md = [huffman(t[i * 257:i * 257 + 257]) for i in range(s.channels)]
        else: s.ld, s.dd, s.rd = huffman(t[:298]), huffman(t[298:346]), huffman(t[346:])
        s.ready = True

    def copy(s, n, dist):
        s.old[s.oldp & 3] = dist
        s.oldp += 1
        s.last = n, dist
        for _ in range(n): s.out.append(s.out[-dist] if dist <= len(s.out) else 0)

    def sound(s, delta):
        v = s.av[s.ch]
        v['n'] += 1
        d = v['d']
        d[:] = [v['ld'], v['ld'] - d[0], d[1], d[2]]
        near = d + [s.delta]
        pred = 8 * v['lc'] + sum(k * x for k, x in zip(v['k'], near)) >> 3 & 255
        c = pred - delta & 255
        e = (delta - 256 if delta > 127 else delta) * 8
        v['dif'][0] += abs(e)
        for i, x in enumerate(near):
            v['dif'][2 * i + 1] += abs(e - x)
            v['dif'][2 * i + 2] += abs(e + x)
        s.delta = v['ld'] = (c - v['lc'] + 128 & 255) - 128
        v['lc'] = c
        if v['n'] & 31 == 0:
            m = v['dif'].index(min(v['dif']))
            v['dif'] = [0] * 11
            if m:
                i = (m - 1) // 2
                if m & 1 and v['k'][i] >= -16: v['k'][i] -= 1
                elif not m & 1 and v['k'][i] < 16: v['k'][i] += 1
        s.out.append(c)

    def file(s, data, size):
        s.data, s.p = data, 0
        start = len(s.out)
        if not s.ready: s.tables()
        while len(s.out) - start < size:
            if s.p > len(data) * 8: raise ValueError('data ended')
            if s.audio:
                v = s.sym(s.md[s.ch])
                if v == 256: s.tables(); continue
                s.sound(v)
                s.ch = (s.ch + 1) % s.channels
                continue
            v = s.sym(s.ld)
            if v < 256: s.out.append(v)
            elif v > 269:
                n = LB[v - 270] + 3 + s.bits(LX[v - 270])
                d = s.sym(s.dd)
                d = DB[d] + 1 + s.bits(DX[d])
                s.copy(n + (d >= 0x2000) + (d >= 0x40000), d)
            elif v == 269: s.tables()
            elif v == 256: s.copy(*s.last)
            elif v < 261:
                d = s.old[s.oldp - (v - 256) & 3]
                n = s.sym(s.rd)
                n = LB[n] + 2 + s.bits(LX[n])
                s.copy(n + (d >= 0x101) + (d >= 0x2000) + (d >= 0x40000), d)
            else: s.copy(2, SB[v - 261] + 1 + s.bits(SX[v - 261]))
        if len(data) >= (s.p >> 3) + 5:  # new tables for the next file
            if s.audio:
                if s.sym(s.md[s.ch]) == 256: s.tables()
            elif s.sym(s.ld) == 269: s.tables()
        return bytes(s.out[start:start + size])


def main(path, folder):
    d = open(path, 'rb').read()
    p, u, bad = d.index(b'Rar!\x1a\x07\0') + 7, None, 0
    while p + 7 <= len(d):
        _, kind, fl, head = struct.unpack_from('<HBHH', d, p)
        if head < 7 or kind == 0x7b: break
        add = struct.unpack_from('<I', d, p + 7)[0] if fl & 0x8000 else 0
        if kind == 0x74:
            pack, size, _, crc, _, ver, method, n, _ = struct.unpack_from('<IIBIIBBHI', d, p + 7)
            name = d[p + 32:p + 32 + n].decode('cp866').replace('\\', '/')
            data = d[p + head:p + head + pack]
            if fl & 0xE0 != 0xE0:
                if method == 0x30: out = data
                else:
                    if not fl & 0x10 or not u: u = Unpack()
                    try: out = u.file(data, size) if ver == 20 else None
                    except (ValueError, IndexError): out = None
                to = os.path.realpath(os.path.join(folder, name))
                if out is None or zlib.crc32(out) != crc or not to.startswith(os.path.realpath(folder) + os.sep):
                    print('bad:', name, file=sys.stderr)
                    bad += 1
                else:
                    os.makedirs(os.path.dirname(to), exist_ok=True)
                    open(to, 'wb').write(out)
        p += head + add
    return bad > 0


if __name__ == '__main__': sys.exit(main(*sys.argv[1:3]))
