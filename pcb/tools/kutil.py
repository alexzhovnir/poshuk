"""Спільні помічники для плат, які будують скрипти (KiCad pcbnew)."""
import json
import math
import os

import pcbnew

mm = pcbnew.FromMM
FPLIB = "/Volumes/FHQM/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints"


def new_board(layers=2, thickness=0.8):
    b = pcbnew.BOARD()
    b.SetCopperLayerCount(layers)
    b.GetDesignSettings().SetBoardThickness(mm(thickness))
    return b


def poly_rects(rects):
    """Об’єднання прямокутників (x0, y0, x1, y1) в один контур."""
    out = pcbnew.SHAPE_POLY_SET()
    for (x0, y0, x1, y1) in rects:
        r = pcbnew.SHAPE_POLY_SET()
        r.NewOutline()
        for (x, y) in ((x0, y0), (x1, y0), (x1, y1), (x0, y1)):
            r.Append(mm(x), mm(y))
        out.BooleanAdd(r)
    return out


def poly_rrect(x0, y0, x1, y1, rad, seg=8):
    p = pcbnew.SHAPE_POLY_SET()
    p.NewOutline()
    for (cx, cy, a0) in ((x1 - rad, y0 + rad, -90), (x1 - rad, y1 - rad, 0), (x0 + rad, y1 - rad, 90), (x0 + rad, y0 + rad, 180)):
        for k in range(seg + 1):
            a = math.radians(a0 + 90 * k / seg)
            p.Append(mm(cx + rad * math.cos(a)), mm(cy + rad * math.sin(a)))
    return p


def draw_outline(b, poly):
    for oi in range(poly.OutlineCount()):
        chains = [poly.Outline(oi)] + [poly.Hole(oi, h) for h in range(poly.HoleCount(oi))]
        for ch in chains:
            n = ch.PointCount()
            for k in range(n):
                p0, p1 = ch.CPoint(k), ch.CPoint((k + 1) % n)
                if p0.x == p1.x and p0.y == p1.y:
                    continue
                s = pcbnew.PCB_SHAPE(b)
                s.SetShape(pcbnew.SHAPE_T_SEGMENT)
                s.SetLayer(pcbnew.Edge_Cuts)
                s.SetStart(pcbnew.VECTOR2I(p0.x, p0.y))
                s.SetEnd(pcbnew.VECTOR2I(p1.x, p1.y))
                s.SetWidth(mm(0.1))
                b.Add(s)


class Nets:
    def __init__(self, b):
        self.b, self.d = b, {}

    def __call__(self, name):
        if name not in self.d:
            ni = pcbnew.NETINFO_ITEM(self.b, name)
            self.b.Add(ni)
            self.d[name] = ni
        return self.d[name]


def lib_fp(b, lib, name, ref, value, x, y, rot=0, bottom=False, pins=None, net=None):
    fp = pcbnew.FootprintLoad(os.path.join(FPLIB, lib + ".pretty"), name)
    if fp is None:
        raise RuntimeError(f"no footprint {lib}:{name}")
    fp.SetReference(ref)
    fp.SetValue(value)
    b.Add(fp)
    fp.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
    fp.SetOrientationDegrees(rot)
    if bottom:
        fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
    if pins:
        for p in fp.Pads():
            if p.GetNumber() in pins:
                p.SetNet(net(pins[p.GetNumber()]))
    return fp


def pad_row_fp(b, ref, value, x, y, n, pitch, w, h, nets_by_pin, net, bottom=False, name="PadRow"):
    """Ряд SMD-майданчиків уздовж X (контактні майданчики, «пальці» шлейфа)."""
    fp = pcbnew.FOOTPRINT(b)
    fp.SetReference(ref)
    fp.SetValue(value)
    fp.SetFPID(pcbnew.LIB_ID("poisk", name))
    fp.SetAttributes(pcbnew.FP_SMD)
    ls = pcbnew.LSET()
    ls.AddLayer(pcbnew.B_Cu if bottom else pcbnew.F_Cu)
    ls.AddLayer(pcbnew.B_Mask if bottom else pcbnew.F_Mask)
    for i in range(n):
        p = pcbnew.PAD(fp)
        p.SetNumber(str(i + 1))
        p.SetAttribute(pcbnew.PAD_ATTRIB_SMD)
        p.SetShape(pcbnew.PAD_SHAPE_RECT)
        p.SetSize(pcbnew.VECTOR2I(mm(w), mm(h)))
        p.SetLayerSet(ls)
        p.SetPosition(pcbnew.VECTOR2I(mm((i - (n - 1) / 2) * pitch), 0))
        if str(i + 1) in nets_by_pin:
            p.SetNet(net(nets_by_pin[str(i + 1)]))
        fp.Add(p)
    s = pcbnew.PCB_SHAPE(fp)
    s.SetShape(pcbnew.SHAPE_T_RECT)
    s.SetLayer(pcbnew.B_CrtYd if bottom else pcbnew.F_CrtYd)
    half = (n - 1) / 2 * pitch + w / 2 + 0.25
    s.SetStart(pcbnew.VECTOR2I(mm(-half), mm(-h / 2 - 0.25)))
    s.SetEnd(pcbnew.VECTOR2I(mm(half), mm(h / 2 + 0.25)))
    s.SetWidth(mm(0.05))
    fp.Add(s)
    fp.Reference().SetVisible(False)
    fp.Value().SetVisible(False)
    b.Add(fp)
    fp.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
    return fp


