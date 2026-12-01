#!/usr/bin/env python3
"""Reference frames for renderer changes (docs/render_plan.md, phase 0; todo (1459)).

    tools/refshots.py capture <outdir> [name ...]   # headless captures of the fixed set
    tools/refshots.py compare <refdir> <newdir>     # pixel diff, writes diff_<name>.ppm
    tools/refshots.py list                          # show the set

Typical use around a renderer change:
    git stash / old build  -> tools/refshots.py capture .claude/work/ref_old
    new build              -> tools/refshots.py capture .claude/work/ref_new
    tools/refshots.py compare .claude/work/ref_old .claude/work/ref_new

Capture runs ./headhunter offscreen at a fixed 60 Hz step without movies, on a
COPY of headhunter.cfg (never touched) with max_fps=0, vsync=0 and a fixed
1280x720 window, so frame N is the same game state in every run.  At most three
runs in parallel (one run needs ~4.6 GB RAM).  Each run is stopped as soon as
its "[shot]" line appears.

Compare checks the frames present in <newdir> (so a partial capture with
names compares just those) and ignores the top 30 rows (FPS/draw-call line) and counts pixels whose
largest channel difference exceeds the threshold (default 8, --thr N).  Exit
code 1 if any frame differs or is missing.  diff_<name>.ppm shows the new frame
dimmed, with differing pixels in red.
"""
import os
import re
import subprocess
import sys
import tempfile
import time

# name, ahf index (2nd column of docs/durchspiel.md), frame, extra environment
# -- what each frame watches.  (1471) names fixed: 35 is LICENCE_A03, S22_GS is 12.
SET = [
    ("villa",      10, 300, {}),                      # translucent floor, sort (1454), shadow (1455), sky (1449)
    ("lab",        11, 400, {}),                      # shadow volumes on opaque floor (869)
    ("hq3",        15, 900, {}),                      # S27_HQ_3
    ("hq2",        27, 400, {}),                      # S48_HQ_2 (archive index 27, not "S27")
    ("office",     32, 400, {}),                      # LEILA_OFFICE
    ("gs_fog",     12, 900, {}),                      # S22_GS: outdoor fog table (919)
    ("vr_a03",     35, 900, {}),                      # LICENCE_A03, VR range
    ("c1",         45, 500, {}),                      # licence test: backdrop colours (1361), floor (1362)
    ("tunnel",     51, 605, {"HH_BIKE_TEST": "5:14511:57314:-3.16"}),   # bike, lighting (1451), radar (1446)
    ("mall",       22, 300, {}),                      # S37_39_MALL_SHOP
    ("mall_night", 22, 300, {"HH_NIGHT_VISION": "1"}),                  # night vision mask (1137)
]

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)          # pc_port/
MAX_PAR = 3
TIMEOUT = 120.0


def make_cfg(tmpdir):
    src = os.path.join(ROOT, "headhunter.cfg")
    lines = []
    if os.path.exists(src):
        with open(src) as f:
            lines = [l for l in f.read().splitlines()
                     if not re.match(r"\s*(max_fps|vsync|window_width|window_height)\s*=", l)]
    lines += ["max_fps=0", "vsync=0", "window_width=1280", "window_height=720"]
    cfg = os.path.join(tmpdir, "h.cfg")
    with open(cfg, "w") as f:
        f.write("\n".join(lines) + "\n")
    return cfg


