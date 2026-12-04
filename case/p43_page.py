# Збирає сторінку ../docs/3d/index.html з p43_page.html, сіток корпусу, деталей плати, кошторису й зображень плати.
# Запуск: P5_TMP=<тека з mesh_*.json і для кожної плати p4_, s3_: parts.glb, top.jpg, bottom.jpg> python3 p43_page.py   (як їх отримати: p43_page.sh)
import base64
import csv
import gzip
import json
import os
import struct
import zlib
import numpy as np

H, T = os.path.dirname(os.path.abspath(__file__)), os.environ["P5_TMP"]
R = os.path.join(H, "..")
load = lambda p: json.load(open(p, encoding="utf8"))
blob, geo = bytearray(), {}


def add(name, p, n, c, f):
    """p мм, n нормалі, c колір на вершину (або None), f трійки індексів"""
    a = np.hstack([np.round(p * 200), np.round(n * 127)] + ([c] if c is not None else [])).astype(np.int32)
    u, inv = np.unique(a, axis=0, return_inverse=True)
    inv = np.asarray(inv).reshape(-1)[f.reshape(-1)]
    geo[name] = [len(blob), len(u), len(inv), int(c is not None)]
    for arr, t in ((u[:, :3], "<i2"), (u[:, 3:6], "i1"), (u[:, 6:9], "u1"), (inv, "<u4")):
        blob.extend(arr.astype(t).tobytes())
        blob.extend(b"\0" * (-len(blob) % 4))


# ---------- корпус: гострі ребра гострі, заокруглення гладкі ----------
for n in ("Bottom", "Top", "Caps", "CapsDark", "CapsRed", "LR", "LegD", "LegR", "LegW", "Switches", "Screen", "Cable", "Battery", "Feet", "Module", "Pins", "Badge", "LegL"):
    p, f = load(T + "/mesh_%s.json" % n)
    p, f = np.array(p, float), np.array(f, int)
    w = np.cross(p[f[:, 1]] - p[f[:, 0]], p[f[:, 2]] - p[f[:, 0]])
    if n[:3] == "Leg":
        fl = w[:, 2] < 0
        f[fl], w = f[fl][:, ::-1], np.abs(w)
    un = w / np.maximum(np.linalg.norm(w, axis=1), 1e-12)[:, None]
    at = [[] for _ in p]
    for i, t in enumerate(f):
        for v in t:
            at[v].append(i)
    N = np.zeros((len(f), 3, 3))
    for i, t in enumerate(f):
        for k, v in enumerate(t):
            q = at[v]
            s = w[q][un[q] @ un[i] > 0.82].sum(0)
            N[i, k] = s / max(np.linalg.norm(s), 1e-12)
    add(n, p[f].reshape(-1, 3), N.reshape(-1, 3), None, np.arange(3 * len(f)).reshape(-1, 3))

# ---------- деталі плати з KiCad ----------
DT = {5126: ("<f4", 4), 5125: ("<u4", 4), 5123: ("<u2", 2)}


def acc(i):
    a = J["accessors"][i]
    v = J["bufferViews"][a["bufferView"]]
    t, s = DT[a["componentType"]]
    k = 3 if a["type"] == "VEC3" else 1
    o = v.get("byteOffset", 0) + a.get("byteOffset", 0)
    st = v.get("byteStride", s * k)
    assert st == s * k
    return np.frombuffer(B, t, a["count"] * k, o).reshape(-1, k)


