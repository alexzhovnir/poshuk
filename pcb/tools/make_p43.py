"""Пошук 4,3″: плата до 100×100 мм. ESP32-P4 або ESP32-S3 по центру, екран 800×480 через шлейф на 40 контактів, 60 клавіш, 12 ігрових кнопок,
картка, USB-C, живлення, два гнізда 2×10 під модулі ззаду.

Запуск (python із KiCad): make_p43.py            -> ../p43.kicad_pcb (P4); з BRD=p43s3 -> ../p43s3.kicad_pcb (S3)
Координати корпусу 110×153.5 мм: X праворуч, Y від користувача до екрана. Зверху клавіші, ігрові кнопки й діоди, решта знизу.
USB на нижньому краї по центру, картка й вимикач на правому боці. Шлейф екрана складено за екраном, він входить у роз’єм угорі плати."""
import csv
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import pcbnew
from kutil import mm, new_board, poly_rrect, draw_outline, Nets, lib_fp, text

BRD = os.environ.get("BRD", "p43")
S3 = BRD == "p43s3"
OUT = os.path.join(HERE, "..", BRD + ".kicad_pcb")
X0, X1, Y0, Y1 = 5.9, 105.8, 2.3, 101.0          # край плати в координатах моделі
ky = lambda y: 100.0 - y
b = new_board(2, 1.6)
net = Nets(b)
edge = poly_rrect(X0, ky(Y1), X1, ky(Y0), 1.0)
for y in (14.0, 72.4):                            # вирізи під стійки гвинтів праворуч
    edge.BooleanSubtract(poly_rrect(104.2, ky(y + 2.25), 110, ky(y - 2.25), 1.0))
draw_outline(b, edge)


def own_fp(ref, value, pads, box, x, y, rot=0, bottom=True, holes=(), name="P5"):
    """Посадкове місце за кресленням зі сторінки деталі на LCSC: pads = [(номер, x, y, ширина, висота, коло)]."""
    fp = pcbnew.FOOTPRINT(b)
    fp.SetReference(ref)
    fp.SetValue(value)
    fp.SetFPID(pcbnew.LIB_ID("poisk", name))
    fp.SetAttributes(pcbnew.FP_SMD)
    ls = pcbnew.LSET()
    for l in (pcbnew.F_Cu, pcbnew.F_Mask, pcbnew.F_Paste):
        ls.AddLayer(l)
    for num, px, py, w, h, nn in pads:
        p = pcbnew.PAD(fp)
        p.SetNumber(str(num))
        p.SetAttribute(pcbnew.PAD_ATTRIB_SMD)
        p.SetShape(pcbnew.PAD_SHAPE_RECT)
        p.SetSize(pcbnew.VECTOR2I(mm(w), mm(h)))
        p.SetLayerSet(ls)
        p.SetPosition(pcbnew.VECTOR2I(mm(px), mm(py)))
        if nn:
            p.SetNet(net(nn))
        fp.Add(p)
    for hx, hy, d in holes:
        p = pcbnew.PAD(fp)
        p.SetAttribute(pcbnew.PAD_ATTRIB_NPTH)
        p.SetShape(pcbnew.PAD_SHAPE_CIRCLE)
        p.SetSize(pcbnew.VECTOR2I(mm(d), mm(d)))
        p.SetDrillSize(pcbnew.VECTOR2I(mm(d), mm(d)))
        p.SetLayerSet(pcbnew.PAD.UnplatedHoleMask())
        p.SetPosition(pcbnew.VECTOR2I(mm(hx), mm(hy)))
        fp.Add(p)
    for layer, g in ((pcbnew.F_CrtYd, 0.0), (pcbnew.F_SilkS, 0.0)):
        s = pcbnew.PCB_SHAPE(fp)
        s.SetShape(pcbnew.SHAPE_T_RECT)
        s.SetLayer(layer)
        s.SetStart(pcbnew.VECTOR2I(mm(box[0]), mm(box[1])))
        s.SetEnd(pcbnew.VECTOR2I(mm(box[2]), mm(box[3])))
        s.SetWidth(mm(0.05 if layer == pcbnew.F_CrtYd else 0.12))
        fp.Add(s)
    m3 = {"KH-6X6X5H-STM": "Button_Switch_SMD.3dshapes/SW_SPST_B3S-1000", "AFC07-S40ECA-00": "Connector_FFC-FPC.3dshapes/Hirose_FH12-40S-0.5SH_1x40-1MP_P0.50mm_Horizontal",
          "TF-01A": "Connector_Card.3dshapes/microSD_HC_Hirose_DM3AT-SF-PEJM5"}.get(name)     # схожі моделі, лише для зображення
    if m3:
        m = pcbnew.FP_3DMODEL()
        m.m_Filename = "${KICAD10_3DMODEL_DIR}/" + m3 + ".step"
        fp.Models().push_back(m)
    b.Add(fp)
    fp.SetPosition(pcbnew.VECTOR2I(mm(x), mm(ky(y))))
    if bottom:
        fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
    fp.SetOrientationDegrees(rot)
    return fp


