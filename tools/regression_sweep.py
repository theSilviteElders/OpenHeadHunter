#!/usr/bin/env python3
"""Compare the two halves of a tools/regression_sweep.sh run.

Reports, per archive, how many error-ish log lines each build produced and
which distinct signatures the change fixed or introduced. Signatures are the
log lines with digits collapsed, so "slot 3" and "slot 17" count as one.

The useful output is the NEW list: everything else is noise you already had.
An archive whose runs loaded no AHF at all is skipped rather than counted --
that is a broken run, not a clean one, and counting it as "zero errors"
silently inverts the result.

Usage: tools/regression_sweep.py [sweep-outdir]
"""

import os
import re
import sys
from collections import Counter

OUT = sys.argv[1] if len(sys.argv) > 1 else '/tmp/hh_sweep'
LOGS = os.path.join(OUT, 'logs')
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

BAD = re.compile(r'not found|invalid|failed|error|out of range|overflow|'
                 r'underflow|truncated|bad magic|Segmentation', re.I)
LOADED = re.compile(r'^\[ahf\] Loaded', re.M)


def read(path):
    try:
        with open(path, errors='replace') as f:
            return f.read()
    except OSError:
        return None


def signatures(text):
    return {re.sub(r'\d+', 'N', line)
            for line in text.splitlines() if BAD.search(line)}


def main():
    src = read(os.path.join(ROOT, 'src', 'game_main.c')) or ''
    names = re.findall(r'"([A-Z0-9_]+\.AHF)"', src)

    print(f"{'idx':>3} {'archive':26} {'baseline':>9} {'current':>8} "
          f"{'fixed':>6} {'new':>5}")
    fixed_all, new_all = set(), set()
    tb = tc = 0

    for i in range(len(names)):
        b = read(os.path.join(LOGS, f'baseline_{i}.log'))
        c = read(os.path.join(LOGS, f'current_{i}.log'))
        if b is None or c is None:
            continue
        if not LOADED.search(b) or not LOADED.search(c):
            print(f"{i:3d} {names[i]:26} SKIPPED - a run loaded no archive")
            continue

        bs, cs = signatures(b), signatures(c)
        bn = sum(1 for l in b.splitlines() if BAD.search(l))
        cn = sum(1 for l in c.splitlines() if BAD.search(l))
        tb += bn
        tc += cn
        fixed_all |= bs - cs
        new_all |= cs - bs
        print(f"{i:3d} {names[i]:26} {bn:9d} {cn:8d} "
              f"{len(bs - cs):6d} {len(cs - bs):5d}")

    print(f"{'':3} {'TOTAL error lines':26} {tb:9d} {tc:8d}")
    print(f"\ndistinct signatures fixed: {len(fixed_all)}   new: {len(new_all)}")

    by_sub = Counter(m.group(1) if (m := re.match(r'\s*\[(\w+)\]', s)) else '?'
                     for s in fixed_all)
    print("fixed, by subsystem:", dict(by_sub))

    # A signature is only genuinely new if the BASELINE never produced it in
    # ANY archive. The per-archive columns above compare baseline_N against
    # current_N, so a signature moves into the "new" set merely because that
    # index's two runs got different distances through their level -- and how
    # far a 15 s run gets varies a lot between runs of the *same* binary.
    # One measured case: MAINMENU logged 27000 lines in the sweep's baseline
    # and 732 in its current, while six isolated re-runs of both binaries gave
    # 445 lines every time. All five "new" signatures that sweep reported were
    # present in the baseline too, just under other archive indices.
    #
    # So this is the column to read. Anything listed here really was absent
    # from the entire baseline sweep.
    everywhere_b, everywhere_c = set(), set()
    for i in range(len(names)):
        b = read(os.path.join(LOGS, f'baseline_{i}.log'))
        c = read(os.path.join(LOGS, f'current_{i}.log'))
        if b:
            everywhere_b |= signatures(b)
        if c:
            everywhere_c |= signatures(c)
    corpus_new = everywhere_c - everywhere_b

    print("\n=== NEW signatures, per archive (noisy -- see corpus-wide below) ===")
    for line in sorted(new_all):
        print("  ", line.strip()[:160])
    if not new_all:
        print("   (none)")

    print("\n=== NEW signatures, CORPUS-WIDE (absent from the whole baseline) ===")
    for line in sorted(corpus_new):
        print("  ", line.strip()[:160])
    if not corpus_new:
        print("   (none)")


if __name__ == '__main__':
    main()
