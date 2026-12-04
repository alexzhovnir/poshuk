#!/usr/bin/env python3
"""Builds the 35 maps of Tanks (gen/tank_maps.c). Left half, the middle column is the last one, the game mirrors it.
# brick  @ steel  ~ water  % bush  - ice"""
import random, sys

W, H, MID = 12, 15, 11

def put(g, x, y, w, h, c):
    for j in range(y, min(y + h, H)):
        for i in range(x, min(x + w, W)): g[j][i] = c

def city(r, g):
    for x in (1, 4, 7, 10):
        for y in (1, 4, 7, 10):
            c = r.choice('#####@%.')
            if c == '#':
                w, h = r.choice([(2, 2), (2, 2), (1, 2), (2, 1), (2, 3)])
                put(g, x, y, w, h, c)
            else: put(g, x, y, 2, r.choice([1, 2]), c)

def streets(r, g):
    step, wide = r.choice([(2, 1), (3, 2), (3, 1)])
    if r.random() < .5:
        for x in range(1, W, step):
            y = r.choice([1, 2])
            while y < 12:
                h = r.choice([2, 3, 4])
                put(g, x, y, wide, min(h, 12 - y), r.choice('####%'))
                if r.random() < .4: put(g, x, min(y + h, 12), wide, 1, r.choice('@%~'))
                y += h + r.choice([1, 2])
    else:
        for y in range(2, 13, step):
            x = r.choice([0, 1])
            while x < W:
                w = r.choice([2, 3, 4])
                put(g, x, y, w, min(wide, 13 - y), r.choice('####%'))
                if r.random() < .4: put(g, x + w, y, 1, 1, '@')
                x += w + r.choice([1, 2])

def river(r, g):
    city(r, g)
    y, gap = r.choice([5, 6, 7]), r.sample(range(W), 3)
    put(g, 0, y - 1, W, 3, '.')
    for x in range(W):
        if x not in gap: g[y][x] = '~'
    put(g, gap[0], y - 1, 1, 3, r.choice('.#'))

def forest(r, g):
    for _ in range(4): put(g, r.randrange(W - 2), r.randrange(1, 10), r.randint(2, 5), r.randint(2, 3), '%')
    for x in (2, 5, 8, 11):
        for y in (2, 5, 8, 11):
            if r.random() < .7: put(g, x, y, r.choice([1, 2]), r.choice([1, 2]), r.choice('###@'))

def castle(r, g):
    x, y, b = r.choice([1, 2, 3]), r.choice([1, 2]), r.choice([10, 11])
    gap = r.choice([2, 3])
    while x < W - 1 and b - y > 1:
        c = r.choice('###%~')
        put(g, x, y, W - x, 1, c); put(g, x, b, W - x, 1, c); put(g, x, y, 1, b - y + 1, c)
        for _ in range(2): g[r.choice([y, b])][r.randrange(x, W)] = '.'
        g[r.randint(y + 1, b - 1)][x] = '.'
        if r.random() < .7: g[y][x] = g[b][x] = '@'
        x, y, b = x + gap + 1, y + gap, b - gap
    for y in range(1, 12, r.choice([3, 4])): g[y][0] = r.choice('#@%')

def stairs(r, g):
    s, period, long = r.choice([1, -1]), r.choice([4, 5, 6]), r.choice([3, 4, 6])
    other = r.choice('#%~')
    for x in range(W):
        for y in range(1, 12):
            k = (y + s * x) % (2 * period)
            if k % period > 1 or x % (long + 1) == long: continue
            g[y][x] = '#' if k < period else other
            if x % (long + 1) == 0 and k == 0: g[y][x] = '@'

def rink(r, g):
    x, y = r.choice([0, 2, 4, 6]), r.choice([2, 3, 4])
    city(r, g)
    for j in range(y, 12 - r.choice([0, 1, 2])):
        for i in range(x, W):
            if g[j][i] == '.' or r.random() < .2: g[j][i] = '-'

STYLES = [city, streets, river, forest, castle, stairs, rink]

def ok(g):
    seen, q = {(0, 0)}, [(0, 0)]
    while q:
        x, y = q.pop()
        for p in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
            if 0 <= p[0] < W and 0 <= p[1] < H and p not in seen and g[p[1]][p[0]] not in '@~': seen.add(p); q.append(p)
    solid = sum(row.count('#') + row.count('@') for row in g)
    free = sum(row.count(c) for row in g for c in '.%-#')
    return len(seen) == free and 28 < solid < 95

def build(n):
    for seed in range(1000):
        r, g = random.Random(n * 1000 + seed), [['.'] * W for _ in range(H)]
        STYLES[n % len(STYLES)](r, g)
        put(g, 0, 0, W, 1, '.'); put(g, 8, 13, 4, 2, '.'); put(g, 0, 14, W, 1, '.')
        for x in (1, 4, 6):
            if r.random() < .6: g[13][x] = '#'
        if ok(g): return [''.join(row) for row in g]
    sys.exit(f'map {n} failed')

maps = [build(n) for n in range(35)]
with open('gen/tank_maps.c', 'w') as f:
    f.write('/* made by tools/tankmaps.py */\nconst char tank_maps[35][15][13] = {\n')
    for m in maps: f.write('    {' + ', '.join(f'"{row}"' for row in m) + '},\n')
    f.write('};\n')
