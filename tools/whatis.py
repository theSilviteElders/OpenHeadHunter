#!/usr/bin/env python3
"""Was weiss dieses Projekt ueber <Adresse|Name> schon?

Der Anlass ist eine Fehlleistung, die in einer einzigen Sitzung dreimal
passiert ist: eine ROM-Adresse frisch "gefunden", ausfuehrlich hergeleitet --
und hinterher stand sie seit Wochen in `todo.md`. Zuletzt `FUN_8c103168`, der
Spieler-Haupttakt: zwoelf Erwaehnungen, darunter die Feststellung, dass ein
Ghidra-Dekompilat daran schon zweimal gescheitert ist. Ein `grep` haette es
beantwortet -- aber nur, wenn man auf die richtige Schreibweise grept.

Genau da liegt der Haken. Dieselbe Adresse steht im Korpus als `8c103168`,
`0x8c103168`, `FUN_8c103168`, `_DAT_8c103168`, `LAB_8c103168`, in Prosa als
"0x8c103168" mit Backticks, und in Ghidra-Ausgaben als gefaltete
Basis+Offset-Rechnung. Wer eine Schreibweise waehlt und nichts findet, haelt
das Ergebnis fuer "unbekannt".

    python3 tools/whatis.py 8c103168
    python3 tools/whatis.py 0x8c25abac
    python3 tools/whatis.py FUN_8c0d707c
    python3 tools/whatis.py API[380]
    python3 tools/whatis.py --context 3 8c106a38

Ausgabe: Trefferzahl je Datei, dann die Fundstellen mit Kontext, die am
staerksten dokumentierten Dateien zuerst. Rueckgabewert 1, wenn nichts
gefunden wurde.

Wichtig, und der Grund fuer die erste Ausgabezeile: das Werkzeug DRUCKT IMMER,
wonach und wo es gesucht hat. Ein leeres Ergebnis soll nicht wie ein Befund
aussehen -- das war der eigentliche Fehler, den es verhindern soll.
"""

import argparse
import os
import re
import sys

# Wo dieses Projekt sein Wissen ablegt. Reihenfolge = Rangfolge in der Ausgabe.
SEARCH = [
    ("todo.md",        "das Journal -- hier steht fast alles zuerst"),
    ("AGENTS.md",      "die verbindliche Referenz"),
    ("CLAUDE.md",      "Projekthinweise"),
    ("docs",           "Formatspezifikationen"),
    ("src",            "Portquelltext"),
    ("sdk",            "SDK-Nachbau"),
    ("tools",          "Werkzeuge"),
    ("scripts",        "Skripte"),
]
TEXT_EXT = {".md", ".c", ".h", ".py", ".sh", ".java", ".txt"}


def variants(term):
    """Alle Schreibweisen, unter denen der Begriff im Korpus stehen kann."""
    t = term.strip()
    m = re.fullmatch(r"(?:0x)?((?:8c|8C)[0-9a-fA-F]{6})", t)
    if m:
        hexpart = m.group(1).lower()
        return [hexpart], True
    m = re.fullmatch(r"(?:FUN_|_?DAT_|LAB_|PTR_\w*_)((?:8c|8C)[0-9a-fA-F]{6})", t)
    if m:
        return [m.group(1).lower()], True
    m = re.fullmatch(r"API\[?(\d+)\]?", t, re.I)
    if m:
        n = int(m.group(1))
        return [f"API[{n}]", f"api_{n:03d}", f"CALL_API {n}"], False
    return [t], False


def walk(root):
    for name, _why in SEARCH:
        p = os.path.join(root, name)
        if os.path.isfile(p):
            yield p
        elif os.path.isdir(p):
            for dirpath, dirnames, filenames in os.walk(p):
                dirnames[:] = [d for d in dirnames
                               if d not in ("__pycache__", "build", "node_modules")]
                for f in sorted(filenames):
                    if os.path.splitext(f)[1] in TEXT_EXT:
                        yield os.path.join(dirpath, f)


def main():
    ap = argparse.ArgumentParser(add_help=True)
    ap.add_argument("term", help="Adresse (8c103168 / 0x8c103168 / FUN_8c103168) oder API[n] oder freier Text")
    ap.add_argument("--context", type=int, default=0, metavar="N",
                    help="N Zeilen Kontext um jeden Treffer (Vorgabe 0)")
    ap.add_argument("--max", type=int, default=40, metavar="N",
                    help="hoechstens N Fundstellen je Datei ausgeben (Vorgabe 40)")
    ap.add_argument("--root", default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    ap.add_argument("--memory", default=None,
                    help="zusaetzlich ein Gedaechtnisverzeichnis durchsuchen")
    args = ap.parse_args()

    pats, is_addr = variants(args.term)
    rx = re.compile("|".join(re.escape(p) for p in pats), re.I)

    print(f"# whatis: '{args.term}'")
    print(f"#   gesucht nach: {', '.join(pats)}"
          + ("   (Adresse: jede Schreibweise trifft, weil nur der Hexteil gesucht wird)"
             if is_addr else ""))
    places = ", ".join(n for n, _ in SEARCH)
    print(f"#   durchsucht:   {places}"
          + (f", {args.memory}" if args.memory else ""))
    print()

    files = list(walk(args.root))
    if args.memory and os.path.isdir(args.memory):
        for f in sorted(os.listdir(args.memory)):
            if os.path.splitext(f)[1] in TEXT_EXT:
                files.append(os.path.join(args.memory, f))

    results = []
    for path in files:
        try:
            lines = open(path, encoding="utf-8", errors="replace").read().split("\n")
        except OSError:
            continue
        hits = [i for i, l in enumerate(lines) if rx.search(l)]
        if hits:
            results.append((len(hits), path, hits, lines))

    if not results:
        print("Keine Fundstelle. Das heisst: in den oben genannten Dateien steht nichts --")
        print("nicht, dass die Sache unbekannt waere. Ghidra-Ausgaben und der ROM selbst")
        print("sind hier NICHT durchsucht.")
        return 1

    print("Trefferzahl je Datei:")
    for n, path, _h, _l in sorted(results, key=lambda r: -r[0]):
        print("  %4d  %s" % (n, os.path.relpath(path, args.root)))
    print()

    for n, path, hits, lines in sorted(results, key=lambda r: -r[0]):
        rel = os.path.relpath(path, args.root)
        print("=" * 70)
        print("%s  (%d Fundstellen)" % (rel, n))
        print("=" * 70)
        for i in hits[:args.max]:
            lo = max(0, i - args.context)
            hi = min(len(lines), i + args.context + 1)
            for j in range(lo, hi):
                mark = ">" if j == i else " "
                text = lines[j]
                if len(text) > 240:
                    text = text[:240] + " …"
                print("%s %6d: %s" % (mark, j + 1, text))
            if args.context:
                print()
        if n > args.max:
            print("  … %d weitere Fundstellen (--max erhoehen)" % (n - args.max))
        print()
    return 0


if __name__ == "__main__":
    sys.exit(main())
