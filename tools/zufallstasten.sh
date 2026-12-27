#!/bin/sh
# zufallstasten.sh <Ausgabeordner> <Name> <Disc> <Startindex> <Saat> <Folge> [ENV...]
# Zufallstasten (HH_FUZZ) durch eine Levelfolge "900:NAME;900:NAME"; meldet, was
# Helden- und Gegnerwache auffaellt (Spruenge, haengende Clips), dazu Tode.
# SEK=<s> Dauer (Vorgabe 60), FPS=<n> (Vorgabe 120), CORES (Vorgabe 14,15),
# BIN=<Programm>.  Gleiche Saat = gleicher Ablauf.  Stumm, ohne Fenster;
# headhunter.cfg wird nur gelesen, Spielstaende gehen in den Ausgabeordner.
[ -n "$5" ] || { sed -n 2,8p "$0"; exit 1; }
cd "$(dirname "$0")/.." || exit 1
mkdir -p "$1/saves"; P=$(cd "$1" && pwd); n=$2; d=$3; i=$4; s=$5; k=$6; shift 6 2>/dev/null || shift 5
sed "s/^window_width=.*/window_width=320/;s/^window_height=.*/window_height=240/;s/^vsync=.*/vsync=0/;s/^max_fps=.*/max_fps=${FPS:-120}/" headhunter.cfg > "$P/fuzz.cfg"
L="$P/$n.log"
ASAN_OPTIONS=detect_leaks=0 taskset -c "${CORES:-14,15}" chrt -i 0 ionice -c 3 nice -n 19 env SDL_VIDEODRIVER=offscreen ALSOFT_DRIVERS=null SDL_AUDIODRIVER=dummy \
    HH_FMV=0 HH_SAVE_DIR="$P/saves" HH_FIXED_DT=60 HH_GOD=1 HH_FUZZ="$s:60" HH_LEVEL_CHANGE="$k" "$@" \
    timeout "${SEK:-60}" "${BIN:-./headhunter}" --config "$P/fuzz.cfg" --scene 1 --ahf-index "$i" --discs "$d" --gamepad 0 > "$L" 2>&1 </dev/null
echo "== $n Ende $? (124 = Zeit um, richtig), $(grep -ac 'level change:' "$L") Wechsel, $(grep -aoE 'wache\] Bild [0-9]+' "$L" | tail -1 | cut -c8-)"
awk '/level change:/{split($0,a,"\x27"); lv=a[4]}
     /\[g?wache\] Bild [0-9]+/ && !/laeuft, bei/ && !/beobachtet/{print "  " lv ": " substr($0,1,170)}
     /\[mwache\]/{print "  " lv ": " substr($0,1,170)}
     /\[death\] kein|Reached max|AddressSanitizer|runtime error/{print "  " lv ": " substr($0,1,170)}' "$L"
