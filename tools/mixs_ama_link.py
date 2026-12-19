#!/usr/bin/env python3
"""mixs_ama_link.py -- belegt, dass `.AMA` die Gewichtsspur der `MIXS`-Morphziele ist.

todo.md (546). Zwei Formate, die getrennt voneinander grundgewahrheitet wurden:

  * `.AOB`s `MIXS`-Block (Leser `FUN_8c0bf1bc`, Tabelle `0x8c13dd2c`):
    `NUMT` u16, dann `MELE`/`BMEL` als Ziel-Deltalisten, `MIXE` schliesst.
  * `.AMA` (Leser `FUN_8c0bd5f8`, Tabelle `0x8c13db54`, siehe `src/ama_loader.c`):
    `NODE`/`NUMT`/`NUMF`, dann je Spur ein RLE-Kanal.

Beide tragen ein Feld namens `NUMT`. Dieses Werkzeug misst, ob es dasselbe
`NUMT` ist -- indem es jede `.AMA` unter `assets/` ihrem gleichnamigen (oder
praefix-gleichnamigen) Modell zuordnet und die beiden Zahlen vergleicht.

Gemessen 2026-09-07 ueber alle 49 `.AMA` und alle 30 `.AOB` mit `MIXS`:

    NUMT gleich 21, verschieden 0
    22566 Untereintraege, davon Index >= NUMT: 0
    Ruhelage im MELE-Kopf == POIN[Basis + Index]: 6766 von 6766 Koepfen,
                                                  31 von 31 Bloecken
      -- die Basis ist der Anfang des LETZTEN POIN-Blocks VOR dem MIXS;
         ohne sie fallen neun Bloecke auf null Treffer
    BMEL belegt in 5 von 30 Dateien -- genau den Figurenmodellen ohne `.AMA`

Damit ist die Bedeutung geschlossen: `MELE`s Kopf-`u16` ist ein
VERTEXINDEX, sein Unter-`u16` ein ZIELINDEX < `NUMT`, und die `.AMA`
liefert je Bild das Gewicht jedes dieser `NUMT` Ziele.

Aufruf:  python3 tools/mixs_ama_link.py [assets-Wurzel]
"""
__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import glob
import os
import struct
import sys


def u16(b, o):
    return struct.unpack_from("<H", b, o)[0]


def u32(b, o):
    return struct.unpack_from("<I", b, o)[0]


def ama_head(b, want60=1):
    """Der Kopfteil von FUN_8c0bd5f8 -- node/numt/numf/loop/comp des gewaehlten Blocks."""
    o = 0
    if b[0:4] == b"AMA_":
        length = u32(b, 4)
        o = 8
        if not want60:
            o += length          # 60-Hz-Block ueberspringen -> 50-Hz-Fassung
    node = numt = numf = None
    loop = comp = 0
    while o + 4 <= len(b):
        t = b[o:o + 4]
        o += 4
        if t == b"MIXS":
            pass
        elif t == b"LOOP":
            loop = 1
        elif t == b"COMP":
            comp = 1
        elif t == b"NUMN":
            o += 2
        elif t == b"NODE":
            node = u16(b, o); o += 2
        elif t == b"NUMT":
            numt = u16(b, o); o += 2
        elif t == b"NUMF":
            numf = u16(b, o); o += 2
            if comp:
                for _ in range(numt or 0):
                    runs = u32(b, o); o += 4
                    for _ in range(runs):
                        first = u16(b, o); last = u16(b, o + 2); o += 4
                        o += 16 if (first & 0x8000) else (last - (first & 0x7fff) + 1) * 4
            else:
                o += (numf or 0) * (numt or 0) * 2
        elif t in (b"MIXE", b"EOF_"):
            break
        else:
            return None
    return node, numt, numf, loop, comp


