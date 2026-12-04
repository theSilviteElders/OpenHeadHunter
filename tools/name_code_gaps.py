#!/usr/bin/env python3
"""Name Ghidra's disassembly gaps from the strings the code inside them touches.

`find_missing_functions.py` answers "where is there undisassembled code".  This
answers "what is it", without needing a Ghidra run at all: for every gap between
two consecutive Ghidra-known function starts, resolve every 4-aligned word that
points at a plausible C string and print them.  A gap full of `Weapons\\ShellWood`
is the weapon sound table; a gap full of `HERO IMMORTAL:` is a debug menu.

Found this way, in one pass: the developer debug menu's root page (a 238-byte
`DEBUG MENU:...` string listing 15 sub-pages), the bike animation-state names,
and Jack's body-variant names.  See todo.md (156).

    python3 tools/name_code_gaps.py <1ST_READ.BIN> <ghidra_output/cd1/1ST_READ.BIN>
        [--min-size N] [--sdk] [--top N] [--grep WORD]

Limits, stated rather than hidden:
*   Only finds what is referenced by an absolute 4-aligned literal.  A string
    built at runtime, indexed out of a table by offset, or loaded from a
    localization file is invisible -- see the `.SEQ`/document-table cases in
    docs/formats.md for how often "reached by offset from a neighbouring base"
    happens in this binary.
*   A gap is bounded by Ghidra's *known* starts, so one gap routinely holds
    several functions, and its string set is their union.  Use it to decide
    where to look, not as a per-function inventory.
*   String detection is deliberately strict (printable, >=4 chars, >=3 letters)
    to keep the noise down; short names like `Wp_` are dropped.
"""
import argparse, collections, struct, sys, os

BASE = 0x8C010000
SDK_START = 0x8C120000          # above this the image is SDK/libc code


def known_starts(ghidra_out):
    """FUN_8c0xxxxx.c filenames -> set of addresses (same convention as
    find_missing_functions.py, kept independent so this tool stands alone)."""
    out = set()
    for name in os.listdir(ghidra_out):
        if name.startswith("FUN_") and name.endswith(".c"):
            try:
                out.add(int(name[4:-2], 16))
            except ValueError:
                pass
    return out


def cstring(data, addr, maxlen=90):
    off = addr - BASE
    if not (0 <= off < len(data)):
        return None
    end = data.find(b"\x00", off)
    if end < 0 or not (4 <= end - off <= maxlen):
        return None
    raw = data[off:end]
    if not all(32 <= c < 127 for c in raw):
        return None
    text = raw.decode()
    if sum(c.isalpha() for c in text) < 3:
        return None
    return text


def scan(data, known, min_size, include_sdk):
    ordered = sorted(known)
    rows = []
    for lo, hi in zip(ordered, ordered[1:]):
        if hi - lo < min_size:
            continue
        if not include_sdk and lo >= SDK_START:
            continue
        strings, nptr = [], 0
        for off in range((lo - BASE) & ~3, hi - BASE, 4):
            word = struct.unpack_from("<I", data, off)[0]
            text = cstring(data, word)
            if text:
                strings.append(text)
            elif BASE <= word < 0x8C190000:
                nptr += 1
        rows.append(dict(lo=lo, hi=hi, size=hi - lo, nptr=nptr,
                         strings=list(dict.fromkeys(strings))))
    return rows


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("binary")
    ap.add_argument("ghidra_out")
    ap.add_argument("--min-size", type=lambda x: int(x, 0), default=0x180,
                    help="ignore gaps smaller than this (default 0x180)")
    ap.add_argument("--sdk", action="store_true",
                    help="include the SDK range above 0x8c120000 too")
    ap.add_argument("--top", type=int, default=20,
                    help="how many gaps to print (default 20)")
    ap.add_argument("--grep", metavar="WORD",
                    help="only gaps with a string containing WORD (case-insensitive)")
    args = ap.parse_args()

    data = open(args.binary, "rb").read()
    known = known_starts(args.ghidra_out)
    if not known:
        sys.exit("no FUN_*.c files found in %s" % args.ghidra_out)
    rows = scan(data, known, args.min_size, args.sdk)

    if args.grep:
        needle = args.grep.lower()
        rows = [r for r in rows
                if any(needle in s.lower() for s in r["strings"])]

    named = [r for r in rows if r["strings"]]
    print("Ghidra knows %d functions; %d gaps >= 0x%x%s; %d of them name themselves"
          % (len(known), len(rows), args.min_size,
             "" if args.sdk else " in game code", len(named)))
    print()
    for r in sorted(named, key=lambda x: -len(x["strings"]))[:args.top]:
        print("=== 0x%08x..0x%08x  %6d B  %3d strings, %3d pointers ==="
              % (r["lo"], r["hi"], r["size"], len(r["strings"]), r["nptr"]))
        for s in r["strings"][:10]:
            print("      %s" % s[:88])
        if len(r["strings"]) > 10:
            print("      ... +%d more" % (len(r["strings"]) - 10))


if __name__ == "__main__":
    main()