def mat(nd):
    m = np.eye(4)
    if "matrix" in nd:
        return np.array(nd["matrix"]).reshape(4, 4).T
    x, y, z, w = nd.get("rotation", [0, 0, 0, 1])
    m[:3, :3] = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)], [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                 [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
    m[:3, :3] = m[:3, :3] * np.array(nd.get("scale", [1, 1, 1]))
    m[:3, 3] = nd.get("translation", [0, 0, 0])
    return m


def gather(i, m, out):
    nd = J["nodes"][i]
    if "mesh" in nd:
        for pr in J["meshes"][nd["mesh"]]["primitives"]:
            if pr.get("mode", 4) == 4:
                q, n = acc(pr["attributes"]["POSITION"]), acc(pr["attributes"]["NORMAL"])
                col = np.array(J["materials"][pr["material"]]["pbrMetallicRoughness"].get("baseColorFactor", [1, 1, 1, 1])[:3])
                out.append((q @ m[:3, :3].T + m[:3, 3], n @ m[:3, :3].T, np.tile(np.round(np.clip(col, 0, 1) * 255), (len(q), 1)), acc(pr["indices"]).reshape(-1, 3)))
    for c in nd.get("children", []):
        gather(c, m @ mat(J["nodes"][c]), out)


C = np.array([[1000, 0, 0, 0], [0, 0, -1000, 100], [0, 1000, 0, 5], [0, 0, 0, 1.0]])       # KiCad (м, Y угору) -> корпус (мм, Z угору)
S = np.diag([0.001, 0.001, 0.001, 1])
seen, brd = {}, {}
for ver, pj in (("p4", "parts"), ("s3", "parts_s3")):
    b = open(T + "/%s_parts.glb" % ver, "rb").read()
    L = struct.unpack("<I", b[12:16])[0]
    J, B = json.loads(b[20:20 + L]), b[28 + L:]
    P = {p["ref"]: p for p in load(H + "/../pcb/%s.json" % pj)}
    inst = []
    for i, nd in enumerate(J["nodes"]):
        if nd.get("name") in P and nd.get("children"):
            key = ver + J["nodes"][nd["children"][0]]["name"]
            if key not in seen:
                o, k, f = [], 0, []
                gather(i, np.eye(4), o)
                for q in o:
                    f.append(q[3] + k)
                    k += len(q[0])
                q0 = np.vstack([q[0] for q in o]) * 1000
                seen[key] = "c%x" % zlib.crc32(np.round(q0, 2).tobytes())           # однакові деталі двох плат зберігаються один раз
                if seen[key] not in geo:
                    nn = np.vstack([q[1] for q in o])
                    add(seen[key], q0, nn / np.maximum(np.linalg.norm(nn, axis=1), 1e-9)[:, None], np.vstack([q[2] for q in o]), np.vstack(f))
            inst.append([nd["name"], seen[key], [round(float(v), 4) for v in (C @ mat(nd) @ S).T.reshape(-1)]])
    brd[ver] = {"inst": inst, "parts": [[p["ref"], [round(v, 2) for v in p["body"]]] for p in P.values() if p["bottom"]]}

rows = [r for r in csv.reader(l for l in open(H + "/../pcb/keys.csv", encoding="utf8") if l[0] != "#")][1:]
keys = [[r[2], round(5.8 + (int(r[1]) + 0.5) * 8.2, 2), 8 + (4.5 - int(r[0])) * 9] for r in rows]
b64 = lambda x: base64.b64encode(x).decode()
data = {"geo": geo, "brd": brd, "keys": keys,
        "bom": load(R + "/docs/bom.json")}
page = open(H + "/p43_page.html", encoding="utf8").read()
page = page.replace("/*DATA*/null", json.dumps(data, ensure_ascii=False, separators=(",", ":"))).replace("@@MESH@@", b64(gzip.compress(bytes(blob), 9)))
for s in ("p4_top", "p4_bottom", "s3_top", "s3_bottom"):
    page = page.replace("@@%s@@" % s.upper(), "data:image/jpeg;base64," + b64(open(T + "/%s.jpg" % s, "rb").read()))
open(R + "/docs/3d/index.html", "w", encoding="utf8").write(page)
print("index.html %.1f МБ, сітка %.1f МБ, деталей %d" % (len(page) / 1e6, len(blob) / 1e6, sum(len(v["inst"]) for v in brd.values())))