def aob_mixs(b):
    """Alle MIXS-Bloecke einer .AOB als (numt, mele, bmel, mele_sub, max_head)."""
    out = []
    i = 0
    while True:
        i = b.find(b"MIXS", i)
        if i < 0:
            return out
        o = i + 4
        numt = None
        mele = bmel = msub = 0
        max_head = -1
        over = 0
        ok = True
        while o + 4 <= len(b):
            s = b[o:o + 4]
            if s == b"MIXE":
                o += 4
                break
            if s == b"NUMT":
                o += 4
                if o + 2 > len(b):
                    ok = False; break
                numt = u16(b, o); o += 2
            elif s in (b"MELE", b"BMEL"):
                o += 4
                if o + 2 > len(b):
                    ok = False; break
                n = u16(b, o); o += 2
                for _ in range(n):
                    if o + 16 > len(b):
                        ok = False; break
                    head = u16(b, o)
                    sub = u16(b, o + 14)
                    o += 16
                    if s == b"MELE":
                        max_head = max(max_head, head)
                        msub += sub
                    for _ in range(sub):
                        if o + 14 > len(b):
                            ok = False; break
                        if numt is not None and u16(b, o) >= numt:
                            over += 1
                        o += 14
                    if not ok:
                        break
                if not ok:
                    break
                if s == b"MELE":
                    mele = n
                else:
                    bmel = n
            else:
                ok = False
                break
        if ok and o <= len(b):
            out.append((numt, mele, bmel, msub, max_head, over))
        i += 4


def poin_total(b):
    total = 0
    j = 0
    while True:
        j = b.find(b"POIN", j)
        if j < 0:
            return total
        if j + 6 <= len(b):
            total += u16(b, j + 4)
        j += 4


def poin_blocks(b):
    """[(Dateiversatz, Vertexanfang, Anzahl)] in Dateireihenfolge."""
    out = []
    j = 0
    cum = 0
    while True:
        j = b.find(b"POIN", j)
        if j < 0:
            return out
        n = u16(b, j + 4)
        out.append((j, cum, n))
        cum += n
        j += 4


def poin_verts(b):
    verts = []
    for pos, _start, n in poin_blocks(b):
        for k in range(n):
            o = pos + 6 + k * 12
            if o + 12 <= len(b):
                verts.append(struct.unpack_from("<3f", b, o))
    return verts


