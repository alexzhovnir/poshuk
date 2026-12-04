#!/usr/bin/env python3
"""Імпорт трас Freerouting (.ses) у плату KiCad, перезаливання полігонів. Запуск: KiCad Python import_ses.py board.kicad_pcb route.ses"""
import sys
import pcbnew

brd, ses = sys.argv[1], sys.argv[2]
b = pcbnew.LoadBoard(brd)
ok = pcbnew.ImportSpecctraSES(b, ses)
pcbnew.ZONE_FILLER(b).Fill(b.Zones())
b.Save(brd)
print("import", ok, "tracks", len(b.GetTracks()))
