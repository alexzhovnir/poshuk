# Пошук 4,3″: корпус під плату з ../pcb. Дві половини, окремі клавіші, модуль ззаду.
# Запуск: P5_TMP=<тека> FreeCAD p43_case.py (модель, перевірка перетинів, зображення renders/p43_*.png)
# Розміри деталей плат: ../pcb/parts.json і parts_s3.json (робить ../pcb/tools/dump_parts.py)
# Осі: X — праворуч, Y — від користувача до екрана, Z — угору, мм. Z=0 — задня стінка зовні.
import csv
import json
import os
import re
import FreeCAD as App
import Part

OUT = os.path.dirname(os.path.abspath(__file__))
FONT = "/System/Library/Fonts/Supplemental/"
V = App.Vector


def box(x0, y0, x1, y1, z0, z1):
    return Part.makeBox(x1 - x0, y1 - y0, z1 - z0, V(x0, y0, z0))


def rbox(x0, y0, x1, y1, z0, z1, r):
    b = box(x0, y0, x1, y1, z0, z1)
    return b.makeFillet(r, [e for e in b.Edges if abs(e.Vertexes[0].Z - e.Vertexes[-1].Z) > 1e-6])


def cyl(d, x, y, z0, z1):
    return Part.makeCylinder(d / 2, z1 - z0, V(x, y, z0))


def stad(u0, v0, L, Hh, axis, at):
    """Контур-стадіон (пігулка) у площині стінки: axis 'y' — передня/задня стінка (u=x, v=z), 'x' — бокова (u=y, v=z)."""
    r, a = Hh / 2, L / 2 - Hh / 2
    p = (lambda u, v: V(u0 + u, at, v0 + v)) if axis == "y" else (lambda u, v: V(at, u0 + u, v0 + v))
    e = [Part.LineSegment(p(-a, -r), p(a, -r)), Part.Arc(p(a, -r), p(a + r, 0), p(a, r)),
         Part.LineSegment(p(a, r), p(-a, r)), Part.Arc(p(-a, r), p(-a - r, 0), p(-a, -r))]
    return Part.Wire([x.toShape() for x in e])


def pill(u0, v0, L, Hh, axis, a0, a1, ch=0.0):
    """Отвір-пігулка від a0 до a1 уздовж нормалі стінки; ch — фаска на краю a0 (зовнішня грань)."""
    n = V(0, 1, 0) if axis == "y" else V(1, 0, 0)
    s = Part.Face(stad(u0, v0, L, Hh, axis, a0)).extrude(n * (a1 - a0))
    if ch:
        d = 1 if a1 > a0 else -1
        s = s.fuse(Part.makeLoft([stad(u0, v0, L + 2 * ch, Hh + 2 * ch, axis, a0 - d * 0.01), stad(u0, v0, L, Hh, axis, a0 + d * ch)], True))
    return s


def text(s, size, x, y, z, font="Arial Bold.ttf", center=True):
    f = [Part.makeFace(w, "Part::FaceMakerBullseye") for w in Part.makeWireString(s, FONT + font, size, 0) if w]
    if not f:
        return None
    c = Part.Compound(f)
    b = c.BoundBox
    c.translate(V(x - (b.XMin + b.XMax) / 2, y - (b.YMin + b.YMax) / 2, z) if center else V(x, y, z))
    return c


# ---------------- висоти ----------------
W, D, WALL, FLOOR, R = 110.0, 153.5, 1.8, 1.6, 6.0
PZ, PT = 5.0, 6.6                     # низ і верх плати: гніздо 5 мм стоїть урівень із задньою стінкою
SWT = PT + 1.5                        # верх кнопки TS-1187A
SZ, SCR_T = 9.1, 3.05                 # екран стоїть вище за пайку гнізд
B, H = 11.5, 13.1                     # низ і верх кришки
CAPT = H + 1.0
SX, SY, SW_, SD_ = 2.25, 82.6, 105.5, 67.2
AX, AY, AW, AD = SX + 5.2, SY + 8.95, 95.04, 53.86     # видима частина за кресленням продавця

