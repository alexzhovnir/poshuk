#!/bin/sh
# Boot tests (run by `make test`; builds nothing, run `make` first).
#  1. Both BIOS ROMs reach the INT 18h monitor menu ("F1-..."/"F2-...",
#     strings at ROM offset 023Ah (1991) / 0233h (1989)).
#  2. Keyboard: F1 in the 1991 menu opens the cassette prompt "Имя файла:".
#  3. Cartridge: ibasic.bin starts IBM BASIC; PRINT 2+3 gives 5.
#  4. MS-DOS from a COPY of system_dos720.img with the B504 ROM: F10 + Enter
#     (quit NC), DIR lists COMMAND.COM.
#  5. One floppy drive: the B504 ROM must not find drive B (no TRK0 from an
#     absent drive), so NC shows no "Can't read the disk in drive B:" box
#     and DIR B: gives the one-drive DOS prompt "Insert diskette for drive B:".
#  6. Hard disk: tools/mkhdd.sh makes dos_nc.img bootable (FDISK /MBR,
#     SYS C:, AUTOEXEC/CONFIG) and the result boots from C: with no B504.
# Tests whose images are missing are skipped with a message.
# Exit code: 0 = every test that ran passed.
here=$(cd "$(dirname "$0")/.." && pwd)
bin="$here/build/poisk-headless"
data="$here/../../../poisk-1/archive/refs/koshovyi_Poisk1/Data"
frames=${FRAMES:-600}
fail=0

if [ ! -x "$bin" ]; then
    echo "run_boot: $bin not found (run make)" >&2
    exit 2
fi

# run NAME PATTERN... -- ARGS: run the emulator, require every pattern.
run() {
    name=$1; shift
    pats=""
    while [ "$1" != "--" ]; do pats="$pats
$1"; shift; done
    shift
    echo "=== $name"
    out=$("$bin" --text "$@" 2>&1)
    rc=$?
    printf '%s\n' "$out" | grep -v '^$'
    if [ $rc -ne 0 ]; then echo "FAIL $name: exit code $rc"; fail=1; return; fi
    printf "%s\n" "$pats" | while IFS= read -r p; do
        [ -z "$p" ] && continue
        printf "%s\n" "$out" | grep -Eq "$p" || { echo "MISSING: $p"; exit 1; }
    done
    if [ $? -eq 0 ]; then echo "PASS $name"; else echo "FAIL $name"; fail=1; fi
}

skip_unless() {   # file name
    [ -f "$1" ] && return 0
    echo "SKIP $2: $1 not found"
    return 1
}

if skip_unless "$data/poisk1_1991.BIN" "1991 menu"; then
    run "1991 menu" 'F1 ?-' 'F2 ?-' -- --bios "$data/poisk1_1991.BIN" --frames "$frames"
    run "1991 F1 key" 'Имя файла' -- --bios "$data/poisk1_1991.BIN" --frames 700 --key 300:3B
fi
if skip_unless "$data/poisk1_1989.bin" "1989 menu"; then
    run "1989 menu" 'F1 ?-' 'F2 ?-' -- --bios "$data/poisk1_1989.bin" --frames "$frames"
fi
if skip_unless "$data/roms/ibasic.bin" "BASIC cartridge"; then
    run "BASIC cartridge" 'IBM Personal Computer Basic' '^ 5$' -- \
        --cart "$data/roms/ibasic.bin" --frames 600 --type 'PRINT 2+3\n' --type-at 300
fi
fdc="$data/fdd/FDD ADD BIOS v4.11.bin"
img="$data/fdd_disk/system_dos720.img"
if skip_unless "$fdc" "MS-DOS" && skip_unless "$img" "MS-DOS"; then
    copy="$here/build/test_dos720.img"
    cp "$img" "$copy"
    run "MS-DOS DIR" 'COMMAND +COM' 'file\(s\)' 'A:\\>' -- --ram 640 --fdc-rom "$fdc" \
        --fdd0 "$copy" --frames 2600 --key 1600:44 --key 1700:1C \
        --type 'DIR\n' --type-at 1900
    cp "$img" "$copy"
    run "MS-DOS one drive" 'Insert diskette for drive B' -- --ram 640 --fdc-rom "$fdc" \
        --fdd0 "$copy" --frames 2400 --key 1500:44 --key 1600:1C \
        --type 'DIR B:\n' --type-at 1800
    rm -f "$copy"
fi
echo "=== HDD boot (tools/mkhdd.sh)"
if [ -f "$data/hdd_disk/dos_nc.img" ]; then
    hdd="$here/build/test_hdd.img"
    out=$(POISK_DATA="$data" sh "$here/tools/mkhdd.sh" "$hdd" 2>&1)
    printf '%s\n' "$out" | grep -v '^ROM '
    if printf '%s\n' "$out" | grep -q '^ok   boots from C:'; then
        echo "PASS HDD boot"
    else
        echo "FAIL HDD boot"; fail=1
    fi
    rm -f "$hdd"
else
    echo "SKIP HDD boot: no dos_nc.img"
fi
exit $fail
