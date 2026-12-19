#!/usr/bin/env python3
"""api_corpus_calls.py -- wie oft ruft der Korpus jeden CALL_API-Eintrag?

Warum das eine eigene Frage ist (todo.md (747)): `tools/progress_bars.py`
fuehrt unter "why inert" eine Liste "no such sentence (look here first)" --
Handler, die nichts tun und dafuer keinen Grund nennen. Die Liste liest sich
wie eine Arbeitsschlange. Beim Nachzaehlen hatten **45 ihrer 50 Eintraege
keinen einzigen Aufrufer** im ganzen Korpus. Das ist kein Loch im Port,
sondern eines in der Buchfuehrung -- und ohne diese Zahl ist es nicht zu
sehen.

**KORREKTUR (748), noch am selben Tag.** Die erste Fassung zaehlte Dateien.
`assets/*/SCRIPT/` enthaelt aber **456 Dateien mit nur 217 verschiedenen
Inhalten**: gemeinsame Requisitenskripte liegen in jedem Levelarchiv noch
einmal -- `DECOY.ASB`, `DSO_GRENADE.ASB` und `DSO_MINE.ASB` je **68 Mal**.
Wer Dateien zaehlt, multipliziert deren APIs mit 68. Genau diese Falle steht
seit (537) in `api_590`s eigenem Kommentar ("die 45 Aufrufstellen der
Arbeitsliste waren 68 Archivkopien von DECOY.ASB") -- und die erste Fassung
ist hineingelaufen. Deshalb zaehlt der Zaehler jetzt ueber den
**Inhalts-Hash**: jedes Skript einmal. Die aufgeblaehte Zahl wird als
`(x N Kopien)` danebengestellt, nicht verschwiegen.

Der Zaehler liest die `.ASB`-Dateien selbst, nicht ueber `inspect_asb.py` als
Unterprozess: 456 Prozessstarts dauern Minuten, ein Durchlauf hier unter
einer Sekunde. Das Format ist dasselbe, das `inspect_asb.py` im Kopf
dokumentiert:

    u32 magic; u32 instr_count; [instr_count x {u32 opcode, u32 operand}]

Opcode **0x07** ist CALL_API, der Operand die Tabellennummer. Der Operand ist
immer ein Literal im Bytecode -- es gibt keinen berechneten Aufruf --, also
ist die Zahl exakt und nicht geschaetzt.

    python3 tools/api_corpus_calls.py                 # Tabelle, absteigend
    python3 tools/api_corpus_calls.py --zero          # nur die ohne Aufrufer
    python3 tools/api_corpus_calls.py 23 60 71        # nur diese Nummern
    python3 tools/api_corpus_calls.py --write         # docs/api_corpus_calls.md

`--write` legt die Tabelle ab, damit `progress_bars.py` sie lesen kann, ohne
selbst den Korpus zu durchlaufen.
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import argparse
import glob
import hashlib
import json
import os
import struct
import sys

ASB_MAGIC_MASK = 0xFFFF0000   # die Version steht im oberen Wort
CALL_API = 0x07
API_COUNT = 619

DEFAULT_GLOBS = (os.path.join(hh_data.assets_root(), '*', 'SCRIPT', '*.ASB'),
                 os.path.join(hh_data.assets_root(), '*', '*.ASB'))

# (759) Wo die Archive der ERSTEN Platte liegen. Dieselbe Suchreihenfolge wie
# `src/ahf_manager.c`, nur ohne die Kleinschreibungsvarianten -- hier zaehlt
# allein, WELCHE Namen es gibt.
CD1_DIRS = ('dump_v2/cd1/AHFDATA', '../dump_v2/cd1/AHFDATA',
            'dump/cd1/data/AHFDATA', '../dump/cd1/data/AHFDATA')


def cd1_archives():
    """(759) Die Archivnamen der ersten Platte, gross geschrieben.

    Warum das hierher gehoert: `assets/` traegt die Extraktion BEIDER Platten
    (113 Mappen), der Katalog des Spiels aber nur 81. Eine Aufrufzahl, die
    beide mischt, laesst eine Arbeitsschlange laenger aussehen, als sie ist --
    genau so ist `API[589]` neun Mal in der Liste gestanden, obwohl sein
    einziges Skript (`SXX_AQ_MAIN`) auf cd2 liegt und auf cd1 nie laeuft.
    Leere Menge heisst "unbekannt": dann wird nichts als unerreichbar
    gemeldet, statt alles zu verdaechtigen."""
    names = hh_data.disc_archives(1)   # (1670) install/archives/cd1/*.lst
    if names:
        return names
    for d in CD1_DIRS:
        if not os.path.isdir(d):
            continue
        out = set()
        for f in os.listdir(d):
            base, ext = os.path.splitext(f)
            if ext.lower() == '.ahf':
                out.add(base.upper())
        if out:
            return out
    return set()


def scan_file(path):
    """{api_index: Aufrufe} fuer eine .ASB-Datei. Leer bei kaputtem Kopf."""
    out = {}
    try:
        d = open(path, 'rb').read()
    except OSError:
        return out
    if len(d) < 8:
        return out
    _magic, n = struct.unpack_from('<2I', d, 0)
    # Eine Instruktion ist 8 Byte; ein Kopf, der ueber die Datei hinauszeigt,
    # ist kein Skript dieses Formats.
    if n <= 0 or 8 + n * 8 > len(d):
        return out
    for i in range(n):
        op, arg = struct.unpack_from('<2I', d, 8 + i * 8)
        if op == CALL_API and arg < API_COUNT:
            out[arg] = out.get(arg, 0) + 1
    return out


def archive_of(path):
    """assets/<ARCHIV>/... oder install/assets_view/<ARCHIV>/... -> <ARCHIV>,
    gross geschrieben.  (1672) Seit (1670) liegt der Korpus unter
    install/assets_view; die feste Stelle parts[1] lieferte dort
    "ASSETS_VIEW", und jede API galt als "0 auf cd1"."""
    parts = path.replace('\\', '/').split('/')
    for i, p in enumerate(parts[:-2]):
        if p.lower() in ('assets_view', 'assets'):
            return parts[i + 1].upper()
    return parts[1].upper() if len(parts) > 2 else ''


def scan_corpus(globs):
    """(748) Ueber den INHALT entdoppeln, nicht ueber die Datei.

    Rueckgabe: (Dateien, verschiedene Skripte, calls, scripts, copies, cd1).
    `calls` zaehlt jedes Skript EINMAL; `copies` die aufgeblaehte Zahl;
    `cd1` nur die Aufrufe aus Skripten, deren Archiv auf der ersten Platte
    liegt (759)."""
    files = []
    for g in globs:
        files.extend(sorted(glob.glob(g)))
    seen = {}
    copies_of = {}
    on_cd1 = cd1_archives()
    hash_on_cd1 = {}
    for p in files:
        try:
            h = hashlib.sha1(open(p, 'rb').read()).hexdigest()
        except OSError:
            continue
        copies_of[h] = copies_of.get(h, 0) + 1
        seen.setdefault(h, p)
        # (759) Erreichbar, sobald IRGENDEINE Kopie des Skripts auf cd1 liegt.
        # `seen` behaelt nur den ersten Pfad; die drei gemeinsamen
        # Requisitenskripte liegen in 68 Archiven, und welches davon zuerst
        # sortiert, sagt ueber die Erreichbarkeit nichts.
        if archive_of(p) in on_cd1:
            hash_on_cd1[h] = 1

    calls, scripts, copies, cd1 = {}, {}, {}, {}
    for h, p in seen.items():
        per = scan_file(p)
        n = copies_of[h]
        reachable = (not on_cd1) or h in hash_on_cd1
        for idx, c in per.items():
            calls[idx] = calls.get(idx, 0) + c
            copies[idx] = copies.get(idx, 0) + c * n
            if reachable:
                cd1[idx] = cd1.get(idx, 0) + c
            scripts.setdefault(idx, set()).add(os.path.basename(p))
    return files, seen, calls, scripts, copies, cd1


def copy_note(uniq, with_copies):
    """(748) Die aufgeblaehte Zahl danebenstellen, wenn sie abweicht."""
    return '' if with_copies == uniq else '   (x%d mit Archivkopien)' % with_copies


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('indices', nargs='*', type=int,
                    help='nur diese API-Nummern zeigen')
    ap.add_argument('--zero', action='store_true',
                    help='nur die Nummern ohne jeden Aufrufer')
    ap.add_argument('--write', action='store_true',
                    help='docs/api_corpus_calls.md schreiben')
    ap.add_argument('--glob', action='append', default=None,
                    help='Suchmuster fuer .ASB-Dateien (mehrfach moeglich)')
    args = ap.parse_args()

    globs = tuple(args.glob) if args.glob else DEFAULT_GLOBS
    files, seen, calls, scripts, copies, cd1 = scan_corpus(globs)
    if not files:
        print('keine .ASB-Dateien gefunden unter %s' % ', '.join(globs),
              file=sys.stderr)
        return 1

    used = sorted(calls, key=lambda i: (-calls[i], i))
    zero = [i for i in range(API_COUNT) if i not in calls]

    only_cd2 = [i for i in calls if cd1.get(i, 0) == 0]
    print('%d Dateien, davon %d verschiedene Skripte (Inhalts-Hash). '
          '%d von %d API-Eintraegen werden gerufen, %d nie.'
          % (len(files), len(seen), len(calls), API_COUNT, len(zero)))
    print('%d davon werden AUSSCHLIESSLICH von cd2-Skripten gerufen und '
          'laufen auf dieser Platte nie.' % len(only_cd2))

    if args.indices:
        for i in args.indices:
            print('  API[%3d]  %5d Aufrufe in %3d Skripten, davon %d auf cd1%s'
                  % (i, calls.get(i, 0), len(scripts.get(i, ())),
                     cd1.get(i, 0),
                     copy_note(calls.get(i, 0), copies.get(i, 0))))
    elif args.zero:
        print('\nohne jeden Aufrufer (%d):' % len(zero))
        for k in range(0, len(zero), 16):
            print('   ' + ' '.join('%3d' % i for i in zero[k:k + 16]))
    else:
        print()
        for i in used:
            print('  API[%3d]  %5d Aufrufe in %3d Skripten, davon %d auf cd1%s'
                  % (i, calls[i], len(scripts[i]), cd1.get(i, 0),
                     copy_note(calls[i], copies.get(i, 0))))

    if args.write:
        os.makedirs('docs', exist_ok=True)
        with open('docs/api_corpus_calls.md', 'w') as f:
            f.write('# Aufrufe je CALL_API-Eintrag im Korpus\n\n')
            f.write('Erzeugt von `tools/api_corpus_calls.py` aus %d `.ASB`-'
                    'Dateien mit **%d verschiedenen Inhalten** -- jedes Skript '
                    'zaehlt EINMAL, Archivkopien nicht mit (748). Der Operand '
                    'von CALL_API ist immer ein Literal im Bytecode, also sind '
                    'die Zahlen exakt.\n\n' % (len(files), len(seen)))
            f.write('%d von %d Eintraegen werden gerufen, **%d nie**.\n\n'
                    % (len(calls), API_COUNT, len(zero)))
            f.write('```json\n%s\n```\n'
                    % json.dumps({str(i): calls[i] for i in sorted(calls)},
                                 indent=0, sort_keys=True))
            f.write('\n## Davon auf cd1 erreichbar (759)\n\n'
                    '`assets/` traegt die Extraktion BEIDER Platten (113 '
                    'Mappen), der Katalog des Spiels nur 81. Ein Eintrag, den '
                    'nur cd2-Skripte rufen, laeuft auf dieser Platte nie -- '
                    'und gehoert deshalb nicht in eine Arbeitsschlange. '
                    '**%d der %d gerufenen Eintraege** sind so.\n\n'
                    % (len(only_cd2), len(calls)))
            f.write('```json\n%s\n```\n'
                    % json.dumps({str(i): cd1.get(i, 0) for i in sorted(calls)},
                                 indent=0, sort_keys=True))
        print('\ndocs/api_corpus_calls.md geschrieben')
    return 0


if __name__ == '__main__':
    sys.exit(main())
