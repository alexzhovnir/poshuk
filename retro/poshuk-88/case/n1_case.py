# Поиск-Н1: полная 3D-модель (корпус, платы, крепёж, шлейфы) для FreeCAD.
# Запуск без окна:  freecadcmd n1_case.py  -> n1_case.FCStd, .step, .stl, контуры плат DXF (../pcb/)
# Запуск с окном:   FreeCAD n1_case.py     -> то же + рендеры в renders/
# Система координат корпуса: X — вправо, Y — от верхнего края (где экран) к пользователю, Z — вверх, мм.
# Координаты плат в таблицах ТЗ и в DXF: начало — левый верхний угол платы, X вправо, Y вниз (как в KiCad).

import os
import FreeCAD as App
import Part

OUT = os.path.dirname(os.path.abspath(__file__))
PCB_OUT = os.path.join(OUT, "..", "pcb")
# вариант: n1 — Поиск-Н1 (родные чипы), p0 — Поиск-0 (ESP32-S3, эмуляция). Корпус, экран, клавиатура, модули — общие.
VARIANT = os.environ.get("POISK_VARIANT", "n1").lower()
PFX = VARIANT + "_"
os.makedirs(PCB_OUT, exist_ok=True)

# ---------------- Корпус ----------------
W, D, H = 97.0, 162.0, 15.0
R = 7.0
WALL, FLOOR, TOP = 1.6, 1.6, 2.0
BOT_H = H - TOP                         # 13.0 — высота ванны К1

# Стойки корпуса В1 (винт M2 снизу в латунную вставку в стойке К2)
CASE_SCREWS = [(6, 6), (91, 6), (6, 84), (91, 84), (6, 156), (91, 156)]
BOSS_D, INSERT_D, SCREW_HEAD_D = 5.6, 3.2, 3.8

# ---------------- Экран ET035VG02-T (уточнить по даташиту) ----------------
SCR_W, SCR_D, SCR_H = 76.84, 63.84, 3.27   # по карточкам ET035VG02-T; распиновку — из даташита Youritech
ACT_W, ACT_D = 70.08, 52.56
SCR_X, SCR_Y = (W - SCR_W) / 2, 7.0
SCR_Z = BOT_H - SCR_H                   # модуль прижат к низу крышки
GLASS = (74.0, 57.0, 1.0)

# ---------------- Главная плата П1 ----------------
P1_X, P1_Y, P1_W, P1_D, P1_T = 2.6, 4.5, 91.8, 73.5, 1.0
P1_Z = 4.0                              # низ платы над полом К1: под детали снизу 2.4 мм
P1_NOTCH = 9.0                          # вырезы в верхних углах под стойки (6,6),(91,6)
P1_HOLES = [(14.0, 5.0), (80.0, 5.0), (8.0, 69.0), (86.0, 69.0)]   # в координатах платы, Ø2.2, В2
P1_TOP_MAX = (SCR_Z - 0.3) - (P1_Z + P1_T)                          # высота деталей сверху
P1_BOT_MAX = P1_Z - FLOOR - 0.3                                     # высота деталей снизу

# ---------------- Плата клавиатуры П2 ----------------
P2_X, P2_Y, P2_W, P2_D, P2_T = 2.6, 79.0, 91.8, 80.4, 0.8
P2_Z = BOT_H - 0.6 - P2_T               # под крышкой, купола 0.6
P2_CLEAR = 6.2                          # отверстия/вырезы вокруг стоек корпуса

# ---------------- Клавиатура (стиль PicoCalc) ----------------
GAP, CAP_H, U = 1.4, 2.2, 8.4
KB_X0 = (W - 10 * U) / 2
TOP_Y = P2_Y + 4.0
ROW_T = 7.0
DPAD = 3 * ROW_T + 2 * GAP
MAIN_Y = TOP_Y + DPAD + 4.0

