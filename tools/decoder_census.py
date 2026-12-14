#!/usr/bin/env python3
"""How much of the ROM does our disassembler actually decode -- and is the
rest data, or a gap?

"Not decoded" on its own says nothing: a literal pool is not a decoder gap.
So this splits the ROM into three buckets instead of two:

  1  decoded          capstone (in sh4_disasm.py's exact mode) read it
  2  provably data    the target of a PC-relative load in bucket 1, i.e.
                      some decoded instruction names it as its own operand
  3  rest             everything else -- unproven data OR a real gap

and then, optionally, runs bucket 3 through a **second, independently
written SH-4 decoder** to tell those two apart. Anything a foreign decoder
names in a spot surrounded by decoded instructions is a gap in ours.

    python3 tools/decoder_census.py [--decoder DIR] [--sites]

`--decoder DIR` must contain a module `sh4recomp.py` exporting
`decode(op) -> (mnemonic, operands) | None`. Nothing is vendored into this
repo: point it at a checkout of whatever second decoder you have. Without
it you still get buckets 1 and 2.

Result on 1ST_READ.BIN, todo.md (475): 85.5 % / 5.7 % / 8.8 %, and 99.9 %
of bucket 3 is unknown to the second decoder too. The 0.1 % that is not:
39 x `fipr` and 1 x `fcnvsd`, all of which sh4_disasm.py's own gap table
now handles -- so that table is complete for this ROM.

The mode matters more than it looks. Built with `CS_MODE_SH4` alone --
without `CS_MODE_SHFPU` -- this census reports 76.5 % and blames capstone
for thousands of missing FPU instructions. The control below is what
caught that: a function whose disassembly is already known by hand must
come out whole.
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import os
import re
import struct
import sys

import capstone

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from sh4_disasm import _CS_MODE          # noqa: E402  -- the one true mode

ROM_PATH = hh_data.rom_path()
BASE = 0x8c010000
LO, HI = 0x8c010000, 0x8c186000          # past the highest known function

# A function this project has disassembled by hand often enough to be sure
# of: 0x8c048842, API[329]'s grid placement, 68 words, ends at the rts.
CONTROL_LO, CONTROL_HI = 0x8c048842, 0x8c0488ca


def main():
    argv = sys.argv[1:]
    ext = None
    if '--decoder' in argv:
        sys.path.insert(0, argv[argv.index('--decoder') + 1])
        try:
            from sh4recomp import decode as ext      # noqa: F811
        except Exception as e:                        # noqa: BLE001
            print(f"# second decoder not loaded ({e})", file=sys.stderr)
            ext = None
    show_sites = '--sites' in argv

    data = open(ROM_PATH, 'rb').read()
    code = data[LO - BASE:HI - BASE]
    n_words = len(code) // 2

    md = capstone.Cs(capstone.CS_ARCH_SH, _CS_MODE)
    # Every SH instruction is 2 bytes. Left at its default capstone skips ONE
    # byte on unknown data and decodes everything after it at an odd address,
    # which quietly turns the whole sweep into noise.
    md.skipdata_setup = (".word", lambda buf, size, off, ud: 2, None)
    md.skipdata = True

    dec = {}
    for ins in md.disasm(code, LO):
        if ins.mnemonic in ('.word', '.byte', '.db'):
            continue
        dec[ins.address] = (ins.mnemonic, ins.op_str or '')

    ctrl = list(range(CONTROL_LO, CONTROL_HI, 2))
    missing = [a for a in ctrl if a not in dec]
    print(f"control {CONTROL_LO:#x}: {len(ctrl) - len(missing)}/{len(ctrl)} decoded"
          + ("   MISSING " + " ".join(f"{a:#x}" for a in missing) if missing else ""))
    if missing:
        print("  -> the sweep is misconfigured; the numbers below mean nothing")

    # capstone resolves a PC-relative load to its absolute target, so the
    # operand string names the data address outright.
    proven = set()
    abs_first = re.compile(r'^(0x[0-9a-f]+)\s*,')
    for addr, (mnem, ops) in dec.items():
        m = abs_first.match(ops)
        if not m:
            continue
        width = 4 if mnem.startswith('mov.l') else (2 if mnem.startswith('mov.w') else 0)
        for k in range(width):
            proven.add(int(m.group(1), 16) + k)

    undec = [LO + i * 2 for i in range(n_words) if (LO + i * 2) not in dec]
    is_data = [a for a in undec if a in proven or (a + 1) in proven]
    rest = [a for a in undec if not (a in proven or (a + 1) in proven)]

    print(f"\nwindow {LO:#x}..{HI:#x}   {n_words} words")
    print(f"  1 decoded        {len(dec):7}  {100.0 * len(dec) / n_words:5.1f} %")
    print(f"  2 provably data  {len(is_data):7}  {100.0 * len(is_data) / n_words:5.1f} %")
    print(f"  3 rest           {len(rest):7}  {100.0 * len(rest) / n_words:5.1f} %")

    if not ext:
        return 0

    from collections import Counter
    named, unknown, sites = Counter(), 0, []
    for a in rest:
        w = struct.unpack_from('<H', data, a - BASE)[0]
        try:
            r = ext(w)
        except Exception:                             # noqa: BLE001
            r = None
        if r and r[0] != 'unk':
            named[r[0]] += 1
            sites.append((a, w, r[0]))
        else:
            unknown += 1

    print(f"\n  bucket 3 through the second decoder:")
    print(f"    unknown there too {unknown:7}  "
          f"({100.0 * unknown / max(1, len(rest)):.1f} % of bucket 3 -- data)")
    print(f"    named             {sum(named.values()):7}")
    for m, c in named.most_common():
        print(f"      {c:7}  {m}")

    if show_sites:
        print("\n  each named site, with how many of its 6 nearest neighbours"
              " decode (6/6 = surrounded by code, so a real gap):")
        for a, w, tag in sites:
            nb = sum(1 for k in (-6, -4, -2, 2, 4, 6) if (a + k) in dec)
            print(f"    {a:#010x}  0x{w:04x}  {tag:10}  neighbours {nb}/6")
    return 0


if __name__ == '__main__':
    sys.exit(main())