def rest_position_check(b):
    """Prueft die Basisregel: der MELE-Index ist LOKAL zum letzten POIN-Block
    VOR dem MIXS, und das Float-Tripel im Kopf ist die Ruhelage dieses Vertex.

    Liefert (Koepfe, Treffer_mit_Basis, Treffer_roh, Bloecke, Bloecke_ganz_ok).
    """
    blocks = poin_blocks(b)
    verts = poin_verts(b)
    heads_total = hit_base = hit_raw = 0
    nblocks = nblocks_ok = 0
    i = 0
    while True:
        i = b.find(b"MIXS", i)
        if i < 0:
            return heads_total, hit_base, hit_raw, nblocks, nblocks_ok
        prev = [st for pos, st, _n in blocks if pos < i]
        base = prev[-1] if prev else 0
        o = i + 4
        heads = []
        ok = True
        while o + 4 <= len(b):
            s = b[o:o + 4]
            if s == b"MIXE":
                break
            if s == b"NUMT":
                o += 6
            elif s in (b"MELE", b"BMEL"):
                o += 4
                if o + 2 > len(b):
                    ok = False
                    break
                n = u16(b, o)
                o += 2
                for _ in range(n):
                    if o + 16 > len(b):
                        ok = False
                        break
                    h = u16(b, o)
                    rest = struct.unpack_from("<3f", b, o + 2)
                    sub = u16(b, o + 14)
                    o += 16 + sub * 14
                    if s == b"MELE":
                        heads.append((h, rest))
                if not ok:
                    break
            else:
                ok = False
                break
        if ok and heads:
            nblocks += 1
            hb = sum(1 for h, rest in heads
                     if h + base < len(verts)
                     and all(abs(rest[t] - verts[h + base][t]) <= 0.01 for t in range(3)))
            hr = sum(1 for h, rest in heads
                     if h < len(verts)
                     and all(abs(rest[t] - verts[h][t]) <= 0.01 for t in range(3)))
            heads_total += len(heads)
            hit_base += hb
            hit_raw += hr
            if hb == len(heads):
                nblocks_ok += 1
        i += 4


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else hh_data.assets_root()
    amas = sorted(glob.glob(os.path.join(root, "**", "*.AMA"), recursive=True))
    if not amas:
        print("keine .AMA unter %r" % root)
        return 1

    eq = ne = nomodel = nomixs = 0
    seen = set()
    print("%-30s %-24s %-22s %s" % ("AMA", "Modell", "AMA (node/numt/numf)", "AOB MIXS"))
    for a in amas:
        d = os.path.dirname(a)
        base = os.path.basename(a)[:-4]
        best = None
        for x in glob.glob(os.path.join(d, "*.AOB")):
            c = os.path.basename(x)[:-4]
            if base == c or base.startswith(c + "_"):
                if best is None or len(c) > len(best):
                    best = c
        key = (os.path.basename(a), best)
        if key in seen:
            continue
        seen.add(key)

        head = ama_head(open(a, "rb").read())
        if best is None:
            nomodel += 1
            print("? %-28s -- kein gleichnamiges Modell" % os.path.basename(a))
            continue
        mix = aob_mixs(open(os.path.join(d, best + ".AOB"), "rb").read())
        if not mix:
            nomixs += 1
            print("? %-28s %-24s %-22s Modell traegt keinen MIXS-Block"
                  % (os.path.basename(a), best,
                     "%s/%s/%s" % (head[0], head[1], head[2]) if head else "-"))
            continue
        m = mix[0]
        same = head and head[1] == m[0]
        eq += 1 if same else 0
        ne += 0 if same else 1
        print("%s %-28s %-24s %-22s NUMT=%-3s MELE=%-5d(%d Unter) BMEL=%-3d maxKopf=%d"
              % ("=" if same else "!", os.path.basename(a), best,
                 "%s/%s/%s" % (head[0], head[1], head[2]), m[0], m[1], m[3], m[2], m[4]))

    # Zweiter Durchgang: alle MIXS-Traeger, unabhaengig von einer .AMA daneben.
    aobs = sorted(glob.glob(os.path.join(root, "**", "*.AOB"), recursive=True))
    files = subs = over = bmel_files = head_ok = 0
    r_heads = r_base = r_raw = r_blocks = r_blocks_ok = 0
    for f in aobs:
        b = open(f, "rb").read()
        mix = aob_mixs(b)
        if not mix:
            continue
        files += 1
        n_poin = poin_total(b)
        h, hb, hr, nb, nbo = rest_position_check(b)
        r_heads += h; r_base += hb; r_raw += hr
        r_blocks += nb; r_blocks_ok += nbo
        for numt, mele, bmel, msub, max_head, ov in mix:
            subs += msub
            over += ov
            if bmel:
                bmel_files += 1
            if max_head < n_poin:
                head_ok += 1

    print()
    print("NUMT gleich %d, verschieden %d, ohne Modell %d, Modell ohne MIXS %d"
          % (eq, ne, nomodel, nomixs))
    print("%d .AOB mit MIXS: %d Untereintraege, davon Zielindex >= NUMT: %d"
          % (files, subs, over))
    print("Kopfindex < POIN-Summe in %d Bloecken; BMEL belegt in %d Dateien"
          % (head_ok, bmel_files))
    print("Ruhelage im MELE-Kopf gegen POIN: %d von %d Koepfen mit Basis "
          "(letzter POIN VOR dem MIXS), %d ohne Basis; %d von %d Bloecken vollstaendig"
          % (r_base, r_heads, r_raw, r_blocks_ok, r_blocks))
    return 0 if ne == 0 and over == 0 and r_base == r_heads else 1


if __name__ == "__main__":
    sys.exit(main())
