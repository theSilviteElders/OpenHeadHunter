#!/usr/bin/env python3
"""find_neighbour_base_reads.py -- findet Leser, die ein Global ueber eine
NACHBARBASIS plus Versatz anfassen statt ueber sein eigenes Literal.

todo.md (549)-(552). Die uebliche Suche nach dem Verbraucher eines Globals ist
der Literalscan: die Adresse als u32 im Abbild suchen und jede Fundstelle
ansehen. Der findet nichts, wenn das Global **ein Feld eines groesseren
Satzes** ist -- dann laedt der Code die BASIS und liest `@(disp,Rm)`, und die
Adresse des Feldes kommt im Abbild ueberhaupt nicht vor.

Genau daran sind in diesem Projekt zwei Absagen gescheitert:

  * (478) erklaerte den Leser der Simulationswelt-Parameter fuer prinzipiell
    unauffindbar. Er las ueber `welt[0x334]`.
  * (551) `API[306]`s "einzelnes Global ohne Leser" war das vierte Wort eines
    16-Byte-Satzes.

Dieses Werkzeug macht die Gegenprobe mechanisch: fuer eine Zieladresse alle
Basen im Fenster darunter (Vielfache von 4 bis +0x3c, weil `mov.l @(disp,Rm)`
nur `disp*4 <= 60` kann), deren Literal irgendwo im Abbild steht; fuer jedes
Literal die ladende Instruktion (`mov.l @(disp,PC),Rn`); und in den 12
Instruktionen danach ein `mov.l @(disp,Rm),Rn` mit passendem `Rm` und
passendem `disp`.

KONTROLLE, ohne die ein Nullergebnis nichts wert ist: ueber 300 zufaellige
BSS-Adressen findet das Werkzeug 5 Treffer (~1,7 %). Es findet also etwas,
wenn etwas da ist -- ein `-> 0 Treffer` ist ein Befund, keine kaputte Suche.
`--control N` wiederholt diese Stichprobe.

    python3 tools/find_neighbour_base_reads.py 0x8c25c104 [0x8c2e1d6c ...]
    python3 tools/find_neighbour_base_reads.py --control 300

GRENZEN, benannt: erfasst nur `mov.l @(disp,Rm),Rn` (Wortzugriffe) innerhalb
von 12 Instruktionen nach der Basisladung und nur Versaetze bis 0x3c. Ein
Zugriff ueber `@(R0,Rm)` mit berechnetem Index, ein weit entfernter Zugriff
oder ein Byte-/Wortzugriff faellt durch. Ein Treffer ist ein Beleg; ein
Nullergebnis grenzt ein, es beweist nicht.
"""
__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import collections
import os
import random
import struct
import sys

ROM = hh_data.rom_path()
BASE = 0x8c010000
LO, HI = 0x8c200000, 0x8c400000


def load():
    with open(ROM, 'rb') as f:
        return f.read()


def literal_index(b):
    lits = collections.defaultdict(list)
    for o in range(0, len(b) - 3, 4):
        v = struct.unpack_from('<I', b, o)[0]
        if LO <= v < HI:
            lits[v].append(BASE + o)
    return lits


def loaders(b, litaddr):
    """Alle `mov.l @(disp,PC),Rn`, die genau dieses Literal holen."""
    out = []
    start = max(0, litaddr - BASE - 1024)
    for o in range(start, litaddr - BASE, 2):
        w = struct.unpack_from('<H', b, o)[0]
        if (w >> 12) == 0xD and ((BASE + o + 4) & ~3) + (w & 0xFF) * 4 == litaddr:
            out.append((BASE + o, (w >> 8) & 0xF))
    return out


def check(b, lits, target, window=12):
    hits = []
    for d in range(4, 64, 4):
        base = target - d
        if base not in lits:
            continue
        for litaddr in lits[base]:
            for ins, reg in loaders(b, litaddr):
                for k in range(1, window + 1):
                    o = ins - BASE + k * 2
                    if o + 2 > len(b):
                        break
                    w = struct.unpack_from('<H', b, o)[0]
                    if (w >> 12) == 0x5 and ((w >> 4) & 0xF) == reg and (w & 0xF) * 4 == d:
                        hits.append((base, d, BASE + o))
    return hits


def main():
    args = sys.argv[1:]
    if not args:
        print(__doc__)
        return 2
    b = load()
    lits = literal_index(b)
    if args[0] == '--control':
        n = int(args[1]) if len(args) > 1 else 300
        random.seed(7)
        sample = random.sample(sorted(lits.keys()), min(n, len(lits)))
        pos = [t for t in sample if check(b, lits, t)]
        print('Kontrolle: von %d zufaelligen BSS-Adressen finden %d einen Leser '
              'ueber eine Nachbarbasis (%.1f %%)'
              % (len(sample), len(pos), 100.0 * len(pos) / len(sample)))
        for t in pos[:8]:
            h = check(b, lits, t)[0]
            print('   %s <- Basis %s +0x%x, gelesen bei %s'
                  % (hex(t), hex(h[0]), h[1], hex(h[2])))
        return 0
    rc = 0
    for a in args:
        target = int(a, 0)
        hits = check(b, lits, target)
        print('=== %s ===' % hex(target))
        for base, d, ins in hits:
            print('   LESER: Basis %s +0x%x, gelesen bei %s' % (hex(base), d, hex(ins)))
        print('   -> %d Treffer' % len(hits))
        if not hits:
            rc = 1
    return rc


if __name__ == '__main__':
    sys.exit(main())
