#!/bin/sh
# Зібрати плату й показати порушення правил.
cd "$(dirname "$0")"
A=/Volumes/FHQM/Applications/KiCad/KiCad.app/Contents
[ "$1" = nobuild ] || $A/Frameworks/Python.framework/Versions/Current/bin/python3 make_p43.py 2>/dev/null
$A/MacOS/kicad-cli pcb drc --format json --severity-all -o "${TMPDIR:-/tmp}/p43drc.json" ../${BRD:-p43}.kicad_pcb >/dev/null 2>&1
python3 - "${TMPDIR:-/tmp}/p43drc.json" <<'P'
import json,collections,sys
d=json.load(open(sys.argv[1])); print(dict(collections.Counter(v['type'] for v in d['violations'])),'unconnected',len(d['unconnected_items']))
for v in d['violations'][:60]:
    print(v['severity'][:4],v['type'],' | '.join(i['description'][:60]+' @%.1f,%.1f'%(i['pos']['x'],100-i['pos']['y']) for i in v['items']))
for v in d['unconnected_items'][:int(len(d['unconnected_items'])<30)*30]:
    print('OPEN',' | '.join(i['description'][:60]+' @%.1f,%.1f'%(i['pos']['x'],100-i['pos']['y']) for i in v['items']))
P