# ---------------- Прочее ----------------
BAT = (72.0, 56.0, 9.0)                 # Li-Po ~4800 мА·ч: занимает зазор до платы клавиатуры (решено)
BAT_X, BAT_Y = 12.5, 94.0
SPK = (10.0, 15.0, 3.0)                 # микродинамик в камере (повёрнут)
SPK_X, SPK_Y = 85.0, 118.0             # справа от аккумулятора
# Модули: сетка 6 ячеек 2×3 на спине (X1–X6). Модуль S = 1 ячейка, M = 2 ячейки по вертикали.
CELL_W, CELL_D, CELL_GAP, MOD_T = 44.0, 48.0, 3.0, 4.0
CELL_X = (W / 2 - 1.0 - CELL_W, W / 2 + 1.0)
CELL_Y = (7.0, 7.0 + CELL_D + CELL_GAP, 7.0 + 2 * (CELL_D + CELL_GAP))
CELLS = [(CELL_X[c], CELL_Y[r]) for r in range(3) for c in range(2)]          # X1 X2 / X3 X4 / X5 X6
MODULES = [(0,), (1,), (2,), (4,), (3, 5)]      # пример набора: 4 × S и M на X4+X6
MAG = (6.0, 6.0, 1.0)
POGO = (21.0, 6.0)                              # окно контактов: 16 площадок Ø1.8, сетка 2 × 8, шаг 2.54, по центру ячейки
POGO_DY = (CELL_D - POGO[1]) / 2
SPINE_X = (45.0, 51.5)                          # гибкая шина П3: хребет между колоннами


def rbox(w, d, h, r, x=0, y=0, z=0):
    r = min(r, w / 2 - 0.01, d / 2 - 0.01)
    b = Part.makeBox(w, d, h, App.Vector(x, y, z))
    if r <= 0:
        return b
    ed = [e for e in b.Edges if abs(e.Vertexes[0].Point.z - e.Vertexes[1].Point.z) > 1e-6]
    return b.makeFillet(r, ed)


def box(w, d, h, x, y, z):
    return Part.makeBox(w, d, h, App.Vector(x, y, z))


def cyl(d, h, x, y, z):
    return Part.makeCylinder(d / 2, h, App.Vector(x, y, z))


def fuse(lst):
    s = lst[0]
    for t in lst[1:]:
        s = s.fuse(t)
    return s


# ======== К1: нижняя ванна ========
k1 = rbox(W, D, BOT_H, R).cut(rbox(W - 2 * WALL, D - 2 * WALL, BOT_H, R - WALL, WALL, WALL, FLOOR))
# сквозные отверстия и потай под винты В1
for (x, y) in CASE_SCREWS:
    k1 = k1.cut(cyl(2.3, FLOOR + 1, x, y, -0.5)).cut(cyl(SCREW_HEAD_D + 0.4, 1.0, x, y, -0.01))
# стойки под П1 (В2): высота до низа платы, вставка M2
for (hx, hy) in P1_HOLES:
    x, y = P1_X + hx, P1_Y + hy
    k1 = k1.fuse(cyl(5.0, P1_Z - FLOOR, x, y, FLOOR)).cut(cyl(INSERT_D, P1_Z, x, y, FLOOR - 0.6))
# карманы магнитов (по 2 на модуль, по диагонали) и окна задних контактов (у внутреннего края модуля)
cx = W / 2
mags, pogos = [], []
for c, (mx0, my0) in enumerate(CELLS):
    if c % 2 == 0:   # левая колонка: магниты верх-лево и низ-право; правая — зеркально (не под шиной П3)
        mags += [(mx0 + 3, my0 + 3), (mx0 + CELL_W - 3 - MAG[0], my0 + CELL_D - 3 - MAG[1])]
    else:
        mags += [(mx0 + CELL_W - 3 - MAG[0], my0 + 3), (mx0 + 3, my0 + CELL_D - 3 - MAG[1])]
    pogos.append((mx0 + (CELL_W - POGO[0]) / 2, my0 + POGO_DY))
for (mx, my) in mags:
    k1 = k1.cut(box(MAG[0] + 0.2, MAG[1] + 0.2, MAG[2], mx - 0.1, my - 0.1, FLOOR - MAG[2]))
for (px, py) in pogos:
    k1 = k1.cut(box(POGO[0], POGO[1], FLOOR + 1, px, py, -0.5))
