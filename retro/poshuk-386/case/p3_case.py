# Поиск-3, мини-ноутбук: эскиз корпуса. Крышка нарисована закрытой, на сайте она открывается вокруг оси HY, HZ.
# Запуск из hw/case: freecadcmd p3_case.py </dev/null     Оси как в p5_case.py, мм.
import FreeCAD as App
import Part

V = App.Vector
W, D, BH = 195, 130, 16
HY, HZ = 125.5, 20.2
P, KX, KY = 12.4, 4.5, 32            # шаг клавиш, левый нижний угол клавиатуры


def box(x0, y0, z0, x1, y1, z1):
    return Part.makeBox(x1 - x0, y1 - y0, z1 - z0, V(x0, y0, z0))


def rbox(x0, y0, z0, x1, y1, z1, r):
    b = box(x0, y0, z0, x1, y1, z1)
    return b.makeFillet(r, [e for e in b.Edges if abs(e.Vertexes[0].Z - e.Vertexes[-1].Z) > 1e-6])


def barrel(x0, x1, r=4):
    return Part.makeCylinder(r, x1 - x0, V(x0, HY, HZ), V(1, 0, 0))


def text(s, size, x, y, z):
    f = [Part.makeFace(w, "Part::FaceMakerBullseye") for w in Part.makeWireString(s, "/System/Library/Fonts/Supplemental/Arial Bold.ttf", size, 0) if w]
    c = Part.Compound(f)
    b = c.BoundBox
    c.translate(V(x - (b.XMin + b.XMax) / 2, y - (b.YMin + b.YMax) / 2, z))
    return c


# ---------- клавиши: подпись, русская буква, ширина, тёмная ли
def r(s, cyr=""):
    return [(a, cyr[i] if i < len(cyr) else "", 1, 0) for i, a in enumerate(s)]


ROWS = [
    [("CTRL", "", 1, 1), ("FN", "", 1, 1), ("RUS", "", 1, 1), ("ALT", "", 1, 1), ("", "", 6, 0), ("ALT", "", 1, 1), ("<", "", 1, 1), ("v", "", 1, 1), (">", "", 1, 1), ("INS", "", 1, 1)],
    [("SHIFT", "", 2, 1)] + r("ZXCVBNM,./", "ЯЧСМИТЬБЮ") + [("^", "", 1, 1), ("SHIFT", "", 2, 1)],
    [("CAPS", "", 1.75, 1)] + r("ASDFGHJKL;'", "ФЫВАПРОЛДЖЭ") + [("ENTER", "", 2.25, 2)],
    [("TAB", "", 1.5, 1)] + r("QWERTYUIOP[]", "ЙЦУКЕНГШЩЗХЪ") + [("\\", "", 1.5, 0)],
    r("`1234567890-=", "Ё") + [("BKSP", "", 2, 1)],
    [("ESC", "", 15 / 14, 2)] + [("F%d" % i, "", 15 / 14, 1) for i in range(1, 13)] + [("DEL", "", 15 / 14, 1)],
]
caps, sw, leg, legw, legr, n = {0: [], 1: [], 2: []}, [], [], [], [], 0
for j, row in enumerate(ROWS):
    x, y = KX, KY + j * P
    for a, c, w, dark in row:
        n += 1
        caps[dark].append(rbox(x + .45, y + .45, 13.4, x + w * P - .45, y + P - .45, 15.8, 1.2))
        cx, cy = x + w * P / 2, y + P / 2
        sw.append(box(cx - 2.6, cy - 2.6, 10.2, cx + 2.6, cy + 2.6, 13.3))
        if a:
            (legw if dark else leg).append(text(a, 2.3 if len(a) > 1 else 3.6, cx - (2.4 if c else 0), cy + (2.2 if c else 0), 15.84))
        if c:
            legr.append(text(c, 3.4, cx + 2.4, cy - 2.4, 15.84))
        x += w * P
    assert abs(x - KX - 15 * P) < 1e-6, j

# ---------- основание
full = rbox(0, 0, 0, W, D, BH, 8)
hollow = rbox(1.8, 1.8, 1.5, W - 1.8, D - 1.8, 14, 6.2)
ports = [box(140, 126, 5.4, 149.4, 131, 8.9), box(157, 126, 5, 164, 131, 12), box(170, 126, 5, 177, 131, 12), box(192, 60, 5.2, 196, 73, 7.4)]
shell = full.cut(hollow).cut(box(KX - .4, KY - .4, 12, KX + 15 * P + .4, KY + 6 * P + .4, 17))
for q in ports:
    shell = shell.cut(q)
