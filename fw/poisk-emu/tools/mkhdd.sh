#!/bin/sh
# Build a bootable B942 hard disk image (MS-DOS 6.20 + Norton Commander)
# inside the emulator, the same way you would on a real Poisk:
#   1. boot MS-DOS from the B504 floppy with the B942 attached;
#   2. FDISK /MBR   (boot code into the MBR; the partition table stays);
#   3. SYS C:       (boot sector, IO.SYS, MSDOS.SYS, COMMAND.COM);
#   4. write AUTOEXEC.BAT and CONFIG.SYS onto C:.
# Source: dos_nc.img (602 x 4 x 17, one FAT16 partition, NC files, no boot
# code) and system_dos720.img from the koshovyi Poisk1 data folder.
# The source images are only read; the result is a new file.
#
# Usage: tools/mkhdd.sh [OUT.img]        (default build/hdd_dos.img)
#   POISK_DATA = folder with fdd/, hdd/, fdd_disk/, hdd_disk/
set -e
cd "$(dirname "$0")/.."
D=${POISK_DATA:-../../../poisk-1/archive/refs/koshovyi_Poisk1/Data}
OUT=${1:-build/hdd_dos.img}
EMU=build/poisk-headless
FDC="$D/fdd/FDD ADD BIOS v4.11.bin"
HDC="$D/hdd/HDD BIOS Version 1.7 Kovalenko 1992.BIN"
for f in "$EMU" "$FDC" "$HDC" "$D/fdd_disk/system_dos720.img" "$D/hdd_disk/dos_nc.img"; do
    [ -f "$f" ] || { echo "missing: $f (run make, or set POISK_DATA)" >&2; exit 1; }
done
mkdir -p "$(dirname "$OUT")"
TMPA=$(mktemp "${TMPDIR:-/tmp}/poisk-a.XXXXXX")
trap 'rm -f "$TMPA"' EXIT
cp "$D/fdd_disk/system_dos720.img" "$TMPA"
cp "$D/hdd_disk/dos_nc.img" "$OUT"

# Floppy DOS starts NC; F10 + Enter quit it at about frame 1700.
dos() {
    "$EMU" --speed 0 --ram 640 --fdc-rom "$FDC" --fdd0 "$TMPA" \
        --hdc-rom "$HDC" --hdd "$OUT" --key 1600:44 --key 1700:1C \
        --type-at 1900 --text "$@"
}
step() { # step NAME EXPECT FRAMES TEXT
    if dos --frames "$3" --type "$4" | grep -q "$2"; then echo "ok   $1"
    else echo "FAIL $1" >&2; exit 1; fi
}
step "FDISK /MBR" 'A:\\>FDISK /MBR' 2600 'FDISK /MBR\n'
step "SYS C:" 'System transferred' 3400 'SYS C:\n'
step "AUTOEXEC.BAT, CONFIG.SYS" 'BUFFERS=10' 8000 \
'ECHO @ECHO OFF>C:\\AUTOEXEC.BAT\nECHO PROMPT $P$G>>C:\\AUTOEXEC.BAT\nECHO PATH C:\\>>C:\\AUTOEXEC.BAT\nECHO VER>>C:\\AUTOEXEC.BAT\nECHO NCS>>C:\\AUTOEXEC.BAT\nECHO FILES=20>C:\\CONFIG.SYS\nECHO BUFFERS=10>>C:\\CONFIG.SYS\nTYPE C:\\CONFIG.SYS\n'

# Check: boot from C: with no floppy controller at all.
if "$EMU" --speed 0 --ram 640 --hdc-rom "$HDC" --hdd "$OUT" --frames 1500 \
     --key 900:44 --key 1000:1C --type 'DIR\n' --type-at 1150 --text | grep -q 'C:\\>DIR'; then
    echo "ok   boots from C:  ->  $OUT"
else
    echo "FAIL image does not boot from C:" >&2; exit 1
fi