pogo_x, pogo_y = pogos[0]
# П3: гибкая шина в пазу пола глубиной 0.35 (под аккумулятором иначе не пройти)
P3_REC = 0.35
x3, y3 = P1_X + 36.0, P1_Y + 71.0
p3_flex_parts = [box(14.0, 80.0 - y3, 0.15, x3, y3, FLOOR - P3_REC),
                 box(SPINE_X[1] - SPINE_X[0], CELL_Y[2] + POGO_DY + 5.0 - (CELL_Y[0] + POGO_DY - 1.0), 0.15,
                     SPINE_X[0], CELL_Y[0] + POGO_DY - 1.0, FLOOR - P3_REC)]
for ry in CELL_Y:
    p3_flex_parts.append(box(pogos[1][0] + POGO[0] + 2 - (pogos[0][0] - 2), POGO[1] + 2, 0.15,
                             pogos[0][0] - 2, ry + POGO_DY - 1.0, FLOOR - P3_REC))
k1 = k1.cut(fuse([box(sh.BoundBox.XLength + 0.4, sh.BoundBox.YLength + 0.4, P3_REC + 0.1,
                      sh.BoundBox.XMin - 0.2, sh.BoundBox.YMin - 0.2, FLOOR - P3_REC) for sh in p3_flex_parts]))
# решётка динамика
# в правом торце: дно занято модулями X4/X6, звук не должен в них упираться
for j in range(5):
    k1 = k1.cut(box(WALL * 3, 1.0, 1.6, W - WALL * 2, SPK_Y + 2.0 + j * 2.6, FLOOR + 0.7))
# вырезы на торцах: USB-C и слот карт (левый), кнопки питания и сброса (правый)
usb_y, card_y = P1_Y + 18.0, P1_Y + 34.0
k1 = k1.cut(rbox(WALL * 3, 9.2, 3.6, 1.6, -WALL, usb_y, P1_Z + P1_T - 0.2).rotated(App.Vector(0, usb_y + 4.6, P1_Z + 2), App.Vector(1, 0, 0), 0))
k1 = k1.cut(rbox(WALL * 3, 12.5, 2.2, 0.8, -WALL, card_y - 0.5, P1_Z + P1_T - 0.1))   # щель под карту microSD в оболочке
k1 = k1.cut(box(WALL * 3, 6.0, 3.0, W - 2 * WALL, P1_Y + 12.0, P1_Z + P1_T + 0.3))
k1 = k1.cut(cyl(1.6, WALL * 3, W - 2 * WALL, P1_Y + 26.0, P1_Z + P1_T + 1.5).rotated(App.Vector(W - WALL, P1_Y + 26.0, P1_Z + P1_T + 1.5), App.Vector(0, 1, 0), 90))

# ======== К2: верхняя крышка ========
k2 = rbox(W, D, TOP, R, 0, 0, BOT_H)
act_x, act_y = cx - ACT_W / 2, SCR_Y + (SCR_D - ACT_D) / 2
k2 = k2.cut(box(ACT_W, ACT_D, TOP + 2, act_x, act_y, BOT_H - 1))
# посадка стекла сверху (углубление 1.0)
k2 = k2.cut(box(GLASS[0], GLASS[1], GLASS[2], cx - GLASS[0] / 2, SCR_Y + (SCR_D - GLASS[1]) / 2, BOT_H + TOP - GLASS[2]))
# стойки корпуса из К2 вниз до пола К1, со вставкой M2
case_bosses = []
for (x, y) in CASE_SCREWS:
    b = cyl(BOSS_D, BOT_H - FLOOR, x, y, FLOOR).cut(cyl(INSERT_D, 4.0, x, y, FLOOR - 0.1))
    case_bosses.append(b)
k2 = k2.fuse(fuse(case_bosses))
# световоды индикаторов
for i in range(3):
    k2 = k2.cut(cyl(1.2, TOP + 2, P1_X + 4.0, P1_Y + 28.5 + i * 2.2, BOT_H - 1))   # над HL1–HL3 на П1, слева от экрана

# ======== Клавиши и отверстия в К2 ========
cells = []
c3 = DPAD / 3
for (i, j) in ((1, 0), (0, 1), (2, 1), (1, 2)):
    cells.append((KB_X0 + i * c3, TOP_Y + j * c3, c3, c3))
