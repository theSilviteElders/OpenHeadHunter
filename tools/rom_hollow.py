#!/usr/bin/env python3
"""rom_hollow.py -- tut die ROM-Funktion eines CALL_API-Eintrags ueberhaupt etwas?

Anlass: todo.md (768). `tools/progress_bars.py --verbose` fuehrt einen Eimer
"faithful: the DC function is hollow too (ROM census)" -- Handler, die im Port
nichts tun, weil die DC-Funktion selbst leer sei. Acht davon werden auf cd1
wirklich gerufen, einer 55 Mal (`API[139]`). Die Einstufungen stuetzten sich
aufs DEKOMPILAT, und das Verzeichnis haelt fest: "Ghidra luegt bei FPU und
schweigt". Eine Funktion, die vier Floats poppt und "nichts" damit tut, ist
genau der Fall, in dem Ghidra Speicher verschluckt.

Also die Pruefung am ROHCODE, mechanisch:

  * Ein SPEICHER zaehlt nur, wenn sein Ziel NICHT der Stapelzeiger r15 ist.
    Speicher in den eigenen Rahmen verfallen beim `rts` -- `API[139]` speichert
    seine vier Floats sehr wohl, aber nach `@(r0,r15)`, und `add #20,r15`
    wirft sie weg. "Ghidra hat den Speicher verschluckt" und "der Speicher geht
    in einen toten Rahmen" sehen im Dekompilat gleich aus und sind nicht
    dasselbe.
  * Ein AUFRUF zaehlt nur, wenn sein Ziel kein Pop/Push-Helfer der VM ist.

**Die Pruefung prueft sich selbst.** Bevor sie irgendetwas "hohl" nennt, laeuft
sie ueber vier Eintraege, deren Wirkung in (754)/(755)/(757)/(760) belegt ist.
Nennt sie einen davon hohl, bricht sie ab -- ein Filter, der immer "hohl" sagt,
beweist ueber sein Weggefiltertes nichts.

Bekannte Unschaerfe, in die sichere Richtung: ein DATENliteral im Bereich des
Abbilds (z.B. eine Tabellenbasis) zaehlt als moegliches Aufrufziel, und ein in
den Code eingestreuter Literalpool kann als Speicher dekodiert werden. Beides
macht aus "hohl" hoechstens "wirkt" -- nie umgekehrt.

    python3 tools/rom_hollow.py 139 74 387        # diese Eintraege
    python3 tools/rom_hollow.py --faithful        # der ganze "hohl"-Eimer
"""
__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import argparse
import os
import re
import subprocess
import sys

ROM = hh_data.rom_path()
IMAGE_LO, IMAGE_HI = 0x8c010000, 0x8c190000

# Die Pop-/Push-Helfer der ASB-VM (FUN_8c0dc150/162/178/18a). Ein Aufruf darauf
# bewegt nur den Skriptstapel.
HELPERS = {0x8c0dc150, 0x8c0dc162, 0x8c0dc178, 0x8c0dc18a}

# Kontrollen: Wirkung in todo.md belegt -- (754) Spurenallokator, (755)
# Respawn, (757) Sichtbarkeitsbyte obj+3, (760) Emitter starten/anhalten.
CONTROLS = (216, 570, 614, 575)


def api_table():
    s = open(os.path.join(os.path.dirname(__file__), 'inspect_asb.py')).read()
    return {int(a): int(b, 16) for a, b in re.findall(r'(\d+):\s*0x([0-9a-f]+)', s)}


def classify(addr, depth=2, _seen=None):
    """(768) `depth`: wie tief Aufrufziele selbst geprueft werden. Die erste
    Fassung zaehlte JEDEN Aufruf als Wirkung und meldete damit fuenf Eintraege
    aus dem "hohl"-Eimer als wirksam -- alle fuenf rufen eine Funktion, die
    nur `return;` (bzw. `return 0;`) enthaelt. Hohl eine Ebene tiefer. Der
    Pruefer war zu streng, nicht die Einstufung."""
    _seen = set() if _seen is None else _seen
    _seen.add(addr)
    out = subprocess.run(['python3', os.path.join(os.path.dirname(__file__), 'sh4_disasm.py'),
                          ROM, hex(addr), '--until-rts'],
                         capture_output=True, text=True).stdout
    lines = out.splitlines()
    stores, targets = [], set()
    for ln in lines:
        m = re.search(r'\b(mov\.[bwl]|fmov(?:\.s)?)\s+\S+,@(\(\S+,)?(r\d+)\)?', ln)
        if m and m.group(3) != 'r15':
            stores.append(ln.strip())
        m = re.search(r'=\s*0x([0-9a-f]{8})\s*\(->', ln)
        if m:
            t = int(m.group(1), 16)
            if t not in HELPERS and IMAGE_LO <= t < IMAGE_HI:
                targets.add(t)
    if depth > 0:
        real = set()
        for t in targets:
            if t in _seen:
                real.add(t)            # Rekursion: vorsichtshalber als Wirkung
                continue
            _, st2, tg2 = classify(t, depth - 1, _seen)
            if st2 or tg2:
                real.add(t)
        targets = real
    return len(lines), stores, sorted(targets)


def faithful_bucket():
    out = subprocess.run(['python3', os.path.join(os.path.dirname(__file__), 'progress_bars.py'),
                          '--verbose'], capture_output=True, text=True).stderr
    m = re.search(r'faithful:.*?\n([0-9 ]+)\n', out)
    return [int(x) for x in m.group(1).split()] if m else []


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('indices', nargs='*', type=int)
    ap.add_argument('--faithful', action='store_true',
                    help='den ganzen "DC-Funktion selbst hohl"-Eimer pruefen')
    args = ap.parse_args()
    tab = api_table()

    bad = []
    for c in CONTROLS:
        n, st, tg = classify(tab[c])
        if not st and not tg:
            bad.append(c)
    if bad:
        print('KONTROLLE FEHLGESCHLAGEN: bekannt wirksame Eintraege %s werden '
              'hohl genannt -- der Pruefer ist blind, keine Aussage.' % bad, file=sys.stderr)
        return 2
    print('Kontrolle: %d bekannt wirksame Eintraege, alle als wirksam erkannt.'
          % len(CONTROLS))

    idx = args.indices or (faithful_bucket() if args.faithful else [])
    if not idx:
        ap.print_help()
        return 1
    hollow = 0
    for i in idx:
        n, st, tg = classify(tab[i])
        verdict = 'HOHL' if not st and not tg else 'WIRKT'
        hollow += verdict == 'HOHL'
        print('API[%3d] 0x%08x  %3d Befehle  Speicher ausserhalb r15: %d  '
              'Aufrufziele: %s  -> %s'
              % (i, tab[i], n, len(st),
                 ','.join('0x%08x' % t for t in tg) or '-', verdict))
    print('\n%d von %d am Rohcode hohl.' % (hollow, len(idx)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