# ---------------- плата ----------------
boards = {k: json.load(open(os.path.join(OUT, "../pcb/%s.json" % k), encoding="utf8")) for k in ("parts", "parts_s3")}
parts = boards[os.environ.get("PARTS", "parts")]                              # корпус один для двох плат: P4 (parts) і S3 (PARTS=parts_s3)
BX0, BX1 = 5.9, 105.8
pcb = rbox(BX0, 2.3, BX1, 101.0, PZ, PT, 1.0)
for y in (14.0, 72.4):
    pcb = pcb.cut(rbox(104.2, y - 2.25, 110, y + 2.25, PZ - 1, PT + 1, 1.0))
HGT = {"U1": 3.4, "J4": 3.57, "U2": 1.7, "U3": 1.2, "U4": 1.2, "J1": 2.0, "J2": 1.9, "J3": 3.2, "BZ1": 3.0, "SW71": 1.5, "SW72": 1.5, "X1": 5.0, "X2": 5.0,
       "D1": 2.4, "D2": 2.4, "L1": 2.0, "L2": 2.0, "S1": 1.4, "S2": 1.5, "S3": 1.5, "BT1": 0.2, "U5": 2.65, "U6": 2.65}
under, sws, metal = [], [], []
for p in parts:
    x0, y0, x1, y1 = p["body"]
    ref = p["ref"]
    if not p["bottom"] and not p["pth"]:
        if ref.startswith("SW"):
            cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
            sws += [box(cx - 2.55, cy - 2.55, cx + 2.55, cy + 2.55, PT, SWT - 0.3), cyl(3.0, cx, cy, SWT - 0.3, SWT)]
        else:
            under.append(box(x0, y0 + 1.2, x1, y1, PT, PT + 2.0) if ref == "J1" else box(x0, y0, x1, y1, PT, PT + 1.2))
        continue
    (metal if ref in ("U1", "J2", "J3") else under).append(box(x0, y0, x1, y1, PZ - HGT.get(ref, 0.8), PZ))
    if p["pth"] and ref[0] == "X":
        under.append(Part.Compound([box(x0 + 1, y0 + 1, x1 - 1, y1 - 1, PT, PT + 1.6)]))      # пайка гнізда зверху

# ---------------- задня половина ----------------
bottom = rbox(0, 0, W, D, 0, B, R)
bottom = bottom.makeChamfer(1.0, [e for e in bottom.Edges if max(v.Z for v in e.Vertexes) < 0.01])
bottom = bottom.cut(rbox(WALL, WALL, W - WALL, D - WALL, FLOOR, B + 1, 3.0))
inner = rbox(WALL + 0.1, WALL + 0.1, W - WALL - 0.1, D - WALL - 0.1, 0, H, 3.0)
SCREWS = [(3.55, 14.0), (W - 3.55, 14.0), (3.55, 72.4), (W - 3.55, 72.4)]
for x, y in SCREWS:
    bottom = bottom.fuse(cyl(3.7, x, y, FLOOR - 0.1, PT))
busy = [(a[0], a[1], a[2], a[3]) for k in boards.values() for p in k for a in (p["body"], p["pads"]) if a and (p["bottom"] or p["pth"])]
busy += [(11.5, 56, 33.5, 74), (W - 33.5, 56, W - 11.5, 74), (6, 75.8, 33, 82.6), (77, 75.8, 104, 82.6), (63, 0, 70, 7), (90, 21, 101, 32)]
grid = [(x / 2, y / 2) for x in range(16, 208) for y in range(9, 199)
        if not any(a - 1.8 < x / 2 < c + 1.8 and b - 1.8 < y / 2 < d + 1.8 for a, b, c, d in busy) and all((x / 2 - a) ** 2 + (y / 2 - b) ** 2 > 30 for a, b in SCREWS)]
posts = [(x, y) for x, y in SCREWS]
while len(posts) < 32:                                                        # опори під плату: кожна наступна там, де до інших найдалі
    posts.append(max(grid, key=lambda g: min((g[0] - a) ** 2 + (g[1] - b) ** 2 for a, b in posts)))
