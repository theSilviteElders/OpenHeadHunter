#!/bin/sh
# sonderbilder.sh <Ausgabeordner> -- je ein Bild von jedem Sonderbildschirm
# (Raetsel, Menues, Hinweise, Game Over ...), stumm und ohne Fenster, dazu
# bogen.png mit allen zusammen.  Nach jeder Aenderung am Renderer ansehen:
# das Bankraetsel war zwei Wochen schwarz (1907), und kein Selbsttest merkte es.
# Laeuft auf CORES (Vorgabe 14,15) nacheinander, etwa drei Minuten.
# headhunter.cfg und saves/ des Nutzers werden nicht angefasst.
set -e
[ -n "$1" ] || { sed -n 2,8p "$0"; exit 1; }
cd "$(dirname "$0")/.."
mkdir -p "$1/saves"; P=$(cd "$1" && pwd)
sed 's/^window_width=.*/window_width=640/;s/^window_height=.*/window_height=480/;s/^vsync=.*/vsync=0/;s/^max_fps=.*/max_fps=60/' headhunter.cfg > "$P/bild.cfg"
N=""
while read -r n disc idx sek bild e; do
    [ -z "$n" ] && continue
    rm -f "$P/$n.ppm"
    # shellcheck disable=SC2086
    taskset -c "${CORES:-14,15}" nice -n 19 env SDL_VIDEODRIVER=offscreen ALSOFT_DRIVERS=null SDL_AUDIODRIVER=dummy \
        HH_FMV=0 HH_SAVE_DIR="$P/saves" HH_FIXED_DT=60 HH_SHOT="$bild:$P/$n.ppm" $e \
        timeout "$sek" ./headhunter --config "$P/bild.cfg" --scene 1 --ahf-index "$idx" --discs "$disc" --gamepad 0 \
        > "$P/$n.log" 2>&1 </dev/null || true
    [ -f "$P/$n.ppm" ] || echo "KEIN BILD: $n (siehe $P/$n.log)"
    N="$N $n"
done <<'L'
bank 1 24 13 500 HH_GOD=1 HH_FIRE_EVENT=6:642 HH_BANKHACK_AUTO=play
bombe 1 30 9 300 HH_GOD=1 HH_BOMB_FORCE=30 HH_BOMB_AUTO=1
stanzen 1 14 11 400 HH_GOD=1 HH_FIRE_EVENT=0x11:403:22
code 1 15 11 400 HH_GOD=1 HH_CONDFLAG=0:108,0:109,112:8 HH_FIRE_EVENT=0x08:0
aufzug 1 13 11 330 HH_GOD=1 HH_CONDFLAG=96:12 HH_USE_GOTO=200:319:40
schiff 2 76 11 400 HH_GOD=1 HH_CONDFLAG=96:68,134:42 HH_FIRE_EVENT=0x1e:1
kamera 2 70 11 400 HH_GOD=1 HH_CONDFLAG=96:68 HH_FIRE_EVENT=0:99
funk 1 10 13 600 HH_GOD=1 HH_RADIO_TEST=1
spinne 1 24 11 450 HH_GOD=1 HH_SPIDER_RIDE=200
nacht 1 22 9 300 HH_GOD=1 HH_NIGHT_VISION=1
leila 1 49 11 420 HH_GOD=1
rad 1 20 12 460 HH_GOD=1 HH_QUICK_ITEMS=2,9,56 HH_QUICK_TEST=400:u
schilder 1 20 9 330 HH_GOD=1 HH_PROMPT_TEST=300
alarm 1 20 11 432 HH_GOD=1 HH_INVULNERABLE=1 HH_HERO_GOTO=100:-1700:-32:26900:0
pause 1 20 9 300 HH_GOD=1 HH_PAUSEMENU_FORCE=1 HH_PAUSEMENU_TAB=3
vrpause 1 34 20 960 HH_GOD=1 HH_PM_START_AT=900
vrmenu 1 13 11 500 HH_GOD=1 HH_LEVEL_CHANGE=60:VrMenu
gameover 1 20 10 360 HH_DIE_TEST=60
abspann 2 33 9 300 HH_GOD=1 HH_END_CREDITS_AT=40
titel 1 1 11 480 HH_GOD=1
L
python3 - "$P" $N <<'Y'
import os, sys
from PIL import Image, ImageDraw
P, N = sys.argv[1], sys.argv[2:]
w = Image.new('RGB', (1600, 300 * ((len(N) + 3) // 4)), (60, 0, 60)); d = ImageDraw.Draw(w)
for i, n in enumerate(N):
    x, y, f = 400 * (i % 4), 300 * (i // 4), os.path.join(P, n + '.ppm')
    if os.path.exists(f): w.paste(Image.open(f).resize((400, 300)), (x, y))
    d.text((x + 4, y + 286), n, fill=(255, 255, 0))
w.save(os.path.join(P, 'bogen.png')); print(os.path.join(P, 'bogen.png'))
Y
