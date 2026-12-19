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

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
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
    0xbc: 'S52 bomb countdown running (bit 0 only)',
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


def bank_detail(assets, bank):
    """Per-bit setter/tester map for one bank.

    This is what actually names a script-only bank: no ROM code mentions
    0x60/0x70/0x83/0x85/0x86, so the only evidence is which script owns which
    bit. The ownership pattern is the finding -- see todo.md (179).
    """
    from asb_stack_sim import api_stack_effects, simulate, UNKNOWN
    eff, _suspect = api_stack_effects()
    sets = collections.defaultdict(list)
    tests = collections.defaultdict(list)
    for dirpath, _dirs, names in os.walk(assets):
        for name in sorted(names):
            if not name.lower().endswith('.asb'):
                continue
            with open(os.path.join(dirpath, name), 'rb') as fh:
                script = ASBScript(fh.read(), name)
            if not script.ok:
                continue
            for _i, v in simulate(script, eff, 272):
                if len(v) == 3 and UNKNOWN not in v and v[0] == bank:
                    sets[v[1]].append((name, v[2]))
            for _i, v in simulate(script, eff, 273):
                if len(v) == 2 and UNKNOWN not in v and v[0] == bank:
                    tests[v[1]].append(name)
    print('bank 0x%02x -- %s' % (bank, BANK_NAMES.get(bank, '?')))
    print('%-6s %-5s %-6s %-38s %s'
          % ('bit', 'sets', 'tests', 'set by', 'values'))
    for bit in sorted(set(sets) | set(tests)):
        st, te = sets.get(bit, []), tests.get(bit, [])
        owners = sorted({n for n, _v in st})
        vals = sorted({v for _n, v in st})
        print('  0x%02x %5d %6d %-38s %s'
              % (bit, len(st), len(te), ', '.join(owners[:2])[:38], vals or ''))
    print('%d bit(s) in use' % len(set(sets) | set(tests)))


def shared_bits(assets):
    """(bank, bit) pairs written by more than one script.

    The integrity question behind this: the flags are global and survive a
    level change, so a bit two unrelated levels both write would let one level
    trip the other's state. Answering it needs the setter sets, not counts --
    every bank-0x86 bit turning out to have exactly one owner is what makes the
    per-level one-shot latches safe to persist (todo.md (180)).
    """
    from asb_stack_sim import api_stack_effects, simulate, UNKNOWN
    eff, _suspect = api_stack_effects()
    setters = collections.defaultdict(set)
    for dirpath, _dirs, names in os.walk(assets):
        for name in sorted(names):
            if not name.lower().endswith('.asb'):
                continue
            with open(os.path.join(dirpath, name), 'rb') as fh:
                script = ASBScript(fh.read(), name)
            if not script.ok:
                continue
            for _i, v in simulate(script, eff, 272):
                if len(v) == 3 and UNKNOWN not in v:
                    setters[(v[0], v[1])].add(name)
    multi = {k: v for k, v in setters.items() if len(v) > 1}
    print('%d (bank, bit) pair(s) written; %d have more than one writer'
          % (len(setters), len(multi)))
    for (bank, bit) in sorted(multi):
        owners = sorted(multi[(bank, bit)])
        print('  0x%02x/0x%02x  %d writer(s): %s'
              % (bank, bit, len(owners), ', '.join(owners[:6])
                 + (' ...' if len(owners) > 6 else '')))
    for bank in sorted({b for b, _ in setters}):
        n = sum(1 for (bk, bt) in multi if bk == bank)
        if n == 0:
            print('  bank 0x%02x: every bit has exactly one writer' % bank)


def numbered_flags(assets):
    """The separate byte table at 0x8c237198 (64 bytes, FUN_8c070f60)."""
    from asb_stack_sim import api_stack_effects, simulate, UNKNOWN
    eff, _suspect = api_stack_effects()
    writes = collections.defaultdict(list)
    reads = collections.Counter()
    for dirpath, _dirs, names in os.walk(assets):
        for name in sorted(names):
            if not name.lower().endswith('.asb'):
                continue
            with open(os.path.join(dirpath, name), 'rb') as fh:
                script = ASBScript(fh.read(), name)
            if not script.ok:
                continue
            for _i, v in simulate(script, eff, 275):
                if len(v) == 2 and UNKNOWN not in v:
                    writes[v[0]].append((name, v[1]))
            for _i, v in simulate(script, eff, 274):
                if v and v[0] is not UNKNOWN:
                    reads[v[0]] += 1
    print('numbered byte table at 0x8c237198, 64 entries')
    for fid in sorted(set(writes) | set(reads)):
        print('  id 0x%02x  %d write(s), %d read(s)'
              % (fid, len(writes.get(fid, [])), reads.get(fid, 0)))
        for name, val in sorted(writes.get(fid, []), key=lambda t: (t[1], t[0])):
            sval = val if val < 0x80000000 else val - 0x100000000
            print('      = %-4d  %s' % (sval, name))


def main():
    args = sys.argv[1:]
    if '--bank' in args:
        i = args.index('--bank')
        bank = int(args[i + 1], 0)
        del args[i:i + 2]
        bank_detail(args[0] if args else hh_data.assets_root(), bank)
        return
    if '--numbered' in args:
        args.remove('--numbered')
        numbered_flags(args[0] if args else hh_data.assets_root())
        return
    if '--shared' in args:
        args.remove('--shared')
        shared_bits(args[0] if args else hh_data.assets_root())
        return
    assets = args[0] if args else hh_data.assets_root()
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
