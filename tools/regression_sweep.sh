#!/bin/bash
# Run every level archive through two builds and record each run's stderr,
# so a change with a wide blast radius can be checked against the whole game
# instead of the two or three levels that happen to be convenient.
#
# Built for the ASB VM file-layout fix (commit 196aedc), which changed the
# executed instruction stream of every script in the game -- five hand-picked
# archives were not enough evidence that nothing had broken.
#
# Usage:
#   tools/regression_sweep.sh <ref:path> [<ref:path> ...] [outdir]
#
# Each <ref:path> names a file to revert in the baseline build. The baseline is
# otherwise a copy of the current working tree -- including uncommitted work --
# because building a bare checkout of an old commit does not necessarily
# produce a runnable binary here (the archive search paths live in a file that
# is often dirty). That is also the right experiment: it isolates the change.
#
#   tools/regression_sweep.sh 616a62c:src/asb_vm.c
#
# Several files at once, for a change that spans them -- reverting only one
# would produce a baseline that is neither the old behaviour nor the new one,
# and may not even build:
#
#   tools/regression_sweep.sh 782c98b:src/asb_api.c 782c98b:sdk/impl/camera.c \
#                             782c98b:sdk/include/camera.h /tmp/sweep
#
# Any argument containing a colon is a revert spec; the first one without is
# the output directory.
#
# Then compare with tools/regression_sweep.py <outdir>.
set -e

REVERTS=()
OUT=""
for arg in "$@"; do
    case "$arg" in
        *:*) REVERTS+=("$arg") ;;
        *)   [ -z "$OUT" ] && OUT="$arg" ;;
    esac
