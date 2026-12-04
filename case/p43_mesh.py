# Сітки корпусу для 3D-сторінки: читає p43_case.FCStd, пише <P5_TMP>/mesh_<деталь>.json
# Запуск: P5_TMP=<тека> freecadcmd p43_mesh.py
import json
import os
import FreeCAD as App
import MeshPart

doc = App.openDocument(os.path.join(os.getcwd(), "p43_case.FCStd"))
for n in ("Bottom", "Top", "Caps", "CapsDark", "CapsRed", "LR", "LegD", "LegR", "LegW", "Switches", "Screen", "Cable", "Battery", "Feet", "Module", "Pins", "Badge", "LegL"):
    m = MeshPart.meshFromShape(Shape=doc.getObject(n).Shape.copy(True, False), LinearDeflection=0.04 if n[:3] == "Leg" else 0.03, AngularDeflection=0.35)
    p, f = m.Topology
    json.dump([[[round(c, 3) for c in v] for v in p], f], open(os.path.join(os.environ["P5_TMP"], "mesh_%s.json" % n), "w"))
    print(n, len(p), len(f))
