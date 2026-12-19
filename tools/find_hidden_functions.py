#!/usr/bin/env python3
"""Findet BLATTfunktionen, die Ghidra gar nicht erst angelegt hat.

Abgrenzung, gemessen statt behauptet
------------------------------------
`find_missing_functions.py --all` deckt dasselbe Feld weitgehend ab und ist
das Werkzeug der Wahl. Von den 298 Kandidaten dieses Skripts stehen **280
bereits** in dessen 720 Adressen -- darunter `0x8c098348`, der Fund, fuer den
dieses Skript ueberhaupt geschrieben wurde. Die urspruengliche Begruendung
(„eine dritte Kategorie, die kein vorhandenes Werkzeug sehen kann") war
falsch; siehe die Retraktion in todo.md (199).

Was bleibt, ist eine echte, klein umrissene Luecke: jenes Werkzeug sucht nach
`sts.l pr,@-r15` und nennt als eigene Grenze „leaf functions that never touch
PR are invisible to step 1". Genau die findet dieses hier -- **18 Adressen,
davon 10 ohne jeden Aufrufer**, im Spielbereich fuenf, alle fuenf tot und alle
fuenf ohne PR-Sicherung. Vier davon liegen im 2D-Kollisionshelfer-Nest um
`FUN_8c0977c2`.

Verfahren
---------
Fuer jedes Paar benachbarter Ghidra-Funktionen wird der Bereich dazwischen
nach `rts` (`0x000b`) abgesucht. Steht hinter einem `rts` (plus Verzoegerungs-
schlitz und etwaigem Fuellsel) ein plausibler Funktionsprolog -- ein Push auf
`@-r15` gefolgt von einem `add #-imm,r15` innerhalb der ersten zwoelf
Halbwoerter --, und endet der Rest selbst wieder mit `rts`, ist das ein
Kandidat.

Danach wird geprueft, ob irgendetwas den Kandidaten erreicht:

* ein 32-Bit-Literal seiner Adresse irgendwo im Abbild (jeder Byteversatz),
* ein `bsr`/`bra` in Reichweite (+-4 KB; gesucht wird in +-32 KB).

Beides negativ => tot. Beides ist eine Aussage ueber DIESES Abbild, nicht
ueber das Spiel: ein `jsr @Rn` mit anders berechneter Adresse bliebe
unsichtbar. Dieser Uebersetzer baut Funktionszeiger aber ueber den
Literalpool, deshalb traegt der Schluss hier.

Grenzen
-------
*   Die ausgegebene Groesse ist der Abstand zur **naechsten Ghidra-Funktion**,
    nicht die Laenge des Kandidaten. Liegen mehrere Kandidaten in derselben
    Luecke, ueberlappen ihre Angaben zwangslaeufig (Beispiel: `0x8c097c40`
    meldet 0x3bc Byte, obwohl schon bei `0x8c097cb4` der naechste Kandidat
    beginnt).
*   Luecken groesser als `MAX_RANGE` werden uebersprungen -- dort steht
    typischerweise ein unpartitionierter Daten-/Bibliotheksbereich, und die
    Trefferzahl waere Rauschen.
*   Ein `rts`-Halbwort im Literalpool kann einen Kandidaten erfinden. Jeder
    Treffer gehoert disassembliert, bevor man ihm glaubt.

Aufruf:  python3 tools/find_hidden_functions.py [rom] [ghidra_output_dir]
"""
__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import collections
import os
import re
import struct
import sys

BASE = 0x8c010000
RTS = 0x000b
MAX_RANGE = 0x1000      # groessere Luecken sind unpartitionierte Datenbereiche
MIN_BODY = 0x40         # kuerzeres ist eher ein Literalpool-Zufall
PROLOGUE_WINDOW = 12    # Halbwoerter


def is_push(w):
    """mov.l Rm,@-r15  /  sts.l pr,@-r15  /  fmov FRm,@-r15"""
    if (w & 0xF00F) == 0x2006 and (w >> 8) & 0xF == 0xF:
        return True
    if w == 0x4F22:
        return True
    if (w & 0xF00F) == 0xF00B and (w >> 8) & 0xF == 0xF:
        return True
    return False


def is_frame(w):
    """add #-imm,r15"""
    return (w & 0xFF00) == 0x7F00 and (w & 0x80)


def main():
    rom = sys.argv[1] if len(sys.argv) > 1 else hh_data.rom_path()
    gdir = sys.argv[2] if len(sys.argv) > 2 else '../ghidra_output/cd1/1ST_READ.BIN'
    data = open(rom, 'rb').read()

    def hw(addr):
        return struct.unpack_from('<H', data, addr - BASE)[0]

    funcs = sorted(int(m.group(1), 16)
                   for f in os.listdir(gdir)
                   for m in [re.match(r'FUN_(8c[0-9a-f]{6})\.c$', f)] if m)
    print(f'Ghidra-Funktionen: {len(funcs)}')

    found = collections.defaultdict(list)
    for i, start in enumerate(funcs[:-1]):
        stop = funcs[i + 1]
        if stop - start > MAX_RANGE:
            continue
        a = start
        while a + 4 < stop:
            if hw(a) == RTS:
                p = a + 4                       # Verzoegerungsschlitz ueberspringen
                while p + 2 < stop and hw(p) in (0x0009, 0x0000):
                    p += 2
                seg = [hw(p + 2 * k) for k in range(PROLOGUE_WINDOW)
                       if p + 2 * k + 2 <= stop]
                if (seg and is_push(seg[0]) and any(is_frame(w) for w in seg)
                        and stop - p >= MIN_BODY
                        and any(hw(q) == RTS for q in range(p, stop, 2))):
                    found[start].append((p, stop))
            a += 2

    def referenced(addr):
        """(Literaltreffer, PC-relative Treffer)"""
        lits = []
        pat = struct.pack('<I', addr)
        i = 0
        while True:
            i = data.find(pat, i)
            if i < 0:
                break
            lits.append(BASE + i)
            i += 1
        rels = []
        lo = max(BASE, addr - 0x8000)
        hi = min(BASE + len(data) - 2, addr + 0x8000)
        for a in range(lo, hi, 2):
            w = hw(a)
            top = w >> 12
            if top in (0xA, 0xB):
                disp = w & 0xFFF
                if disp & 0x800:
                    disp -= 0x1000
                if a + 4 + disp * 2 == addr:
                    rels.append(a)
        return lits, rels

    total = sum(len(v) for v in found.values())
    print(f'Kandidaten: {total} in {len(found)} Luecken\n')
    dead = live = 0
    for start in sorted(found):
        for (p, stop) in found[start]:
            lits, rels = referenced(p)
            if lits or rels:
                live += 1
                tag = f'GERUFEN  Literale={[hex(x) for x in lits]} PC-rel={[hex(x) for x in rels]}'
            else:
                dead += 1
                tag = 'TOT (kein Literal, kein bsr/bra)'
            print(f'  {p:#010x}  {stop - p:#6x} Byte  hinter FUN_{start:08x}  {tag}')
    print(f'\ntot: {dead}   gerufen: {live}')


if __name__ == '__main__':
    main()