def lib(l, name, ref, value, x, y, pins, rot=0, bottom=True):
    fp = lib_fp(b, l, name, ref, value, x, ky(y), 0, bottom, pins, net)
    fp.SetOrientationDegrees(rot)
    return fp


cnt = {}


def two(kind, value, x, y, a, c, rot=0):
    """Резистор, конденсатор, індуктивність або діод на два виводи, знизу."""
    fps = {"R": ("Resistor_SMD", "R_0805_2012Metric_Pad1.20x1.40mm_HandSolder"), "C": ("Capacitor_SMD", "C_0805_2012Metric_Pad1.18x1.45mm_HandSolder"),
           "L": ("Inductor_SMD", "L_APV_ANR4020"), "D": ("Diode_SMD", "D_SMA"), "F": ("Fuse", "Fuse_1206_3216Metric"),
           "H": ("LED_SMD", "LED_0805_2012Metric"), "V": ("Diode_SMD", "D_SOD-123")}
    cnt[kind] = cnt.get(kind, 0) + 1
    pre = {"H": "LED", "V": "DV"}.get(kind, kind)
    return lib(*fps[kind], f"{pre}{cnt[kind]}", value, x, y, {"1": a, "2": c}, rot)


TS = ("Button_Switch_SMD", "SW_Push_1P1T_XKB_TS-1187A")                        # низька кнопка 5.1×5.1×1.5

