#!/usr/bin/env python3
"""Find, for ROM functions the port does not cite, the most similar functions it does.

    python3 tools/similar_functions.py                  # clones of ported functions
    python3 tools/similar_functions.py --of 0x8c0a523a  # nearest functions of one
    python3 tools/similar_functions.py --csv out.csv    # all of them, with callers

Every function is walked along its control flow.  Compared are the shape of the
code (instruction trigrams without registers, displacements and literals) and
what it touches: constants, addresses of globals, structure offsets, callees.
Rare features weigh more (idf).  Shape alone proves nothing for short bodies,
so the instruction count is always printed.
"""
import bisect, collections, csv, math, os, re, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import count_functions as C

ROM = 'install/disc1/1ST_READ.BIN'
BASE = 0x8c010000


class Code:
    def __init__(self, starts):
        self.rom = open(ROM, 'rb').read()
        self.starts = starts
        self.set = set(starts)

    def w(self, a):
        o = a - BASE
        return struct.unpack_from('<H', self.rom, o)[0] if 0 <= o < len(self.rom) - 1 else None

    def l(self, a):
        o = a - BASE
        return struct.unpack_from('<I', self.rom, o)[0] if 0 <= o < len(self.rom) - 3 else 0

    def walk(self, start):
        """addresses of the instructions reached from start"""
        seen, todo = set(), [start]
        i = bisect.bisect_right(self.starts, start)
        end = self.starts[i] if i < len(self.starts) else start + 0x4000
        while todo:
            pc = todo.pop()
            while pc not in seen and start <= pc < end:
                o = self.w(pc)
                if o is None:
                    break
                seen.add(pc)
                hi = o >> 8
                if hi in (0x89, 0x8b, 0x8d, 0x8f):              # bt bf bt/s bf/s
                    d = o & 0xff
                    todo.append(pc + 4 + 2 * (d - 256 if d > 127 else d))
                    if hi & 4:
                        seen.add(pc + 2)
                        pc += 2
                elif o >> 12 == 0xa:                            # bra
                    d = o & 0xfff
                    seen.add(pc + 2)
                    todo.append(pc + 4 + 2 * (d - 4096 if d > 2047 else d))
                    break
                elif o in (0x000b, 0x002b) or o & 0xf0ff in (0x402b, 0x0023):
                    seen.add(pc + 2)                            # rts rte jmp braf
                    break
                pc += 2
        return sorted(seen)

    def features(self, start):
        ins = self.walk(start)
        shape, data, calls = [], set(), set()
        for pc in ins:
            o = self.w(pc)
            top = o >> 12
            if top == 0xd:
                v = self.l((pc & ~3) + 4 + 4 * (o & 0xff))
                k = 'L'
                if v in self.set:
                    calls.add(v)
                elif 0x8c010000 <= v < 0x8d000000:
                    data.add(('g', v))
                elif v:
                    data.add(('c', v))
            elif top == 9:
                v = self.w(pc + 4 + 2 * (o & 0xff)) or 0
                data.add(('c', v))
                k = 'W'
            elif top == 0xb:
                d = o & 0xfff
                calls.add(pc + 4 + 2 * (d - 4096 if d > 2047 else d))
                k = 'B'
            elif top in (1, 5):
                k = '%x' % top
                if o >> 8 & 15 != 15 and (o >> 4 & 15) != 15:
                    data.add(('o', 4 * (o & 15)))
            elif top in (7, 0xe):
                k = '%x' % top
                if not 0xf8 <= o & 0xff and o & 0xff > 16:
                    data.add(('i', o & 0xff))
            elif top in (8, 0xa, 0xc):
                k = '%x' % (o >> 8)
            else:
                k = '%x%x' % (top, o & 15)
                if top in (0, 4):
                    k = '%x%02x' % (top, o & 0xff if o & 15 not in (4, 5, 6, 12, 13, 14, 15, 7) else o & 15)
            shape.append(k)
        tri = collections.Counter(zip(shape, shape[1:], shape[2:]))
        return len(ins), tri, data | {('f', c) for c in calls}, calls


