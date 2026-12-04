#!/usr/bin/env python3
"""Find SH-4 functions that Ghidra's auto-analysis never turned into Functions.

Why this exists
---------------
Ghidra discovers functions by following calls it can see.  It cannot see a
call made through a function-pointer table, and it gives up inside very large
or oddly-shaped routines.  The Headhunter corpus is missing real, called code
because of that -- including the master per-frame player tick (0x8c103168,
~31 KB), the inventory item-use scan (0x8c09e400) and the cutscene-step loop
that drives ASB event 0x14.  Every one of those was found by hand, one at a
time, after a bisect over ghidra_output/'s filenames had pointed at the wrong
function.  This script finds them all at once instead.

Method
------
1.  Scan the image for `sts.l pr,@-r15` (0x4f22), the PR save that every
    non-leaf SH-4 function performs.
2.  Require the *next* instruction to plausibly open a function body
    (`add #-imm,r15`, `mov.l Rm,@(disp,r15)`, `mov.l Rm,@-r15`, `mov r15,Rn`,
    a PC-relative load, or `mov #imm,Rn`).  This throws away stray 0x4f22
    bytes sitting in data.  `mov #imm,Rn` was missing until 2026-08-10, which
    silently dropped every function that saves PR and goes straight to
    building a call argument without allocating a frame at all -- the
    debug-menu page at 0x8c053866 (`sts.l pr,@-r15; mov #2,r5`) is the case
    that exposed it.  Adding it raised the counts from 326/709 to 328/720.
3.  Walk backwards over the callee-saved register pushes that precede the PR
    save (`mov.l Rm,@-r15`, `fmov.s FRm,@-r15`) to get the *real* entry
    point.  The player tick starts six instructions before its own `sts.l pr`.
4.  Drop anything Ghidra already knows (its own start, or a start within the
    16 bytes before the PR save).
5.  Optionally keep only addresses that appear somewhere in the image as a
    4-byte-aligned literal -- i.e. addresses that are demonstrably *called*,
    since that is how SH-4 reaches a distant callee (`mov.l @(disp,pc),Rn` +
    `jsr @Rn`).  This is the high-confidence set.

Known limits, stated rather than hidden
---------------------------------------
*   Leaf functions that never touch PR are invisible to step 1.
*   A function reached only by `bsr` (PC-relative, no literal) or only
    through a runtime-computed pointer will not survive step 5; use
    --all to see those too.
*   Step 2 rejected the real function at 0x8c073b10, whose first instruction
    after the PR save is a plain PC-relative load into r3 -- covered by the
    0xDnnn case now, but the filter is deliberately conservative and will
    keep producing false negatives.  It is a floor on the gap, not a census.
*   **Accuracy, not just completeness (measured 2026-08-10).**  Replaying
    step 3 against the 2991 Ghidra-known functions that do have a PR save,
    the reported address equals the real entry point in only **67.3%** of
    cases.  The other third are *too late*: the walk stops at the PR save
    because the bytes in front of it are ordinary work rather than register
    pushes (67.3% of all functions have `sts.l pr` as their very first
    instruction; the rest spread out to +22).  Real case: the debug-menu page
    at 0x8c0531ac does two global stores before saving PR, and comes out as
    0x8c0531d8, 0x2c bytes late.
    Being late is far less harmful than being early -- Ghidra disassembles
    forward from whatever address it is given, so a mid-function address still
    recovers most of the body, while an address inside a literal pool yields
    garbage.  But do not read the output as a list of entry points; read it as
    "there is undisassembled code at or just before this address".

Usage
-----
    python3 tools/find_missing_functions.py <1ST_READ.BIN> <ghidra_output_dir>
    python3 tools/find_missing_functions.py ... --all       # skip the call check
    python3 tools/find_missing_functions.py ... --report    # per-gap summary

The plain output is one hex address per line -- exactly the format
scripts/ForceAsbApiFunctions.java takes as its argument, so the list can be
concatenated onto the one force_asb_functions.sh already builds.
"""

import argparse
import collections
import os
import re
import struct
import sys

BASE = 0x8C010000
STS_L_PR = 0x4F22


def known_starts(ghidra_out_dir):
    """Function entry points Ghidra already found, taken from its export."""
    out = set()
    for name in os.listdir(ghidra_out_dir):
        m = re.fullmatch(r"FUN_([0-9a-f]{8})\.c", name)
        if m:
            out.add(int(m.group(1), 16))
    if not out:
        sys.exit("no FUN_*.c files in %s -- run the decompile first" % ghidra_out_dir)
    return out


