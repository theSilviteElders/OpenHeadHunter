#!/usr/bin/env python3
"""Inventar der HH_*-Umgebungsvariablen des Ports.

Liest jedes `getenv("HH_...")` in src/ und sdk/impl/ und druckt eine Markdown-
Tabelle: Variable, Fundstelle(n), und der Kommentar, der der Fundstelle am
naechsten steht (dieselbe Zeile, sonst bis zu vier Zeilen davor). Die Doku
entsteht aus dem Code, damit sie nicht altert:

    python3 tools/env_vars.py > docs/env_vars.md
"""
import os, re, sys, glob

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FILES = sorted(glob.glob(os.path.join(ROOT, 'src', '*.c')) +
               glob.glob(os.path.join(ROOT, 'sdk', 'impl', '*.c')))
PAT = re.compile(r'getenv\(\s*"(HH_[A-Z0-9_]+)"')

def clean(c):
    c = re.sub(r'^\s*(/\*+|\*+/|\*|//)\s?', '', c).strip()
    c = re.sub(r'\s*\*/\s*$', '', c)
    return c

def comment_near(lines, i):
    """Der Kommentar auf der Zeile selbst, sonst der Blockkommentar, der (bis
    zu drei Codezeilen darueber) endet."""
    same = lines[i]
    m = re.search(r'/\*\s*(.*?)\s*\*/', same) or re.search(r'//\s*(.*)$', same)
    if m and m.group(1).strip():
        return m.group(1).strip()
    k = i - 1
    skipped = 0
    while k >= 0 and skipped < 9:
        s = lines[k].strip()
        if s.endswith('*/') or s.startswith('//'):
            break
        k -= 1; skipped += 1
    if k < 0 or skipped >= 9:
        return ''
    out = []
    while k >= 0:
        s = lines[k].strip()
        if s.startswith('//'):
            out.insert(0, clean(s))
            if k == 0 or not lines[k - 1].strip().startswith('//'):
                break
            k -= 1; continue
        out.insert(0, clean(s))
        if s.startswith('/*'):
            break
        k -= 1
    return ' '.join(x for x in out if x)

found = {}
for f in FILES:
    with open(f, encoding='utf-8', errors='replace') as fh:
        lines = fh.read().split('\n')
    for i, ln in enumerate(lines):
        for m in PAT.finditer(ln):
            name = m.group(1)
            rel = os.path.relpath(f, ROOT)
            found.setdefault(name, []).append((rel, i + 1, comment_near(lines, i)))

print('# HH_*-Umgebungsvariablen des Ports\n')
print('Erzeugt von `tools/env_vars.py` aus jedem `getenv("HH_...")` in `src/` und `sdk/impl/`;')
print('der Kommentar ist der, der im Code neben der Abfrage steht. %d Variablen.\n' % len(found))
print('| Variable | Fundstelle | Kommentar im Code |')
print('|---|---|---|')
for name in sorted(found):
    sites = found[name]
    where = ', '.join('`%s:%d`' % (r, l) for r, l, _ in sites[:3]) + (' …' if len(sites) > 3 else '')
    note = next((c for _, _, c in sites if c), '')
    note = note.replace('|', '\\|')
    if len(note) > 220:
        note = note[:217] + '…'
    print('| `%s` | %s | %s |' % (name, where, note))