rx = KB_X0 + DPAD + 3.0
rw = KB_X0 + 10 * U - rx
for row, n in enumerate((5, 5, 7)):
    w = rw / n
    for k in range(n):
        cells.append((rx + k * w, TOP_Y + row * (ROW_T + GAP), w, ROW_T + GAP))
for r in range(2):
    for k in range(10):
        cells.append((KB_X0 + k * U, MAIN_Y + r * U, U, U))
for k in range(9):
    cells.append((KB_X0 + k * U, MAIN_Y + 2 * U, U, U))
cells.append((KB_X0 + 9 * U, MAIN_Y + 2 * U, U, 2 * U))
for k in range(9):
    cells.append((KB_X0 + k * U, MAIN_Y + 3 * U, U, U))
for (k, span) in ((0, 2), (2, 1), (3, 1), (4, 3), (7, 1), (8, 1), (9, 1)):
    cells.append((KB_X0 + k * U, MAIN_Y + 4 * U, span * U, U))
caps = []
for (x, y, w, d) in cells:
    k2 = k2.cut(box(w - GAP + 0.6, d - GAP + 0.6, TOP + 2, x + GAP / 2 - 0.3, y + GAP / 2 - 0.3, BOT_H - 1))
    # колпачок с юбкой-упором под крышкой
    cap = box(w - GAP, d - GAP, CAP_H + TOP, x + GAP / 2, y + GAP / 2, BOT_H - 0.2)
    skirt = box(w - GAP + 1.6, d - GAP + 1.6, 0.4, x + GAP / 2 - 0.8, y + GAP / 2 - 0.8, BOT_H - 0.6)
    caps.append(cap.fuse(skirt))
keycaps = fuse(caps)

# ======== Экран и стекло ========
screen = box(SCR_W, SCR_D, SCR_H, SCR_X, SCR_Y, SCR_Z)
active = box(ACT_W, ACT_D, 0.1, act_x, act_y, BOT_H - 0.1)
glass = box(GLASS[0], GLASS[1], GLASS[2], cx - GLASS[0] / 2, SCR_Y + (SCR_D - GLASS[1]) / 2, BOT_H + TOP - GLASS[2])


# ======== П1: главная плата ========
def p1_outline_pts():
    n = P1_NOTCH
    return [(n, 0), (P1_W - n, 0), (P1_W - n, n), (P1_W, n), (P1_W, P1_D), (0, P1_D), (0, n), (n, n)]


def poly_extrude(pts, h, ox, oy, oz):
    vs = [App.Vector(ox + x, oy + y, oz) for (x, y) in pts] + [App.Vector(ox + pts[0][0], oy + pts[0][1], oz)]
    return Part.Face(Part.makePolygon(vs)).extrude(App.Vector(0, 0, h))


p1 = poly_extrude(p1_outline_pts(), P1_T, P1_X, P1_Y, P1_Z)
for (hx, hy) in P1_HOLES:
    p1 = p1.cut(cyl(2.2, P1_T + 1, P1_X + hx, P1_Y + hy, P1_Z - 0.5))
