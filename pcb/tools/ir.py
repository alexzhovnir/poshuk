"""Падіння напруги на доріжках: ir.py плата.kicad_pcb "VSYS Q2.3 U3.4 1.0" ... (коло, звідки, куди, ампер).
Мідь малюється сіткою 0.1 мм на двох шарах (35 мкм), далі розв’язується сітка опорів."""
import json, math, os, subprocess, sys
KP = "/Volumes/FHQM/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/Current/bin/python3"
if sys.argv[1] == "--dump":
    import pcbnew
    b = pcbnew.LoadBoard(sys.argv[2]); mm = lambda v: pcbnew.ToMM(v) + 5; nets = set(sys.argv[4].split(",")); o = {n: dict(poly=[[], []], via=[], pads={}) for n in nets}
    L = (pcbnew.F_Cu, pcbnew.B_Cu)
    def polys(ps):
        r = []
        for i in range(ps.OutlineCount()):
            c = ps.Outline(i); r.append([[(mm(c.CPoint(k).x), mm(c.CPoint(k).y)) for k in range(c.PointCount())],
                                         [[(mm(h.CPoint(k).x), mm(h.CPoint(k).y)) for k in range(h.PointCount())] for h in (ps.Hole(i, j) for j in range(ps.HoleCount(i)))]])
        return r
    def add(it, n):
        for i, l in enumerate(L):
            if it.IsOnLayer(l):
                ps = pcbnew.SHAPE_POLY_SET(); it.TransformShapeToPolygon(ps, l, 0, mm_e, pcbnew.ERROR_INSIDE); o[n]["poly"][i] += polys(ps)
    mm_e = pcbnew.FromMM(0.01)
    for t in b.GetTracks():
        n = t.GetNetname()
        if n in nets:
            add(t, n)
            if t.GetClass() == "PCB_VIA": o[n]["via"].append((mm(t.GetPosition().x), mm(t.GetPosition().y)))
    for f in b.GetFootprints():
        for p in f.Pads():
            n = p.GetNetname()
            if n in nets:
                add(p, n); q = p.GetPosition(); o[n]["pads"].setdefault(f.GetReference() + "." + p.GetNumber(), []).append((mm(q.x), mm(q.y), 0 if p.IsOnLayer(L[0]) else 1))
                if p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH: o[n]["via"].append((mm(q.x), mm(q.y)))
    for z in b.Zones():
        n = z.GetNetname()
        if n in nets and not z.GetIsRuleArea():
            for i, l in enumerate(L):
                if z.IsOnLayer(l): o[n]["poly"][i] += polys(z.GetFilledPolysList(l))
    json.dump(o, open(sys.argv[3], "w")); sys.exit()
import numpy as np
from PIL import Image, ImageDraw
import scipy.sparse as sp
from scipy.sparse.linalg import spsolve
from scipy.sparse.csgraph import connected_components
S, RS, RV = 10, 0.0005, 0.001
Q = [a.split() for a in sys.argv[2:]]
tmp = os.path.join(os.environ.get("TMPDIR", "/tmp"), "ir.json")
subprocess.run([KP, os.path.abspath(__file__), "--dump", sys.argv[1], tmp, ",".join({q[0] for q in Q})], stderr=subprocess.DEVNULL)
d = json.load(open(tmp)); cache = {}
for net, a, c, amp in Q:
    if net not in cache:
        o = d[net]; G = []
        for l in range(2):
            m = np.zeros((1100, 1200), bool)
            for out, holes in o["poly"][l]:
                xs = [p[0] for p in out]; ys = [p[1] for p in out]; x0, y0 = int(min(xs) * S) - 1, int(min(ys) * S) - 1
                im = Image.new("1", (int((max(xs)) * S) - x0 + 3, int(max(ys) * S) - y0 + 3)); dr = ImageDraw.Draw(im)
                T = lambda r: [(x * S - x0 - .5, y * S - y0 - .5) for x, y in r]
                dr.polygon(T(out), fill=1)
                for h in holes: dr.polygon(T(h), fill=0)
                k = np.array(im); m[y0:y0 + k.shape[0], x0:x0 + k.shape[1]] |= k
            G.append(m)
        m = np.stack(G); idx = -np.ones(m.shape, int); idx[m] = np.arange(m.sum()); N = m.sum(); I, J, W = [], [], []
        for A, B in ((idx[:, 1:], idx[:, :-1]), (idx[:, :, 1:], idx[:, :, :-1])):
            k = (A >= 0) & (B >= 0); I.append(A[k]); J.append(B[k]); W.append(np.full(k.sum(), 1 / RS))
        for x, y in o["via"]:
            p, q = idx[0, int(y * S), int(x * S)], idx[1, int(y * S), int(x * S)]
            if p >= 0 and q >= 0: I.append([p]); J.append([q]); W.append([1 / RV])
        I, J, W = map(np.concatenate, (I, J, W)); Y = sp.coo_matrix((W, (I, J)), (N, N)); Y = (Y + Y.T).tocsr()
        cache[net] = (idx, Y, connected_components(Y)[1])
    idx, Y, comp = cache[net]
    nd = lambda p: [idx[l, int(y * S), int(x * S)] for x, y, l in d[net]["pads"][p]]
    s, t = nd(a), nd(c)
    if comp[s[0]] != comp[t[0]]: print(net, a, c, "НЕ З’ЄДНАНО"); continue
    k = np.where(comp == comp[s[0]])[0]; pos = -np.ones(len(comp), int); pos[k] = np.arange(len(k)); y = Y[k][:, k]
    Lp = (sp.diags(np.asarray(y.sum(1)).ravel()) - y).tolil(); bb = np.zeros(len(k)); bb[pos[s[0]]] = 1
    for q in t: Lp[pos[q], pos[q]] += 1e6
    for q in s[1:]: i, j = pos[s[0]], pos[q]; Lp[i, i] += 1e5; Lp[j, j] += 1e5; Lp[i, j] -= 1e5; Lp[j, i] -= 1e5
    R = spsolve(Lp.tocsc(), bb)[pos[s[0]]]
    print(f"{net:5} {a:>7} -> {c:7} {R*1000:6.0f} мОм  {R*float(amp)*1000:5.0f} мВ за {amp} А")