for x, y in posts[4:]:
    bottom = bottom.fuse(cyl(3.0, x, y, FLOOR - 0.1, PZ))
for x in (6.0, 102.5):                                                        # ребра під екран
    bottom = bottom.fuse(box(x, 104, x + 1.5, 147, FLOOR - 0.1, SZ))
for x in (30.0, 78.0):                                                        # упор верхнього краю плати
    bottom = bottom.fuse(box(x, 101.2, x + 4, 102.4, FLOOR - 0.1, PT))
bottom = bottom.common(rbox(0, 0, W, D, -1, B, R))
for x, y in SCREWS:
    bottom = bottom.cut(cyl(2.2, x, y, -1, B)).cut(cyl(3.9, x, y, -1, 1.2))
for x in (19.3, 90.7):                                                        # вікна гнізд
    bottom = bottom.cut(box(x - 13.1, 76.3, x + 13.1, 82.1, -1, FLOOR + 1))
bottom = bottom.cut(box(48, 148.4, 62, 150.8, -1, FLOOR + 0.5))                # зачіп модуля зверху посередині
pads = []
for cx in (22.5, W - 22.5):                                                   # L і R: язички задньої стінки, гнуться по всьому верхньому краю
    x0, x1 = cx - 10.5, cx + 10.5
    for c in (box(x0 - 0.5, 56.5, x0, 73.5, -1, 3), box(x1, 56.5, x1 + 0.5, 73.5, -1, 3), box(x0 - 0.5, 56.5, x1 + 0.5, 57.0, -1, 3), box(x0, 69.5, x1, 73.5, 0.5, 3)):
        bottom = bottom.cut(c)
    grip = [box(cx - 6, y, cx + 6, y + 1, -1, 0.4) for y in (59.5, 62.0, 64.5, 67.0)]
    t = box(x0, 57, x1, 69.5, -0.04, 0)
    for g in grip:
        bottom, t = bottom.cut(g), t.cut(g)
    bottom = bottom.fuse(cyl(3.4, cx, 64.0, FLOOR - 0.1, PZ - 1.55))
    pads.append(t)
# USB-C по центру знизу: зовні стінка тонша, штекер дістає
UZ = PZ - 1.6                                                                  # вісь гнізда: корпус 8,94 × 3,26 мм
bottom = bottom.cut(pill(55.0, UZ, 12.4, 6.0, "y", 0.0, 0.6, 0.3))            # неглибока пігулка під литий штекер
bottom = bottom.cut(pill(55.0, UZ, 9.5, 3.85, "y", 0.6, 1.0, 0.2))            # отвір по гнізду, зазор 0,3 мм
bottom = bottom.cut(pill(55.0, UZ, 10.0, 4.4, "y", 1.0, 2.4))                 # зсередини: місце для корпусу гнізда
# правий бік: картка й вимикач, навпроти них виїмки під палець
CY, KY = 42.5, 26.0
bottom = bottom.cut(box(W - WALL - 0.1, CY - 9, W - WALL + 0.4, CY + 9, FLOOR, B + 0.1))
SDZ = PZ - 1.0                                                                 # щілина картки TF-01A
bottom = bottom.cut(pill(CY, SDZ, 16.0, 5.4, "x", W, W - 1.0, 0.4))            # виїмка під ніготь
bottom = bottom.cut(pill(CY, SDZ, 12.4, 1.9, "x", W - 1.0, W - 4.0, 0.25))     # щілина 12,4 × 1,9: картка 11 × 0,7
bottom = bottom.fuse(box(105.95, KY - 7.6, W - WALL + 0.1, KY + 7.6, FLOOR - 0.1, 8.0))
SWZ = PZ - 0.7                                                                 # важіль MSK12C02: 1,3 мм, хід 1,5 мм
bottom = bottom.cut(pill(KY, SWZ, 8.4, 3.4, "x", W, W - 2.8, 0.3))             # заглиблення: важіль на 0,5 мм нижче дна
bottom = bottom.cut(pill(KY, SWZ, 3.6, 1.8, "x", W - 2.8, 105.9))              # щілина під важіль
bottom = bottom.cut(box(105.9, KY - 3.6, 106.8, KY + 3.6, PZ - 1.7, PZ + 0.1))   # зсередини: місце для корпусу
bottom = bottom.cut(cyl(1.4, 66.5, 4.5, -1, 3)).cut(Part.makeCone(1.0, 0.7, 0.3, V(66.5, 4.5, 0)))   # світло заряджання з фаскою
for y in (23.0, 30.0):                                                        # BOOT і RESET: натискаються ззаду кінчиком ручки
    bottom = bottom.cut(cyl(4.6, 14.5, y, -1, 3)).cut(Part.makeCone(3.1, 2.3, 0.8, V(14.5, y, 0)))