# детали П1: (имя, w, d, h, x, y, сторона)
P1_PARTS = [
    ("DD7 ATF1508AS TQFP-100 (video)", 16.0, 16.0, 1.4, 10.0, 11.0, "top"),
    ("DD1 V40 QFP-80", 17.2, 23.2, 2.7, 34.0, 11.0, "top"),
    ("DD5 SRAM AS6C8008 TSOP-II-44", 11.8, 18.4, 1.2, 53.0, 11.0, "top"),
    ("DD8 SRAM AS6C8008 TSOP-II-44 (не устан.)", 11.8, 18.4, 1.2, 56.0, 12.0, "bottom"),
    ("A2 ESP32-C3-WROOM-02U Wi-Fi/BT (полуотверстия)", 18.0, 20.0, 3.3, 15.8, 30.3, "top"),
    ("DD15 VRAM AS6C62256 SOP-28 (повёрнута)", 17.9, 10.3, 2.65, 0.95, 51.75, "top"),
    ("DD2 82C55 QFP-44", 13.2, 13.2, 2.0, 67.0, 11.0, "top"),
    ("DD3 82C55 QFP-44", 13.2, 13.2, 2.0, 67.0, 26.0, "top"),
    ("DD4 ATF1508AS TQFP-100 (system)", 16.0, 16.0, 1.4, 51.0, 31.0, "top"),
    ("DD14 74HC573 TSSOP-20", 6.5, 6.4, 1.2, 34.0, 34.0, "bottom"),
    ("DD6 Flash TSOP-32", 8.0, 14.0, 1.2, 82.0, 26.0, "top"),
    ("XS1 microSD (диск, снизу)", 12.0, 15.0, 1.8, 41.0, 38.5, "bottom"),
    ("XS4 USB-C", 7.4, 9.0, 3.2, 0.0, 18.0, "top"),
    ("XS2 card slot microSD push-push", 14.5, 11.5, 1.6, 0.0, 34.0, "top"),
    ("SB1 power", 4.0, 6.0, 3.0, P1_W - 4.0, 12.0, "top"),
    ("SB2 reset", 4.0, 4.0, 2.5, P1_W - 4.0, 24.0, "top"),
    ("Power zone (DA1-DA9, SOT-23/SO-8, дроссели 4040)", 24.0, 18.0, 1.9, 64.0, 45.0, "top"),
    ("XS3 ZIF screen", 30.0, 5.0, 1.2, 30.8, 58.0, "top"),
    ("XS5 ZIF keyboard", 16.0, 4.5, 1.2, 10.0, 66.0, "top"),
    ("XS6 ZIF rear", 14.0, 4.5, 1.2, 36.0, 66.5, "bottom"),
    ("XS7 battery JST-SH", 6.0, 4.5, 3.0, 82.0, 64.0, "top"),
    ("A1 RP2350 Stamp", 25.4, 25.4, 1.6, 12.0, 30.0, "bottom"),
    ("DD9 DD16 DD17 74LVC245", 14.0, 7.0, 1.0, 40.0, 12.0, "bottom"),
    ("XP1 debug", 10.0, 5.0, 1.0, 60.0, 40.0, "bottom"),
]
if VARIANT == "p0":
    # Поиск-0: ESP32-S3 эмулирует Поиск-1, сам выводит видео 640×480 (RGB 8 бит) — без CPLD, ОЗУ, 82C55
    P1_PARTS = [
        ("A1 ESP32-S3-WROOM-1U-N16R8 (Wi-Fi, BT, 8 МБ PSRAM)", 18.0, 25.5, 3.2, 10.0, 12.0, "top"),
        ("DD1 PCA9555PW: столбцы клавиатуры, SPI экрана", 7.8, 6.4, 1.2, 33.0, 20.0, "top"),
        ("XS4 USB-C", 7.4, 9.0, 3.2, 0.0, 18.0, "top"),
        ("XS2 microSD push-push (диск и карты программ)", 14.5, 11.5, 1.6, 0.0, 34.0, "top"),
        ("SB1 power", 4.0, 6.0, 3.0, P1_W - 4.0, 12.0, "top"),
        ("SB2 reset/boot", 4.0, 4.0, 2.5, P1_W - 4.0, 24.0, "top"),
        ("Power: TP4056, TLV62569, TPS61165, дроссели", 20.0, 14.0, 1.9, 64.0, 45.0, "top"),
        ("DA9 PAM8302 SO-8", 6.0, 5.0, 1.75, 66.0, 60.0, "top"),
        ("XS3 FPC 54p экран", 32.0, 5.0, 1.2, 32.0, 58.0, "top"),
        ("XS5 ZIF keyboard", 16.0, 4.5, 1.2, 10.0, 66.0, "top"),
        ("XS6 ZIF rear", 14.0, 4.5, 1.2, 36.0, 66.5, "bottom"),
        ("XS7 battery JST-SH", 6.0, 4.5, 3.0, 82.0, 64.0, "top"),
        ("Passives bottom", 30.0, 20.0, 1.0, 30.0, 30.0, "bottom"),
    ]
