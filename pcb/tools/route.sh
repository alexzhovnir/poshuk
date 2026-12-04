#!/bin/sh
# Розвести плату: route.sh <тека для тимчасових файлів> [кількість проходів]
cd "$(dirname "$0")"
A=/Volumes/FHQM/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/Current/bin/python3
$A -c "import pcbnew; b=pcbnew.LoadBoard('../${BRD:-p43}.kicad_pcb'); [b.Remove(z) for z in list(b.Zones()) if not z.GetIsRuleArea()]; pcbnew.ExportSpecctraDSN(b,'$1/p43.dsn')" 2>/dev/null
rm -f "$1/p43.ses"
java -Djava.awt.headless=true -jar /Volumes/FHQM/Applications/freerouting/freerouting-2.6.0.jar -de "$1/p43.dsn" -do "$1/p43.ses" -mp ${2:-40} -mt 0 > "$1/route.log" 2>&1
$A ./import_ses.py ../${BRD:-p43}.kicad_pcb "$1/p43.ses" 2>/dev/null
$A ./fatten.py ../${BRD:-p43}.kicad_pcb VBUS,VBAT,VRAW,VSYS,VMOD,3V3,5V,SW33,BL_SW,BL_A
