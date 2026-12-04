#!/bin/sh
# Падіння напруги на доріжках живлення й землі.
cd "$(dirname "$0")"
V=U1.77 G=U1.79; [ "$BRD" = p43s3 ] && V=U1.2 G=U1.40
python3 ./ir.py ../${BRD:-p43}.kicad_pcb "VBUS J3.A4 U2.4 0.6" "VBUS J3.A4 D1.2 1" "VBAT J4.1 Q1.3 1" "VBAT U2.5 J4.1 0.6" "VRAW Q1.2 Q2.2 1" \
 "VSYS Q2.3 U3.4 0.8" "VSYS Q2.3 L2.2 0.3" "VSYS Q2.3 F1.1 0.5" "VMOD F1.2 X1.1 0.5" "VMOD F1.2 X2.1 0.5" "3V3 L1.2 $V 0.8" "3V3 L1.2 J1.37 0.1" "3V3 L1.2 J2.4 0.2" "3V3 L1.2 X1.2 0.3" "3V3 L1.2 X2.2 0.3" \
 "GND U3.2 J4.2 1" "GND $G U3.2 0.8" "GND U2.3 J3.A1 0.6" "GND J3.A1 J4.2 0.6" "GND J2.6 U3.2 0.2" "GND J1.38 U3.2 0.1" "GND U4.4 U3.2 0.3" "GND X1.4 U3.2 0.5" "GND X2.4 U3.2 0.5" "GND U5.12 U3.2 0.1"