import math
for r, n in ((0, 1), (2.1, 6), (4.2, 12)):                                    # звук: 19 отворів колами, дзеркально до BOOT і RESET
    for k in range(n):
        a = 2 * math.pi * k / n + (math.pi / n if n == 12 else 0)
        x, y = 95.5 + r * math.cos(a), 26.5 + r * math.sin(a)
        bottom = bottom.cut(cyl(1.0, x, y, -1, 3)).cut(Part.makeCone(0.75, 0.5, 0.25, V(x, y, 0)))
for a in ("U1", "J4"):                                                         # модуль P4 і роз’єм батареї: стінка тонша на 0.4 мм
    x0, y0, x1, y1 = next(p["body"] for p in boards["parts"] if p["ref"] == a)
    bottom = bottom.cut(box(x0 - 0.4, y0 - 0.4, x1 + 0.4, y1 + 0.4, FLOOR - 0.4, FLOOR + 0.01))
FEET = [(14, 10), (96, 13), (12, 143), (98, 143)]
feet = []
for x, y in FEET:
    bottom = bottom.cut(cyl(8.4, x, y, -1, 0.5))
    feet.append(cyl(8.0, x, y, -1.6, 0.5))

# ---------------- кришка ----------------
top = rbox(0, 0, W, D, B, H, R)
top = top.makeChamfer(0.6, [e for e in top.Edges if min(v.Z for v in e.Vertexes) > H - 0.01])
for x, y in SCREWS:
    top = top.fuse(cyl(3.7, x, y, PT + 0.1, B + 0.1).common(inner))
for x, y in [(10, 4.6), (40, 4.6), (102, 4.6), (38, 60), (72, 60), (38, 73), (72, 73), (60, 79)]:          # притискають плату
    top = top.fuse(cyl(3.0, x, y, PT + 0.05, B + 0.1))
for x in (22.0, 78.0):                                                        # верхній край кришки тримають два язички
    top = top.fuse(box(x, D - WALL - 1.4, x + 10, D - WALL - 0.2, B - 4, B + 0.1)).fuse(box(x, D - WALL - 0.3, x + 10, D - WALL + 0.6, B - 4, B - 3))
    bottom = bottom.cut(box(x - 0.4, D - WALL - 0.5, x + 10.4, D - WALL + 0.9, B - 4.3, B - 2.8))
for x, y in SCREWS:
    top = top.cut(cyl(1.7, x, y, PT - 1, H - 0.9))
top = top.cut(box(SX - 0.25, SY - 0.25, SX + SW_ + 0.25, SY + SD_ + 0.25, B - 1, SZ + SCR_T + 0.05))
win = rbox(AX - 0.6, AY - 0.6, AX + AW + 0.6, AY + AD + 0.6, B - 1, H + 1, 1.0)
top = top.cut(win).cut(box(20.2, 80.9, 69.4, SY + 0.1, B - 1, SZ + SCR_T))      # місце для згину шлейфа

# ---------------- клавіші ----------------
light, dark, red, lgd, lgw, lgr = [], [], [], [], [], []
FZ0, FZ1 = B - 1.1, B - 0.25          # бортик клавіші під кришкою: клавіша не випадає