# ---------- клавіатура 12×5, крок 8.2×9, і діоди зверху ----------
rows = [r for r in csv.reader(l for l in open(os.path.join(HERE, "../keys.csv"), encoding="utf8") if l[0] != "#")][1:]
for i, r in enumerate(rows):
    ro, co, leg = int(r[0]), int(r[1]), r[2]
    mr, mc = (ro, co) if co < 8 else (5 + ro // 2, co - 8 + 4 * (ro % 2))      # матриця 8×8 на 5 рядів по 12
    cx, cy, kn = 5.8 + (co + 0.5) * 8.2, 8 + (4.5 - ro) * 9, f"K{i + 1}"
    lib(*TS, f"SW{i + 1}", leg, cx, cy, {"1": f"ROW{mr}", "2": kn}, 0, False)
    lib("Diode_SMD", "D_SOD-123", f"D{i + 101}", "1N4148W", cx, cy + 4.5, {"1": f"COL{mc}", "2": kn}, 0, False)

# ---------- ігрові кнопки: ті самі 8 стовпців, ряди 7 і 8 ----------
for i, (leg, x, y, dx, dy, rot) in enumerate([
        ("UP", 20, 74, 14.9, 73.8, 90), ("DOWN", 20, 60, 14.9, 58.8, 90), ("LEFT", 12, 67, 12, 62.5, 0), ("RIGHT", 28, 67, 28, 62.5, 0),
        ("SELECT", 47.5, 67, 47.5, 62.5, 0), ("START", 62.5, 67, 62.5, 62.5, 0),
        ("X", 90, 73.6, 95.1, 73.8, 90), ("B", 90, 60.4, 95.1, 58.6, 90), ("Y", 82, 67, 82, 62.5, 0), ("A", 98, 67, 98, 62.5, 0)]):
    ro, co = (8, i) if i < 8 else (7, i - 2)
    lib(*TS, f"SW{i + 61}", leg, x, y, {"1": f"ROW{ro}", "2": "K_" + leg}, 0, False)
    lib("Diode_SMD", "D_SOD-123", f"D{i + 161}", "1N4148W", dx, dy, {"1": f"COL{co}", "2": "K_" + leg}, rot, False)
for i, (leg, x) in enumerate([("L", 22.5), ("R", 87.5)]):                      # знизу, під вказівні пальці
    lib(*TS, f"SW{i + 71}", leg, x, 64.0, {"1": "ROW7", "2": "K_" + leg})
    two("V", "1N4148W", x, 85.5, f"COL{4 + i}", "K_" + leg)

# ---------- процесор по центру ----------
EX, EY = 55.0, 46.0
LCD = ["R3", "R4", "R5", "R6", "R7", "G2", "G3", "G4", "G5", "G6", "G7", "B3", "B4", "B5", "B6", "B7", "PCLK", "HS", "VS", "DE"]
if S3:                                                                                                      # ESP32-S3-WROOM-1U: антена на дроті, як у P4
    pins = {"1": "GND", "2": "3V3", "3": "EN", "4": "SD_CS", "5": "SPI_MOSI", "6": "SPI_SCK", "7": "SPI_MISO", "8": "MOD_IRQ", "13": "USB_DN", "14": "USB_DP", "16": "SND",
            "26": "BL_PWM", "36": "I2C_SCL", "37": "MOD_CS", "38": "I2C_SDA", "39": "VBAT_ADC", "40": "GND", "41": "GND"}
    for p, q in zip([9, 10, 11, 12, 15, 17, 18, 19, 20, 21, 22, 23, 24, 25, 27, 31, 32, 33, 34, 35], LCD[::-1]):  # за годинниковою стрілкою, без перетинів
        pins[str(p)] = "LCD_" + q
    BOOT = pins["27"]                                                                                       # IO0: низький рівень під час увімкнення = прошивання
    esp = lib("RF_Module", "ESP32-S3-WROOM-1U", "U1", "ESP32-S3-WROOM-1U-N16R8", EX, EY, pins, 0)
    for p in list(esp.Pads()):
        if p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH:                                                       # отвори під модулем потрапляють у кнопки зверху
            esp.Remove(p)
else:                                                                                                       # Guition JC-ESP32P4-M3-C6: 27 × 27 мм, 80 контактів із кроком 1.27 по краях. Виводи й розміри з файлів виробника
    pins = {n: "GND" for n in (1, 3, 7, 25, 32, 41, 44, 79, 80)}
    pins.update({77: "3V3", 78: "3V3", 75: "EN", 74: "C6_EN", 58: "VO4", 42: "USB_DN", 43: "USB_DP", 16: "C6_RX", 17: "C6_TX", 18: "C6_BOOT"})
    pins.update(dict(zip([n for n in range(47, 68) if n != 58], ["LCD_" + x for x in LCD])))                     # зліва направо, без перетинів
    pins.update({68 + k: f"IO{k}" for k in range(6)})                                                           # GPIO48-53
    pins.update({76: "CS2", 4: "IO6", 5: "IO7", 6: "IO8", 8: "IO9", 9: "IO10", 11: "IO11", 12: "MOD_CS", 13: "SPI_SCK", 14: "SPI_MOSI", 15: "SPI_MISO", 19: "SD_CS", 20: "MOD_IRQ",
                 21: "VBAT_ADC", 22: "I2C_SDA", 23: "I2C_SCL", 24: "BL_PWM", 45: "ROW8", 46: "SND"})             # 2 = антена, 10 зайнято зв’язком з ESP32-C6
    BOOT = pins[54]                                                                                             # GPIO35: низький рівень під час увімкнення = прошивання
    pp = []
    for n in range(1, 81):                                                                                      # майданчик 2 мм: 1.4 мм зовні, зручно паяти
        k = (n - 1) % 20
        x, y, w, h = ((-13.9, -12.1 + 1.27 * k, 2, .75), (-12.09 + 1.27 * k, 13.9, .75, 2), (13.9, 12.09 - 1.27 * k, 2, .75), (12.07 - 1.27 * k, -13.9, .75, 2))[(n - 1) // 20]
        pp.append((n, x, y, w, h, pins.get(n)))
    own_fp("U1", "JC-ESP32P4-M3-C6", pp, (-13.5, -13.5, 13.5, 13.5), EX, EY, 0, name="JC-ESP32P4-M3")

# ---------- екран: AFC07-S40ECA-00, контакти зверху. Креслення продавця: центр хвоста 28.6 мм від лівого краю екрана, контакт 1 ліворуч,
# метал спереду. Після двох згинів метал знову дивиться вгору, а контакт 1 шлейфа потрапляє на майданчик 40 ----------
fpc = {1: "BL_K", 2: "BL_A", 3: "GND", 4: "3V3", 29: "GND", 30: "LCD_PCLK", 31: "DISP", 32: "LCD_HS", 33: "LCD_VS", 34: "LCD_DE", 36: "GND"}
for k in range(8):
    for base, c, lo in ((5, "R", 3), (13, "G", 2), (21, "B", 3)):
        fpc[base + k] = f"LCD_{c}{k}" if k >= lo else "GND"
J = [(n, -9.75 + 0.5 * (n - 1), -1.32, 0.3, 1.2, fpc.get(41 - n)) for n in range(1, 41)] + [(41, 11.35, 1.32, 2.2, 3.3, "GND"), (42, -11.35, 1.32, 2.2, 3.3, "GND")]
own_fp("J1", "AFC07-S40ECA-00", J, (-13.1, -2.1, 13.1, 4.4), 30.9, 95.8, 180, False, name="AFC07-S40ECA-00")
two("R", "10k", 47.0, 93.5, "DISP", "3V3")

# ---------- USB-C, картка, вимикач ----------
sd = {2: "SD_CS", 3: "SPI_MOSI", 4: "3V3", 5: "SPI_SCK", 6: "GND", 7: "SPI_MISO"}
S = [(n, 2.24 - 1.1 * (n - 1), -5.28, 0.6, 1.3, sd.get(n)) for n in range(1, 10)]
S += [(10, -7.76, -4.42, 1.2, 1.4, "GND"), (13, 6.92, -4.42, 1.2, 1.4, "GND"), (12, 7.76, 5.28, 1.2, 2.0, "GND"), (11, -7.76, 5.28, 1.2, 2.0, "GND")]
own_fp("J2", "TF-01A", S, (-8.5, -6.1, 8.2, 9.4), X1 - 7.0, 42.5, 270, holes=[(-4.95, 5.57, 1.0), (3.05, 5.57, 1.0)], name="TF-01A")
two("R", "10k", 88.5, 46.0, "SD_CS", "3V3")
two("R", "10k", 88.5, 43.4, "SPI_MISO", "3V3")
two("C", "10u", 88.5, 40.8, "3V3", "GND")
usb = {"A1": "GND", "A12": "GND", "B1": "GND", "B12": "GND", "A4": "VBUS", "A9": "VBUS", "B4": "VBUS", "B9": "VBUS",
       "A5": "CC1", "B5": "CC2", "A6": "USB_DP", "B6": "USB_DP", "A7": "USB_DN", "B7": "USB_DN", "SH": "GND"}
lib("Connector_USB", "USB_C_Receptacle_HRO_TYPE-C-31-M-12", "J3", "TYPE-C-31-M-12", 55.0, Y0 + 2.75, usb, 180)
two("R", "5.1k", 47.6, 10.0, "CC1", "GND", 90)
two("R", "5.1k", 62.4, 10.5, "CC2", "GND", 90)
lib("Button_Switch_SMD", "SW_SPDT_Shouhan_MSK12C02", "S1", "MSK12C02", X1 - 2.0, 26.0, {"1": "PWR_G", "2": "GND", "SH": "GND"}, 270)
two("H", "заряд", 66.5, 4.5, "CHRG", "LED_A")
two("R", "1k", 66.5, 7.4, "LED_A", "VBUS")

# ---------- живлення ----------
lib("Package_SO", "SOIC-8-1EP_3.9x4.9mm_P1.27mm_EP2.41x3.3mm", "U2", "TP4056-42-ESOP8", 75.0, 11.0,
    {"1": "GND", "2": "PROG", "3": "GND", "4": "VBUS", "5": "VBAT", "7": "CHRG", "8": "VBUS", "9": "GND"}, 0)
two("R", "2k", 83.5, 13.5, "PROG", "GND")
two("C", "10u", 83.5, 11.0, "VBUS", "GND")
two("C", "10u", 83.5, 8.5, "VBAT", "GND")
two("D", "SS34", 76.0, 18.5, "VRAW", "VBUS")
two("R", "10k", 67.5, 14.5, "VBUS", "GND")
lib("Package_TO_SOT_SMD", "SOT-23", "Q1", "AO3401A", 67.5, 18.0, {"1": "VBUS", "2": "VRAW", "3": "VBAT"}, 0)
lib("Package_TO_SOT_SMD", "SOT-23", "Q2", "AO3401A", 67.5, 23.0, {"1": "PWR_G", "2": "VRAW", "3": "VSYS"}, 0)
two("R", "100k", 67.5, 26.5, "PWR_G", "VRAW")
lib("Package_TO_SOT_SMD", "SOT-23-5", "U3", "TLV62569DBVR", 78.0, 45.5, {"1": "VSYS", "2": "GND", "3": "SW33", "4": "VSYS", "5": "FB33"}, 180)
two("L", "2.2u", 84.0, 45.5, "SW33", "3V3")
two("C", "22u", 84.0, 49.2, "3V3", "GND")
two("C", "10u", 78.0, 41.7, "VSYS", "GND")
two("R", "453k", 78.0, 49.2, "FB33", "3V3")
two("R", "100k", 78.0, 51.8, "FB33", "GND")
lib("Connector_Molex", "Molex_PicoBlade_53261-0271_1x02-1MP_P1.25mm_Horizontal", "J4", "MX1.25 2P", 62.0, 96.6, {"1": "VBAT", "2": "GND", "MP": "GND"}, 0)
own_fp("BT1", "LiPo", [(1, -2.0, 0, 2.5, 2.5, "VBAT"), (2, 2.0, 0, 2.5, 2.5, "GND")], (-3.5, -1.5, 3.5, 1.5), 73.0, 97.5, 0, name="BatteryPads")

# ---------- підсвітка: TPS61165, 20 мА через 10 Ом ----------
lib("Package_TO_SOT_SMD", "SOT-23-6", "U4", "TPS61165DBVR", 54.5, 86.0,
    {"1": "VSYS", "2": "BL_PWM", "3": "BL_SW", "4": "GND", "5": "BL_COMP", "6": "BL_K"}, 180)
two("L", "10u", 60.8, 86.0, "BL_SW", "VSYS")
two("D", "SS16", 56.5, 81.0, "BL_A", "BL_SW")
two("C", "1u 50V", 51.2, 82.4, "BL_A", "GND", 90)
two("R", "10", 54.5, 90.4, "BL_K", "GND")
two("C", "220n", 50.9, 86.6, "BL_COMP", "GND", 90)
two("C", "10u", 59.0, 90.4, "VSYS", "GND")
two("R", "100k", 56.0, 77.0, "BL_PWM", "GND")

# ---------- обв’язка процесора ----------
if S3:
    two("C", "100n", 42.0, 38.2, "3V3", "GND")
    two("C", "22u", 42.0, 35.6, "3V3", "GND")
    two("R", "10k", 42.0, 40.8, "3V3", "EN")
    two("C", "1u", 42.0, 43.4, "EN", "GND")
    two("R", "10k", 68.0, 54.5, BOOT, "3V3", 90)
    two("R", "470", 70.5, 54.5, BOOT, "BOOT", 90)
else:
    two("C", "100n", 64.8, 63.6, "3V3", "GND")
    two("C", "22u", 64.8, 66.2, "3V3", "GND")
    two("C", "10u", 36.5, 55.0, "VO4", "GND", 90)
    two("R", "10k", 59.0, 63.6, "3V3", "EN")
    two("C", "1u", 59.0, 66.2, "EN", "GND")
    two("R", "10k", 53.2, 63.6, "3V3", "C6_EN")
    two("C", "1u", 53.2, 66.2, "C6_EN", "GND")
    two("R", "10k", 73.5, 39.5, "C6_BOOT", "3V3", 90)
    two("R", "10k", 36.5, 48.0, BOOT, "3V3", 90)
    two("R", "470", 34.0, 48.0, BOOT, "BOOT", 90)
    two("R", "10k", 36.5, 43.0, pins[55], "3V3", 90)                                     # GPIO36: високий рівень під час прошивання
two("R", "220k", 73.5, 35.0, "VBAT", "VBAT_ADC", 90)
two("R", "220k", 71.0, 30.2, "VBAT_ADC", "GND")
two("C", "100n", 65.4, 29.2, "VBAT_ADC", "GND")
if not S3:
    for i, n in enumerate(("C6_RX", "C6_TX", "C6_BOOT", "GND")):                                                # прошивання ESP32-C6, якщо знадобиться
        own_fp(f"TP{i + 1}", n, [(1, 0, 0, 1.5, 1.5, n)], (-.9, -.9, .9, .9), 77.0 + 2.5 * i, 29.0, 0, name="TestPad")
for ref, y, n in (("S2", 23.0, "BOOT"), ("S3", 30.0, "EN")):
    lib(*TS, ref, "BOOT" if n == "BOOT" else "RESET", 14.5, y, {"1": n, "2": "GND"}, 0)

# ---------- звук ----------
own_fp("BZ1", "MLT-8530", [(1, -3.6, 3.6, 2.4, 2.4, "3V3"), (2, 3.6, 3.6, 2.4, 2.4, "BZ"), (3, 3.6, -3.6, 2.4, 2.4, None), (4, -3.6, -3.6, 2.4, 2.4, None)],
       (-5.0, -5.0, 5.0, 5.0), 95.5, 26.5, 0, name="MLT-8530")             # справа, дзеркально до BOOT і RESET (x 14,5)
lib("Package_TO_SOT_SMD", "SOT-23", "Q3", "MMBT3904", 86.8, 21.0, {"1": "SND_B", "2": "GND", "3": "BZ"}, 0)
two("R", "1k", 87.0, 24.6, "SND", "SND_B")
two("R", "10k", 87.0, 27.0, "SND", "GND")
two("V", "1N4148W", 87.4, 31.6, "3V3", "BZ")

# ---------- один XL9555: стовпці й ряди клавіатури, 0x20 ----------
xp = {"2": "GND", "3": "GND", "21": "GND", "12": "GND", "24": "3V3", "22": "I2C_SCL", "23": "I2C_SDA"}
for k in range(8):
    xp[str(4 + k)], xp[str(13 + k)] = f"COL{k}", f"ROW{k}"
lib("Package_SO", "SOIC-24W_7.5x15.4mm_P1.27mm", "U5", "XL9555D", 55.0, 20.5, xp, 90)
two("C", "100n", 44.5, 18.5, "3V3", "GND", 90)
if S3:                                                                                                      # у S3 мало виводів: ряд 8, CS2 та IO модулів на другому XL9555, 0x21
    xp = {"1": "MOD_IRQ", "2": "GND", "3": "GND", "21": "3V3", "12": "GND", "24": "3V3", "22": "I2C_SCL", "23": "I2C_SDA"}
    for k, n in enumerate([f"IO{k}" for k in range(6)] + ["CS2", "ROW8"] + [f"IO{k}" for k in range(6, 12)]):
        xp[str(4 + k + (k > 7))] = n
    lib("Package_SO", "SOIC-24W_7.5x15.4mm_P1.27mm", "U6", "XL9555D", 64.0, 67.0, xp, 90)
    two("C", "100n", 74.8, 67.0, "3V3", "GND", 90)
two("R", "4.7k", 42.0, 18.5, "I2C_SDA", "3V3", 90)
two("R", "4.7k", 39.5, 18.5, "I2C_SCL", "3V3", 90)

# ---------- два гнізда 2×10 під модулі ззаду ----------
two("F", "PTC 1A", 73.0, 88.0, "VSYS", "VMOD")
two("F", "PTC 0.5A", 79.5, 88.0, "VBUS", "5V")
two("R", "10k", 83.5, 57.0, "MOD_IRQ", "3V3")
two("R", "10k", 77.5, 57.0, "MOD_CS", "3V3")
two("R", "10k", *((77.5, 59.6) if S3 else (47.4, 63.6)), "CS2", "3V3")
for ref, x, cs, io in (("X1", 19.3, "CS2", 0), ("X2", 90.7, "MOD_CS", 6)):
    head = ["VMOD", "3V3", "5V", "GND", "GND", "I2C_SDA", "I2C_SCL", "SPI_SCK", "SPI_MOSI", "SPI_MISO", cs, "MOD_IRQ"] + [f"IO{io + k}" for k in range(6)] + [None, None]
    h = lib("Connector_PinSocket_2.54mm", "PinSocket_2x10_P2.54mm_Vertical", ref, "2x10 2.54 H5.0", 0, 0, {str(i + 1): n for i, n in enumerate(head) if n}, 90)
    px, py = [p.GetPosition().x for p in h.Pads()], [p.GetPosition().y for p in h.Pads()]
    h.Move(pcbnew.VECTOR2I(mm(x) - (min(px) + max(px)) // 2, mm(ky(79.2)) - (min(py) + max(py)) // 2))

# ---------- земля з двох боків ----------
for layer in (pcbnew.F_Cu, pcbnew.B_Cu):
    z = pcbnew.ZONE(b)
    z.SetLayer(layer)
    z.SetNet(net("GND"))
    z.SetLocalClearance(mm(0.2))
    z.SetMinThickness(mm(0.2))
    z.SetThermalReliefGap(mm(0.2))
    z.SetThermalReliefSpokeWidth(mm(0.3))
    o = z.Outline()
    o.NewOutline()
    for x, y in ((X0 + 0.4, Y0 + 0.4), (X1 - 0.4, Y0 + 0.4), (X1 - 0.4, Y1 - 0.4), (X0 + 0.4, Y1 - 0.4)):
        o.Append(mm(x), mm(ky(y)))
    b.Add(z)

text(b, "+", 76.6, ky(97.5), 1.4, pcbnew.B_SilkS)
text(b, "-", 69.4, ky(97.5), 1.4, pcbnew.B_SilkS)
text(b, "POSHUK 4.3 %s  v0.5" % ("S3" if S3 else "P4"), 40.0, ky(74.0), 1.6, pcbnew.B_SilkS)
text(b, "ON", 99.0, ky(22.0), 0.8, pcbnew.B_SilkS)

for fp in b.GetFootprints():
    fp.Value().SetVisible(False)
    if fp.GetLayer() == pcbnew.F_Cu:
        fp.Reference().SetVisible(False)
    for t in (fp.Reference(),):
        t.SetTextSize(pcbnew.VECTOR2I(mm(0.8), mm(0.8)))
        t.SetTextThickness(mm(0.12))
for ref, num in (("J3", "SH"), ("U3", "2"), ("U4", "4"), ("U2", "3"), ("X1", "4"), ("X2", "4")):          # земля без тонких перемичок
    for p in b.FindFootprintByReference(ref).Pads():
        if p.GetNumber() == num:
            p.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
b.Save(OUT)
print("saved", len(list(b.GetFootprints())), "parts,", b.GetNetCount(), "nets")