def keepout(b, x0, y0, x1, y1, layers=(pcbnew.F_Cu, pcbnew.B_Cu)):
    z = pcbnew.ZONE(b)
    z.SetIsRuleArea(True)
    z.SetDoNotAllowTracks(True)
    z.SetDoNotAllowVias(True)
    z.SetDoNotAllowPads(True)
    z.SetDoNotAllowFootprints(True)
    z.SetDoNotAllowZoneFills(True)
    ls = pcbnew.LSET()
    for l in layers:
        ls.AddLayer(l)
    z.SetLayerSet(ls)
    o = z.Outline()
    o.NewOutline()
    for (x, y) in ((x0, y0), (x1, y0), (x1, y1), (x0, y1)):
        o.Append(mm(x), mm(y))
    b.Add(z)


def text(b, s, x, y, size=1.0, layer=pcbnew.F_SilkS):
    t = pcbnew.PCB_TEXT(b)
    t.SetText(s)
    t.SetLayer(layer)
    t.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
    t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size)))
    t.SetTextThickness(mm(size * 0.15))
    if layer in (pcbnew.B_SilkS, pcbnew.B_Fab):
        t.SetMirrored(True)
    b.Add(t)


def write_pro(path, clearance=0.1, track=0.15, via=0.45, drill=0.2):
    base = {"bus_width": 12, "diff_pair_gap": 0.15, "diff_pair_via_gap": 0.25, "diff_pair_width": 0.1,
            "line_style": 0, "microvia_diameter": 0.3, "microvia_drill": 0.1, "pcb_color": "rgba(0, 0, 0, 0.000)",
            "schematic_color": "rgba(0, 0, 0, 0.000)", "wire_width": 6}
    pro = {"meta": {"filename": os.path.basename(path), "version": 3},
           "net_settings": {"classes": [dict(base, name="Default", clearance=clearance, track_width=track,
                                             via_diameter=via, via_drill=drill, priority=2147483647),
                                        dict(base, name="Power", clearance=0.15, track_width=0.3,
                                             via_diameter=0.5, via_drill=0.2, priority=0)],
                            "meta": {"version": 4}, "net_colors": None, "netclass_assignments": None,
                            "netclass_patterns": [{"netclass": "Power", "pattern": p}
                                                  for p in ("VSYS*", "GND", "3V3")]},
           "board": {"design_settings": {
               "rules": {"min_clearance": 0.1, "min_track_width": 0.1, "min_via_diameter": 0.45,
                         "min_through_hole_diameter": 0.2, "min_hole_clearance": 0.15,
                         "min_copper_edge_clearance": 0.2, "min_silk_clearance": 0.0},
               "rule_severities": {"silk_overlap": "ignore", "silk_over_copper": "ignore",
                                   "silk_edge_clearance": "ignore", "text_height": "ignore",
                                   "lib_footprint_issues": "ignore", "lib_footprint_mismatch": "ignore"}}}}
    json.dump(pro, open(path, "w"), indent=2)


def pogo_grid_fp(b, ref, value, x, y, pin_net, net, pad_d, bottom=True, mirror=False, cols=8, pitch=2.54, row_gap=3.0,
                 name="Pogo_2x8_P2.54"):
    """Сітка 2 × 8 круглих SMD-майданчиків: ряд 1 — контакти 1–8, ряд 2 — 9–16, зліва направо (вигляд зверху крізь корпус).
    mirror=True — для плати модуля, яка дивиться на корпус лицем (вигляд зовні — дзеркально)."""
    fp = pcbnew.FOOTPRINT(b)
    fp.SetReference(ref)
    fp.SetValue(value)
    fp.SetFPID(pcbnew.LIB_ID("poisk", name))
    fp.SetAttributes(pcbnew.FP_SMD)
    ls = pcbnew.LSET()
    for l in ((pcbnew.B_Cu, pcbnew.B_Mask, pcbnew.B_Paste) if bottom else (pcbnew.F_Cu, pcbnew.F_Mask, pcbnew.F_Paste)):
        ls.AddLayer(l)
    for i in range(2 * cols):
        r, c = divmod(i, cols)
        px = (c - (cols - 1) / 2) * pitch
        if mirror:
            px = -px
        p = pcbnew.PAD(fp)
        p.SetNumber(str(i + 1))
        p.SetAttribute(pcbnew.PAD_ATTRIB_SMD)
        p.SetShape(pcbnew.PAD_SHAPE_CIRCLE)
        p.SetSize(pcbnew.VECTOR2I(mm(pad_d), mm(pad_d)))
        p.SetLayerSet(ls)
        p.SetPosition(pcbnew.VECTOR2I(mm(px), mm((r - 0.5) * row_gap)))
        if str(i + 1) in pin_net:
            p.SetNet(net(pin_net[str(i + 1)]))
        fp.Add(p)
    s = pcbnew.PCB_SHAPE(fp)
    s.SetShape(pcbnew.SHAPE_T_RECT)
    s.SetLayer(pcbnew.B_CrtYd if bottom else pcbnew.F_CrtYd)
    hx, hy = (cols - 1) / 2 * pitch + pad_d / 2 + 0.25, row_gap / 2 + pad_d / 2 + 0.25
    s.SetStart(pcbnew.VECTOR2I(mm(-hx), mm(-hy)))
    s.SetEnd(pcbnew.VECTOR2I(mm(hx), mm(hy)))
    s.SetWidth(mm(0.05))
    fp.Add(s)
    fp.Reference().SetVisible(False)
    fp.Value().SetVisible(False)
    b.Add(fp)
    fp.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
    return fp