def key(shape, flange, stems, where):
    """shape/flange: функції (z0, z1, зазор) -> тіло; stems: де внизу кнопки."""
    global top
    top = top.cut(shape(B - 1, H + 1, 0.2))
    c = shape(FZ0, CAPT, 0.0)
    c = c.makeFillet(0.5, [e for e in c.Edges if min(v.Z for v in e.Vertexes) > CAPT - 0.01]).fuse(flange(FZ0, FZ1))
    for x, y in stems:
        c = c.fuse(cyl(3.2, x, y, SWT + 0.03, FZ0 + 0.1))
    where.append(c)


RU = dict(zip("QWERTYUIOP[]ASDFGHJKL;'ZXCVBNM,.`\\", "ЙЦУКЕНГШЩЗХЇФІВАПРОЛДЖЄЯЧСМИТЬБЮ'Ґ"))
rows = [r for r in csv.reader(l for l in open(os.path.join(OUT, "../pcb/keys.csv"), encoding="utf8") if l[0] != "#")][1:]
for r in rows:
    ro, co, n = int(r[0]), int(r[1]), r[2]
    cx, cy = 5.8 + (co + 0.5) * 8.2, 8 + (4.5 - ro) * 9
    if n in ("SPACE_L", "SPACE_R"):
        continue
    e = 8.2 if n == "SPACE_M" else 0.0
    f = lambda z0, z1, g, a=3.4 + e, d=3.7: rbox(cx - a - g, cy - d - g, cx + a + g, cy + d + g, z0, z1, 1.2)
    fl = lambda z0, z1, a=3.9 + e, d=4.25: rbox(cx - a, cy - d, cx + a, cy + d, z0, z1, 1.0)
    special = len(n) > 1 and n != "SPACE_M"
    key(f, fl, [(cx - e, cy), (cx, cy), (cx + e, cy)] if e else [(cx, cy)], dark if special else light)
    z = CAPT + 0.03
    if special:
        for i, s in enumerate(n.split("/")):
            lgw.append(text(s, 1.9 if len(s) < 4 else 1.55 if len(s) < 5 else 1.3, cx, cy + (0 if "/" not in n else 1.2 - 2.4 * i), z))
    elif n in RU:
        lgd.append(text(n, 2.5, cx - 1.5, cy + 1.5, z))
        lgr.append(text(RU[n], 2.5, cx + 1.4, cy - 1.6, z))
    elif n != "SPACE_M":
        lgd.append(text(n, 3.0, cx, cy, z))

# хрестовина, круглі кнопки, Select і Start
cross = lambda z0, z1, g, a=3.6, l=11.4, m=10.4: rbox(20 - l - g, 67 - a - g, 20 + l + g, 67 + a + g, z0, z1, 1.0).fuse(
    rbox(20 - a - g, 67 - m - g, 20 + a + g, 67 + m + g, z0, z1, 1.0)).removeSplitter()
key(cross, lambda z0, z1: cross(z0, z1, 0.5), [(12, 67), (28, 67), (20, 74), (20, 60)], dark)
dark[-1] = dark[-1].fuse(cyl(3.0, 20, 67, PT + 0.2, FZ0 + 0.1))               # опора в центрі: натискається один бік
for n, x, y in (("X", 90, 73.6), ("B", 90, 60.4), ("Y", 82, 67), ("A", 98, 67)):
    key(lambda z0, z1, g: cyl(7.8 + 2 * g, x, y, z0, z1), lambda z0, z1: cyl(8.8, x, y, z0, z1), [(x, y)], red)
    lgw.append(text(n, 3.2, x, y, CAPT + 0.03))
for n, x in (("SELECT", 47.5), ("START", 62.5)):
    key(lambda z0, z1, g: rbox(x - 4.5 - g, 67 - 2.2 - g, x + 4.5 + g, 67 + 2.2 + g, z0, z1, 2.0),
        lambda z0, z1: rbox(x - 5, 64.3, x + 5, 69.7, z0, z1, 2.0), [(x, 67)], dark)
    lgw.append(text(n, 1.4, x, 67, CAPT + 0.03))