def scan(data, known, require_called):
    def word(addr):
        off = addr - BASE
        if off < 0 or off + 2 > len(data):
            return None
        return struct.unpack_from("<H", data, off)[0]

    def is_push(x):
        # n is the HIGH nibble of the register field: mask 0xff0f, not 0xf0ff.
        # Getting that backwards silently disables the whole backward walk and
        # reports each function's PR save as its entry point instead.
        return x is not None and (
            (x & 0xFF0F) == 0x2F06  # mov.l  Rm,@-r15
            or (x & 0xFF0F) == 0xFF0B  # fmov.s FRm,@-r15
            or x == 0x4F22  # sts.l  pr,@-r15
        )

    def is_frame_setup(x):
        # What may legitimately follow the PR save.  The name is historical:
        # this is really "does the next word look like the start of a function
        # body", and a function that only calls others needs no frame at all --
        # it saves PR and goes straight to building an argument.  Leaving
        # `mov #imm,Rn` out of this list silently dropped every such function
        # (real case: the debug-menu page at 0x8c053866, whose second word is
        # `mov #2,r5`).
        return x is not None and (
            (x & 0xFF80) == 0x7F80  # add    #-imm,r15
            or (x & 0xF00F) == 0x1F02  # mov.l  Rm,@(disp,r15)
            or (x & 0xFF0F) == 0x2F06  # mov.l  Rm,@-r15
            or (x & 0xF0FF) == 0x6F03  # mov    r15,Rn
            or (x & 0xFF00) == 0x9000  # mov.w  @(disp,pc),r0
            or (x & 0xF000) == 0xD000  # mov.l  @(disp,pc),Rn
            or (x & 0xF000) == 0xE000  # mov    #imm,Rn
        )

    # Counted unconditionally: --all skips the *filter* below, but the entry-
    # point disambiguation in the backward walk needs this table in both modes.
    literals = collections.Counter()
    for off in range(0, len(data) - 3, 4):
        literals[struct.unpack_from("<I", data, off)[0]] += 1

    lo, hi = min(known), max(known)
    found = set()
    for addr in range(lo, hi, 2):
        if word(addr) != STS_L_PR:
            continue
        if any(k in known for k in range(addr - 16, addr + 2, 2)):
            continue
        if not is_frame_setup(word(addr + 2)):
            continue
        # Walk back over the register pushes that precede the PR save.  The
        # walk cannot tell code from data, and SH-4 puts a literal pool between
        # functions -- float literals alias the push encodings (0x2FE6 masks to
        # `mov.l r14,@-r15`, any 0xFF?B word to `fmov.s FRm,@-r15`), so it can
        # run into the preceding pool and report an entry point a few bytes too
        # low.  Real case: the debug-menu page at 0x8c053866 has
        # 0x2FE6/0xFFFB/0xFFCB in front of it and came out as 0x8c053860.
        #
        # Measured against the 2991 Ghidra-known functions that have a PR save,
        # though, that failure does not occur once -- so it is a real but rare
        # hazard, not a systematic one.  Prefer a chain member that callers
        # actually point at, and fall back to the far end (the old behaviour)
        # otherwise; on those 2991 controls the two agree exactly, so this is
        # a hardening with no measured effect on the corpus, kept because the
        # 0x8c053866 case is documented and the alternative silently emits an
        # address inside a literal pool.
        #
        # Two other pickers were tried and rejected by the same measurement:
        # always taking the PR save (identical, 67.3%) and searching a 8/16/24-
        # byte literal window below it (worse -- 67.1/67.0/66.8% -- and it
        # introduces too-low answers where the far end had none).
        chain = [addr]
        start = addr
        while is_push(word(start - 2)) and (start - 2) not in known:
            start -= 2
            chain.append(start)
            if len(chain) > 12:  # no real prologue pushes this many registers
                break
        referenced = [c for c in chain if literals[c]]
        start = referenced[-1] if referenced else chain[-1]
        if require_called and not literals[start]:
            continue
        found.add(start)
    return sorted(found)



