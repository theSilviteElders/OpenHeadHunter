#!/usr/bin/env python3
"""(1221) compare HH_AOB_SUM (port, aob_walk) against ROMSUM (recomp bench
BENCH_AOB): per model and array, byte count + FNV-1a of the data."""
import sys
def load(p, key):
    d = {}
    for l in open(p, errors='replace'):
        f = l.split()
        if f and f[0] == key:
            d[f[1].upper()] = {f[i]: (int(f[i+1]), f[i+2]) for i in range(2, len(f), 3)}
    return d
port, rom = load(sys.argv[1], 'SUM'), load(sys.argv[2], 'ROMSUM')
both = sorted(set(port) & set(rom))
bad = {}
for n in both:
    for t, (rb, rh) in rom[n].items():
        if t not in port[n]: continue
        pb, ph = port[n][t]
        if (pb, ph) != (rb, rh):
            bad.setdefault(t, []).append((n, rb, pb))
print(f'{len(both)} Modelle auf beiden Seiten')
for t in ('POIN', 'UVVE', 'ARGB', 'NVER', 'ECKE', '3DTM', 'E3DT', 'FARB'):
    b = bad.get(t, [])
    print(f'  {t}: {len(both)-len(b)} gleich, {len(b)} verschieden' + (''.join(f'\n     {n}: ROM {r} Byte, Port {p}' for n, r, p in b[:6])))
sys.exit(1 if bad else 0)
