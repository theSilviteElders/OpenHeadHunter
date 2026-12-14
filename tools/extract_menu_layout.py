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

Aufruf:  python3 tools/extract_menu_layout.py [--csv|--drawn|--mask]

Zwei Dinge, die ein linearer Befehlsscan NICHT sieht und die beide erst
auffielen, als die Zuordnung nicht aufging:

  * Aufruf 39 (`savegame_select`) steht in einer SCHLEIFE
    (`0x8c084254..0x8c084290`, `cmp/ge #8`): acht Widgets, y = 71 - 20*i,
    abgelegt als Array `0x8c246100[i]`. Der Satz ist 102 Widgets gross,
    nicht 95. Es ist zugleich der einzige Aufruf, dessen Speicherziel
    BERECHNET ist -- daran laesst er sich mechanisch erkennen.
  * Der Erbauer legt das Zielglobal ueber `mov r3,r8` in ein
    callee-saved Register (es muss den `jsr` ueberleben). Ohne diesen
    einen Befehl im Verfolger blieben 36 der 95 unzugeordnet.
"""
__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import os
import struct
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROM = hh_data.rom_path()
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



# ── Wer wird gezeichnet? ───────────────────────────────────
#
# `FUN_8c083bcc` legt jedes Widget an und speichert den Zeiger in ein
# eigenes Global. `FUN_8c0837ac(.., .., widget)` ist der Zeichenaufruf: es
# addiert den gemeinsamen Menueanker `DAT_8c14b73c` zur x-Position, schreibt
# die Matrix und reicht das Objekt weiter. Der Zeiger kommt so:
#
#     mov.l <literal>,rN     ; rN = die ADRESSE des Globals
#     mov.l @rN,r4           ; r4 = der Widgetzeiger   (auch @(disp,rN))
#     jsr   FUN_8c0837ac
#
# Also laesst sich aus jedem Zeichenaufruf das Global und damit der
# Widgetindex zurueckrechnen -- die Sichtbarkeit je Reiter kommt aus dem
# ROM, nicht aus den Namen.
#
# Korrektur zu (567): dort standen ZWEI Zeichner (`FUN_8c08bdec`,
# `FUN_8c0854c0`), weil nur die zwei Namen aus `FUN_8c04ddb4` bekannt
# waren. Ein Literalscan nach `FUN_8c0837ac` findet 59 Zeichenaufrufe in
# ACHT Funktionen -- darunter die beiden fehlenden Reiter. `FUN_8c087d28`
# hiess in (567) "der Schieber"; es ist der STAT-Reiter.
DRAWERS = [
    ('FUN_8c0866a4', 0x8C0866A4, 0x8C087354, 'DATA'),   # + die Reiterleiste
    ('FUN_8c0854c0', 0x8C0854C0, 0x8C086056, 'ITEM'),
    ('FUN_8c08bdec', 0x8C08BDEC, 0x8C08C47C, 'MAP'),
    # KEIN Reiter: `FUN_8c087d28` ist der SCHIEBER, wie (567) sagte -- (568)
    # taufte es "STAT", weil es STAT_frame/STAT_license zeichnet, und las
    # dabei nur den Rumpf. Sein KOPF sagt, was es ist: `DAT_8c14da98` == 0
    # -> sofort `bra` ans Ende (ein Aktivschalter: ein Leser hier, zwei
    # Schreiber in der Schiebeverwaltung), danach wickelt es den Anker
    # `DAT_8c14b73c` mit +-0x280 um, also genau eine Bildschirmbreite. Es
    # zeichnet STAT-Inhalt, weil STAT am Umbruchpunkt der Nachbar von MAP
    # ist -- nicht, weil es der STAT-Reiter waere.
    ('FUN_8c087d28', 0x8C087D28, 0x8C087E30, None),
    ('FUN_8c086326', 0x8C086326, 0x8C0866A4, 'DATA'),   # bsr aus FUN_8c0866a4
    # STAT, belegt: die Reiterverwaltung bei 0x8c087ff4 verzweigt im
    # Ruhezustand (kein Schiebevorgang) auf den AKTIVEN Reiter
    # `DAT_8c14b730`, mit allen vier Faellen --
    #     == 0 -> DAT_8c14d758 = 1   (die MAP-Flagge)
    #     == 1 -> jsr FUN_8c0866a4   (DATA)
    #     == 2 -> DAT_8c14d75c = 1   (die ITEM-Flagge)
    #     == 3 -> bsr FUN_8c087998   (STAT)
    # -- und Reiter 3 ist STAT. MAP und ITEM haben eigene, unbedingt
    # gerufene Zeichner und brauchen nur ihre Flagge; DATA und STAT haben
    # keine und werden direkt gerufen. In (570) stand hier `None`, weil nur
    # der Schiebe-Aufruf bekannt war.
    ('FUN_8c087998', 0x8C087998, 0x8C087D28, 'STAT'),
    ('FUN_8c08bc4c', 0x8C08BC4C, 0x8C08BD1C, 'MAP'),    # bsr aus FUN_8c08bdec
    ('FUN_8c08bd1c', 0x8C08BD1C, 0x8C08BDEC, 'MAP'),    # bsr aus FUN_8c08bdec
]

# Die Reihenfolge im ROM, aus ZWEI unabhaengigen Quellen und nicht aus den
# Namen:
#   * die x-Positionen der vier Beschriftungen -- map -227,1 < data -138,6
#     < item -49,1 < stat +39,9, und die vier Reiterknoepfe stehen exakt
#     darunter (-227,1 / -137,1 / -47,1 / +43,1);
#   * welche `_hi`-Fassung in welchem `DAT_8c14b730`-Zweig gezeichnet wird:
#     Zweig 0 -> TOP_text_map_hi, Zweig 2 -> TOP_text_item_hi, und das
#     uebereinstimmend in VIER verschiedenen Zeichnern.
# Die erste Fassung dieser Liste war DATA/ITEM/MAP/STAT -- die Reihenfolge,
# in der die Namen in `FUN_8c083bcc` zuerst auffallen. Sie war geraten.
TABS = ('MAP', 'DATA', 'ITEM', 'STAT')

DRAW = 0x8C0837AC
DRAW_DIRECT = 0x8C0C3C04      # der Objektzeichner, auch direkt gerufen
TABSTATE = 0x8C14B730         # der aktive Reiter; alle vier Zeichner lesen ihn


def build_globals(b):
    """Global-Adresse -> Widgetindex, in Baureihenfolge.

    Der Erbauer legt das Zielglobal NICHT immer direkt an: der Compiler
    laedt es nach r3 und schiebt es mit `mov r3,r8` in ein callee-saved
    Register, damit es den `jsr` ueberlebt. Ohne `mov Rm,Rn` blieben
    genau diese 36 der 95 Widgets unzugeordnet. Ein Ziel, das aus einer
    RECHNUNG stammt (`add r3,r8`), ist kein einzelnes Global, sondern ein
    ARRAY -- das ist der Schleifenfall, siehe `array_stores`.
    """
    out, idx, gr = {}, 0, {}
    a, pend = BUILDER[0], -1
    while a < BUILDER[1]:
        w = u16(b, a)
        pc4 = (a + 4) & ~3
        if (w >> 12) == 0xD:
            gr[(w >> 8) & 0xF] = u32(b, pc4 + (w & 0xFF) * 4)
        elif (w & 0xF00F) == 0x6003:                 # mov Rm,Rn
            m, n = (w >> 4) & 0xF, (w >> 8) & 0xF
            if m in gr:
                gr[n] = gr[m]
            else:
                gr.pop(n, None)
        elif (w & 0xF00F) == 0x300C:                 # add Rm,Rn -> berechnet
            gr.pop((w >> 8) & 0xF, None)
        elif (w & 0xF0FF) == 0x400B:
            if gr.get((w >> 8) & 0xF) == CREATE:
                pend = a          # ab hier den Speicherbefehl suchen
        elif pend >= 0 and (w & 0xF00F) == 0x2002 and (w & 0x00F0) == 0x0000:
            g = gr.get((w >> 8) & 0xF)      # mov.l r0,@rN
            # Zwei getrennte Globalbloecke: 0x8c244xxx-0x8c246xxx traegt die
            # Masse, 0x8c14dxxx die vier DATA-Pfeile (derselbe Block, in dem
            # auch der Menueanker DAT_8c14b73c liegt). Ein zu enger Filter
            # sah wie ein Verfolgerfehler aus und war einer der Reichweite.
            if g and 0x8C140000 <= g < 0x8C300000:
                out[g] = idx
            idx += 1
            pend = -1
        a += 2
    return out


def drawn_by(b, lo, hi):
    """(Global, Reiter-oder-None) je Zeichenaufruf, in Reihenfolge.

    ZWEI Zeichenpfade, nicht einer: `FUN_8c0837ac` (das den Menueanker
    addiert) und `FUN_8c0c3c04` DIREKT. 59 Aufrufe gehen den ersten Weg,
    28 den zweiten -- und darunter sind die acht Reiterbeschriftungen
    `TOP_text_<reiter>` samt ihren `_hi`-Fassungen, die ueber den ersten
    Weg gar nicht auftauchen.

    Der Zeiger kommt nicht nur als `mov.l @Rm,Rn`: viele Stellen laden ihn
    als `mov.l @(disp,Rm),Rn`, der direkte Pfad zusaetzlich mit einer
    zweiten Indirektion (`mov.l @r4,r4`). Und `mov Rm,Rn` muss auch hier
    mitgefuehrt werden, aus demselben Grund wie im Erbauer.

    REITERKONTEXT: die Zeichner verzweigen auf `DAT_8c14b730`, den aktiven
    Reiter, in stereotyper Form --

        mov.l @<8c14b730>,r0 ; tst r0,r0    ; bf ENDE   -> Reiter 0
        mov.l @<8c14b730>,r0 ; cmp/eq #k,r0 ; bf ENDE   -> Reiter k

    -- und ein linearer Scan wirft diese Zweige sonst zusammen. Wo ein
    Kontext gilt, zaehlt der Aufruf fuer JENEN Reiter, nicht fuer den des
    umgebenden Zeichners.
    """
    out, gr, src = [], {}, {}
    tabreg = -1          # Register, das gerade DAT_8c14b730 haelt
    ctx, ctx_end = None, 0
    a = lo
    while a < hi:
        if ctx is not None and a >= ctx_end:
            ctx = None
        w = u16(b, a)
        pc4 = (a + 4) & ~3
        n, m = (w >> 8) & 0xF, (w >> 4) & 0xF
        if (w >> 12) == 0xD:
            gr[n] = u32(b, pc4 + (w & 0xFF) * 4)
            src.pop(n, None)
        elif (w & 0xF00F) == 0x6003:            # mov Rm,Rn
            if m in gr:
                gr[n] = gr[m]
            else:
                gr.pop(n, None)
            if m in src:
                src[n] = src[m]
            else:
                src.pop(n, None)
            if tabreg == m:
                tabreg = n
        elif (w & 0xF00F) == 0x6002:            # mov.l @Rm,Rn
            if gr.get(m) == TABSTATE:
                tabreg = n
            else:
                src[n] = gr[m] if m in gr else src.get(m)
            gr.pop(n, None)
        elif (w & 0xF000) == 0x5000:            # mov.l @(disp,Rm),Rn
            g = gr.get(m)
            src[n] = (g + (w & 0xF) * 4) if g else None
            gr.pop(n, None)
        elif (w & 0xF00F) == 0x000E:            # mov.l @(r0,Rm),Rn
            gr.pop(n, None)
            src.pop(n, None)
        elif (w & 0xF0FF) == 0x4029 or (w & 0xF00F) == 0x2008:
            pass                                 # tst -- unten mit dem bf
        elif (w & 0xF0FF) == 0x400B:
            t = gr.get(n)
            if t == DRAW or t == DRAW_DIRECT:
                out.append((src.get(4), ctx))
        a += 2
        # tst/cmp auf den Reiter, gefolgt von bf: der Zweigkoerper gilt
        if tabreg >= 0:
            w1 = u16(b, a - 2)
            val = None
            if (w1 & 0xF00F) == 0x2008 and ((w1 >> 8) & 0xF) == tabreg \
                    and ((w1 >> 4) & 0xF) == tabreg:
                val = 0                                  # tst rN,rN
            elif (w1 & 0xFF00) == (0x8800 | (0 << 8)) and tabreg == 0:
                val = w1 & 0xFF                          # cmp/eq #imm,r0
                if val > 127:
                    val -= 256
            if val is not None and val >= 0:
                w2 = u16(b, a)
                if (w2 & 0xFF00) == 0x8B00:              # bf disp
                    d = w2 & 0xFF
                    if d > 127:
                        d -= 256
                    ctx, ctx_end = val, a + 4 + d * 2
    return out


FRAME_DRAWER = (0x8C087E30, 0x8C087FF4)     # der Rahmen: BACK/TOP/BOTTOM, alle Reiter
MASK_NEVER = 0x10                            # (680) kein Leser: angelegt, nie gezeichnet


def func_end(lo):
    """Das Ende der Funktion ab `lo`: der naechste Funktionsanfang aus
    Ghidras Export (der Literalpool liegt HINTER dem rts, die Bereiche in
    DRAWERS enden davor -- ein Leser im Pool waere sonst unsichtbar)."""
    global _FUNCS
    try:
        _FUNCS
    except NameError:
        d = os.path.join(ROOT, '..', 'ghidra_output', 'cd1', '1ST_READ.BIN')
        _FUNCS = sorted(int(f[4:12], 16) for f in os.listdir(d)
                        if f.startswith('FUN_8c') and f.endswith('.c')) if os.path.isdir(d) else []
    for a in _FUNCS:
        if a > lo:
            return a
    return lo + 0x1000


def readers_of(b, g):
    """Welche Zeichner LESEN das Global `g` (Literalpool)? (680)

    Die Aufrufscans oben sehen nur `FUN_8c0837ac`/`FUN_8c0c3c04`-Stellen mit
    erkennbarem Argument. Ein Widget, dessen Zeiger ueber ein Array
    (`@(r0,rN)`) oder in einem nicht gelisteten Rumpf gelesen wird, bleibt
    dort bei 0 -- und 0 hiess "immer zeichnen". Genau so kamen Item-Raster,
    Ausweis und STAT-Rahmen auf jeden Reiter. Ein Leser des Globals ist
    ein Zeichner, wo immer er sitzt; die Funktion liefert Reiterbits, oder
    'frame' fuer den gemeinsamen Rahmen, oder nichts.
    """
    bits, frame = 0, False
    lit = struct.pack('<I', g)
    pos = b.find(lit)
    while pos >= 0:
        a = BASE + pos
        # BUILDER reicht bis 0x8c0879a0 und deckt damit auch die Zeichner ab
        # -- ausgenommen ist nur der Erbauer SELBST (bis zu seinem Ende).
        if not (BUILDER[0] <= a < func_end(BUILDER[0])):
            if FRAME_DRAWER[0] <= a < func_end(FRAME_DRAWER[0]):
                frame = True
            for _n, lo, hi, tab in DRAWERS:
                if lo <= a < func_end(lo):
                    # FUN_8c087d28 (tab None, der Schieber) liest nur STAT-
                    # Widgets: STAT_frame, STAT_license(_angela) -- als Leser
                    # zaehlt er fuer STAT.
                    bits |= 1 << TABS.index(tab if tab else 'STAT')
        pos = b.find(lit, pos + 4)
    return bits, frame


def tab_masks(b):
    """Widgetindex -> Reitermaske (Bit 0 MAP, 1 DATA, 2 ITEM, 3 STAT;
    0 = der Rahmen, immer; MASK_NEVER = kein Leser)."""
    gmap = build_globals(b)
    mask = {}
    for _name, lo, hi, tab in DRAWERS:
        own = (1 << TABS.index(tab)) if tab else 0
        for g, ctx in drawn_by(b, lo, hi):
            i = gmap.get(g)
            if i is None:
                continue
            bit = (1 << ctx) if (ctx is not None and ctx < len(TABS)) else own
            if not bit:
                continue
            mask[i] = mask.get(i, 0) | bit
    # (680) zweiter Durchgang: die Leser der Globale. Ein Array-Mitglied
    # ohne eigenen Leser erbt vom naechstniedrigeren gleichnamigen Global,
    # das einen hat (der Zeichner laeuft ueber die Basis).
    rows = scan(b)
    by_idx = {i: g for g, i in gmap.items()}
    for i in range(len(rows)):
        if mask.get(i):
            continue
        g = by_idx.get(i)
        if g is None:
            continue
        bits, frame = readers_of(b, g)
        if not bits and not frame:
            name = rows[i][4]
            # nur ein ARRAY-Nachbar zaehlt: gleicher Name, hoechstens acht
            # Plaetze (32 Byte) tiefer -- DATA_arrow_up bei 0x8c246020 erbt
            # nichts von den ITEM-Pfeilen gleichen Namens bei 0x8c14da84.
            base = [(by_idx[j], j) for j in by_idx
                    if rows[j][4] == name and g - 32 <= by_idx[j] < g]
            for gb, _j in sorted(base, reverse=True):
                bits, frame = readers_of(b, gb)
                if bits or frame:
                    break
        if frame:
            continue                     # 0 = immer
        mask[i] = bits if bits else MASK_NEVER
    return mask


# ── Die Textschicht der vier Reiter (todo.md 583) ────────────────────
#
# Die Reiterzeichner rufen drei Funktionen mit derselben Signatur:
#
#     FUN_8c0e8460(schriftname, x, y, farbe, text)
#     FUN_8c0e9168(...)   FUN_8c0e9598(...)
#
# `param_1` ist ein ZEIGER AUF EINEN NAMEN, kein Handle -- an den neun
# beobachteten Adressen stehen Zeichenketten (`font_menu`, `Font_estile`,
# `font_small`, `Font_EstileSmall`, `font_options_big`), teils in
# verschiedener Schreibweise derselben Schrift. `locale.c` nannte
# `FUN_8c0e8460(font, x, y, colour, &table[n])` schon richtig.
#
# Der TEXT (fuenftes Argument) liegt auf dem Stack und zeigt durchweg nach
# 0x8c2e.... -- also RAM, zur Laufzeit gefuellt. Er ist hier bewusst NICHT
# erraten; erhoben wird, was im ROM steht: Schrift, y, Farbe.
TEXT_FNS = (0x8C0E8460, 0x8C0E9168, 0x8C0E9598)


def read_cstr(b, addr, limit=64):
    o = addr - BASE
    if o < 0 or o >= len(b):
        return None
    out = bytearray()
    while o < len(b) and len(out) < limit:
        c = b[o]
        if c == 0:
            break
        if c < 32 or c > 126:
            return None
        out.append(c)
        o += 1
    return out.decode('ascii') if out else None


ANCHOR = 0x8C14B73C          # DAT_8c14b73c -- der Reiteranker (todo.md 571)


def anchor_x(rom_path, site, window=0x40):
    """`r5 = *DAT_8c14b73c + N` vor der Aufrufstelle aufloesen -- EXAKT.

    Drei Fassungen, zwei Fehler, und beide hatten dieselbe Gestalt: eine
    Zahl aus der NACHBARSCHAFT, die plausibel aussah.

    (1) Die erste nahm "das letzte kleine mov.w-Literal vor dem
        Ankerliteral". Sie meldete reihenweise den y-Wert der Zeile
        darueber -- das Fenster reichte in die vorige Aufrufstelle hinein.

    (2) Die zweite verfolgte zwar die Registerkette, aber ohne zu pruefen,
        ob deren Glieder ZUSAMMENHAENGEN. Sie durfte den `add rM,r5` eines
        frueheren Aufrufs mit dem `mov.l @rN,r5` desselben frueheren
        Aufrufs paaren und das Ergebnis dem spaeteren zuschreiben. So
        stand fuer MAPs Kopfzeile 524 statt 92, fuer STATs 540 statt 92
        und fuer AUDIO/VIBRATION/SUBTITLE 320/300/300 statt 100 -- lauter
        Zahlen, die anderswo im selben Reiter wirklich vorkommen. Ein
        falscher Wert, der aus der Nachbarschaft geborgt ist, faellt
        genau deshalb nicht auf.

    (3) Und sie kannte nur `add rM,r5`. Die Sofortwertform `add #N,r5`
        fasst -128..127, das ROM benutzt sie also fuer die kleinen
        Versaetze -- die blieben "nicht aufloesbar", obwohl der Wert zwei
        Befehle vor dem Aufruf steht. Vgl. [[reference_sh4_movw_blindspot]].

    Jetzt wird die Kette STRENG ZUSAMMENHAENGEND verlangt, in genau der
    Reihenfolge, in der der Compiler sie erzeugt, unmittelbar vor dem jsr:

        mov.l  <lit>,rN        ; rN = 0x8c14b73c  (der Anker)
        mov.l  @rN,r5          ; r5 = *Anker
        add    #N,r5   | add rM,r5
        ...                    ; nur noch Argumentladungen, kein jsr

    Passt das nicht, wird None gemeldet -- "kenne ich nicht" ist eine
    zulaessige Antwort, "irgendeine Zahl aus der Naehe" nicht.
    """
    import subprocess
    here = os.path.dirname(os.path.abspath(__file__))
    dis = os.path.join(here, 'sh4_disasm.py')
    r = subprocess.run([sys.executable, dis, rom_path, hex(site - window),
                        hex(site + 2)], capture_output=True, text=True).stdout
    lines = [l for l in r.splitlines() if l.startswith('0x8c')]
    if len(lines) < 4:
        return None
    # Ab dem Aufruf rueckwaerts, aber NUR bis zum vorigen jsr/bsr/rts:
    # was davor steht, gehoert einer anderen Aufrufstelle.
    body = []
    for l in reversed(lines[:-1]):
        if re.search(r'\b(jsr|bsr|bsrf|rts|jmp)\b', l):
            break
        body.append(l)
    body.reverse()

    # Vorwaerts: das Ankerliteral, unmittelbar gefolgt von `mov.l @rN,r5`.
    start = None
    for i in range(len(body) - 1):
        m = re.search(r'mov\.l\s+0x[0-9a-f]+,(r\d+)\b.*=\s*(0x[0-9a-f]+)', body[i])
        if not m or int(m.group(2), 16) != ANCHOR:
            continue
        if re.search(r'mov\.l\s+@' + m.group(1) + r',r5\b', body[i + 1]):
            start = i + 2
            break
    if start is None:
        return None

    # Danach jedes `add ...,r5` einsammeln, bis r5 anders beschrieben wird.
    total, unknown = 0, False
    for k in range(start, len(body)):
        l = body[k]
        m = re.search(r'\badd\s+#(-?\d+),r5\b', l)
        if m:
            total += int(m.group(1))
            continue
        m = re.search(r'\badd\s+(r\d+),r5\b', l)
        if m:
            # Woher kommt rM? Nur ein Literal im selben Block zaehlt.
            reg, val = m.group(1), None
            for q in range(k - 1, -1, -1):
                mm = re.search(r'mov\.[wl]\s+0x[0-9a-f]+,' + reg + r'\b.*=\s*(0x[0-9a-f]+)',
                               body[q])
                if mm:
                    val = int(mm.group(1), 16)
                    break
                if re.search(r',' + reg + r'\b', body[q]):
                    break
            if val is None:
                # Ein LAUFZEITWERT (typisch `mov.l @(56,r15),rM`). Die alte
                # Fassung liess ihn stillschweigend weg und meldete nur den
                # festen Teil -- also eine Untergrenze als waere sie der
                # Wert. Er wird jetzt benannt.
                unknown = True
            else:
                total += val
            continue
        if re.search(r',r5\b', l):
            break
    if unknown:
        return 'anker+%d+?' % total
    return 'anker+%d' % total


STRTAB = 0x8C2E2F0C          # Basis des Zeigerfelds von String_Collection.csv
STRTAB_ROWS = 174            # FUN_8c07b3b8(0x8c2e2f0c, "Locale\\String_Collection.csv", 174)


def csv_en(n):
    """Die englische Spalte einer String_Collection-Zeile -- nur als
    KOMMENTAR in der erzeugten Tabelle, damit sie lesbar ist. Der Port
    schlaegt zur Laufzeit selbst nach, in der eingestellten Sprache."""
    import csv as _csv, io as _io
    global _CSV
    try:
        _CSV
    except NameError:
        path = os.path.join(hh_data.assets_root(), 'HEADHUNTER', 'LOCALE',
                            'STRING_COLLECTION.CSV')
        try:
            raw = open(path, 'rb').read().decode('iso-8859-1')
            _CSV = list(_csv.reader(_io.StringIO(raw)))
        except Exception:
            _CSV = []
    if 0 <= n < len(_CSV) and _CSV[n]:
        return _CSV[n][0].split(';')[0]
    return '?'


def text_row(rom_path, site, window=0x40):
    """Die ZEILENNUMMER in String_Collection.csv, die dieser Aufruf zeichnet.

    Das fuenfte Argument liegt auf dem Stack. Das ROM baut es so:

        mov.l  <lit>,rX      ; = 0x8c2e2f0c + zeile*4
        mov.l  @rX,rY        ; der Zeiger auf die Zeichenkette
        mov.l  rY,@-r15      ; 5. Argument

    Verfolgt wird die Kette rueckwaerts und exakt; kommt rY woanders her
    (ein Funktionsergebnis, ein Puffer), ist das Ergebnis None -- geraten
    wird nicht.
    """
    import subprocess
    here = os.path.dirname(os.path.abspath(__file__))
    dis = os.path.join(here, 'sh4_disasm.py')
    r = subprocess.run([sys.executable, dis, rom_path, hex(site - window),
                        hex(site + 2)], capture_output=True, text=True).stdout
    lines = [l for l in r.splitlines() if l.startswith('0x8c')]

    push_i = push_reg = None
    for i, l in enumerate(lines):
        m = re.search(r'mov\.l\s+(r\d+),@-r15\b', l)
        if m:
            push_i, push_reg = i, m.group(1)
    if push_i is None:
        return None
    for i in range(push_i - 1, -1, -1):
        m = re.search(r'mov\.l\s+@(r\d+),' + push_reg + r'\b', lines[i])
        if m:
            src = m.group(1)
            for j in range(i - 1, -1, -1):
                mm = re.search(r'mov\.l\s+0x[0-9a-f]+,' + src +
                               r'\b.*=\s*(0x[0-9a-f]+)', lines[j])
                if mm:
                    v = int(mm.group(1), 16)
                    d = v - STRTAB
                    if 0 <= d < STRTAB_ROWS * 4 and d % 4 == 0:
                        return d // 4
                    return None
                if re.search(r',' + src + r'\b', lines[j]):
                    return None
            return None
        if re.search(r',' + push_reg + r'\b', lines[i]):
            return None          # rY kam anders zustande
    return None


def text_calls(rom_path):
    """Je Reiter die Textaufrufe, ueber tools/sh4_disasm.py --find-calls."""
    import subprocess
    here = os.path.dirname(os.path.abspath(__file__))
    dis = os.path.join(here, 'sh4_disasm.py')
    tabs = [('MAP', 0x8C08BDEC, 0x8C08C47C), ('DATA', 0x8C0866A4, 0x8C087354),
            ('ITEM', 0x8C0854C0, 0x8C086056), ('STAT', 0x8C087998, 0x8C087D28)]
    out = {}
    for name, lo, hi in tabs:
        rows = []
        for fn in TEXT_FNS:
            r = subprocess.run([sys.executable, dis, rom_path, '--find-calls',
                                hex(fn), '--scan-start', hex(lo),
                                '--scan-end', hex(hi)],
                               capture_output=True, text=True).stdout
            for line in r.splitlines():
                line = line.strip()
                if not line.startswith('0x8c'):
                    continue
                site = int(line.split(':')[0], 16)
                def reg(k):
                    m = re.search(r'\b%s=(0x-?[0-9a-f]+)' % k, line)
                    if not m:
                        return None
                    v = int(m.group(1), 16)
                    return v & 0xFFFFFFFF if v < 0 else v
                rows.append((site, fn, reg('r4'), reg('r5'), reg('r6'), reg('r7')))
        # x aufloesen, wo der Tracker passt: das ROM rechnet
        #   r5 = *DAT_8c14b73c + konstante
        # -- die Textspalte haengt am REITERANKER, sie schiebt also mit.
        # Ohne diesen Schritt meldet der Tracker nur "?" und die Spalte sieht
        # aus wie "unbekannt", obwohl sie vollstaendig bestimmt ist.
        rows = [ (site, fn, r4, anchor_x(rom_path, site) if r5 is None else r5,
                  r6, r7, text_row(rom_path, site))
                 for (site, fn, r4, r5, r6, r7) in rows ]
        rows.sort()
        out[name] = rows
    return out


def main():
    b = load()
    if '--slots' in sys.argv:
        # Die C-Tabelle fuer src/pause_menu.c ERZEUGEN, nicht abtippen --
        # dieselbe Disziplin wie bei --mask. Eine von Hand uebertragene
        # Tabelle aus 49 Zeilen ist eine Fehlerquelle ohne Gegenprobe.
        b = load()
        calls = text_calls(ROM)
        print('static const PmTextSlot k_text_slots[] = {')
        total = 0
        for name in ('MAP', 'DATA', 'ITEM', 'STAT'):
            seen = []
            for site, fn, r4, r5, r6, r7, row in calls[name]:
                font = read_cstr(b, r4) if r4 else None
                if font is None or r6 is None:
                    continue
                if isinstance(r5, str) and r5.endswith('+?'):
                    # `anker + N + <Laufzeitwert>` -- der feste Teil ist
                    # bekannt, die Stelle aber nicht. Als Zahl waere N eine
                    # Untergrenze, die sich als Wert ausgibt; also -1.
                    x, anch, note_x = -1, 1, r5
                elif isinstance(r5, str) and r5.startswith('anker+'):
                    x, anch, note_x = int(r5[6:]), 1, None
                elif r5 is None:
                    note_x = None
                    # x nicht aufloesbar -- der Slot bleibt TROTZDEM drin,
                    # mit x = -1. Ein Filter, der das Unaufgeloeste wegwirft,
                    # macht aus einer offenen Frage eine Nichtexistenz: beim
                    # ersten Anlauf verschwand so ITEMs y=100-Zeile, und mit
                    # ihr die Aussage "y=100 steht in allen vier Reitern".
                    x, anch = -1, 1
                else:
                    x, anch, note_x = r5, 0, None
                argb = r7 if r7 in (0xffffffff, 0xff73c5bb) else 0xffffffff
                # Die AUSRICHTUNG steckt in der WAHL des Zeichners, nicht in
                # einem Argument: 0x8c0e8460 setzt x direkt, 0x8c0e9168 zieht
                # die halbe gemessene Zeilenbreite ab, 0x8c0e9598 die ganze.
                # Bodenprobe im Maschinencode: 8c0e920c cmp/gt+addc+shar (halb),
                # 8c0e963c nur sub (ganz). Ohne diese Spalte zeichnet der Port
                # alles linksbuendig und die Spaltenzahlen 356/540 stimmen
                # scheinbar -- als ANFANG statt als MITTE.
                align = {0x8C0E8460: 0, 0x8C0E9168: 1, 0x8C0E9598: 2}[fn]
                key = (x, r6, font.lower(), anch, argb, row if row is not None else -1,
                       align, note_x)
                if key in seen:
                    continue
                seen.append(key)
            seen.sort(key=lambda k: (k[1], k[0]))
            # FLIESSSATZ: die Stellen mit `anker+300+<Laufzeitwert>` sind
            # keine Unbekannten, sondern eine LAYOUTREGEL -- das ROM setzt
            # den Wert hinter sein Etikett:
            #   FUN_8c0e9ab4(schrift, etikett) -> breite
            #   x = anker + breite + 0x131
            # (0x12c im Befehlsstrom, die restlichen 5 stecken im
            # gespeicherten Zwischenwert; Ghidra faltet beides zu 0x131.)
            # Das Etikett ist der Slot mit derselben Hoehe bei x=300 --
            # `VIBRATION   on off`, wo `off` hinter `on` haengt.
            flow = {}
            for a, k in enumerate(seen):
                if not (k[7] and k[7].endswith('+?')):
                    continue
                for bi, k2 in enumerate(seen):
                    if bi != a and k2[1] == k[1] and k2[0] == 300:
                        flow[a] = bi
                        break
            print('    /* %s -- %d Zeilen */' % (name, len(seen)))
            for idx, (x, y, font, anch, argb, row, align, note_x) in enumerate(seen):
                note = ''
                if row >= 0:
                    note = '   /* %s */' % csv_en(row)
                elif x < 0:
                    note = '   /* x im ROM nicht aufloesbar */'
                if note_x:
                    note = (note[:-3] + ', x = %s */' % note_x) if note \
                           else '   /* x = %s */' % note_x
                print('    { PM_TAB_%-4s "%s", %3d, %3d, %d, %s, %3d, %-9s, %2d },%s'
                      % (name + ',', font, x, y, anch,
                         'PM_CYAN ' if argb == 0xff73c5bb else 'PM_WHITE',
                         row, ('PM_ALIGN_L', 'PM_ALIGN_C', 'PM_ALIGN_R')[align],
                         (total + flow[idx]) if idx in flow else -1, note))
            total += len(seen)
        print('};')
        print('/* %d Slots, erzeugt mit extract_menu_layout.py --slots */' % total)
        return 0

    if '--text' in sys.argv:
        b = load()
        calls = text_calls(ROM)
        for name in ('MAP', 'DATA', 'ITEM', 'STAT'):
            rows = calls[name]
            print('\n=== %s: %d Textaufrufe' % (name, len(rows)))
            print('    %-10s %-14s %-18s %5s %5s %-9s %s'
                  % ('stelle', 'funktion', 'schrift', 'x', 'y', 'farbe', 'csv-zeile'))
            for site, fn, r4, r5, r6, r7, row in rows:
                fname = read_cstr(b, r4) if r4 else None
                print('    %08x   FUN_%06x   %-18s %5s %5s %-9s %s'
                      % (site, fn, fname or ('?%s' % (hex(r4) if r4 else '')),
                         r5 if r5 is not None else '?',
                         r6 if r6 is not None else '?',
                         ('%08x' % r7) if r7 is not None else '?',
                         row if row is not None else '-'))
        # Bilanz: welche Schrift, welche Zeile, welche Farbe wie oft
        import collections
        fonts = collections.Counter(); ys = collections.Counter()
        cols = collections.Counter()
        for name in calls:
            for site, fn, r4, r5, r6, r7, row in calls[name]:
                f = read_cstr(b, r4) if r4 else None
                if f: fonts[f.lower()] += 1
                if r6 is not None: ys[r6] += 1
                if r7 is not None: cols['%08x' % r7] += 1
        print('\nSchriften (Schreibweise vereinheitlicht): %s'
              % ', '.join('%s x%d' % kv for kv in fonts.most_common()))
        print('Farben: %s' % ', '.join('%s x%d' % kv for kv in cols.most_common()))
        print('Zeilen, die in ALLEN vier Reitern vorkommen: %s'
              % sorted(y for y in ys if all(
                  any(r[4] == y for r in calls[t]) for t in calls)))
        return 0

    if '--drawn' in sys.argv:
        gmap = build_globals(b)
        rows = scan(b)
        print('%d Globals in Baureihenfolge zugeordnet (von %d Widgets)'
              % (len(gmap), len(rows)))
        for name, lo, hi, tab in DRAWERS:
            d = drawn_by(b, lo, hi)
            print('\n%s (%s): %d Zeichenaufrufe' % (name, tab, len(d)))
            for g, ctx in d:
                i = gmap.get(g)
                nm = ((rows[i][3] or '') + (rows[i][4] or '')
                      if i is not None and i < len(rows) else '?')
                print('   %-12s -> %-4s %-10s %s'
                      % (hex(g) if g else '?', i if i is not None else '?',
                         ('Reiter %d' % ctx) if ctx is not None else '', nm))
        return 0
    if '--mask' in sys.argv:
        rows = scan(b)
        mask = tab_masks(b)
        print('/* erzeugt von tools/extract_menu_layout.py --mask; 0x00 = der Rahmen (immer),')
        print(' * 0x10 = kein Leser im ROM (angelegt, nie gezeichnet) -- (680) */')
        print('static const unsigned char k_widget_tabs[%d] = {' % len(rows))
        for i in range(0, len(rows), 12):
            print('    ' + ' '.join('0x%02x,' % mask.get(k, 0)
                                    for k in range(i, min(i + 12, len(rows)))))
        print('};')
        n = sum(1 for i in range(len(rows)) if mask.get(i))
        print('/* %d von %d Widgets werden von mindestens einem Reiter'
              ' gezeichnet */' % (n, len(rows)))
        return 0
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