def scan_bsr(data, known):
    """Funktionsanfaenge, die der Prolog-Scan PRINZIPIELL nicht sehen kann.

    `scan()` sucht `sts.l pr,@-r15`. Eine BLATTfunktion -- eine, die selbst
    nichts ruft -- braucht kein PR zu sichern und hat deshalb gar keinen
    Prolog; sie faengt gleich mit ihrer Arbeit an. Solche Funktionen sind
    fuer diesen Scan unsichtbar, egal wie gut er sonst ist.

    Ein `bsr`-Ziel dagegen IST ein Funktionsanfang, per Definition des
    Befehls (`bra` waere ein Sprung innerhalb). Das Problem ist nur, Code
    von Daten zu trennen: die Bitmuster 0xB000..0xBFFF kommen in
    Literalpools massenhaft vor, und der Bereich einer Ghidra-Funktion
    hilft dabei NICHT -- SH-4 legt den Pool hinter dem Code derselben
    Funktion ab, also liegt er mitten im "bekannten" Bereich.

    Zwei Filter, beide gemessen (cd1, gegen 3574 rohe bsr-Ziele):

        roh                      2639 unbekannt, 52 % erreichen ein rts
        + nop im Schlitz          91 unbekannt, 87 % erreichen ein rts

    `nop` im Verzoegerungsschlitz ist streng (nur 846 der 3574 bsr haben
    einen), laesst also echte Aufrufe liegen -- aber was durchkommt, ist
    fast durchweg echt. Die rts-Probe schneidet den Rest ab.

    Kontrollpunkt: `0x8c0881d0`, der Ratengeber des Pausenmenues (17
    Aufrufer, kein Prolog, endet mit `rts`) -- von Hand belegt in
    todo.md (571)/(573), und `scan()` findet ihn nicht.
    """
    def word(addr):
        off = addr - BASE
        if off < 0 or off + 2 > len(data):
            return None
        return struct.unpack_from("<H", data, off)[0]

    end = BASE + len(data)
    targets = collections.Counter()
    addr = BASE
    while addr < end - 4:
        w = word(addr)
        if (w & 0xF000) == 0xB000 and word(addr + 2) == 0x0009:  # bsr + nop
            v = w & 0xFFF
            disp = v - 4096 if v > 2047 else v
            t = addr + 4 + disp * 2
            if BASE <= t < end:
                targets[t] += 1
        addr += 2

    out = []
    for t in sorted(targets):
        if t in known:
            continue
        if not any(word(t + 2 * k) == 0x000B for k in range(200)):
            continue          # kein rts in Reichweite -> vermutlich Daten
        out.append((t, targets[t]))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("binary")
    ap.add_argument("ghidra_out")
    ap.add_argument("--all", action="store_true",
                    help="keep candidates with no literal-pool reference too")
    ap.add_argument("--bsr", action="store_true",
                    help="statt der Prolog-Suche: bsr-Ziele, die Ghidra nicht "
                         "kennt -- findet BLATTfunktionen ohne PR-Save, die "
                         "der Prolog-Scan prinzipiell nicht sehen kann")
    ap.add_argument("--report", action="store_true",
                    help="human-readable per-gap summary instead of the address list")
    args = ap.parse_args()

    data = open(args.binary, "rb").read()
    known = known_starts(args.ghidra_out)

    if args.bsr:
        rows = scan_bsr(data, known)
        if args.report:
            print("Ghidra kennt %d Funktionen." % len(known))
            print("bsr-Ziele ohne Ghidra-Funktion: %d\n" % len(rows))
            print("  %-12s %s" % ("Adresse", "Aufrufer"))
            for t, n in sorted(rows, key=lambda r: -r[1])[:30]:
                print("  %08x     %d" % (t, n))
        else:
            print("\n".join("%08x" % t for t, _ in rows))
        return

    missing = scan(data, known, require_called=not args.all)

    if not args.report:
        print("\n".join("%08x" % a for a in missing))
        return

    starts = sorted(known)
    import bisect
    per_gap = collections.Counter()
    for a in missing:
        i = bisect.bisect_right(starts, a) - 1
        nxt = starts[i + 1] if i + 1 < len(starts) else starts[-1]
        per_gap[(starts[i], nxt)] += 1

    print("Ghidra kennt %d Funktionen." % len(known))
    print("Nicht erkannt: %d%s" % (len(missing), "" if args.all else " (nur nachweislich aufgerufene)"))
    print("Verteilt auf %d Lücken. Die größten:\n" % len(per_gap))
    print("  %-12s %-12s %7s  %s" % ("von", "bis", "Bytes", "fehlend"))
    for (s, e), n in per_gap.most_common(20):
        print("  FUN_%08x FUN_%08x %7d  %d" % (s, e, e - s, n))


if __name__ == "__main__":
    main()
