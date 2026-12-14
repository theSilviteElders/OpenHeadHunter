#!/usr/bin/env bash
# Korpusweiter Beleg fuer den Ladefehler aus todo.md (395).
#
# Fuer jedes cd1-Archiv das erste `.ASW` laden und zwei Zahlen einsammeln,
# die der Lader selbst meldet:
#
#   Offsetvergleich  Marken, die ein unabhaengiger Bytescan der Datei sieht,
#                    der Tag-Lauf aber nicht (und die Gegenrichtung).
#   Blindlauf        Strecken, auf denen die aeussere Schleife in
#                    4-Byte-Schritten ueber Nutzdaten laeuft.
#
# Beide muessen 0 sein. Vor (395) waren sie es in keinem geprueften Level.
# Gerendert wird auf 64x64 -- das Bild interessiert nicht, nur der Lader.
#
#   tools/asw_walk_sweep.sh [AHFDATA-Verzeichnis]
#
# (1670) Ohne Verzeichnis: die cd1-Archive der Installation
# (install/archives/cd1/*.lst), an scene_preview als blosser Name.
set -u
DIR="${1:-}"
if [ -z "$DIR" ]; then
    INST=$(python3 tools/hh_data.py 2>/dev/null | sed -n 's/^installation : //p')
    if [ -n "$INST" ] && [ "$INST" != "None" ]; then
        LIST=$(ls "$INST"/archives/cd1/*.lst | sed 's#.*/##; s#\.lst$#.AHF#')
    else
        DIR=../dump_v2/cd1/AHFDATA
    fi
fi
[ -n "$DIR" ] && LIST=$(ls "$DIR"/*.AHF)
OUT="${SWEEP_OUT:-/tmp/asw_walk_sweep.log}"
: > "$OUT"

tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
tot=0; ok=0; noasw=0; bad=0; grind=0
while IFS= read -r f; do
    name=$(basename "$f" .AHF)
    tot=$((tot+1))
    log="$tmp/$name.log"
    env SDL_VIDEODRIVER=offscreen SDL_AUDIODRIVER=dummy HH_ASW_GRIND=16 \
        timeout 180 ./scene_preview "$f" "$tmp/x.ppm" --size 64 64 --top \
        > "$log" 2>&1
    cmp=$(grep -a "Offsetvergleich" "$log" | head -1)
    g=$(grep -ac "Blindlauf" "$log")
    if [ -z "$cmp" ]; then
        # (403) Diese Meldung hiess frueher "kein .ASW / kein GBSP" und war
        # damit zweideutig: die Probe stand im GBSP-Fall, also schwieg sie
        # auch fuer Dateien MIT .ASW und ohne GBSP. Seit die Probe am Ende
        # von asw_load steht, bedeutet ein fehlender Vergleich wirklich
        # "keine .ASW geladen" -- und das wird jetzt gegengeprueft.
        if grep -aq "\[asw\] loaded" "$log"; then
            bad=$((bad+1))
            printf '%-28s  .ASW geladen, aber KEIN Vergleich gedruckt\n' "$name" >> "$OUT"
        else
            noasw=$((noasw+1))
            printf '%-28s  keine .ASW im Archiv\n' "$name" >> "$OUT"
        fi
        continue
    fi
    miss=$(printf '%s' "$cmp" | sed -n 's/.*: \([0-9]*\) Marken nur im Bytestrom, \([0-9]*\) nur im Lauf.*/\1 \2/p')
    a=${miss%% *}; b=${miss##* }
    grind=$((grind+g))
    if [ "$a" = "0" ] && [ "$b" = "0" ] && [ "$g" = "0" ]; then
        ok=$((ok+1))
        printf '%-28s  ok\n' "$name" >> "$OUT"
    else
        bad=$((bad+1))
        printf '%-28s  FEHLT %s / ueberzaehlig %s / Blindlaeufe %s\n' \
               "$name" "$a" "$b" "$g" >> "$OUT"
        grep -a "Blindlauf" "$log" | sed 's/^/    /' >> "$OUT"
    fi
done <<< "$LIST"
{
  echo
  echo "Archive gesamt      $tot"
  echo "  sauber            $ok"
  echo "  mit Befund        $bad"
  echo "  ohne .ASW         $noasw"
  echo "Blindlaufstrecken   $grind"
} >> "$OUT"
cat "$OUT"
