#!/usr/bin/env python3
"""Nie erwaehnte Abschnitte INNERHALB grosser ROM-Funktionen (1934).

  tools/abschnittsluecken.py [MinFunktion=0x600] [MinLuecke=0x100] [FUN_8c...]

Sammelt jede Adresse 0x8c...... aus src/, sdk/impl, docs/ und todo.md und nennt
je Funktion (Anfang laut ghidra_output) die laengsten Bereiche ohne Erwaehnung.
Eine Luecke ist ein Hinweis, kein Beweis: vor dem Bauen lesen."""
import os, re, sys, glob, bisect
top = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
minf = int(sys.argv[1], 0) if len(sys.argv) > 1 else 0x600
minl = int(sys.argv[2], 0) if len(sys.argv) > 2 else 0x100
only = int(sys.argv[3].replace('FUN_', ''), 16) if len(sys.argv) > 3 else None
fs = sorted(int(m[1], 16) for f in glob.glob(top + '/../ghidra_output/cd1/1ST_READ.BIN/FUN_8c*.c')
            if (m := re.search(r'FUN_(8c[0-9a-f]{6})\.c$', f)))
seen = set(); insrc = set()
files = glob.glob(top + '/src/*.[ch]') + glob.glob(top + '/sdk/impl/*.[ch]') + glob.glob(top + '/docs/*.md') + [top + '/todo.md']
for f in files:
    t = open(f, encoding='utf-8', errors='replace').read()
    a = {int(x, 16) for x in re.findall(r'8c[01][0-9a-f]{5}(?![0-9a-f])', t)}
    seen |= a
    if '/src/' in f: insrc |= a
    # Bereiche "0x8caaaaaa..0x8cbbbbbb" gelten als gelesen
    for x, y in re.findall(r'(8c[01][0-9a-f]{5})\s*(?:\.\.+|–|-|bis)\s*(?:0x)?(8c[01][0-9a-f]{5})', t):
        x, y = int(x, 16), int(y, 16)
        if 0 < y - x < 0x1000: seen.update(range(x, y + 1, 0x20))
s = sorted(seen); out = []
for i, a in enumerate(fs[:-1]):
    e = fs[i + 1]
    if e - a < minf or e - a > 0x10000 or (only and a != only): continue
    if a not in insrc and not only: continue
    p = [a] + s[bisect.bisect_right(s, a):bisect.bisect_left(s, e)] + [e]
    for x, y in zip(p, p[1:]):
        if y - x >= minl: out.append((y - x, a, x, y, e - a, len(p) - 2))
out.sort(reverse=True)
for d, a, x, y, sz, n in out[:60 if not only else 400]:
    print('%5d  FUN_%08x (%5d Byte, %3d Erwaehnungen)  0x%08x..0x%08x' % (d, a, sz, n, x, y))
