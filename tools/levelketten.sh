#!/bin/sh
# levelketten.sh <Ausgabeordner> [Saat] [Disc 1|2] -- viele Level hintereinander
# in gemischter Folge und meldet, was nur NACH einem anderen Level schiefgeht:
# unerwartete Tode, Moduslecks, falsche Reihenfolge beim Levelstart, Level ohne
# Welt.
# Ein Direktstart zeigt solche Altlasten nie ((1914), (1917), (1918)).
# BIN=<Pfad> nimmt ein anderes Programm (z. B. einen ASan-Bau), SEK=<s> die Dauer
# je Kette (Vorgabe 50), KETTE="60:NAME;..." eine eigene Folge, CORES die Kerne (Vorgabe 14,15).  Zwei Ketten, stumm,
# ohne Fenster; headhunter.cfg und saves/ des Nutzers bleiben unberuehrt.
[ -n "$1" ] || { sed -n 2,10p "$0"; exit 1; }
cd "$(dirname "$0")/.." || exit 1
mkdir -p "$1/saves"; P=$(cd "$1" && pwd); SAAT=${2:-1}; D=${3:-1}
sed 's/^window_width=.*/window_width=320/;s/^window_height=.*/window_height=240/;s/^vsync=.*/vsync=0/;s/^max_fps=.*/max_fps=60/' headhunter.cfg > "$P/kette.cfg"
[ "$D" = 2 ] && START=70 || START=13
for k in 0 1; do
    [ -n "$KETTE" ] && K=$KETTE || K=$(python3 - "$SAAT" "$k" "install/archives/cd$D" <<'Y'
import os, random, re, sys
saat, k, d = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
# ohne reine Archive, Filme, Menues und das Bombenkapitel (Flagge 0xbc/0 sperrt dort das Speichern)
aus = re.compile(r'^(HEADHUNTER|HERO|ENEMIES|HIGHPOLY|INTERMISSION|MAINMENU|VRMENU|BEACHAREA|FACTORYAREA.*|RACE|5060HZ|GAMEEND|.*MOVIE|.*BOMB_SEWER.*|S52_FA)$')
L = sorted(f[:-4] for f in os.listdir(d) if f.endswith('.lst') and not aus.match(f[:-4]))
random.Random(saat).shuffle(L)
print(';'.join('%d:%s' % (70 + k, x) for x in L[k::2]))
Y
)
    L="$P/kette_$SAAT-$k.log"
    ASAN_OPTIONS=detect_leaks=0 taskset -c "${CORES:-14,15}" nice -n 19 env SDL_VIDEODRIVER=offscreen ALSOFT_DRIVERS=null SDL_AUDIODRIVER=dummy \
        HH_FMV=0 HH_SAVE_DIR="$P/saves" HH_FIXED_DT=60 HH_GOD=1 HH_LEVEL_CHANGE="$K" \
        timeout "${SEK:-50}" "${BIN:-./headhunter}" --config "$P/kette.cfg" --scene 1 --ahf-index $START --discs "$D" --gamepad 0 > "$L" 2>&1 </dev/null
    r=$?
    echo "== Kette $k: $(grep -ac 'level change:' "$L") Wechsel, Ende $r (124 = Zeit um, richtig)"
    awk '/level change:/{ if (lv && k !~ /^G+NE/) print "  Reihenfolge in " lv ": " k " (soll GNE: gespeichert, Nachnahme, Ereignis 7)"
                          split($0,a,"\x27"); vor=lv; lv=a[4]; k=""; ohne=0 }
         /has no .ASW -- a script-only scene/{ohne=1}
         /loaded now \(/{ohne=0}
         ohne && /load_static_asw:.*already loaded/{print "  " lv " (nach " vor "): startet ohne Welt (1920)"; ohne=0}
         /checkpoint\] saved/{k=k "G"} /re-taken/{k=k "N"} /event 7 to/{k=k "E"}
         /\[death\] (kein|hero down)|Stapel voll|Reached max|ueberlebte|AddressSanitizer|runtime error/{print "  " lv " (nach " vor "): " substr($0,1,140)}' "$L"
done
