# Проба для 3D-друку: кут корпусу з 8 клавішами, хрестовиною й кнопкою L. Геометрія береться з p43_case.py.
# Запуск: PYTHONUTF8=1 freecadcmd p43_test.py  -> p43_test.stl (усе на одному столі, друкувати без підтримок)
import os
import Mesh
import MeshPart

HERE = os.path.dirname(os.path.abspath(__file__))
exec(open(os.path.join(HERE, "p43_case.py"), encoding="utf8").read().split("\nC = Part.Compound")[0])

XR, XB, Y0, Y1, ZS = 46.2, 39.2, 32.0, 86.0, PT          # правий край, початок планки, низ, верх, стик планок
clip = box(-1, Y0, XR, Y1, -5, 20)
outer = rbox(0, 0, W, D, -1, H, R)
tb = bottom.common(clip).fuse(box(XB, Y0, XR, Y1, 0, ZS)).common(clip)
tb = tb.cut(box(XB, Y0 - 1, XR + 1, Y1 + 1, ZS, 20))
for x, y in ((7.2, 38), (7.2, 55), (37, 38), (37, 54), (7.8, 75), (7.2, 84), (36, 84), (22, 45)):      # опори замість деталей плати
    tb = tb.fuse(cyl(2.4, x, y, FLOOR - 0.1, PZ))
tt = top.common(clip).fuse(box(38.6, Y0, XR, Y1, B, H)).fuse(box(XB + 0.2, Y0, XR, Y1, ZS + 0.1, H))
tt = tt.fuse(box(0, Y0, XR, 35.6, B, H)).fuse(box(0, 80.5, XR, Y1, B, H)).common(outer)
for x, y in ((42.9, 40), (42.9, 78)):
    tb = tb.cut(cyl(2.2, x, y, -1, ZS + 1)).cut(cyl(3.9, x, y, -1, 1.2))
    tt = tt.cut(cyl(1.7, x, y, ZS - 1, H - 0.9))
tt, tb = tt.removeSplitter(), tb.removeSplitter()

caps = [k for k in light + dark if k.BoundBox.XMax < 38.8 and k.BoundBox.YMin > 35 and k.BoundBox.YMax < 80]
spots = [((s.BoundBox.XMin + s.BoundBox.XMax) / 2, (s.BoundBox.YMin + s.BoundBox.YMax) / 2) for s in sws[::2]]
spots = [q for q in spots if q[0] < 38.6 and 35 < q[1] < 80]
board = rbox(5.5, Y0 + 0.5, 38.9, Y1 - 0.5, PZ, PT, 1.0)


def frame(x, y, z0, z1):                                  # канавка навколо місця кнопки
    return box(x - 3.0, y - 3.0, x + 3.0, y + 3.0, z0, z1).cut(box(x - 2.6, y - 2.6, x + 2.6, y + 2.6, z0 - 1, z1 + 1))


for x, y in spots:
    board = board.cut(frame(x, y, PT - 0.3, PT + 1))
board = board.cut(frame(22.5, 64.0, PZ - 1, PZ + 0.3))
lsw = box(22.5 - 2.55, 64 - 2.55, 22.5 + 2.55, 64 + 2.55, PZ - 1.5, PZ)
real = [s for s in sws if s.BoundBox.XMax < 38.8 and s.BoundBox.YMin > 35 and s.BoundBox.YMax < 80]
named = [("bottom", tb), ("top", tt), ("board", board), ("caps", Part.Compound(caps)), ("switches", Part.Compound(real)), ("L", lsw)]
for i, (n, a) in enumerate(named):
    print("PART", n, "solids", len(a.Solids), "valid", a.isValid(), [round(q, 1) for q in (a.BoundBox.XLength, a.BoundBox.YLength, a.BoundBox.ZLength)])
    for m, b_ in named[i + 1:]:
        v = a.common(b_).Volume
        if v > 0.02:
            print("HIT", n, m, round(v, 2))
print("KEYS", len(caps), "BUTTON SPOTS", len(spots) + 1)

# ---------- розкладка на стіл ----------
plate = []


def put(s, x, y, turn=False):
    s = s.copy()
    if turn:
        s.rotate(V(0, 0, 0), V(1, 0, 0), 180)
    bb = s.BoundBox
    s.translate(V(x - bb.XMin, y - bb.YMin, -bb.ZMin))
    plate.append(s)


put(tb, 0, 0)
put(tt, 52, 0, True)
put(board, 104, 0)
kx = 0
for c in sorted(caps, key=lambda c: c.BoundBox.XLength):
    put(c, kx, 60, True)
    kx += c.BoundBox.XLength + 4
m = Mesh.Mesh()
for s in plate:
    q = MeshPart.meshFromShape(Shape=s, LinearDeflection=0.04, AngularDeflection=0.35)
    print("MESH closed", q.isSolid(), "selfint", q.hasSelfIntersections(), "nonmanifold", q.hasNonManifolds())
    m.addMesh(q)
m.write(os.path.join(HERE, "p43_test.stl"))
print("PLATE", [round(q, 1) for q in (m.BoundBox.XLength, m.BoundBox.YLength, m.BoundBox.ZLength)])