chips = []
for (_, w, d, h, x, y, side) in P1_PARTS:
    z = P1_Z + P1_T if side == "top" else P1_Z - h
    chips.append(box(w, d, h, P1_X + x, P1_Y + y, z))
p1_parts = fuse(chips)

# ======== П2: клавиатура ========
P2_PTS = [(0, 0), (P2_W, 0), (P2_W, P2_D - 4.5), (P2_W - 4.5, P2_D), (4.5, P2_D), (0, P2_D - 4.5)]   # фаски под скругление корпуса
p2 = poly_extrude(P2_PTS, P2_T, P2_X, P2_Y, P2_Z)
P2_CUTS = [(x, y) for (x, y) in CASE_SCREWS if y > 60]
for (x, y) in P2_CUTS:
    p2 = p2.cut(cyl(P2_CLEAR, P2_T + 1, x, y, P2_Z - 0.5))
domes = fuse([cyl(5.0, 0.5, x + w / 2, y + d / 2, P2_Z + P2_T) for (x, y, w, d) in cells])

# ======== Аккумулятор, динамик, задние контакты, модуль ========
battery = box(BAT[0], BAT[1], BAT[2], BAT_X, BAT_Y, FLOOR + 0.3)
speaker = box(SPK[0], SPK[1], SPK[2], SPK_X, SPK_Y, FLOOR)
magnets = fuse([box(MAG[0], MAG[1], MAG[2], mx, my, FLOOR - MAG[2]) for (mx, my) in mags])
p3 = fuse([box(POGO[0] + 2, POGO[1] + 2, 0.15, px - 1, py - 1, FLOOR - P3_REC + 0.15) for (px, py) in pogos])
def _mod(cells):
    x0, y0 = CELLS[cells[0]]
    d = CELL_D + (len(cells) - 1) * (CELL_D + CELL_GAP)
    return rbox(CELL_W, d, MOD_T, 4.0, x0, y0, -MOD_T - 0.05)
module = fuse([_mod(m) for m in MODULES])

# ======== Шлейфы и провода ========
ZT = P1_Z + P1_T
# Ш1: шлейф экрана — с нижнего края модуля, перегиб за край П1, назад поверх платы к XS3
x1, yf = P1_X + 30.8, P1_Y + P1_D + 0.6
fpc_scr = fuse([box(30.0, yf - (SCR_Y + SCR_D - 1.0), 0.15, x1, SCR_Y + SCR_D - 1.0, SCR_Z - 0.2),
                box(30.0, 0.15, SCR_Z - 0.2 - (ZT + 1.2), x1, yf, ZT + 1.2),
                box(30.0, yf - (P1_Y + 62.5), 0.15, x1, P1_Y + 62.5, ZT + 1.2)])
# Ш2: шлейф клавиатуры — от XS5 вверх к П2
x2, y2 = P1_X + 10.0, P1_Y + 70.5
fpc_kbd = fuse([box(16.0, 0.15, P2_Z - 0.2 - ZT, x2, y2, ZT),
                box(16.0, P2_Y + 6 - y2, 0.15, x2, y2, P2_Z - 0.2)])
# Ш3 = П3: гибкая шина в пазу пола (см. выше)
fpc_rear = fuse(p3_flex_parts)
# Ш4, Ш5: провода аккумулятора и динамика
wire_bat = box(1.2, BAT_Y - (P1_Y + P1_D), 1.0, P1_X + 82.5, P1_Y + P1_D, ZT + 0.2)   # мимо стойки (91; 84)
wire_spk = box(1.0, SPK_Y - (P1_Y + P1_D) + 0.5, 1.0, SPK_X + 1.0, P1_Y + P1_D - 0.5, FLOOR + 3.2)   # мимо стойки (91; 84)
# антенна Wi-Fi/BT: плёночная 2.4 ГГц TE Linx ANT-2.4-FPC-LH100UF (45 × 7, кабель 100 мм IPEX) на верхней стенке изнутри,
# над экраном (пластик не экранирует, от металла экрана и аккумулятора подальше)
ANT = (45.0, 0.15, 7.0, 26.0, WALL + 0.05, P1_Z + P1_T + 0.5)
antenna = box(*ANT)
cables = fuse([fpc_scr, fpc_kbd, fpc_rear, wire_bat, wire_spk, antenna])

