#!/bin/sh
# Puts programs on the DOS disk: tools/dosdisk.sh build/card/poisk/hdd.img [folder of the old project poisk-1]
# They come from its archive/ and sw/. Needs mtools, unzip, bsdtar.
# The image is replaced at the end, so a running DOS is not disturbed.
set -e
[ -f "$1" ] || { echo "usage: $0 hdd.img [folder]" >&2; exit 1; }
IMG=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
TOOLS=$(cd "$(dirname "$0")" && pwd)
cd "${2:-$TOOLS/../../../../poisk-1}"
NET=archive/retrolib/poisk-pc.narod.ru_2023 FDD=archive/refs/koshovyi_Poisk1/Data/fdd_disk
export MTOOLS_SKIP_CHECK=1
T=$(mktemp -d) && trap 'rm -rf "$T" "$IMG.new"' EXIT
mkdir "$T/c" "$T/x"
zip() { mkdir "$T/x/$1" && unzip -qo "$NET/$1.zip" -d "$T/x/$1"; }
rar() { mkdir "$T/x/$1" && python3 "$TOOLS/unrar2.py" "$(find archive/retrolib -name "$1.rar" | head -1)" "$T/x/$1"; }
from() { i=$1 d=$T/c/$2; shift 2; mkdir -p "$d"; for f; do mtype -i "$i" "::/$f" > "$d/$f"; done; }

dos() { iconv -f UTF-8 -t CP866 | sed "s/\$/$(printf '\r')/"; }

mkdir "$T/c/GAMES" "$T/c/LINEWARS" "$T/c/PAINT" "$T/c/CAD" "$T/c/FOCAL" "$T/c/COMAL"
zip games-xt; cp "$T"/x/games-xt/GAMES-XT/* "$T/c/GAMES"
for z in WORDWAR WORTHY20; do zip $z; cp "$T"/x/$z/* "$T/c/GAMES"; done
zip linewars; cp "$T"/x/linewars/* "$T/c/LINEWARS"
zip ncad42; cp "$T"/x/ncad42/* "$T/c/CAD"
zip focal220; find "$T/x/focal220" -type f ! -name '*.C' -exec cp {} "$T/c/FOCAL" \;
zip comal22; unzip -qo "$T/x/comal22/comal.zip" -d "$T/c/COMAL"
zip pcpaint31; cp "$T/x/pcpaint31/pcpaint31/pcpaint install version"/* "$T/c/PAINT"
for n in vc50/VC/VC dn2-115/DN2_115/DN tp301a/TP301/TP minotawr/MINOTAVR/MINOTAVR; do
    rar "${n%%/*}"
    cp -R "$T/x/${n%/*}" "$T/c/${n##*/}"
done
mkdir "$T/c/POISK"                      # games made for Poisk. VOLEY does not start
rar poiskgam; find "$T/x/poiskgam" -name '*.COM' ! -name VOLEY.COM -exec cp {} "$T/c/POISK" \;
rar games-p1; find "$T/x/games-p1" -name '*.COM' -exec cp {} "$T/c/POISK" \;
rar mytennis; cp "$T"/x/mytennis/* "$T/c/GAMES"
rar croszero; cp "$T"/x/croszero/CROSZERO/* "$T/c/GAMES"
mkdir "$T/c/KOMERS"; unzip -qo archive/retrolib/myabandonware/Kommersant_DOS_RU.zip -d "$T/c/KOMERS"
mkdir "$T/c/FRACT"; bsdtar -xf "$NET/fractal.rar" -C "$T/c/FRACT"
from $FDD/system_dos720.img DOS FORMAT.COM SYS.COM FDISK.EXE DISKCOPY.EXE UNDELETE.EXE UNFORMAT.COM DEFRAG.EXE DEFRAG.HLP
from $FDD/basic.img BASIC BASIC.COM BAS.COM DEMO.BAS DEMOT.BAS
from sw/build/dos.img WORK HELLO.COM EDIT.COM TERM.COM FETCH.COM SVCTEST.COM POISKEMM.SYS POISKUMB.SYS
cp sw/shell/build/SHELL.COM "$T/c/WORK"

# The settings of SHELL.COM with the folders of this disk and these games
{ iconv -f CP866 -t UTF-8 sw/shell/build/SHELL.INI | tr -d '\r' | sed '/^\[Игры\]/,$d
s/C:.DOS.BASIC.COM/C:\\BASIC\\BAS.COM/; s/C:.UTIL./C:\\WORK\\/; s/A:.HELLO/C:\\WORK\\HELLO/; s/A:.NC/C:\\NC/; s/LastDir=A:/LastDir=C:/'
  cat <<'EOF'
[Игры]
Коммерсантъ|Киев, 1991|C:\KOMERS\COMERSNT.EXE|game|
Десант|Игра Поиска|C:\POISK\DESANT.COM|game|
Ливингстон|Игра Поиска|C:\POISK\LIV.COM|game|
Город|Город приключений|C:\POISK\GOROD.COM|game|
Искатель|Игра Поиска|C:\POISK\ISKATEL.COM|game|
Кошки-мышки|Игра Поиска|C:\POISK\KM.COM|game|
Планета|Полёт на планету|C:\POISK\PLANETA.COM|game|
Минотавры|Minotaurs|C:\MINOTAVR\MINOTAVR.EXE|game|
Пинбол|Metaball|C:\GAMES\METABALL.COM|game|
Викинг|Пинбол Viking|C:\GAMES\VIKING.COM|game|
Шашки|Chekkers|C:\GAMES\CHEKKERS.EXE|game|
Реверси|Othello|C:\GAMES\OTHELLO.EXE|game|
Захватчики|Clone Invader|C:\GAMES\INVADER.EXE|game|
Зверь|Beast|C:\GAMES\BEAST.COM|game|
Мины|Mines|C:\GAMES\MINES.EXE|game|
Четыре в ряд|Connect 4|C:\GAMES\4ACROSS.EXE|game|
Вильф|Wilf II|C:\GAMES\WILF.EXE|game|
EOF
} | dos > "$T/c/WORK/SHELL.INI"

dos > "$T/c/AUTOEXEC.BAT" <<'EOF'
@ECHO OFF
PROMPT $P$G
PATH C:\;C:\WORK;C:\DOS;C:\VC;C:\DN
VER
NCS
EOF
dos > "$T/c/NC.MNU" <<'EOF'
F1:	Оболочка Поиска
	shell
F2:	Текстовый редактор
	edit
V:	Volkov Commander
	vc
D:	DOS Navigator
	dn
K:	Коммерсантъ
	cd \komers
	comersnt
	cd \
F3:	Рисование
	cd \paint
	pcpaint
	cd \
F4:	Бейсик: игры и показ
	cd \basic
	bas demo
	cd \
F5:	Фракталы
	cd \fract
	fractint
	cd \
F6:	Чертежи в 3D
	cd \cad
	northcad
	cd \
1:	Пинбол
	cd \games
	metaball
	cd \
2:	Пинбол Viking
	cd \games
	viking
	cd \
3:	Шашки
	cd \games
	chekkers
	cd \
4:	Реверси
	cd \games
	othello
	cd \
5:	Захватчики
	cd \games
	invader
	cd \
6:	Beast
	cd \games
	beast
	cd \
EOF
cp "$IMG" "$IMG.new"
mcopy -s -n -o -i "$IMG.new@@8704" "$T"/c/* ::/
mv "$IMG.new" "$IMG"
MTOOLS_SKIP_CHECK=1 mdir -i "$IMG@@8704" :: | tail -2
