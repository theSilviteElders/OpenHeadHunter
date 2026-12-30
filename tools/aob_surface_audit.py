#!/usr/bin/env python3
"""Every surface of every .AOB: the texture the file names against the one the
game's parser stored (todo (2034)), the twin of asw_surface_audit.py.

    python3 tools/aob_surface_audit.py        # needs ./aob_walk and install/
"""
import collections
import glob
import re
import struct
import subprocess


def chunk_names(c):
    """texture of one SURS block before its reflection layer: a set of names"""
    for m in re.finditer(rb'(ENV[MS]|TEXT|TEXA)', c):
        t, q = m[1], m.end()
        if t.startswith(b'ENV'):
            return None
        if q + 2 > len(c):
            continue
        n = struct.unpack_from('<H', c, q)[0]
        s = c[q + 2:q + 1 + n]
        if not 1 < n < 64 or not re.fullmatch(rb'[\x20-\xff]+', s):
            continue
        out = {s.decode('latin1').lower()}
        if t == b'TEXA':
            q += 2 + n
            cnt = struct.unpack_from('<H', c, q)[0]
            q += 2
            for _ in range(min(cnt, 72)):
                n = struct.unpack_from('<H', c, q)[0]
                out.add(c[q + 2:q + 1 + n].decode('latin1').lower())
                q += 2 + n
        return out
    return None


tot = collections.Counter()
for p in sorted(glob.glob('install/data/**/*.AOB', recursive=True)):
    d = open(p, 'rb').read()
    want = [chunk_names(c) for c in d.split(b'SURSSLEN')[1:]]
    r = subprocess.run(['./aob_walk', '--surfaces', p], capture_output=True, timeout=30).stdout.decode('latin1')
    got = [m[1].strip() for m in re.finditer(r'^ {2}[ \d]\d (.{20,}?) [0-9a-f]{8} \d', r, re.M)]
    tot['Dateien'] += 1
    tot['Flaechen'] += len(want)
    name = p.split('/')[-1]
    if len(got) != len(want):
        tot['andere Anzahl'] += 1
        print(name, 'Datei', len(want), 'Port', len(got))
        continue
    bad = [(i, sorted(w)[:2] if w else '-', g) for i, (w, g) in enumerate(zip(want, got))
           if (g.lower() not in w if w else g not in ('', '-'))]
    if bad:
        tot['abweichend'] += len(bad)
        print(name, len(bad), 'von', len(want), bad[:4])
print(dict(tot))