# ---------------- табличка з логотипом: окрема деталь 0.4 мм, клеїться в заглиблення кришки ----------------
LOGO = [(0, "M0 36V0H46Q56 0 56 10V31Q56 36 51 36H31V13H25V36Z"), (60.5, "M0 10Q0 0 10 0H46Q56 0 56 10V26Q56 36 46 36H10Q0 36 0 26ZM25 12V24H31V12Z"),
        (121, "M0 0H20V23H25.5V0H44.5V23H50V0H70V36H10Q0 36 0 26Z"), (195.5, "M0 0H25V14H31V0H56V26Q56 36 46 36H2V27H31V22H10Q0 22 0 12Z"),
        (256, "M0 0H25V12H31V0H56V9L47 18L56 27V36H31V24H25V36H0Z"), (0, "M0 43H312V46H0ZM0 49.5H312V52.5H0ZM0 56H312V59H0Z")]
LX, LY, LW, LH = W / 2 - 16.5, 76.7, 33.0, 7.2                       # по центру: між екраном і SELECT/START
top = top.cut(rbox(LX - 0.1, LY - 0.1, LX + LW + 0.1, LY + LH + 0.1, H - 0.3, H + 1, 1.1))
badge = rbox(LX, LY, LX + LW, LY + LH, H - 0.3, H + 0.1, 1.0)


def logo(k, z):
    """контури логотипа з SVG: нахил букв такий самий, як на сайті; k — мм на одиницю"""
    out = []
    for dx, d in LOGO:
        def at(x, y):
            x += dx
            return V(LX + LW / 2 + (x - 0.42 * y + 24 - 168) * k, LY + LH / 2 - (y - 29.5) * k, z)
        wires, edges, p, q = [], [], None, None
        for c, a in re.findall(r"([MHVQLZ])([^MHVQLZ]*)", d):
            a = [float(s) for s in a.split()]
            if c == "Q":
                b = Part.BezierCurve()
                b.setPoles([at(*p), at(*a[:2]), at(*a[2:])])
                edges.append(b.toShape())
                p = a[2:]
                continue
            n = {"M": a, "L": a, "H": a + [p[1]] if p else a, "V": [p[0]] + a if p else a, "Z": q}[c]
            if c == "M":
                q = n
            elif n != p:
                edges.append(Part.makeLine(at(*p), at(*n)))
            if c == "Z":
                wires.append(Part.Wire(edges))
                edges = []
            p = n
        out.append(Part.makeFace(wires, "Part::FaceMakerBullseye"))
    return out


brand = logo(0.086, H + 0.13)

screen = box(SX, SY, SX + SW_, SY + SD_, SZ, SZ + SCR_T)
active = box(AX, AY, AX + AW, AY + AD, SZ + SCR_T, SZ + SCR_T + 0.05)
battery = rbox(45, 105, 97, 145.5, FLOOR + 0.2, FLOOR + 6.2, 2.0)               # Li-Po 604050 із платою захисту; праворуч від шлейфа, над нею місце на здуття
cable = box(20.7, 81.3, 68.8, 81.5, 8.8, 11.9)                                 # шлейф: униз біля краю екрана, назад під екраном, згин, у роз’єм
for c in (box(20.7, 81.3, 68.8, 103, 8.75, 8.95), box(20.7, 102.9, 41.2, 111.8, 8.75, 8.95), box(20.7, 111.6, 41.2, 111.8, 7.5, 8.95), box(20.7, 100.4, 41.2, 111.8, 7.5, 7.65)):
    cable = cable.fuse(c)
lines = ["ПОШУК    640K    MS-DOS", "", "C:\\>dir", "SHELL    COM     TERM     COM", "EDIT     COM     CHAT     COM", "", "C:\\>_"]
txt = [text(l, 3.5, AX + 4, AY + AD - 8 - i * 5.6, SZ + SCR_T + 0.08, "Courier New Bold.ttf", False) for i, l in enumerate(lines) if l]

# ---------------- модуль: клин-підставка ----------------
prof = Part.makePolygon([V(5, 74.2, -0.2), V(5, 152, -0.2), V(5, 152, -15), V(5, 74.2, -7.7), V(5, 74.2, -0.2)])
module = Part.Face(prof).extrude(V(100, 0, 0))
module = module.makeFillet(1.2, [e for e in module.Edges if e.BoundBox.ZMax < -1])
for x, y in FEET[2:]:
    module = module.cut(cyl(9, x, y, -2.2, 0))
