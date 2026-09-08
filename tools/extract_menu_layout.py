#!/usr/bin/env python3
"""extract_menu_layout.py -- die Widgetliste des Pausenmenues samt Positionen.

todo.md (565). `FUN_8c083bcc` (`API[289]`, 972 Zeilen) baut den ganzen
`IngameMenu`-Widgetsatz, indem es 95-mal

    FUN_8c09ccac(x, y, verzeichnis, name)

ruft -- genauer: mit DREI Floats, denn `fr4`, `fr5` und `fr6` werden
einzeln geladen (`mova` + `fmov.s`, also SZ=0). Ghidra faltet sie zu zwei
`undefined8`-Parametern und macht aus dem dritten Literal einen Zeiger
(`CONCAT44(PTR_s_BACK_ring_8c083d04, DAT_8c083d00)`) -- aus der C-Ausgabe
ist die Position nicht zu lesen.

`FUN_8c09ccac` legt je Aufruf ein Objekt vom Typ `<verzeichnis><name>`
an, schiebt es auf den 2D-Widget-Stapel `DAT_8c270df8` und setzt seine
Matrixtranslation aus den beiden Floats.

Ghidra hilft hier nicht: die beiden Positionen liegen in `fr4`/`fr5`, und die
C-Ausgabe zeigt statt ihrer `CONCAT44`-Rauschen. Dieses Werkzeug liest den
Befehlsstrom: es verfolgt `mova`+`fmov @r0,frN`, `fldi0`/`fldi1` und die
PC-relativen Ganzzahlladungen und druckt an jedem `jsr` auf `FUN_8c09ccac`,
was in `fr4`, `fr5`, `r4` und `r5` steht.

Aufruf:  python3 tools/extract_menu_layout.py [--csv]
"""
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROM = os.path.join(ROOT, '..', 'dump_v2', 'cd1', '1ST_READ.BIN')
BASE = 0x8C010000
BUILDER = (0x8C083BCC, 0x8C0879A0)      # FUN_8c083bcc .. sein Ende
CREATE = 0x8C09CCAC


def load():
    with open(ROM, 'rb') as f:
        return f.read()


def u16(b, a):
    return struct.unpack_from('<H', b, a - BASE)[0]


def u32(b, a):
    return struct.unpack_from('<I', b, a - BASE)[0]


def f32(b, a):
    o = a - BASE
    if o < 0 or o + 4 > len(b):
        return None          # `mova` zeigte nicht ins Abbild
    return struct.unpack_from('<f', b, o)[0]


def cstr(b, a):
    o = a - BASE
    if o < 0 or o >= len(b):
        return None
    e = b.find(b'\0', o)
    try:
        return b[o:e].decode('latin-1')
    except Exception:
        return None


def scan(b):
    """(fr4, fr5, dir, name) je Aufruf, in Reihenfolge."""
    out = []
    fr = {}          # Registernummer -> float (KLEBRIG, wie die Register)
    fresh = set()    # welche fr in diesem Aufruf neu gesetzt wurden
    gr = {}          # Registernummer -> int
    a = BUILDER[0]
    while a < BUILDER[1]:
        w = u16(b, a)
        pc4 = (a + 4) & ~3

        # mov.l @(disp,PC),Rn
        if (w >> 12) == 0xD:
            gr[(w >> 8) & 0xF] = u32(b, pc4 + (w & 0xFF) * 4)
        # mov.w @(disp,PC),Rn
        elif (w >> 12) == 0x9:
            gr[(w >> 8) & 0xF] = u16(b, (a + 4) + (w & 0xFF) * 2)
        # mova @(disp,PC),R0
        elif (w & 0xFF00) == 0xC700:
            gr[0] = pc4 + (w & 0xFF) * 4
        # fmov.s @Rm,FRn ist 1111nnnnmmmm1000 -- hier mit Rm == R0, weil
        # `mova` die Literaladresse dorthin legt. (0xF__6 waere
        # `fmov.s @(R0,Rm),FRn`, ein anderer Befehl.)
        elif (w & 0xF00F) == 0xF008 and ((w >> 4) & 0xF) == 0 and 0 in gr:
            n = (w >> 8) & 0xF
            fr[n] = f32(b, gr[0]); fresh.add(n)
        # fldi0 FRn / fldi1 FRn
        elif (w & 0xF0FF) == 0xF08D:
            n = (w >> 8) & 0xF
            fr[n] = 0.0; fresh.add(n)
        elif (w & 0xF0FF) == 0xF09D:
            n = (w >> 8) & 0xF
            fr[n] = 1.0; fresh.add(n)
        # mov #imm,Rn
        elif (w >> 12) == 0xE:
            v = w & 0xFF
            gr[(w >> 8) & 0xF] = v - 256 if v > 127 else v
        # jsr @Rn
        elif (w & 0xF0FF) == 0x400B:
            tgt = gr.get((w >> 8) & 0xF)
            if tgt == CREATE:
                out.append((fr.get(4), fr.get(5), fr.get(6),
                            cstr(b, gr.get(4, 0)), cstr(b, gr.get(5, 0)),
                            tuple(sorted(fresh & {4, 5, 6}))))
                fresh = set()
        a += 2
    return out


def main():
    b = load()
    rows = scan(b)
    as_csv = '--csv' in sys.argv
    if as_csv:
        print('index,fr4,fr5,fr6,frisch,dir,name')
    else:
        print('%-4s %9s %9s %9s %-9s %s'
              % ('#', 'fr4', 'fr5', 'fr6', 'frisch', 'verzeichnis + name'))
    def g(v):
        return '%.2f' % v if v is not None else '?'
    for i, (a, bb, c, d, n, fresh) in enumerate(rows):
        fstr = ''.join(str(k) for k in fresh) or '-'
        if as_csv:
            print('%d,%s,%s,%s,%s,%s,%s' % (i, a, bb, c, fstr, d, n))
        else:
            print('%-4d %9s %9s %9s %-9s %s%s'
                  % (i, g(a), g(bb), g(c), fstr, d or '?', n or '?'))
    print('\n%d Aufrufe von FUN_8c09ccac' % len(rows))
    return 0


if __name__ == '__main__':
    sys.exit(main())
