#!/usr/bin/env python3
"""Korpuszaehlung ueber die .ASW-`BSPT`-Baeume: gibt es Knoten mit genau EINEM Kind?

Warum: das ROM enthaelt VIER Baumlaeufer ueber denselben Baum, und sie sind sich
ueber den Blatttest nicht einig.

  FUN_8c1162e8  (Segment)        \
  FUN_8c1156cc  (Kugel, Einfuegen) >  Blatt <=> childA == 0 || childB == 0
  FUN_8c116018  (Kugel, Abfrage)  /
  FUN_8c012024  (Einzelpunkt)     -> Blatt <=> *(u32*)(node+0x10) == 0, also BEIDE

Die beiden Tests unterscheiden sich genau bei Knoten mit einem Kind. Ob sie
aequivalent sind, ist deshalb keine Frage an den Code, sondern an die DATEN --
und die beantwortet dieses Skript.

Plattenformat je Knoten (`FUN_8c0bc1ac`): 4 float Ebene, u16 childA, u16 childB,
u16 Regionsindex = 22 Byte. Kindindex 0 = kein Kind (Knoten 0 ist die Wurzel und
kann daher nie Kind sein).

Aufruf:  python3 tools/bspt_leaf_census.py [assets-Verzeichnis]
"""
__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import glob
import os
import struct
import sys

NODE_SIZE = 22


def sections(data):
    """Alle plausiblen BSPT-Sektionen einer Datei: (node_count, Datenoffset)."""
    out = []
    pos = 0
    while True:
        pos = data.find(b'BSPT', pos)
        if pos < 0:
            return out
        off = pos + 4
        if off + 2 > len(data):
            return out
        (n,) = struct.unpack_from('<H', data, off)
        off += 2
        if 0 < n < 8192 and off + n * NODE_SIZE <= len(data):
            out.append((n, off))
        pos += 4


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else hh_data.assets_root()
    files = sorted(glob.glob(os.path.join(root, '**', '*.ASW'), recursive=True) +
                   glob.glob(os.path.join(root, '**', '*.asw'), recursive=True))
    n_files = n_secs = 0
    tot = leaf = one = two = 0
    anomalies = []

    for path in files:
        data = open(path, 'rb').read()
        secs = sections(data)
        if not secs:
            continue
        n_files += 1
        for (count, off) in secs:
            n_secs += 1
            s_leaf = s_inner = 0
            max_child = 0
            for i in range(count):
                a, b = struct.unpack_from('<HH', data, off + i * NODE_SIZE + 16)
                tot += 1
                max_child = max(max_child, a, b)
                if a == 0 and b == 0:
                    s_leaf += 1
                    leaf += 1
                else:
                    s_inner += 1
                    if a == 0 or b == 0:
                        one += 1
                        anomalies.append(
                            ('EIN Kind', os.path.basename(path), i, a, b))
                    else:
                        two += 1
            if s_leaf != s_inner + 1:
                anomalies.append(
                    ('nicht streng binaer', os.path.basename(path),
                     count, s_leaf, s_inner))
            if max_child >= count:
                anomalies.append(
                    ('Kindindex ausserhalb', os.path.basename(path),
                     count, max_child, 0))

    print(f'Dateien mit BSPT : {n_files}')
    print(f'BSPT-Sektionen   : {n_secs}')
    print(f'Knoten gesamt    : {tot}')
    print(f'  beide Kinder 0 (Blatt nach BEIDEN Tests) : {leaf}')
    print(f'  genau EIN Kind 0 (Tests weichen ab)      : {one}')
    print(f'  zwei echte Kinder                        : {two}')
    print(f'  Blaetter - innere Knoten                 : {leaf - two}'
          f'  (erwartet: {n_secs}, ein Baum je Sektion)')
    if anomalies:
        print(f'\nAuffaelligkeiten: {len(anomalies)}')
        for a in anomalies[:20]:
            print('   ', a)
    else:
        print('\nKeine Auffaelligkeiten: jeder Baum ist streng binaer, '
              'alle Kindindizes im Bereich.')
    return 1 if anomalies else 0


if __name__ == '__main__':
    sys.exit(main())