hook = box(49, 149.4, 61, 150.6, -0.3, FLOOR + 1.0).fuse(box(49, 149.4, 61, 151.3, FLOOR + 0.2, FLOOR + 1.0))      # заводиться першим, під нахилом
module = module.fuse(hook)
pins = Part.Compound([box(x + 2.54 * i - 0.3, y - 0.3, x + 2.54 * i + 0.3, y + 0.3, -1, 4.2) for x in (19.3 - 11.43, 90.7 - 11.43) for i in range(10) for y in (77.93, 80.47)])

C = Part.Compound
PARTS = {
    "Bottom": (bottom, (0.66, 0.67, 0.67)), "Top": (top, (0.83, 0.84, 0.82)), "Caps": (C(light), (0.94, 0.94, 0.91)),
    "CapsDark": (C(dark), (0.43, 0.45, 0.44)), "CapsRed": (C(red), (0.56, 0.29, 0.22)), "LR": (C(pads), (0.43, 0.45, 0.44)),
    "LegD": (C([t for t in lgd if t]), (0.1, 0.1, 0.12)), "LegR": (C([t for t in lgr if t]), (0.63, 0.29, 0.20)), "LegW": (C([t for t in lgw if t]), (1.0, 1.0, 1.0)),
    "Switches": (C(sws), (0.75, 0.75, 0.75)), "PCB": (pcb, (0.08, 0.42, 0.25)), "Chips": (C(under), (0.12, 0.12, 0.13)), "Metal": (C(metal), (0.78, 0.79, 0.82)),
    "Screen": (screen, (0.16, 0.16, 0.18)), "Active": (active, (0.03, 0.06, 0.16)), "Text": (C(txt), (0.75, 0.95, 0.80)),
    "Cable": (cable, (0.9, 0.6, 0.15)), "Battery": (battery, (0.25, 0.55, 0.9)), "Feet": (C(feet), (0.15, 0.15, 0.15)),
    "Module": (module, (0.54, 0.32, 0.26)), "Pins": (pins, (0.9, 0.75, 0.3)),
    "Badge": (badge, (0.43, 0.45, 0.44)), "LegL": (C(brand), (0.96, 0.96, 0.95)),
}
solid = ["Bottom", "Top", "Caps", "CapsDark", "CapsRed", "Switches", "PCB", "Chips", "Metal", "Screen", "Battery", "Cable", "Module", "Feet", "Badge"]
bad = []
for i, a in enumerate(solid):
    for b in solid[i + 1:]:
        c = PARTS[a][0].common(PARTS[b][0])
        if c.Volume > 0.05:
            bad.append("%s x %s %.2f at %s" % (a, b, c.Volume, [tuple(round(q, 1) for q in (s.BoundBox.XMin, s.BoundBox.YMin, s.BoundBox.ZMin, s.BoundBox.XMax, s.BoundBox.YMax, s.BoundBox.ZMax)) for s in c.Solids][:6]))
for a, b in ((12, 33), (W - 33, W - 12)):                                   # хід майданчиків L і R: вільне місце над ними
    room = box(a, 57, b, 73.5, FLOOR, FLOOR + 1.6)
    bad += ["L/R travel hits " + n for n in ("Chips", "Metal", "Cable", "PCB", "Screen") if PARTS[n][0].common(room).Volume > 0.01]
room = C([box(19.5, 87.5, 27.5, 94.6, 8.1, 8.75), box(59.5, 95, 65.5, 102, 7.9, 8.75)])      # пайка й деталі на шлейфі екрана (креслення продавця)
bad += ["flex parts hit " + n for n in ("Chips", "Metal", "PCB", "Switches", "Battery", "Bottom", "Top") if PARTS[n][0].common(room).Volume > 0.01]
ant = box(WALL + 0.1, 20, WALL + 0.4, 45, 2.0, 11.0)                          # гнучка антена на лівій стінці
bad += ["antenna hits " + n for n in ("Bottom", "Top", "PCB", "Caps", "CapsDark", "Chips") if PARTS[n][0].common(ant).Volume > 0.01]
allk = light + dark + red
for i, a in enumerate(allk):
    for b in allk[i + 1:]:
        if a.BoundBox.intersect(b.BoundBox) and a.common(b).Volume > 0.01:
            bad.append("key x key %s %s" % (a.BoundBox.Center, b.BoundBox.Center))
