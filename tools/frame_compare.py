#!/usr/bin/env python3
"""frame_compare.py -- zwei aufgenommene Bilder vergleichen.

todo.md (556). Anlass: eine Renderaenderung liess sich in diesem Projekt
**nicht pruefen**. `HH_SHOT="200:<pfad>"` nimmt Bild 200 auf, aber zwei
Laeufe DESSELBEN Baus lieferten verschiedene Bilder -- die Animationen
laufen nach `dt`, und `dt` kam von der Wanduhr, also von der Maschinenlast.
Ein Vergleich zweier Baus mass damit die Systemlast, nicht den Code.

Die Kontrolle, ohne die das Fehlurteil stehen geblieben waere: **denselben
Bau zweimal** laufen lassen und vergleichen. Erst danach ist ein Unterschied
zwischen zwei Baus ein Befund.

Zwei Dinge machen den Vergleich brauchbar:

  * `HH_FIXED_DT=<bilder je sekunde>` (sdk/impl/kamui2.c) nimmt die Bildzeit
    fest statt von der Uhr. Danach haengt Bild N nur noch von N ab.
  * `--skip-rows N` blendet die obersten N Zeilen aus. Dort steht der
    Statusstreifen von `debug_overlay_draw()`, der von sich aus je Lauf
    anders aussieht (Zeilen 9-16 bei 1280x720).

Gemessen 2026-09-08, BEACHAREA, Bild 200, zweimal derselbe Bau:

    ohne HH_FIXED_DT : viele tausend Byte verschieden
    mit  HH_FIXED_DT : 56 von 2 764 816 Byte (0,002 %), alle in Zeile 9-16
    mit  --skip-rows 24 : 0

Aufruf:
    python3 tools/frame_compare.py a.ppm b.ppm [--skip-rows 24]
Rueckgabe 0 wenn gleich, 1 wenn verschieden.
"""
import sys


def read_ppm(path):
    with open(path, 'rb') as f:
        data = f.read()
    # P6\n<w> <h>\n<max>\n
    parts = []
    i = 0
    while len(parts) < 4 and i < len(data):
        # Kommentare ueberspringen
        if data[i:i + 1] == b'#':
            while i < len(data) and data[i] != 10:
                i += 1
            continue
        j = i
        while j < len(data) and data[j] not in b' \t\r\n':
            j += 1
        if j > i:
            parts.append(data[i:j])
        i = j + 1
    if len(parts) < 4 or parts[0] != b'P6':
        raise ValueError('%s ist kein binaeres PPM (P6)' % path)
    w, h = int(parts[1]), int(parts[2])
    return w, h, data[i:]


def main():
    argv = sys.argv[1:]
    args, skip, i = [], 0, 0
    while i < len(argv):
        if argv[i] == '--skip-rows' and i + 1 < len(argv):
            skip = int(argv[i + 1])
            i += 2
            continue
        if not argv[i].startswith('--'):
            args.append(argv[i])
        i += 1
    if len(args) != 2:
        print(__doc__)
        return 2

    w1, h1, p1 = read_ppm(args[0])
    w2, h2, p2 = read_ppm(args[1])
    if (w1, h1) != (w2, h2):
        print('verschiedene Groessen: %dx%d gegen %dx%d' % (w1, h1, w2, h2))
        return 1

    start = skip * w1 * 3
    a, b = p1[start:], p2[start:]
    n = min(len(a), len(b))
    bad = 0
    rows = {}
    for k in range(n):
        if a[k] != b[k]:
            bad += 1
            r = skip + (k // 3) // w1
            rows[r] = rows.get(r, 0) + 1

    print('%dx%d, %d Zeilen uebersprungen: %d von %d Byte verschieden (%.4f %%)'
          % (w1, h1, skip, bad, n, 100.0 * bad / n if n else 0.0))
    if rows:
        worst = sorted(rows.items(), key=lambda t: -t[1])[:8]
        print('   betroffene Zeilen (die staerksten): %s'
              % ', '.join('%d:%d' % t for t in worst))
    return 0 if bad == 0 else 1


if __name__ == '__main__':
    sys.exit(main())
