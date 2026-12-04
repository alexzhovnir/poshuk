#!/bin/sh
# Збирає ../docs/3d/index.html. Потрібні FreeCAD, KiCad, python3 з numpy і Pillow. Шлях до програм: APPS=/Applications
set -e
cd "$(dirname "$0")"
A=${APPS:-/Volumes/FHQM/Applications}
export P5_TMP=$(mktemp -d) LC_ALL=en_US.UTF-8 PYTHONUTF8=1
K=$A/KiCad/KiCad.app/Contents/MacOS/kicad-cli
"$(find "$A/FreeCAD.app" -iname freecadcmd | head -1)" p43_mesh.py >/dev/null 2>&1
for v in p4 s3; do
PCB=../pcb/p43.kicad_pcb
[ $v = p4 ] || PCB=../pcb/p43s3.kicad_pcb
"$K" pcb export glb --subst-models --no-board-body -f -o "$P5_TMP/${v}_parts.glb" $PCB >/dev/null 2>&1
python3 - $PCB "$P5_TMP/bare.kicad_pcb" <<'P'
import re, sys
s = open(sys.argv[1], encoding="utf8").read()
# плата без 3D-моделей деталей: потрібні лише доріжки
s = re.sub(r'\(model "[^"]*"(?:[^()]|\((?:[^()]|\([^()]*\))*\))*\)', "", s)
open(sys.argv[2], "w", encoding="utf8").write(s)
P
for s in top bottom; do
  "$K" pcb render --side $s -w 2400 --height 2400 --background transparent --use-board-stackup-colors -o "$P5_TMP/${v}_$s.png" "$P5_TMP/bare.kicad_pcb" >/dev/null 2>&1
done
done
python3 -c "
import os
from PIL import Image
for s in ('p4_top', 'p4_bottom', 's3_top', 's3_bottom'):
    i = Image.open(os.environ['P5_TMP'] + '/%s.png' % s)
    i.crop(i.getchannel('A').getbbox()).convert('RGB').resize((1600, 1581)).save(os.environ['P5_TMP'] + '/%s.jpg' % s, quality=80)"
python3 p43_page.py