rep = "SIZE %.1f x %.1f x %.1f, solids bottom %d top %d, keys %d\n%s\n" % (W, D, H, len(bottom.Solids), len(top.Solids), len(allk), "\n".join(bad) or "NO COLLISIONS")
open(os.path.join(os.environ.get("P5_TMP", OUT), "p43_check.txt"), "w").write(rep)

cut = {}
for n in ("Bottom", "PCB", "Chips", "Cable", "Top", "Screen", "Battery"):      # розріз уздовж корпусу через L і шлейф
    cut[n] = [[(round(q.y, 2), round(q.z, 2)) for q in w.discretize(Deflection=0.05)] for w in PARTS[n][0].slice(V(1, 0, 0), 22.5)]
json.dump(cut, open(os.path.join(os.environ.get("P5_TMP", OUT), "cut.json"), "w"))
doc = App.newDocument("Poshuk43")
ob = {}
for n, (sh, _) in PARTS.items():
    ob[n] = doc.addObject("Part::Feature", n)
    ob[n].Shape = sh
doc.recompute()
doc.saveAs(os.path.join(OUT, "p43_case.FCStd"))

if App.GuiUp:
    import FreeCADGui as Gui
    for n, (_, col) in PARTS.items():
        vo = ob[n].ViewObject
        vo.ShapeColor, vo.LineColor, vo.LineWidth = col, (0.3, 0.3, 0.3), 1
        if n in ("LegD", "LegR", "LegW", "LegL", "Text", "Active", "LR"):
            vo.DisplayMode = "Shaded"
    v = Gui.activeDocument().activeView()
    v.setAnimationEnabled(False)
    v.setCameraType("Perspective")
    Z, X = V(0, 0, 1), V(1, 0, 0)

    def shot(fn, hide=(), w=1300, h=1500):
        for n in PARTS:
            ob[n].ViewObject.Visibility = n not in hide
        v.fitAll()
        v.saveImage(os.path.join(OUT, "renders", fn), w, h, "White")

    M = ("Module", "Pins")
    v.setCameraOrientation(App.Rotation(Z, 20).multiply(App.Rotation(X, 40)))
    shot("p43_front.png", M)
    v.setCameraOrientation(App.Rotation(Z, 20).multiply(App.Rotation(X, 180 - 35)).multiply(App.Rotation(Z, 180)))
    shot("p43_back.png", M)
    ob["Module"].Placement.Base = ob["Pins"].Placement.Base = V(0, 0, -35)
    shot("p43_module.png")
    ob["Module"].Placement.Base = ob["Pins"].Placement.Base = V(0, 0, 0)
    v.setCameraOrientation(App.Rotation(Z, 90).multiply(App.Rotation(X, 90)))
    shot("p43_side.png", (), 1500, 600)
    for n, dz in {"Battery": 30, "PCB": 45, "Chips": 45, "Metal": 45, "Cable": 45, "Switches": 45, "Screen": 75, "Active": 75, "Text": 75, "Caps": 95, "CapsDark": 95,
                  "CapsRed": 95, "LegD": 95, "LegR": 95, "LegW": 95, "Top": 125, "Badge": 125, "LegL": 125, "Feet": -20}.items():
        ob[n].Placement.Base = V(0, 0, dz)
    v.setCameraOrientation(App.Rotation(Z, 25).multiply(App.Rotation(X, 62)))
    shot("p43_exploded.png", M, 1300, 1600)
    for o in ob.values():                                                     # коли вікно закривається, файл зберігається ще раз
        o.Placement.Base = V(0, 0, 0)
    Gui.getMainWindow().close()
