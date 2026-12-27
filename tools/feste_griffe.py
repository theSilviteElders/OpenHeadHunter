#!/usr/bin/env python3
"""Skriptbefehle, bei denen ein Argument meist aus einer Variablen kommt, an
wenigen Stellen aber als feste Zahl dasteht (1935).  So fiel (1934) auf, dass
Levelklaenge ueber ihre Platznummer angesprochen werden.

  tools/feste_griffe.py <Ordner mit inspect_asb-Ausgaben *.txt>"""
import re, sys, glob, os, collections
P = collections.defaultdict(lambda: [collections.Counter(), collections.Counter(), collections.defaultdict(set)])
for f in glob.glob(sys.argv[1] + '/*.txt'):
    L = []
    for l in open(f, errors='replace'):
        m = re.match(r'\s+\d+\s+([A-Z_]+)\s+(\S*)\s*(.*)', l)
        if m: L.append(m.groups())
    for i, (op, a, _) in enumerate(L):
        if op != 'CALL_API': continue
        j = i - 1; k = 0
        while j >= 0 and k < 10:                 # von rechts: Argument k
            o, v, _c = L[j]
            if o.startswith('PUSH_INT'): kind, val, j = 'zahl', int(v, 16), j - 1
            elif o.startswith('PUSH_FLT'): kind, val, j = 'float', None, j - 1
            elif o.startswith('DEREF') and j and L[j-1][0].startswith('ADDR'): kind, val, j = 'var', None, j - 2
            elif o == 'ADDR_B' or o == 'ADDR_A': kind, val, j = 'adr', None, j - 1
            elif o == 'EVENT_ARG': kind, val, j = 'var', None, j - 1
            else: break
            r = P[(int(a), k)]; r[0][kind] += 1
            if kind == 'zahl':
                val = val - (1 << 32) if val >> 31 else val
                r[1][val] += 1; r[2][val].add(os.path.basename(f)[:-8])
            k += 1
for (n, k), (c, v, w) in sorted(P.items(), key=lambda x: -x[1][0]['var']):
    z = {x: y for x, y in v.items() if x > 0}
    if c['var'] >= 8 and z and sum(z.values()) <= 0.25 * c['var']:
        print('API[%d] Arg %d v.r.: %d Variable, %d Zahl > 0: %s' % (n, k, c['var'], sum(z.values()),
              ', '.join('%d (%s)' % (x, '/'.join(sorted(w[x])[:3])) for x in sorted(z)[:8])))
