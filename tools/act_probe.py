#!/usr/bin/env python3
"""Offline reader for a .ACT collision tree -- completeness check + point query.

Two questions this answers without starting the game:

  1. Does the port's act_loader.c see the whole file? The parser here follows
     docs/formats.md's byte layout independently and prints consumed vs. file
     size. A file that ends exactly on the last point is fully described; a
     remainder means the spec (or the loader) is missing something.
  2. What lies above and below a given world position? `--at X Y Z` lists every
     polygon whose XZ outline contains that point, with its own Y and material
     index. That is a sharper answer than the runtime's nearest-centroid
     search, which is XZ-only and happily returns a polygon from another
     storey.

Written for todo.md (468), where the question was whether 19 crates placed
from the ROM's own table stand on the floor. The answer needed exactly this:
the runtime probe said "nothing below", and only a containment test over the
raw file could tell "the loader dropped it" apart from "the mesh has no
polygon there".

Usage:
    python3 tools/act_probe.py <file.ACT> [--at X Y Z]... [--quiet]
"""

import struct
import sys


def parse(path):
    d = open(path, 'rb').read()
    if d[0:4] != b'COLL' or d[4:8] != b'VERS':
        raise ValueError('not a .ACT file: %r' % d[0:8])
    ver = d[8:12]
    o = 12
    (declared,) = struct.unpack_from('<I', d, o)
    o += 4

    polys = []          # (surface_mask, [point index, ...])
    seen = [0]

    def node():
        nonlocal o
        seen[0] += 1
        is_internal = d[o]
        o += 1
        if is_internal == 1:
            left, right = struct.unpack_from('<hh', d, o)
            o += 4 + 16                      # children + split plane
            if left >= 0:
                node()
            if right >= 0:
                node()
        else:
            o += 2                           # flag_a, flag_b
            (mask,) = struct.unpack_from('<H', d, o)
            o += 2
            o += 1                           # flag_c
            count = d[o]
            o += 1
            for _ in range(count):
                vc = d[o]
                o += 1
                polys.append((mask, struct.unpack_from('<%dH' % vc, d, o)))
                o += 2 * vc

    node()
    (pcount,) = struct.unpack_from('<I', d, o)
    o += 4
    pts = [struct.unpack_from('<3f', d, o + i * 12) for i in range(pcount)]
    o += pcount * 12
    return dict(version=ver, declared=declared, nodes=seen[0], polys=polys,
                points=pts, consumed=o, size=len(d))


def contains_xz(pts, poly, x, z):
    """Standard crossing test in the XZ plane."""
    inside = False
    n = len(poly)
    for i in range(n):
        x1, _, z1 = pts[poly[i]]
        x2, _, z2 = pts[poly[(i + 1) % n]]
        if (z1 > z) != (z2 > z):
            if x < (x2 - x1) * (z - z1) / (z2 - z1) + x1:
                inside = not inside
    return inside


def main():
    argv = sys.argv[1:]
    if not argv:
        print(__doc__)
        return 1
    path = argv[0]
    quiet = '--quiet' in argv
    queries = []
    i = 1
    while i < len(argv):
        if argv[i] == '--at' and i + 3 < len(argv):
            queries.append(tuple(float(v) for v in argv[i + 1:i + 4]))
            i += 4
        else:
            i += 1

    a = parse(path)
    pts = a['points']
    if not quiet:
        print(path)
        print('  Version %s   Knoten angesagt %d, gelesen %d'
              % (a['version'].decode('latin1'), a['declared'], a['nodes']))
        print('  Polygone %d   Punkte %d' % (len(a['polys']), len(pts)))
        rest = a['size'] - a['consumed']
        print('  verbraucht %d von %d Byte -> Rest %d%s'
              % (a['consumed'], a['size'], rest,
                 '' if rest == 0 else '   *** die Datei ist nicht ausgelesen'))
        xs = [p[0] for p in pts]
        ys = [p[1] for p in pts]
        zs = [p[2] for p in pts]
        print('  Huelle X %.0f..%.0f  Y %.0f..%.0f  Z %.0f..%.0f'
              % (min(xs), max(xs), min(ys), max(ys), min(zs), max(zs)))

    for (qx, qy, qz) in queries:
        hits = []
        for mask, idx in a['polys']:
            if len(idx) < 3:
                continue
            px = [pts[i][0] for i in idx]
            pz = [pts[i][2] for i in idx]
            if qx < min(px) or qx > max(px) or qz < min(pz) or qz > max(pz):
                continue
            if contains_xz(pts, idx, qx, qz):
                py = [pts[i][1] for i in idx]
                hits.append((sum(py) / len(py), mask & 0x3f, mask >> 6))
        hits.sort()
        print('  (%.0f, %.0f, %.0f) -> %d Polygon(e) ueber dieser XZ-Stelle'
              % (qx, qy, qz, len(hits)))
        for y, mat, cat in hits:
            print('      Y %8.1f  (%+.1f)  Material %2d  Kategorien 0x%03x'
                  % (y, y - qy, mat, cat))
    return 0


if __name__ == '__main__':
    sys.exit(main())
