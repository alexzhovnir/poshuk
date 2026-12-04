"""Деталі плати для моделі корпусу: назва, сторона, рамка в координатах корпусу -> ../parts.json"""
import json, os, pcbnew
H = os.path.dirname(os.path.abspath(__file__))
b = pcbnew.LoadBoard(os.path.join(H, "../%s.kicad_pcb" % os.environ.get("BRD", "p43")))
mm = pcbnew.ToMM
out = []
for f in b.GetFootprints():
    bot = f.IsFlipped()
    q = []
    for p in f.Pads():
        bb = p.GetBoundingBox()
        q.append((mm(bb.GetX()), 100 - mm(bb.GetY() + bb.GetHeight()), mm(bb.GetX() + bb.GetWidth()), 100 - mm(bb.GetY())))
    pads = [min(a[0] for a in q), min(a[1] for a in q), max(a[2] for a in q), max(a[3] for a in q)]
    fl = pcbnew.B_Fab if bot else pcbnew.F_Fab
    xs, ys = [], []
    if not any(g.GetLayer() == fl and g.GetClass() == "PCB_SHAPE" for g in f.GraphicalItems()):
        fl = pcbnew.B_CrtYd if bot else pcbnew.F_CrtYd
    for g in f.GraphicalItems():
        if g.GetLayer() == fl and g.GetClass() == "PCB_SHAPE":
            bb = g.GetBoundingBox(); xs += [mm(bb.GetLeft()), mm(bb.GetRight())]; ys += [100 - mm(bb.GetTop()), 100 - mm(bb.GetBottom())]
    body = [min(xs), min(ys), max(xs), max(ys)] if xs else None
    out.append(dict(ref=f.GetReference(), value=f.GetValue(), bottom=bot, pads=[round(v, 2) for v in pads], body=body and [round(v, 2) for v in body],
                    pth=any(p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH for p in f.Pads())))
json.dump(out, open(os.path.join(H, "../%s.json" % os.environ.get("PARTS", "parts")), "w"), ensure_ascii=False, indent=0)
