#!/usr/bin/env python3
"""Census of the condition-flag array: which banks exist and who touches them.

The game keeps one flat array of 256-bit flag banks. Both accessors live at
fixed addresses and encode the whole addressing scheme in four lines:

    FUN_8c07100c(bank, bit) -> bool     test
    FUN_8c070f98(bank, bit, value)      set / clear

    word = base + (bank + (bit >> 8)) * 0x20 + ((bit & 0xff) >> 5) * 4
    mask = 1 << (bit & 0x1f)            base = 0x8c235958

`bank` is a record index into one array, not a separate array per bank, and a
bit index of 256 or more spills into the following record. Nothing bounds
either argument.

The extent is not inferred here, it is read out of the reset function
FUN_8c070f60, which states both sizes as literals:

    memset(0x8c235958, 0, 0x1840)   ->  0x1840 / 0x20 = 194 banks (0x00..0xc1)
    memset(0x8c237198, 0, 64)       ->  the separate numbered-byte table

That gives the census a real cross-check rather than a plausibility argument:
the highest constant bank found anywhere must land on the last record, and it
does (0xc1).

Two populations use the array and they barely overlap, so both have to be
counted or the picture is wrong:

  * the ROM, via constant arguments at each call site (read out of the
    decompiled C, which resolves these constants reliably; the ROM register
    tracer misses the `mov.w`-from-literal-pool form and finds only a quarter
    of them), and
  * the shipped scripts, via API[272]/[273] -- which are not a separate flag
    space, they forward straight into the same two primitives. This is the
    busier population by far and it uses the full 256-bit width.

Usage:  python3 tools/flag_bank_census.py [assets_dir]
"""

import collections
import glob
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from inspect_asb import ASBScript

GHIDRA = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                      '../../ghidra_output/cd1/1ST_READ.BIN')

GET, SET = 'FUN_8c07100c', 'FUN_8c070f98'
BASE = 0x8c235958
BANK_STRIDE = 0x20
RESET_SIZE = 0x1840                    # FUN_8c070f60's literal
DC_BANKS = RESET_SIZE // BANK_STRIDE    # 194

# Names established elsewhere in the project; see todo.md (178) for the census
# these came out of and for which ones were already known.
BANK_NAMES = {
    0x00: 'per-level script flags (base via FUN_8c094d98)',
    0x10: 'per-level script flags (base via FUN_8c094d98)',
    0x20: 'per-level script flags',
    0x30: 'vehicle/bike audio state',
    0x40: 'vehicle state',
    0x50: 'per-level script flags (base via FUN_8c094db6)',
    0x60: 'script-only: the single busiest bank',
    0x70: 'script-only',
    0x80: 'engine',
    0x82: 'engine',
    0x83: 'script-only',
    0x84: 'Extras/bonus-gallery unlocks (+0/+0x10/+0x20)',
    0x85: 'script-only',
    0x86: 'mixed engine + script',
    0x87: 'VMU/menu',
    0xbc: 'single global flag, always bit 0',
    0xbd: 'general-purpose engine flags (bits 1..6, 9)',
    0xbe: 'room cleared',
    0xbf: 'room armed',
    0xc0: 'mission-objective / journal log',
    0xc1: 'mission-objective / journal log',
}


def split_args(s):
    out, depth, cur = [], 0, ''
    for ch in s:
        if ch in '([':
            depth += 1
        if ch in ')]':
            depth -= 1
        if ch == ',' and depth == 0:
            out.append(cur.strip())
            cur = ''
            continue
        cur += ch
    out.append(cur.strip())
    return out


def call_args(src, fn):
    for m in re.finditer(re.escape(fn) + r'\s*\(', src):
        i, depth = m.end(), 1
        while i < len(src) and depth:
            if src[i] == '(':
                depth += 1
            elif src[i] == ')':
                depth -= 1
            i += 1
        yield split_args(src[m.end():i - 1])


