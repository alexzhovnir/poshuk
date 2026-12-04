#!/bin/sh
# Presses keys on a screenless flaOS and saves screenshots to build/shots. Fails if flaOS crashes.
cd "$(dirname "$0")/.." && rm -rf build/shots build/testcard && mkdir -p build/shots build/testcard/notes build/testcard/games
echo 'Купити батарею й екран' > build/testcard/notes/список.txt
U=$(printf '\021') D=$(printf '\022') R=$(printf '\023') L=$(printf '\024') ESC=$(printf '\033') BS=$(printf '\010')
NL='
'
shot() { KEYS="$2" SHOT="build/shots/$1.ppm" CARD="$3" build/flaos-test || { echo "screen $1: FAILED"; exit 1; }; }
C=build/testcard
shot home "" $C
shot poisk "$R$R$R" $C
shot last "$D$D$D$D$D$D$R$R$R$R" $C
shot console "${NL}help${NL}ls${NL}cat notes/список.txt${NL}привітт${BS}" $C
shot nocard "${NL}ls${NL}run chat${NL}$U$U" ""
shot long "${NL}$(printf 'довгий рядок %.0s' 1 2 3 4 5 6 7 8 9 10 11 12)${NL}$(printf 'abcdefghi %.0s' 1 2 3 4 5 6 7 8 9)$L$L" $C
shot back "${NL}ls${NL}$ESC$R" $C
shot run "${NL}run console${NL}exit${NL}" $C
N="$D$R"
shot n-edit "${N}${NL}${NL}Список покупок${NL}${NL}молоко, хліб, батарея й екран на чотири й три десятих дюйма, дроти${NL}чайй${BS}" $C
shot n-list "${N}${NL}$D" $C
shot n-del "${N}${NL}$D$(printf '\177')" $C
shot n-keep "${N}${NL}$D$(printf '\177')$ESC" $C
shot n-nocard "${N}${NL}" ""
shot n-empty "${N}${NL}${NL}   $ESC" $C
shot n-cat "${NL}ls notes${NL}cat notes/note-1.txt${NL}" $C
click() { printf '\001%d,%d;' $1 $2; }
shot m-console "$(click 450 90)ls" $C
shot m-back "$(click 450 90)$(click 30 20)" $C
shot m-poisk "$(click 730 90)" $C
shot m-note "$(click 550 180)$(click 200 110)" $C
shot m-cursor "$(click 550 180)$(click 200 110)$(click 76 60)" $C
shot m-list "$(click 550 180)$(click 200 110)$(click 30 20)" $C
shot m-del "$(click 550 180)$D$(click 190 462)" $C
shot m-keep "$(click 550 180)$D$(click 190 462)$(click 390 462)" $C
chmod 555 $C/notes
shot n-fail "${N}${NL}${NL}Не влазить$ESC" $C
chmod 755 $C/notes
grep -q 'чай$' $C/notes/note-1.txt && [ "$(ls $C/notes | wc -l)" -eq 2 ] || { echo "notes on the card: FAILED"; exit 1; }
DOS="$R$R$R$NL"
shot d-nobios "$DOS" $C
make -s card P=$C/poisk
if [ -f $C/poisk/hdd.img ]; then
    REST=700 shot d-boot "$DOS" $C
    python3 -c 'import sys; d = open("build/shots/d-boot.ppm", "rb").read()[-1152000:]; p = [d[i:i + 3] for i in range(0, len(d), 3)]; sys.exit(sum(c[2] > 150 and c[0] + c[1] < 20 for c in p) < 20000)' || { echo "colours of DOS: FAILED"; exit 1; } # blue panels
    shot d-back "$DOS$(click 30 20)" $C
    shot d-hint "$DOS$(click 120 460)" $C