# ======== Винты ========
screws = []
for (x, y) in CASE_SCREWS:
    screws.append(cyl(SCREW_HEAD_D, 1.0, x, y, 0.0).fuse(cyl(2.0, 8.0, x, y, 1.0)))
for (hx, hy) in P1_HOLES:
    x, y = P1_X + hx, P1_Y + hy
    screws.append(cyl(3.8, 1.3, x, y, P1_Z + P1_T).fuse(cyl(2.0, 4.0, x, y, P1_Z + P1_T - 4.0)))
screws = fuse(screws)

PARTS = {
    "K1_Bottom": (k1, (0.18, 0.19, 0.21)),
    "K2_Top": (k2, (0.25, 0.27, 0.29)),
    "K3_Glass": (glass, (0.55, 0.70, 0.75)),
    "K4_Keycaps": (keycaps, (0.32, 0.34, 0.37)),
    "Screen": (screen, (0.08, 0.08, 0.08)),
    "ActiveArea": (active, (0.0, 0.55, 0.62)),
    "P1_Main": (p1, (0.10, 0.22, 0.45) if VARIANT == "p0" else (0.10, 0.45, 0.20)),
    "P1_Parts": (p1_parts, (0.06, 0.06, 0.06)),
    "P2_Keyboard": (p2, (0.12, 0.40, 0.18)),
    "P2_Domes": (domes, (0.80, 0.80, 0.82)),
    "Battery": (battery, (0.75, 0.55, 0.15)),
    "Speaker": (speaker, (0.55, 0.20, 0.20)),
    "Magnets": (magnets, (0.65, 0.65, 0.70)),
    "P3_Rear": (p3, (0.85, 0.65, 0.20)),
    "Cables": (cables, (0.90, 0.60, 0.15)),
    "Screws": (screws, (0.75, 0.75, 0.78)),
    "Module": (module, (0.35, 0.45, 0.70)),
}

# ======== Проверка пересечений ========
check = ["Screen", "P1_Main", "P1_Parts", "P2_Keyboard", "Battery", "Speaker", "Cables"]
problems = []
for i, a in enumerate(check):
    for b in check[i + 1:]:
        v = PARTS[a][0].common(PARTS[b][0]).Volume
        if v > 0.5:
            problems.append(f"{a} x {b}: {v:.1f} mm3")
for a in ("P1_Parts", "Battery", "Speaker", "P2_Keyboard", "Screen", "Cables", "P3_Rear"):
    v = PARTS[a][0].common(PARTS["K2_Top"][0]).Volume + PARTS[a][0].common(PARTS["K1_Bottom"][0]).Volume
    if v > 0.5:
        problems.append(f"{a} x case: {v:.1f} mm3")

doc = App.newDocument("PoiskN1")
objs = {}
MIR = (App.Vector(0, D / 2, 0), App.Vector(0, 1, 0))   # в FreeCAD Y вверх: экран должен быть сверху
for name, (shape, _) in PARTS.items():
    o = doc.addObject("Part::Feature", name)
    o.Shape = shape.mirror(*MIR)
    objs[name] = o
doc.recompute()
doc.saveAs(os.path.join(OUT, PFX + "case.FCStd"))
Part.export([objs[n] for n in PARTS], os.path.join(OUT, PFX + "assembly.step"))
import Mesh
for n in ("K1_Bottom", "K2_Top", "K4_Keycaps"):
    Mesh.export([objs[n]], os.path.join(OUT, f"{PFX}{n.lower()}.stl"))


# ======== DXF контуров плат для KiCad (Edge.Cuts) ========
def dxf_write(path, polys, circles):
    L = ["0", "SECTION", "2", "ENTITIES"]
    for pts in polys:
        for (a, b) in zip(pts, pts[1:] + pts[:1]):
            L += ["0", "LINE", "8", "Edge.Cuts", "10", f"{a[0]:.3f}", "20", f"{-a[1]:.3f}", "11", f"{b[0]:.3f}", "21", f"{-b[1]:.3f}"]
    for (x, y, d) in circles:
        L += ["0", "CIRCLE", "8", "Edge.Cuts", "10", f"{x:.3f}", "20", f"{-y:.3f}", "40", f"{d / 2:.3f}"]
    L += ["0", "ENDSEC", "0", "EOF"]
    open(path, "w").write("\n".join(L) + "\n")


