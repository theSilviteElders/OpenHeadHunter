#!/usr/bin/env python3
"""C-Schnipsel nach SH-4 uebersetzen und mit dem ROM vergleichen.

Warum
-----
Ghidras C ist fuer SH-4-Gleitkommacode unzuverlaessig: `FUN_8c113514`
dekompiliert zu `CONCAT44`-Ketten mit `in_FPSCR_SZ`-Verzweigungen und
vierzehn "Removing unreachable block"-Warnungen, und wer das liest, sieht
Mischungen, wo Additionen stehen (todo (399), derselbe Fall wie (364)).
Bisher half nur Handzerlegung.

Dieses Werkzeug dreht die Richtung um: **Vermutung hinschreiben, uebersetzen,
mit dem ROM vergleichen.** Stimmt die Befehlsgestalt ueberein, ist die
Vermutung belegt, ohne dass jemand dem Dekompilierer glauben muss.

Grenzen, die man kennen muss
----------------------------
* Uebersetzt wird mit **GCC**, das Spiel wurde sehr wahrscheinlich mit
  Hitachis **SHC** gebaut (beide FIDBs im Projekt heissen so). Befehl fuer
  Befehl stimmt es also NICHT ueberein. Was uebertraegt, sind die **Idiome**:
  wie ein Float-Vergleich, eine Klemme, ein ARGB-Auspacken aussehen.
* Der Schnipsel geht an **godbolt.org**, einen fremden Dienst. Nur eigenen
  Testcode hineingeben, nichts aus dem Projekt.
* Ohne Netz tut das Werkzeug nichts; es ist eine Lesehilfe, keine Abhaengigkeit.

Gebrauch
--------
    python3 tools/sh4_compile.py datei.c
    python3 tools/sh4_compile.py -            # C von stdin
    python3 tools/sh4_compile.py x.c --flags "-ml -m4-single -O3 -ffast-math"
    python3 tools/sh4_compile.py x.c --ops    # nur die Befehlsnamen, gezaehlt

`--ops` ist der eigentliche Vergleichsmodus: dieselbe Zaehlung laesst sich mit
`tools/sh4_disasm.py <adresse> --until-rts` ueber die ROM-Funktion machen, und
zwei Histogramme nebeneinander sagen mehr als zwei Listings.

Quelle der Compilerliste: https://dreamcast.wiki/SH4_in_Compiler_Explorer
"""
import argparse
import json
import re
import sys
import urllib.request
from collections import Counter

API = "https://godbolt.org/api/compiler/%s/compile"
DEFAULT_COMPILER = "cshg1220"          # sh gcc 12.2.0, C
DEFAULT_FLAGS = "-ml -m4-single -O2"


def compile_sh4(source, compiler, flags):
    body = json.dumps({
        "source": source,
        "options": {
            "userArguments": flags,
            "filters": {"binary": False, "labels": True, "directives": True,
                        "commentOnly": True, "intel": False, "demangle": True},
        },
    }).encode()
    req = urllib.request.Request(API % compiler, data=body,
                                 headers={"Content-Type": "application/json",
                                          "Accept": "application/json"})
    with urllib.request.urlopen(req, timeout=60) as r:
        return json.load(r)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("file", help="C-Datei oder - fuer stdin")
    ap.add_argument("--compiler", default=DEFAULT_COMPILER,
                    help="Compiler-Id (Vorgabe %s)" % DEFAULT_COMPILER)
    ap.add_argument("--flags", default=DEFAULT_FLAGS,
                    help="Compilerflags (Vorgabe %r)" % DEFAULT_FLAGS)
    ap.add_argument("--ops", action="store_true",
                    help="nur Befehlsnamen zaehlen statt Listing")
    a = ap.parse_args()

    src = sys.stdin.read() if a.file == "-" else open(a.file, encoding="utf-8").read()
    try:
        d = compile_sh4(src, a.compiler, a.flags)
    except Exception as e:                       # noqa: BLE001
        print("Uebersetzung nicht moeglich (%s: %s)." % (type(e).__name__, e),
              file=sys.stderr)
        print("Das Werkzeug braucht Netz und godbolt.org; ohne beides gibt es "
              "kein Ergebnis, und das ist kein stiller Nullwert.", file=sys.stderr)
        return 2

    for m in d.get("stderr", []):
        print("cc:", m.get("text", ""), file=sys.stderr)
    if d.get("code"):
        print("Compiler meldet Fehler (exit %s)." % d["code"], file=sys.stderr)
        return 1

    lines = [l.get("text", "") for l in d.get("asm", [])]
    if not a.ops:
        for t in lines:
            if t.strip():
                print(t)
        return 0

    ops = Counter()
    for t in lines:
        t = t.strip()
        if not t or t.startswith(".") or t.endswith(":"):
            continue
        m = re.match(r"([a-z][a-z0-9._/]*)", t)
        if m:
            ops[m.group(1)] += 1
    print("%d Befehle, %d verschiedene" % (sum(ops.values()), len(ops)))
    for op, n in ops.most_common():
        print("  %-10s %d" % (op, n))
    return 0


if __name__ == "__main__":
    sys.exit(main())