for s in (12, 152):                                                      # прорези динамиков
    for i in range(6):
        shell = shell.cut(box(s + i * 5, 110, 12, s + i * 5 + 1.6, 118, 17))
bottom = shell.common(box(-1, -1, -1, W + 1, D + 1, 9))
top = shell.common(box(-1, -1, 9, W + 1, D + 1, BH + 1))
for a, b in ((12, 35), (160, 183)):
    top = top.fuse(barrel(a, b).fuse(box(a, HY - 4, BH - .5, b, HY + 4, HZ)))
power = Part.makeCylinder(3.2, 2, V(97.5, 114, BH - 2))
top = top.cut(Part.makeCylinder(3.5, 4, V(97.5, 114, BH - 3)))

battery = Part.Compound([rbox(4, 6, 1.7, 63, 106, 7.7, 1.5), rbox(64, 6, 1.7, 123, 106, 7.7, 1.5)])
board = rbox(127, 5, 3.4, 192, 127.5, 4.8, 5)
chips = [(131, 10, 28, 28, 3.4), (161, 10, 28, 28, 3.4), (131, 42, 18, 10, 1.2), (131, 55, 18, 10, 1.2), (153, 42, 26, 26, 3.2), (131, 70, 15.4, 20.5, 2.4), (150, 72, 12, 16, 2.4), (166, 74, 17, 17, 3.6), (132, 95, 14, 8, 1.8), (152, 95, 9, 9, 1.6)]
chips = Part.Compound([box(x, y, 4.8, x + w, y + d, 4.8 + h) for x, y, w, d, h in chips])
metal = Part.Compound([box(140.3, 120, 5.5, 149.1, 129.6, 8.7), box(157.5, 116, 5.2, 163.5, 129.5, 11), box(170.5, 116, 5.2, 176.5, 129.5, 11), box(181, 60.5, 5.2, 194.4, 72.5, 7)])
speakers = Part.Compound([box(10, 109, 9, 42, 119, 13.5), box(150, 108.5, 11.3, 182, 115.6, 13.5)])
kbd = box(3, KY - .8, 9, W - 3, KY + 6 * P + .8, 10.2)
cells = Part.Compound([rbox(6.5 + i * 46, 40, -4, 50.5 + i * 46, 88, 0, 4) for i in range(4)])

# ---------- крышка
slab = rbox(0, 0, BH + .2, W, 121, BH + 8.2, 8).fuse(barrel(36, 159)).fuse(box(36, 112, BH + .2, 159, HY, BH + 8.2))
lid = slab.cut(box(13.5, 9, BH + 1.6, 181.5, 112, BH + 6.6)).cut(box(20, 17, BH, 175, 104, BH + 2))
glass = box(15, 10.5, BH + 1.8, 180, 110.5, BH + 5.3)
active = box(20.45, 17.55, BH + 1.7, 174.55, 103.45, BH + 1.8)

PARTS = {"Bottom": bottom, "Top": top, "Power": power, "Battery": battery, "PCB": board, "Chips": chips, "Metal": metal, "Speakers": speakers, "Keyboard": kbd,
         "Switches": Part.Compound(sw), "Caps": Part.Compound(caps[0]), "CapsDark": Part.Compound(caps[1]), "CapsRed": Part.Compound(caps[2]),
         "LegD": Part.Compound(leg), "LegW": Part.Compound(legw), "LegR": Part.Compound(legr), "Module": cells, "L_Case": lid, "L_Screen": glass, "L_Active": active}
solid = [k for k in PARTS if not k.startswith("Leg")]
bad = []
for i, a in enumerate(solid):
    for b in solid[i + 1:]:
        v = PARTS[a].common(PARTS[b]).Volume
        if v > .3:
            bad.append("%s x %s %.1f" % (a, b, v))
for ang in (30, 60, 90, 112, 130):                                       # крышка не задевает основание при открытии
    m = lid.copy()
    m.rotate(V(0, HY, HZ), V(1, 0, 0), -ang)
    v = sum(m.common(PARTS[k]).Volume for k in ("Top", "Bottom", "Caps", "CapsDark"))
    if v > .3:
        bad.append("lid %d: %.1f" % (ang, v))
print("@ p3 %d keys, %s x %s x %.1f," % (n, W, D, BH + 8.2), bad or "no collisions")
doc = App.newDocument("Poisk3")
for k, s in PARTS.items():
    doc.addObject("Part::Feature", k).Shape = s
doc.recompute()
doc.saveAs("p3_case.FCStd")
