#!/usr/bin/env python3
"""Welche der 619 ASB-Handler sind schon im ORIGINAL hohl -- und bei welchen
wurde der Rumpf ENTFERNT?

Warum das eine eigene Frage ist
-------------------------------
Ein Handler, dessen ROM-Rumpf nur die Argumente vom Skriptstapel holt und
zurueckkehrt, sieht in `asb_api.c` genauso aus wie einer, den dieser Port
noch nicht umgesetzt hat: beide sind ein leerer Rumpf mit den richtigen
Pops. Der Unterschied ist aber der ganze Unterschied --

  * ist das Original hohl, ist `(void)s;` die RICHTIGE Umsetzung. Der
    Eintrag ist FERTIG und gehoert auf keine Arbeitsliste.
  * fehlt hier etwas, das dort steht, ist es eine Luecke.

Bis (619)/(620) wurde das von Hand entschieden, Handler fuer Handler. Das
Verfahren, das dabei herauskam, laesst sich mechanisieren, und genau das tut
dieses Werkzeug.

Das Kriterium: der STAPELRAHMEN
-------------------------------
Der Prolog eines SH-4-Handlers sagt, wieviel Platz der Compiler fuer lokale
Variablen reserviert hat. Legt eine hohle Funktion mehr Rahmen an, als ihre
sichtbaren Werte brauchen, ist der Ueberschuss ein FOSSIL: dort standen
einmal Variablen, deren Code weggefallen ist.

Der Fall, an dem das gefunden wurde, ist `FUN_8c0d1732` (das Ziel von
API[549]):

    sts.l  pr,@-r15
    add    #-36,r15     <- 36 Byte Rahmen anlegen
    add    #36,r15      <- und in der naechsten Instruktion freigeben
    lds.l  @r15+,pr
    rts

Dagegen API[157]: Rahmen 4 Byte, genau die Ablage des Skriptzeigers -- diese
Funktion hatte nie einen Rumpf.

Wie „hohl" hier definiert ist
-----------------------------
Streng und bewusst KONSERVATIV: hohl heisst, dass jede einzelne Instruktion
aus einer kleinen Liste stammt (Prolog/Epilog, Konstanten laden, Aufrufe der
VM-Stapelhelfer, und Zugriffe, die AUSSCHLIESSLICH den eigenen Rahmen ueber
r15 betreffen). Alles andere -- jede Verzweigung, jeder Zugriff ueber einen
anderen Zeiger, jeder Aufruf, der kein Stapelhelfer ist -- macht den Handler
zu `ECHT`.

Die Fehlerrichtung ist damit die richtige: im Zweifel bleibt ein Handler auf
der Arbeitsliste. Ein `HOHL` ist eine Aussage, ein `ECHT` nur die Abwesenheit
einer.

Der Disassembler ist absichtlich handgeschrieben und deckt genau diese
Liste ab. capstone waere hier ein Risiko: es dekodiert `0xff0a`
(SH-4 `FMOV.S FRm,@Rn` = `1111 nnnn mmmm 1010`) gar nicht, und eine
Funktion, deren Disassembler mittendrin aufhoert, sieht aus wie eine, die
dort endet -- genau der Fehler, der API[336] fast als „endet nach dem Pop"
durchgegangen waere.

Weiterleitungen
---------------
Manche Handler tun selbst nichts, sondern reichen den Skriptzeiger an genau
eine andere Funktion weiter (so API[549]). Deren Rumpf waere nach obiger
Regel `ECHT` (ein Aufruf, der kein Stapelhelfer ist). Das Werkzeug folgt
solchen Weiterleitungen EINE Ebene und urteilt ueber das Ziel.

    python3 tools/api_hollow_census.py            # Uebersicht + alle Fossilien
    python3 tools/api_hollow_census.py --list HOHL
    python3 tools/api_hollow_census.py 549 157 336
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import os
import sys
import struct
import argparse
from collections import Counter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from inspect_asb import API_TABLE                                    # noqa: E402

BASE = 0x8C010000

# Die Stapelhelfer der Skript-VM, aus einem Scan ueber alle 619 Eintraege:
# das sind die mit Abstand haeufigsten Sprungziele.
VM_HELPERS = {
    0x8c0dc150: "pop_int",
    0x8c0dc162: "pop_ref",
    0x8c0dc178: "pop_float",
    0x8c0dc18a: "push",
    0x8c0dc1a8: "push_b",
}


def _load_rom():
    p = hh_data.rom_path()
    if os.path.exists(p):
        return open(p, "rb").read()
    sys.exit("1ST_READ.BIN nicht gefunden")


ROM = _load_rom()


def hw(a):
    return struct.unpack_from("<H", ROM, a - BASE)[0]


def rd32(a):
    return struct.unpack_from("<I", ROM, a - BASE)[0]


class Body:
    """Was ein Rumpf enthaelt, so weit dieses Werkzeug ihn versteht."""

    def __init__(self):
        self.frame = 0          # Bytes, die der Prolog reserviert
        self.slots = set()      # beschriebene Rahmenversaetze
        self.calls = []         # Sprungziele in Reihenfolge
        self.benign = True      # nur Instruktionen aus der Liste?
        self.reason = ""        # erste Instruktion, die es nicht war
        self.length = 0
        self.found_rts = False


def decode(addr, limit=0x200):
    """Laeuft linear bis zum ersten `rts` (samt Verzoegerungsschlitz)."""
    b = Body()
    regs = {}                      # Registerinhalt, soweit aus dem Literalpool
    a = addr
    end = addr + limit
    seen_prologue = False
    while a < end:
        w = hw(a)
        b.length = a - addr + 2

        if w == 0x000B:            # rts -- Verzoegerungsschlitz noch mitnehmen
            b.found_rts = True
            b.length += 2
            return b

        ok = False
        if w in (0x4F22, 0x4F26, 0x0009):          # sts.l pr / lds.l pr / nop
            ok = True
            if w == 0x4F22:
                seen_prologue = True
        elif (w & 0xFF00) == 0x7F00:               # add #imm,r15
            imm = w & 0xFF
            if imm >= 0x80:
                imm -= 0x100
            if imm < 0 and b.frame == 0:
                b.frame = -imm
            ok = True
        elif (w >> 12) == 0xD:                     # mov.l @(disp,PC),Rn
            n = (w >> 8) & 0xF
            lit = ((a + 4) & ~3) + (w & 0xFF) * 4
            regs[n] = rd32(lit)
            ok = True
        elif (w >> 12) == 0x9:                     # mov.w @(disp,PC),Rn
            ok = True
        elif (w >> 12) == 0xE:                     # mov #imm,Rn
            imm = w & 0xFF
            regs[(w >> 8) & 0xF] = imm - 0x100 if imm >= 0x80 else imm
            ok = True
        elif (w & 0xF0FF) == 0x400B:               # jsr @Rn
            n = (w >> 8) & 0xF
            b.calls.append(regs.get(n))
            ok = True
        elif (w & 0xF00F) == 0x6003:               # mov Rm,Rn
            ok = True
        elif (w & 0xF00E) == 0x600C:               # extu/exts .b/.w
            ok = True
        elif (w & 0xF00F) == 0x2002:               # mov.l Rm,@Rn
            if ((w >> 8) & 0xF) == 15:
                b.slots.add(0)
                ok = True
        elif (w & 0xF00F) == 0x6002:               # mov.l @Rm,Rn
            if ((w >> 4) & 0xF) == 15:
                ok = True
        elif (w >> 12) == 0x1:                     # mov.l Rm,@(disp,Rn)
            if ((w >> 8) & 0xF) == 15:
                b.slots.add((w & 0xF) * 4)
                ok = True
        elif (w >> 12) == 0x5:                     # mov.l @(disp,Rn),Rm
            if ((w >> 4) & 0xF) == 15:
                ok = True
        elif (w & 0xF00F) == 0xF00A:               # fmov.s FRm,@Rn
            if ((w >> 8) & 0xF) == 15:
                b.slots.add(0)
                ok = True
        elif (w & 0xF00F) == 0xF007:               # fmov.s FRm,@(r0,Rn)
            # Der Compiler legt das 2., 3., 4. Float ueber r0 = 4, 8, 12 ab
            # (API[139]); der Versatz steht in r0, das `mov #imm,r0` davor.
            if ((w >> 8) & 0xF) == 15 and isinstance(regs.get(0), int) \
                    and 0 <= regs[0] < 0x80:
                b.slots.add(regs[0])
                ok = True
        elif (w & 0xF00F) == 0x0006:               # mov.l Rm,@(r0,Rn)
            if ((w >> 8) & 0xF) == 15 and isinstance(regs.get(0), int) \
                    and 0 <= regs[0] < 0x80:
                b.slots.add(regs[0])
                ok = True
        elif (w & 0xF00F) == 0x000E:               # mov.l @(r0,Rm),Rn
            if ((w >> 4) & 0xF) == 15:
                ok = True

        if not ok:
            b.benign = False
            if not b.reason:
                b.reason = "%04x @%08x" % (w, a)
            # weiterlaufen, um `rts` und Rahmen noch zu sehen
        a += 2

    b.benign = False
    if not b.reason:
        b.reason = "kein rts in %d Bytes" % limit
    return b


def classify(addr, depth=0):
    """-> (klasse, rahmen, noetig, text)"""
    b = decode(addr)
    if not b.found_rts:
        return ("ECHT", b.frame, 0, "kein rts gefunden")

    others = [c for c in b.calls if c not in VM_HELPERS]
    if not b.benign:
        return ("ECHT", b.frame, 0, "Instruktion " + b.reason)

    # Der Skriptzeiger liegt in einem Rahmenplatz; jeder weitere beschriebene
    # Platz ist ein Zwischenwert. Mehr Rahmen als das = Fossil.
    needed = 4 * max(1, len(b.slots))

    pops = sum(1 for c in b.calls if VM_HELPERS.get(c, "").startswith("pop"))
    pushes = sum(1 for c in b.calls if VM_HELPERS.get(c, "").startswith("push"))
    text = "%d Pop, %d Push" % (pops, pushes)

    if others:
        if len(others) == 1 and others[0] and depth == 0:
            # Weiterleitung: eine Ebene tiefer urteilen. Rahmen, Pops und
            # Pushes bleiben die des HANDLERS -- die muss der Port nachbauen;
            # das Ziel entscheidet nur, ob dahinter noch etwas steht.
            sub, sframe, sneed, stext = classify(others[0], depth + 1)
            if sub in ("HOHL", "FOSSIL"):
                text += ", leitet an %08x weiter (%s, Rahmen %d statt %d)" % (
                    others[0], sub, sframe, sneed)
                if b.frame > needed or sub == "FOSSIL":
                    return ("FOSSIL", b.frame, needed, text)
                return ("HOHL", b.frame, needed, text)
        return ("ECHT", b.frame, needed,
                "ruft %s" % ", ".join("%08x" % c for c in others if c))

    if b.frame > needed:
        return ("FOSSIL", b.frame, needed, text)
    return ("HOHL", b.frame, needed, text)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("apis", nargs="*", type=int)
    ap.add_argument("--list", metavar="KLASSE",
                    help="alle Eintraege dieser Klasse auflisten")
    args = ap.parse_args()

    rows = {}
    for idx, addr in sorted(API_TABLE.items()):
        rows[idx] = (addr,) + classify(addr)

    if args.apis:
        for i in args.apis:
            addr, k, fr, nd, t = rows[i]
            print("API[%3d] %08x  %-6s Rahmen %2d, noetig %2d   %s"
                  % (i, addr, k, fr, nd, t))
        return

    tally = Counter(r[1] for r in rows.values())
    total = len(rows)
    print("619 ASB-Handler, aus dem ROM klassifiziert\n")
    for k in ("HOHL", "FOSSIL", "ECHT"):
        print("  %-6s %3d  (%4.1f %%)" % (k, tally[k], 100.0 * tally[k] / total))
    print()

    if args.list:
        for i, (addr, k, fr, nd, t) in sorted(rows.items()):
            if k == args.list.upper():
                print("  API[%3d] %08x  Rahmen %2d, noetig %2d   %s"
                      % (i, addr, fr, nd, t))
        return

    print("Fossilien -- Rahmen groesser als die sichtbaren Werte brauchen.")
    print("Hier stand einmal Code:\n")
    for i, (addr, k, fr, nd, t) in sorted(rows.items()):
        if k == "FOSSIL":
            print("  API[%3d] %08x  Rahmen %2d statt %2d   %s"
                  % (i, addr, fr, nd, t))


if __name__ == "__main__":
    main()
