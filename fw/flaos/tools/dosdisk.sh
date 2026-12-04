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

# CP866 has no і and ґ
dos() { sed 's/і/i/g; s/І/I/g; s/ґ/г/g; s/Ґ/Г/g' | iconv -f UTF-8 -t CP866 | sed "s/\$/$(printf '\r')/"; }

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

# The settings of SHELL.COM. It finds the sections [Настройки] and [Главная] only by these Russian names
dos > "$T/c/WORK/SHELL.INI" <<'EOF'
; SHELL.INI - Оболонка Пошуку
[Настройки]
Theme=1          ; 0 своя, 1 синя, 2 ніч, 3 ЕПТ
Bg=1             ; колір тла 0-15 (лише дозволені)
Palette=1        ; 1 блакитний/малиновий/білий, 0 зелений/червоний/коричневий
Click=0
Pause=BAT        ; NO | BAT | ALL | ERR
Ask=1            ; 1 = вікно запуску перед кожною програмою
DosText=40       ; 40 або 80 колонок для програм DOS
Hidden=0
Basic=C:\BASIC\BAS.COM   ; чим запускати .BAS (файл - перший параметр)
LastDir=C:\

[Главная]
; Підпис (до 9) | значок32 | дія | опис (до 38)
Файли|files|@FILES|Диски, папки, запуск програм
Програми|apps|@LIST:Програми|Твої програми з SHELL.INI
Ігри|games|@LIST:Ігри|Ігри з SHELL.INI
Бейсик|basic|C:\BASIC\BAS.COM|Бейсик: BASIC.COM
Текст|text|C:\WORK\EDIT.COM|Редактор тексту: EDIT.COM
DOS|dos|@DOS|Командний рядок, EXIT - назад
Параметри|settings|@SETTINGS|Колір, звук, пауза, годинник
Система|system|@SYSTEM|Пам'ять, диски, версія DOS

[Програми]
; Назва (до 30) | опис (до 30) | команда з параметрами | значок16 | позначки
Привіт|Перевірка: HELLO.COM|C:\WORK\HELLO.COM|prog|P
Нортон|Norton Commander|C:\NCMAIN.EXE|tool|N

[Ігри]
Комерсант|Київ, 1991|C:\KOMERS\COMERSNT.EXE|game|
Десант|Гра Пошуку|C:\POISK\DESANT.COM|game|
Лівінгстон|Гра Пошуку|C:\POISK\LIV.COM|game|
Місто|Місто пригод|C:\POISK\GOROD.COM|game|
Шукач|Гра Пошуку|C:\POISK\ISKATEL.COM|game|
Кішки-мишки|Гра Пошуку|C:\POISK\KM.COM|game|
Планета|Політ на планету|C:\POISK\PLANETA.COM|game|
Мінотаври|Minotaurs|C:\MINOTAVR\MINOTAVR.EXE|game|
Пінбол|Metaball|C:\GAMES\METABALL.COM|game|
Вікінг|Пінбол Viking|C:\GAMES\VIKING.COM|game|
Шашки|Chekkers|C:\GAMES\CHEKKERS.EXE|game|
Реверсі|Othello|C:\GAMES\OTHELLO.EXE|game|
Загарбники|Clone Invader|C:\GAMES\INVADER.EXE|game|
Звір|Beast|C:\GAMES\BEAST.COM|game|
Міни|Mines|C:\GAMES\MINES.EXE|game|
Чотири в ряд|Connect 4|C:\GAMES\4ACROSS.EXE|game|
Вільф|Wilf II|C:\GAMES\WILF.EXE|game|
EOF

dos > "$T/c/AUTOEXEC.BAT" <<'EOF'
@ECHO OFF
PROMPT $P$G
PATH C:\;C:\WORK;C:\DOS;C:\VC;C:\DN
VER
NCS
EOF
dos > "$T/c/NC.MNU" <<'EOF'
F1:	Оболонка Пошуку
	shell
F2:	Текстовий редактор
	edit
V:	Volkov Commander
	vc
D:	DOS Navigator
	dn
K:	Комерсант
	cd \komers
	comersnt
	cd \
F3:	Малювання
	cd \paint
	pcpaint
	cd \
F4:	Бейсик: ігри й показ
	cd \basic
	bas demo
	cd \
F5:	Фрактали
	cd \fract
	fractint
	cd \
F6:	Креслення в 3D
	cd \cad
	northcad
	cd \
1:	Пінбол
	cd \games
	metaball
	cd \
2:	Пінбол Viking
	cd \games
	viking
	cd \
3:	Шашки
	cd \games
	chekkers
	cd \
4:	Реверсі
	cd \games
	othello
	cd \
5:	Загарбники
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
