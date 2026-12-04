"""Після розведення: розширити доріжки живлення, де є місце, і зшити землю отворами. KiCad Python: fatten.py плата коло,коло,..."""
import sys
import pcbnew
from pcbnew import FromMM as mm
b = pcbnew.LoadBoard(sys.argv[1])
PW = set(sys.argv[2].split(","))
CL, HOLE = mm(0.17), mm(0.27)
F, B = pcbnew.F_Cu, pcbnew.B_Cu
pads = [p for f in b.GetFootprints() for p in f.Pads()]
tracks = list(b.GetTracks())
rules = [z for z in b.Zones() if z.GetIsRuleArea()]
bb = b.GetBoardEdgesBoundingBox()


def busy(shape, box, net, layers, own_pads=False):
    """Чи заважає чужа мідь, отвір, край або проріз."""
    x = pcbnew.BOX2I(box.GetPosition(), box.GetSize())
    x.Inflate(mm(0.5))
    if not bb.Contains(x):
        return True
    for z in rules:
        if z.Outline().Collide(shape, 0):
            return True
    for it in pads + tracks:
        if not x.Intersects(it.GetBoundingBox()):
            continue
        isp = it.GetClass() == "PAD"
        if it.GetNetname() == net and not (isp and it.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH) and not (own_pads and (isp or it.GetClass() == "PCB_VIA")):
            continue
        for l in layers:
            if it.IsOnLayer(l) and it.GetEffectiveShape(l).Collide(shape, CL):
                return True
        if isp and it.HasHole() and it.GetEffectiveHoleShape().Collide(shape, HOLE):
            return True
    return False


n = 0
for t in tracks:
    if t.GetClass() != "PCB_TRACK" or t.GetNetname() not in PW:
        continue
    old = t.GetWidth()
    for w in (1.5, 1.2, 1.0, 0.8, 0.65):
        if mm(w) <= old:
            break
        t.SetWidth(mm(w))
        if not busy(t.GetEffectiveShape(t.GetLayer()), t.GetBoundingBox(), t.GetNetname(), (t.GetLayer(),)):
            n += 1
            break
        t.SetWidth(old)
gnd = b.FindNet("GND")
zs = {z.GetLayer(): z for z in b.Zones() if not z.GetIsRuleArea()}
pcbnew.ZONE_FILLER(b).Fill(b.Zones())
m, done = 0, []
x = bb.GetLeft() + mm(1.5)
while x < bb.GetRight():
    y = bb.GetTop() + mm(1.5)
    while y < bb.GetBottom():
        p = pcbnew.VECTOR2I(x, y)
        if all((p - q).EuclideanNorm() > mm(3.5) for q in done) and all(zs[l].HitTestFilledArea(l, p, -mm(0.3)) for l in (F, B)):
            v = pcbnew.PCB_VIA(b)
            v.SetPosition(p)
            v.SetWidth(mm(0.6))
            v.SetDrill(mm(0.3))
            v.SetNet(gnd)
            if not busy(v.GetEffectiveShape(F), v.GetBoundingBox(), "GND", (F, B), True):
                b.Add(v)
                done.append(p)
                m += 1
        y += mm(0.5)
    x += mm(0.5)
pcbnew.ZONE_FILLER(b).Fill(b.Zones())
b.Save(sys.argv[1])
print("widened", n, "ground vias", m)
