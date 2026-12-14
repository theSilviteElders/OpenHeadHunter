#!/usr/bin/env python3
"""Recover every 4-character-tag dispatch table in the ROM, in one pass.

Most of this game's binary formats are flat streams of 4-byte tags, and each
loader matches its tags against a table of *pointers to 4-char strings* rather
than against inline constants. Ghidra routinely drops those tables (they are
built as a stack-local array of pointers, which the decompiler folds away), so
for years each one had to be recovered by hand, per format, usually by first
finding a path/extension string and working outwards.

They are all findable at once, because the shape is unmistakable: a run of
consecutive 4-aligned words, each pointing at a NUL-terminated string of
exactly 4 characters drawn from [0-9A-Z_]. Scanning the whole image for that
run recovers every table in the binary, including formats not yet identified.

That is how the `.ACM` cutscene table at 0x8c133e1c was recovered, closing a
"targeted raw-byte scan, if this thread is resumed" note that had been open
since 2026-07-22 -- and the same pass turned up the 3-entry `RLSN`/`RLTX`/`RLEN`
sub-table its inner loop compares against, which is short enough that any
per-format search tuned for "a table" would have skipped it.

    tools/find_tag_tables.py                  # every run of >= 3 entries
    tools/find_tag_tables.py --min 2          # include pairs (noisier)
    tools/find_tag_tables.py --tag CANI       # only tables containing a tag

Runs of 2 are frequently real (`CHLD`/`3DTM`, `YES_`/`NO__`) but also where
false positives live, so they are off by default.
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import struct
import sys

ROM_PATHS = [hh_data.rom_path(), "../dump_v2/cd1/1ST_READ.BIN", "dump_v2/cd1/1ST_READ.BIN",
             "../../dump_v2/cd1/1ST_READ.BIN"]
BASE = 0x8C010000
# Where string data lives; keeps the scan from matching code words by accident.
DATA_LO, DATA_HI = 0x8C130000, 0x8C160000


def load_rom():
    import os
    for p in ROM_PATHS:
        if os.path.exists(p):
            return open(p, "rb").read()
    sys.exit("1ST_READ.BIN not found (looked in %s)" % ", ".join(ROM_PATHS))


def tag_at(rom, addr):
    """Return the 4-char tag string at `addr`, or None."""
    if not (DATA_LO <= addr < DATA_HI):
        return None
    off = addr - BASE
    b = rom[off:off + 5]
    if len(b) != 5 or b[4] != 0:
        return None
    # 0-9, A-Z and '_' -- the full alphabet every real tag in this game uses.
    if all(0x30 <= c <= 0x5A or c == 0x5F for c in b[:4]):
        return b[:4].decode()
    return None


def find_runs(rom, minimum):
    runs, run = [], []
    for off in range(0, len(rom) - 3, 4):
        t = tag_at(rom, struct.unpack_from("<I", rom, off)[0])
        if t:
            run.append((BASE + off, t))
        else:
            if len(run) >= minimum:
                runs.append(run)
            run = []
    if len(run) >= minimum:
        runs.append(run)
    return runs


def main():
    args = sys.argv[1:]
    minimum = 3
    want = None
    if "--min" in args:
        minimum = int(args[args.index("--min") + 1])
    if "--tag" in args:
        want = args[args.index("--tag") + 1].upper()

    rom = load_rom()
    runs = find_runs(rom, minimum)
    shown = 0
    for r in runs:
        tags = [t for _, t in r]
        if want and want not in tags:
            continue
        shown += 1
        print("0x%08x  %2d entries: %s" % (r[0][0], len(r), " ".join(tags)))
    print("\n%d table(s)%s" % (shown, "" if want is None else " containing %r" % want))


if __name__ == "__main__":
    main()
