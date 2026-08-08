#!/usr/bin/env python3
"""Recover Dreamcast SDK function names from their own assertion messages.

Ghidra's SDK symbol matching (DreamcastRE.java) identifies library functions by
CRC32 over their bytes. That only fires on an exact byte match against a known
SDK object, so it silently misses every function the game was linked against
from a different SDK build -- which in this ROM is most of them.

Those functions name themselves anyway. Sega's `libaudio64` (and the same habit
appears elsewhere) builds its error paths around string literals that start with
the function's own name:

    "acDspLoadPrograms - address is NULL"
    "acDigiOpen - port is out of range"

So: scan the image for `ac<Name> - ...` style messages, then ask Ghidra's own
decompiled output which function references each one. Whatever function holds a
message naming X is X.

    tools/find_sdk_names.py              # attributed names, one per line
    tools/find_sdk_names.py --all        # also list messages nobody references
    tools/find_sdk_names.py --prefix sd  # a different SDK library prefix

Two limits worth knowing, both visible in the output rather than hidden:

* Only functions Ghidra discovered as functions can be attributed, because the
  attribution comes from its decompiled sources. Messages belonging to
  undiscovered functions show up under `--all` as unattributed.
* A function can carry a *callee's* message as well as its own -- `acDspLoadPrograms`
  also holds `acDspInstallProgram - can't send ...`. The rule that resolves it:
  the **argument-validation** message ("... is NULL", "... out of range") names
  the function you are looking at; a "can't send/can't do X" message names the
  operation it delegates to. Functions with more than one name are reported
  separately instead of being guessed at.

Result when this was written: 64 distinct names exist as messages, 26 functions
carry them, 23 map to exactly one name -- and all 23 are functions Ghidra's CRC
matcher had *not* named. The two techniques find disjoint sets, so run both.
"""

import glob
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DECOMP = [os.path.join(HERE, "..", "..", "ghidra_output", "cd1", "1ST_READ.BIN"),
          os.path.join(HERE, "..", "ghidra_output", "cd1", "1ST_READ.BIN")]
ROMS = ["../dump_v2/cd1/1ST_READ.BIN", "dump_v2/cd1/1ST_READ.BIN",
        os.path.join(HERE, "..", "..", "dump_v2", "cd1", "1ST_READ.BIN")]


def decomp_dir():
    for d in DECOMP:
        if os.path.isdir(d):
            return d
    sys.exit("decompiled output not found (looked in %s)" % ", ".join(DECOMP))


def rom_bytes():
    for p in ROMS:
        if os.path.exists(p):
            return open(p, "rb").read()
    return None


def main():
    prefix = "ac"
    if "--prefix" in sys.argv:
        prefix = sys.argv[sys.argv.index("--prefix") + 1]
    show_all = "--all" in sys.argv

    # 1. Every self-naming message in the image, for the "unattributed" report.
    in_rom = set()
    rom = rom_bytes()
    if rom:
        pat = re.compile((r"(%s[A-Z][A-Za-z0-9_]{2,40})\s*[-:]\s" % prefix).encode())
        in_rom = {m.group(1).decode() for m in pat.finditer(rom)}

    # 2. Attribution: which decompiled function references which message.
    sym = re.compile(r"s_(%s[A-Z][A-Za-z0-9]*)_" % prefix)
    owners = {}
    for f in glob.glob(os.path.join(decomp_dir(), "FUN_*.c")):
        names = set(m.group(1) for m in sym.finditer(open(f, errors="replace").read()))
        if names:
            owners[os.path.basename(f)[:-2]] = names

    single = sorted((k, next(iter(v))) for k, v in owners.items() if len(v) == 1)
    multi = sorted((k, sorted(v)) for k, v in owners.items() if len(v) > 1)

    for fn, name in single:
        print("%-16s  %s" % (fn, name))

    if multi:
        print("\n# more than one name -- entry-validation message names the function,")
        print("# a \"can't send\" message names what it delegates to:")
        for fn, names in multi:
            print("%-16s  %s" % (fn, ", ".join(names)))

    attributed = {n for _, n in single} | {n for _, ns in multi for n in ns}
    print("\n%d function(s) carry messages; %d map to exactly one name."
          % (len(owners), len(single)))
    if in_rom:
        missing = sorted(in_rom - attributed)
        print("%d distinct names exist as messages in the image; %d attributed."
              % (len(in_rom), len(attributed)))
        if missing:
            print("%d unattributed (their function was not discovered by Ghidra)%s"
                  % (len(missing), ":" if show_all else " -- pass --all to list"))
            if show_all:
                for n in missing:
                    print("    %s" % n)


if __name__ == "__main__":
    main()