fi
rm -rf $C/poisk
F="$D$R$R$NL" DEL=$(printf '\177')
mkdir -p $C/files/deep && echo 'довгий текст' > $C/files/a.txt && head -c 3000 /dev/zero > $C/files/game.nes
shot f-root "$F" $C
shot f-dir "$F$NL" $C
shot f-text "$F$NL$D$NL" $C
shot f-bin "$F$NL$D$D$NL" $C
shot f-full "$F$DEL$NL" $C
shot f-up "$F$D$D$NL$ESC" $C
shot f-taken "$F$NL${D}r$BS$DEL$DEL$DEL${DEL}game.nes$NL" $C
shot f-ren "$F$NL${D}к-новий$NL" $C
shot f-name "$F$NL${D}r$(printf 'дуже довга назва %.0s' 1 2 3)" $C
shot f-ask "$F$NL$D$D$DEL" $C
mkdir -p "$C/games/довга папка з іграми/ще одна"
shot f-path "$F$D$NL$NL$NL" $C
rm -r "$C/games/довга папка з іграми"
shot f-mouse "$F$NL${D}rx$(click 590 462)" $C
[ -f "$C/files/a-новийx.txt" ] && mv "$C/files/a-новийx.txt" "$C/files/a-новий.txt" || { echo "rename by mouse: FAILED"; exit 1; }
shot f-del "$F$NL$D$D$DEL$NL" $C
shot f-nocard "$F$NL" ""
shot f-click "$(click 640 180)$(click 200 60)$(click 210 462)" $C
[ -f "$C/files/a-новий.txt" ] && [ ! -f $C/files/game.nes ] && [ -d $C/files/deep ] && [ "$(ls $C/files | wc -l)" -eq 2 ] || { echo "files on the card: FAILED"; exit 1; }
K="$D$D"
shot k-clock "$K$NL" $C
shot k-calc "$K$R${NL}12*3${NL}+4${NL}200+10%${NL}7/3" $C
shot k-zero "$K$R${NL}7/0${NL}" $C
shot k-pad "$K$R$NL$(click 438 104)$(click 666 208)$(click 514 208)$(click 742 416)" $C
shot k-cal "$K$R$R$NL${NL}Зустріч о 10:00, взяти паяльник і плату$ESC" $C
grep -q 'плату$' $C/calendar/$(date +%F).txt || { echo "calendar on the card: FAILED"; exit 1; }
shot k-month "$K$R$R$NL$(click 340 462)$(click 340 462)" $C
shot k-empty "$K$R$R$NL$R$NL$ESC" $C
[ "$(ls $C/calendar | wc -l)" -eq 1 ] || { echo "empty day on the card: FAILED"; exit 1; }
T="$K$D$D$R"
shot t-set "$T${NL}130" $C
shot t-bar "$T${NL}130$NL$ESC" $C
shot t-done "$T${NL}2$NL$ESC" $C
shot t-app "$T${NL}2$NL" $C
mkdir -p $C/books && cp "books/Довідка flaOS.txt" $C/books/ && B="$D$D$D"
shot r-list "$B$NL" $C
shot r-page "$B$NL$NL$R" $C
grep -q '^[1-9]' "$C/books/.Довідка flaOS.txt.pos" || { echo "place in the book: FAILED"; exit 1; }
shot r-back "$B$NL$NL$L" $C
shot r-nocard "$B$NL" ""
G="$R$R$NL"
shot g-list "$G" $C
shot g-snake "$G$NL$D" $C
shot g-blocks "$G$D$NL$L$L $R$R $U " $C
shot g-2048 "$G$D$D$NL$L$U$L$U$R$D$L$U" $C
shot g-mines "$G$D$D$D$NL$NL$L$L$L$L$L$L " $C
TK="$G$D$D$D$D$NL"
shot g-tanks "$TK" $C
REST=120 PAD=-1 shot g-fight "$TK$NL" $C
REST=900 PAD=-1 shot g-two "$TK$D$R$R$NL" $C
REST=20000 PAD=-1 shot g-long "$TK$D$NL" $C # plays to the end
# two of them play together to the end, every fourth packet is lost: both must see the same
for i in 1 2; do mkdir -p $C/duel$i && echo 'sleep=0' > $C/duel$i/settings.txt; done
export LAN=47900 LOSS=25 WAIT=1000 REST=14000 PAD=-1
shot g-duel1 "$TK$D$D$NL" $C/duel1 & shot g-duel2 "$TK$D$D$NL" $C/duel2 && wait $! || exit 1
unset LAN LOSS WAIT REST PAD
cmp build/shots/g-duel1.ppm build/shots/g-duel2.ppm && ! cmp -s build/shots/g-duel1.ppm build/shots/g-tanks.ppm || { echo "tanks in the network: FAILED"; exit 1; }
# Doom for two. The one who stays must see that the other one left
for i in 1 2; do mkdir -p $C/duel$i/doom && cp ../third_party/retro-go/prboom-go/components/prboom/data/doom1.wad $C/duel$i/doom/Doom.wad; done
export LAN=47920 WAIT=3000
DM="$G$D$D$D$D$D$D$NL"
REST=300 shot g-doom0 "$DM" $C/duel1 # nobody to play with
(REST=2600 shot g-doom1 "$DM" $C/duel1) & (REST=900 shot g-doom2 "$DM" $C/duel2) && wait $! || exit 1
wait
unset LAN WAIT
for i in 1 2; do [ -s build/shots/g-doom$i.ppm ] && ! cmp -s build/shots/g-doom$i.ppm build/shots/g-doom0.ppm || { echo "Doom in the network: FAILED"; exit 1; }; done
rm -r $C/duel1 $C/duel2
shot g-record "$G$D$D$NL$L$U$L$U$R$D$L$U$L$U$L$U$ESC" $C
grep -q '^2048=[1-9]' $C/games.txt || { echo "game records: FAILED"; exit 1; }
NES=../third_party/retro-go/retro-core/components/nofrendo/docs/nes-test-roms-master.zip
mkdir -p $C/nes && unzip -qoj $NES '*/240pee/240pee.nes' '*/mmc3_test_2/rom_singles/1-clocking.nes' -d $C/nes && printf 'NES\032\002\001' > $C/nes/cut.nes
mv $C/nes/1-clocking.nes $C/nes/save.nes && printf '\103' | dd of=$C/nes/save.nes bs=1 seek=6 conv=notrunc 2>/dev/null # this copy has a battery
REST=300 PAD=2 shot e-menu "$G$D$D$D$D$D$NL" $C
shot e-cut "$G$D$D$D$D$D$D$NL" $C
REST=300 shot e-test "$G$D$D$D$D$D$D$D$NL" $C
shot e-back "$G$D$D$D$D$D$D$D$NL$(printf '%0200d' 0)$ESC" $C # 200 keys = some time to play
[ -s $C/nes/.save.nes.sav ] || { echo "save of the cartridge: FAILED"; exit 1; }
shot w-ask "$D$D$R$R$R$NL" $C
shot w-none "$D$D$R$R$R${NL}qqq$NL" $C
shot w-city "$D$D$R$R$R${NL}Лондон$NL" $C
grep -q 'Лондон' $C/weather.txt || { echo "weather city: FAILED"; exit 1; }
shot w-again "$D$D$R$R$R$NL" $C
NONET=1 shot w-nonet "$D$D$R$R$R$NL" $C
shot c-chat "$R${NL}Привіт$NL" $C
NOKEY=1 shot c-nokey "$R$NL" $C
export AIR=build/testcard/air.txt; : > $AIR
shot l-empty "$D$NL" $C
shot l-mine "$D${NL}Хто в ефірі?$NL" $C
grep -q 'Хто в ефірі' $AIR || { echo "radio: FAILED"; exit 1; }
shot x-gps "$B$R$NL$NL" $C
shot x-remote "$B$R$R$NL$U$NL" $C
shot x-nfc "$B$R$R$R$NL" $C
REST=1800 shot x-sensor "$B$D$NL" $C
S="$D$R$R$R$NL"
shot s-screen "$S$NL$L$L$D$R" $C
grep -q '^bright=7' $C/settings.txt && grep -q '^sleep=3' $C/settings.txt || { echo "settings on the card: FAILED"; exit 1; }
shot s-sound "$S$(click 100 170)$(click 340 160)" $C
grep -q '^beep=0' $C/settings.txt && grep -q '^bright=7' $C/settings.txt || { echo "settings by mouse: FAILED"; exit 1; }
shot s-wifi "$S$D$D$D" $C
shot s-system "$S$D$D$D$D$D$D" $C
shot s-module "$S$D$D$D$D$D$D$D$D" $C
shot s-style "$S$D$NL$D$R" $C
grep -q '^style=4' $C/settings.txt || { echo "button style: FAILED"; exit 1; }
for i in 1 2 3 4 5; do
    echo "style=$i" > $C/settings.txt
    shot b-home$i "$D" $C
    shot b-calc$i "$K$R$NL" $C
    shot b-cal$i "$K$R$R$NL" $C
    shot b-set$i "$S$D$NL" $C
done
shot s-nocard "$S$NL$L" ""
echo 'sleep=1' > $C/settings.txt
REST=1900 shot s-dark "" $C
[ -z "$(tail -c +16 build/shots/s-dark.ppm | tr -d '\000')" ] || { echo "screen off: FAILED"; exit 1; }
rm $C/settings.txt
shot pgup "${NL}help${NL}help${NL}help${NL}$(printf '\013')" $C
echo "screens: ok"