def tables():
    funcs = C.load_functions()
    starts = sorted(funcs)
    src = C.cited([p for d in ('src', 'sdk/impl') for p in C.glob.glob(d + '/**/*.[ch]', recursive=True)], starts)
    api, eff = C.api_handlers(funcs)
    game = [a for a in starts if a < C.SDK_START]
    port = {a for a in game if a in eff or a in src and a not in api}
    code = Code(starts)
    return funcs, game, port, api, {a: code.features(a) for a in game}, code


def cosine(a, b, na, nb):
    if len(a) > len(b):
        a, b = b, a
    s = sum(v * b.get(k, 0) for k, v in a.items())
    return s / (na * nb) if na and nb else 0.0


def main():
    funcs, game, port, api, F, code = tables()
    df_t, df_d = collections.Counter(), collections.Counter()
    for n, tri, data, calls in F.values():
        df_t.update(tri.keys())
        df_d.update(data)
    N = len(F)
    T, D = {}, {}
    for a, (n, tri, data, calls) in F.items():
        t = {k: (1 + math.log(v)) * math.log(N / df_t[k]) for k, v in tri.items()}
        d = {k: math.log(N / df_d[k]) for k in data}
        T[a] = t, math.sqrt(sum(v * v for v in t.values()))
        D[a] = d, math.sqrt(sum(v * v for v in d.values()))
    callers = collections.defaultdict(set)
    for a, f in F.items():
        for c in f[3]:
            callers[c].add(a)

    def near(a, pool, k=3):
        out = []
        n = F[a][0]
        for b in pool:
            if b == a or not 0.5 <= (F[b][0] + 4) / (n + 4) <= 2:
                continue
            t = cosine(T[a][0], T[b][0], T[a][1], T[b][1])
            if t < .25:
                continue
            d = cosine(D[a][0], D[b][0], D[a][1], D[b][1])
            out.append((t, d, b))
        return sorted(out, key=lambda x: -(x[0] + x[1]))[:k]

    if '--of' in sys.argv:
        a = int(sys.argv[sys.argv.index('--of') + 1], 16)
        print('%08x %s: %d instructions, callers %s' % (a, funcs[a], F[a][0], ' '.join('%08x' % c for c in sorted(callers[a]))))
        for t, d, b in near(a, game, 12):
            print('  shape %.2f  data %.2f  %08x  %3d instr.  %s' % (t, d, b, F[b][0], 'in port' if b in port else ''))
        return
    naf = [a for a in game if a not in port]
    rows = []
    for a in naf:
        c = callers[a]
        ref = bool(c) or code.rom.find(struct.pack('<I', a)) >= 0
        rows.append((a, F[a][0], 'api' if a in api else 'dead' if not ref else '', len(c), len(c & port), near(a, port)))
    if '--csv' in sys.argv:
        with open(sys.argv[sys.argv.index('--csv') + 1], 'w', newline='') as f:
            w = csv.writer(f)
            w.writerow('address instructions note callers callers_in_port similar shape data'.split())
            for a, n, note, c, cp, nb in rows:
                b = nb[0] if nb else (0, 0, 0)
                w.writerow(['0x%08x' % a, n, note, c, cp, '0x%08x' % b[2] if nb else '', '%.2f' % b[0], '%.2f' % b[1]])
    hits = [r for r in rows if r[5] and r[1] >= 12 and r[5][0][0] >= .9]
    print('not in the port: %d (inert api handlers %d, unreferenced %d); called by a ported function: %d; near clone (shape >= .9, >= 12 instr.) of a ported function: %d'
          % (len(rows), sum(r[2] == 'api' for r in rows), sum(r[2] == 'dead' for r in rows), sum(r[4] > 0 for r in rows), len(hits)))
    for a, n, note, c, cp, nb in sorted(hits, key=lambda r: -r[1]):
        print('%08x %4d instr. callers %2d (%2d ported) %-4s ~ %s' % (a, n, c, cp, note, '  '.join('%08x %.2f/%.2f' % (b, t, d) for t, d, b in nb[:2])))


if __name__ == '__main__':
    main()