if VARIANT == "n1":
    dxf_write(os.path.join(PCB_OUT, "n1_main_outline.dxf"), [p1_outline_pts()], [(x, y, 2.2) for (x, y) in P1_HOLES])
dxf_write(os.path.join(PCB_OUT, "n1_kbd_outline.dxf"), [P2_PTS],
          [(x - P2_X, y - P2_Y, P2_CLEAR) for (x, y) in P2_CUTS])

print("SAVED", W, D, H, "keys", len(cells), "P1 top max", round(P1_TOP_MAX, 2), "bottom max", round(P1_BOT_MAX, 2))
print("PROBLEMS", problems if problems else "none")

# ======== Рендеры ========
if App.GuiUp:
    import FreeCADGui as Gui
    for name, (_, col) in PARTS.items():
        vo = objs[name].ViewObject
        vo.ShapeColor = col
        vo.LineColor = (0.1, 0.1, 0.1)
    objs["K3_Glass"].ViewObject.Transparency = 60
    rd = os.path.join(OUT, "renders")
    os.makedirs(rd, exist_ok=True)
    v = Gui.activeDocument().activeView()
    v.setAnimationEnabled(False)

    def shot(fn, w=1400, h=1400):
        v.fitAll()
        v.saveImage(os.path.join(rd, fn), w, h, "White")

    def show(names):
        for n in PARTS:
            objs[n].ViewObject.Visibility = n in names

    allp = list(PARTS)
    show([n for n in allp if n != "Module"]); v.viewAxonometric(); shot(PFX + "iso.png")
    v.viewTop(); shot(PFX + "top.png")
    show(["K1_Bottom", "P1_Main", "P1_Parts", "Battery", "Speaker", "Cables", "Screws", "Magnets", "P3_Rear"])
    v.viewTop(); shot(PFX + "inside.png"); v.viewAxonometric(); shot(PFX + "inside_iso.png")
    show(["P1_Main", "P1_Parts"]); v.viewBottom(); shot(PFX + "p1_bottom.png")
    show([n for n in allp]); v.viewBottom(); shot(PFX + "back_module.png")
    v.viewRight(); shot(PFX + "side.png", 1800, 700)
    # задняя сторона: ячейки X1–X6 без модулей, с модулями, модули «на подлёте» снизу
    show([n for n in allp if n != "Module"]); v.viewBottom(); shot(PFX + "back_cells.png")
    show([n for n in allp]); v.viewBottom(); shot(PFX + "back_modules.png")
    objs["Module"].Placement.Base = App.Vector(0, 0, -14)
    show(["K1_Bottom", "Magnets", "P3_Rear", "Module"])
    v.setCameraOrientation(App.Rotation(App.Vector(1, 0, 0), 180).multiply(App.Rotation(0.424708, 0.17592, 0.339851, 0.820473)))
    shot(PFX + "back_modules_iso.png", 1400, 1600)
    objs["Module"].Placement.Base = App.Vector(0, 0, 0)
    # взрыв-схема
    import copy
    offs = {"K1_Bottom": 0, "Magnets": 0, "P3_Rear": 0, "Screws": -14, "Battery": 12, "Speaker": 12,
            "P1_Main": 24, "P1_Parts": 24, "Cables": 24, "P2_Keyboard": 40, "P2_Domes": 40, "Screen": 40,
            "ActiveArea": 70, "K2_Top": 70, "K4_Keycaps": 82, "K3_Glass": 82, "Module": -30}
    for n, dz in offs.items():
        objs[n].Placement.Base = App.Vector(0, 0, dz)
    show(allp); v.viewAxonometric(); shot(PFX + "exploded.png", 1400, 1800)
    print("RENDERED")
    Gui.getMainWindow().close()