def rom_census():
    """-> (bank -> {kind: [(func, bit_expr)]}, non-constant site list)."""
    out = collections.defaultdict(lambda: collections.defaultdict(list))
    nonconst = []
    for path in sorted(glob.glob(GHIDRA + '/*.c')):
        name = os.path.basename(path)[:-2]
        with open(path, encoding='utf-8', errors='replace') as fh:
            src = fh.read()
        for fn, kind in ((GET, 'get'), (SET, 'set')):
            if fn not in src:
                continue
            for args in call_args(src, fn):
                if not args:
                    continue
                # The two definitions themselves show up as calls; skip them.
                if name in (GET, SET):
                    continue
                try:
                    bank = int(args[0], 0)
                except ValueError:
                    nonconst.append((kind, name, args[0],
                                     args[1] if len(args) > 1 else '?'))
                    continue
                out[bank][kind].append((name, args[1] if len(args) > 1 else '?'))
    return out, nonconst


def script_census(assets):
    """-> (bank -> {api: count}, wide_bit_counts, totals, unresolved)."""
    from asb_stack_sim import api_stack_effects, simulate, UNKNOWN
    eff, _suspect = api_stack_effects()
    banks = collections.defaultdict(collections.Counter)
    wide = collections.Counter()
    tot = collections.Counter()
    unres = collections.Counter()
    maxbit = 0
    for dirpath, _dirs, names in os.walk(assets):
        for name in sorted(names):
            if not name.lower().endswith('.asb'):
                continue
            with open(os.path.join(dirpath, name), 'rb') as fh:
                script = ASBScript(fh.read(), name)
            if not script.ok:
                continue
            for api in (272, 273):
                for _i, vals in simulate(script, eff, api):
                    tot[api] += 1
                    bank = vals[0] if vals else UNKNOWN
                    bit = vals[1] if len(vals) > 1 else UNKNOWN
                    # Count the bank even when only the bit is unresolved.
                    # Requiring both dropped bank 0x85 out of the table
                    # entirely -- a census that hides a whole bank because one
                    # of its two arguments is computed is worse than useless.
                    if bank is not UNKNOWN:
                        banks[bank][api] += 1
                    if bank is UNKNOWN or bit is UNKNOWN:
                        unres[api] += 1
                        continue
                    if bit >= 32:
                        wide[api] += 1
                    maxbit = max(maxbit, bit)
    return banks, wide, tot, unres, maxbit


def main():
    assets = sys.argv[1] if len(sys.argv) > 1 else 'assets'
    rom, nonconst = rom_census()
    scr, wide, tot, unres, maxbit = script_census(assets)

    print('array at 0x%08x, %d bank(s) of %d bytes (FUN_8c070f60 memsets 0x%x)'
          % (BASE, DC_BANKS, BANK_STRIDE, RESET_SIZE))
    highest = max(list(rom) + list(scr))
    print('highest bank seen: 0x%02x -- %s the last record (0x%02x)'
          % (highest, 'IS' if highest == DC_BANKS - 1 else 'is NOT',
             DC_BANKS - 1))
    print()
    print('%-6s %-4s %-4s %-5s %-5s  %s'
          % ('bank', 'ROM', 'ASB', 'get', 'set', 'name'))
    for bank in sorted(set(rom) | set(scr)):
        nrom = sum(len(v) for v in rom.get(bank, {}).values())
        print('  0x%02x %5d %4d %5d %5d  %s'
              % (bank, nrom,
                 sum(scr.get(bank, {}).values()),
                 scr.get(bank, {}).get(273, 0),
                 scr.get(bank, {}).get(272, 0),
                 BANK_NAMES.get(bank, '')))
    print()
    print('%d ROM site(s) take the bank from a variable:' % len(nonconst))
    for kind, func, bank, bit in nonconst:
        print('   %-4s %-16s bank=%-46s bit=%s' % (kind, func, bank[:46], bit[:30]))
    print()
    for api in (272, 273):
        print('API[%d]: %d site(s), %d unresolved, %d with bit >= 32 (%.0f%%)'
              % (api, tot[api], unres[api], wide[api],
                 100.0 * wide[api] / max(tot[api], 1)))
    print('highest bit index in the corpus: 0x%x (a bank holds 256)' % maxbit)


if __name__ == '__main__':
    main()