def capture(outdir, names):
    exe = os.path.join(ROOT, "headhunter")
    if not os.path.exists(exe):
        sys.exit("refshots: ./headhunter missing -- build first (make headhunter)")
    todo = [s for s in SET if not names or s[0] in names]
    unknown = set(names) - {s[0] for s in SET}
    if unknown:
        sys.exit("refshots: unknown name(s): " + ", ".join(sorted(unknown)))
    os.makedirs(outdir, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="refshots.")
    cfg = make_cfg(tmp)
    running = []   # (name, proc, logpath, start, ppm)
    ok = True
    head = (subprocess.run(["git", "-C", ROOT, "log", "--oneline", "-1"],
                           capture_output=True, text=True).stdout.strip())
    with open(os.path.join(outdir, "INFO.txt"), "w") as f:
        f.write("commit: %s\ncaptured: %s\n" % (head, time.strftime("%Y-%m-%d %H:%M:%S")))

    def start(s):
        name, idx, frame, extra = s
        ppm = os.path.abspath(os.path.join(outdir, name + ".ppm"))
        if os.path.exists(ppm):
            os.remove(ppm)
        log = os.path.join(outdir, name + ".log")
        env = dict(os.environ, SDL_VIDEODRIVER="offscreen", HH_FMV="0", HH_FIXED_DT="60",
                   HH_SHOT_AT="%d:%s" % (frame, ppm))
        env.update(extra)
        lf = open(log, "w")
        p = subprocess.Popen([exe, "--config", cfg, "--scene", "1", "--ahf-index", str(idx),
                              "--discs", "1", "--gamepad", "0"],
                             cwd=ROOT, env=env, stdout=lf, stderr=subprocess.STDOUT)
        running.append((name, p, log, time.time(), ppm, lf))

    queue = list(todo)
    while queue or running:
        while queue and len(running) < MAX_PAR:
            start(queue.pop(0))
        time.sleep(0.5)
        for r in list(running):
            name, p, log, t0, ppm, lf = r
            with open(log, errors="replace") as f:
                done = "[shot]" in f.read()
            if done or p.poll() is not None or time.time() - t0 > TIMEOUT:
                if p.poll() is None:
                    p.terminate()
                    try:
                        p.wait(5)
                    except subprocess.TimeoutExpired:
                        p.kill()
                lf.close()
                running.remove(r)
                good = done and os.path.exists(ppm)
                ok &= good
                print("%-11s %s" % (name, "ok" if good else "FAILED (see %s)" % log))
    return 0 if ok else 1


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    # P6 header: magic, width, height, maxval, separated by whitespace (comments allowed)
    toks, pos = [], 0
    while len(toks) < 4:
        while data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b"#":
            pos = data.index(b"\n", pos) + 1
            continue
        end = pos
        while not data[end:end + 1].isspace():
            end += 1
        toks.append(data[pos:end])
        pos = end
    if toks[0] != b"P6":
        raise ValueError("%s: not a P6 PPM" % path)
    w, h = int(toks[1]), int(toks[2])
    return w, h, data[pos + 1:pos + 1 + w * h * 3]


def compare(refdir, newdir, thr):
    bad = 0
    print("%-11s %10s %6s  %s" % ("frame", "pixels", "max", "box (x0,y0)-(x1,y1)"))
    for name, _, _, _ in SET:
        a_p, b_p = os.path.join(refdir, name + ".ppm"), os.path.join(newdir, name + ".ppm")
        if not os.path.exists(b_p):
            continue                      # partial capture: only what newdir has
        if not os.path.exists(a_p):
            print("%-11s missing in %s" % (name, refdir))
            bad += 1
            continue
        w, h, a = read_ppm(a_p)
        w2, h2, b = read_ppm(b_p)
        if (w, h) != (w2, h2):
            print("%-11s size differs %dx%d vs %dx%d" % (name, w, h, w2, h2))
            bad += 1
            continue
        n, mx = 0, 0
        x0, y0, x1, y1 = w, h, -1, -1
        out = bytearray(len(b))
        for i in range(w * h):
            j = 3 * i
            d = max(abs(a[j] - b[j]), abs(a[j + 1] - b[j + 1]), abs(a[j + 2] - b[j + 2]))
            y = i // w
            if y >= 30 and d > thr:
                n += 1
                mx = max(mx, d)
                x = i - y * w
                x0, y0, x1, y1 = min(x0, x), min(y0, y), max(x1, x), max(y1, y)
                out[j], out[j + 1], out[j + 2] = 255, 0, 0
            else:
                out[j], out[j + 1], out[j + 2] = b[j] // 3, b[j + 1] // 3, b[j + 2] // 3
        with open(os.path.join(newdir, "diff_%s.ppm" % name), "wb") as f:
            f.write(b"P6\n%d %d\n255\n" % (w, h) + bytes(out))
        box = "(%d,%d)-(%d,%d)" % (x0, y0, x1, y1) if n else "-"
        print("%-11s %10d %6d  %s" % (name, n, mx, box))
        bad += (n > 0)
    return 1 if bad else 0


def main(argv):
    if len(argv) >= 2 and argv[1] == "list":
        for name, idx, frame, extra in SET:
            print("%-11s ahf %2d  frame %4d  %s" % (name, idx, frame,
                  " ".join("%s=%s" % kv for kv in extra.items())))
        return 0
    if len(argv) >= 3 and argv[1] == "capture":
        return capture(argv[2], argv[3:])
    if len(argv) >= 4 and argv[1] == "compare":
        thr = 8
        rest = argv[4:]
        if len(rest) == 2 and rest[0] == "--thr":
            thr = int(rest[1])
        return compare(argv[2], argv[3], thr)
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
