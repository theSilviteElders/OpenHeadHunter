#!/bin/sh
# tools/reg.sh -- the headless per-level regression used since (710):
#   tools/reg.sh 11 12 15 16 27 32 47 52
# One line per archive index: asw (the .ASW loaded), err (error/fatal/
# assert lines), fort (scripted cameras that went live), band (band-camera
# traces) and the camera slots the level arrived on.  Never touches
# headhunter.cfg: it works on a copy with max_fps=0/vsync=0 in a temp dir
# (or $HH_REG_DIR).  Runs offscreen without FMVs at a fixed 60-Hz step,
# 25 s of wall clock per level (HH_REG_SECONDS).
D=${HH_REG_DIR:-${TMPDIR:-/tmp}/hh_reg.$$}
mkdir -p "$D"
sed -e 's/^max_fps=.*/max_fps=0/' -e 's/^vsync=.*/vsync=0/' headhunter.cfg > "$D/h.cfg"
secs=${HH_REG_SECONDS:-25}
for i in "$@"; do
  out=$(SDL_VIDEODRIVER=offscreen HH_FMV=0 HH_FIXED_DT=60 timeout "$secs" ./headhunter --config "$D/h.cfg" --scene 1 --ahf-index "$i" --discs 1 --gamepad 0 2>&1)
  asw=$(echo "$out" | grep -c '\[level\] Loaded ASW')
  err=$(echo "$out" | grep -ciE 'error|fatal|segfault|assert')
  fort=$(echo "$out" | grep -c 'camscript.*active')
  band=$(echo "$out" | grep -c 'slot 8')
  slots=$(echo "$out" | grep -oE 'cam slot [0-9]+' | sort | uniq -c | tr -s ' ' | tr '\n' ' ')
  echo "idx $i: asw=$asw err=$err fort=$fort band=$band slots=[$slots]"
done
[ -z "$HH_REG_DIR" ] && rm -rf "$D"