done
[ ${#REVERTS[@]} -gt 0 ] || {
    echo "usage: regression_sweep.sh <ref:path> [<ref:path> ...] [outdir]" >&2
    exit 1
}
OUT="${OUT:-/tmp/hh_sweep}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"

rm -rf "$OUT"
mkdir -p "$OUT/logs" "$OUT/baseline" "$OUT/current"

echo "[sweep] staging baseline (reverting ${#REVERTS[@]} file(s))"
# `dump`/`dump_v2` are excluded for the same reason as `assets`: the game data
# is read through the symlinks set up below, so copying 1.8 GB of it per
# baseline only fills the scratch filesystem. Two sweeps used to be enough to
# run /tmp out of space, which fails in rsync long before any run starts.
rsync -a --exclude='.git' --exclude='assets' --exclude='*.o' \
      --exclude='dump' --exclude='dump_v2' \
      --exclude='/install' --exclude='/all_images' \
      --exclude='headhunter' --exclude='aob_viewer' "$ROOT/" "$OUT/baseline/"
for spec in "${REVERTS[@]}"; do
    file="${spec#*:}"
    src="${spec%%:*}"
    # A spec's left side is normally a git ref. It may also be a path to a
    # local file, for the case a change touches a file that carries unrelated
    # uncommitted work: no committed revision of it is a valid baseline (it
    # would revert that unrelated work too and swamp the diff), so the caller
    # hand-builds the baseline copy and points at it here.
    if [ -f "$src" ]; then
        echo "[sweep]   $file <- $src (local file)"
        cp "$src" "$OUT/baseline/$file"
    else
        echo "[sweep]   $file <- $src"
        git -C "$ROOT" show "$spec" > "$OUT/baseline/$file"
    fi
done
ln -sfn "$ROOT/assets" "$OUT/baseline/assets"
# (1670) Installationsverzeichnis: headhunter sucht ./install (vfs.c)
[ -d "$ROOT/install" ] && ln -sfn "$ROOT/install" "$OUT/baseline/install"
make -C "$OUT/baseline" -j"$(nproc)" headhunter > "$OUT/baseline_build.log" 2>&1

echo "[sweep] staging current"
make -C "$ROOT" -j"$(nproc)" headhunter > "$OUT/current_build.log" 2>&1
cp "$ROOT/headhunter" "$OUT/current/"
ln -sfn "$ROOT/assets" "$OUT/current/assets"
[ -d "$ROOT/install" ] && ln -sfn "$ROOT/install" "$OUT/current/install"

# ../dump_v2 relative to each run directory, matching ahf_manager.c's search.
ln -sfn "$(cd "$ROOT/.." && pwd)/dump_v2" "$OUT/dump_v2"

# Run headless. A sweep is 62 game launches; each opens a real window and takes
# keyboard focus, which makes the machine unusable for ~15 minutes. SDL's
# "offscreen" video driver gives a real GL context with no window and no focus
# stealing. Verified against a windowed run of the same archive: identical
# stderr, line for line, except one heap pointer printed in hex (ASLR). That is
# what this sweep measures, so it is a safe substitute here. NOT verified for
# pixel output -- a SIGUSR1 screenshot under offscreen came back near-blank, so
# use SWEEP_WINDOWED=1 for anything visual.
#
# Xvfb is deliberately NOT used: this is a Wayland session, so SDL ignores
# DISPLAY and picks the wayland driver regardless -- a windowed run that only
# looks headless. (The local Xvfb is also broken: missing libselinux.so.1.)
# Set SWEEP_WINDOWED=1 to watch the runs instead.
if [ -z "${SWEEP_WINDOWED:-}" ]; then
    export SDL_VIDEODRIVER=offscreen
    echo "[sweep] headless (SDL_VIDEODRIVER=offscreen)"
else
    echo "[sweep] windowed -- 62 windows will open and steal focus"
fi

# How many archives to run: ask the build, do not re-derive it.
#
# This used to be `grep -c '"*.AHF"' src/game_main.c`, which was right only for
# as long as that array WAS the archive list. It is now a seed -- the real list
# is discovered from disk by ahf_catalog_build() -- so the grep answered 31 for
# a catalog of 81 and this sweep quietly stopped visiting 50 archives while
# still calling itself a whole-game sweep. A full 81-archive pass found 74
# distinct error signatures that occur ONLY in those 50 (mostly [aob] not found
# for models the unswept levels' .ASW files reference).
#
# So: run the freshly built binary once and read the count it prints. One extra
# launch, and it cannot drift from whatever the game actually offers.
CATLINE=$(cd "$OUT/current" && timeout 20 ./headhunter --gamepad 0 2>/dev/null | grep -m1 '^\[ahf\] catalog: ' || true)
N=$(echo "$CATLINE" | sed -n 's/^\[ahf\] catalog: \([0-9]*\) archives.*/\1/p')
if [ -z "$N" ] || [ "$N" -lt 1 ]; then
    echo "[sweep] could not read the archive catalog from the build -- aborting." >&2
    echo "[sweep] (expected an '[ahf] catalog: N archives' line on stdout)" >&2
    exit 1
fi

# A baseline that predates the catalog offers fewer archives and clamps any
# out-of-range ahf_index to 0 (game_main.c), so its extra runs would all be
# archive 0 rather than the archive the current build ran. That produces
# spurious "fixed"/"new" rows, so say so rather than let it pass unremarked.
BN=$(cd "$OUT/baseline" && timeout 20 ./headhunter --gamepad 0 2>/dev/null | grep -m1 '^\[ahf\] catalog: ' | sed -n 's/^\[ahf\] catalog: \([0-9]*\) archives.*/\1/p' || true)
if [ -n "$BN" ] && [ "$BN" != "$N" ]; then
    echo "[sweep] WARNING: baseline offers $BN archives, current offers $N."
    echo "[sweep]          indices >= $BN are archive 0 in the baseline -- compare those rows manually."
fi

SECS="${SWEEP_SECS:-15}"
echo "[sweep] $N archives x 2 builds, ${SECS}s each (~$((N * SECS * 2 / 60)) min)"

for variant in baseline current; do
  cd "$OUT/$variant"
  for i in $(seq 0 $((N - 1))); do
    # gamepad=0 is not cosmetic: SDL_VIDEODRIVER=offscreen disables video
    # only, so an attached controller keeps delivering button events into the
    # level scene's key bindings (SPACE cycles the archive, A reloads the
    # level) while the sweep runs. That made repeated runs of one unchanged
    # build disagree -- see todo.md (172).
    printf 'window_width=640\nwindow_height=480\nfov_degrees=60.00\nvsync=0\nahf_index=%d\nstarting_scene=1\nlanguage=0\ngamepad=0\n' "$i" > headhunter.cfg
    timeout "$SECS" ./headhunter > "$OUT/logs/${variant}_${i}.log" 2>&1 || true
  done
done

echo "[sweep] done -> $OUT/logs"
echo "[sweep] compare: python3 tools/regression_sweep.py $OUT"
