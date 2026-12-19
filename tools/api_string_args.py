#!/usr/bin/env python3
"""Resolve the *string* arguments every CALL_API site passes, corpus-wide.

A seventh audit dimension, and the one that keeps settling arguments the other
six cannot. The six existing audits (pop_push, pop_type, pop_order, getter,
impl_provenance, wiring_inventory) all reason about a handler's *shape* -- how
many values it pops, of what type, in what order, what a caller does with the
result. None of them look at the one thing scripts hand over that is
self-describing: the literal names.

That matters most exactly where the ROM is useless. API[218]/[220]/[221] are
byte-identical apart from a destination global, so no amount of decompilation
separates them; their script arguments are "<Level>_col", "<Level>_dec" and
"<Level>_cam" at 66/66, 52/66 and 66/66 sites, which separates them instantly.
Same story for API[104], where dir="Cars\" at 156 of 156 sites identified a
table that had carried a wrong label for months.

    tools/api_string_args.py                 # every API that passes strings
    tools/api_string_args.py 104 221         # just these
    tools/api_string_args.py --suffix        # group by trailing _token
    tools/api_string_args.py --dirs          # only args ending in a backslash

**The 212-byte trap.** ADDR_B pushes `operand + data2_buf` (FUN_8c0dc278 case
0x23), so its operand is a direct offset into data2 -- but inspect_asb.py's
string table is keyed by *combined* data1+data2 offsets. Looking an operand up
in that table without subtracting data1_size shifts every lookup and lands on a
neighbouring string instead of failing, which is how todo.md entry 20 talked
itself into retracting a correct finding. This tool subtracts it (see
`_strings_by_operand`); do not "simplify" that away.

ADDR_A operands index data1, the zero-initialised variable frame -- never a
string, so they are reported as <var> rather than resolved.

Two limits worth knowing before trusting a row:

* The walk-back collects every ADDR_B between the previous CALL_API and this
  one, without knowing the handler's arity. If a call takes fewer arguments
  than there are pushes in that run, it over-collects. API[559] is the worked
  example: FUN_8c029f00 pops a single int, yet 15 sites report a string. Check
  the ROM's pop sequence before reading meaning into a low-share row.
* Names that reach an API through a variable are invisible here. API[408] is
  45% <var>, so its 57 resolved names are a lower bound on its vocabulary.
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import os
import re
import sys
import glob
import struct
from collections import Counter, defaultdict

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ASSETS = hh_data.assets_root()

OP_PUSH_INT, OP_PUSH_FLT = 0x00, 0x01
OP_ADDR_A, OP_ADDR_B, OP_CALL_API = 0x22, 0x23, 0x07


def parse_asb(path):
    """Sequential layout, per FUN_8c0ce51a. Returns (instructions, data1_size, data2)."""
    try:
        b = open(path, 'rb').read()
    except OSError:
        return None
    try:
        o = 0
        _magic, n = struct.unpack_from('<II', b, o); o += 8
        if n > 200000 or o + n * 8 > len(b):
            return None
        instrs = list(struct.iter_unpack('<II', b[o:o + n * 8])); o += n * 8
        d1, = struct.unpack_from('<I', b, o); o += 4 + d1
        d2, = struct.unpack_from('<I', b, o); o += 4
        return instrs, d1, b[o:o + d2]
    except (struct.error, IndexError):
        return None


def _strings_by_operand(data2):
    """offset-in-data2 -> string. An ADDR_B operand indexes this directly.

    Every offset is registered, not just string starts, so an operand pointing
    into the middle of a string still resolves (the game would read from there).
    """
    out = {}
    pos = 0
    while pos < len(data2):
        if 32 <= data2[pos] < 127:
            end = pos
            while end < len(data2) and data2[end] != 0:
                end += 1
            s = data2[pos:end].decode('latin1', errors='replace')
            if len(s) >= 2:
                out[pos] = s
            pos = end + 1
        else:
            pos += 1
    return out


def collect():
    """api_index -> Counter of resolved string args; plus per-api site total."""
    per_api = defaultdict(Counter)
    totals = Counter()
    scripts = defaultdict(set)
    files = sorted(glob.glob(os.path.join(ASSETS, '**', '*.ASB'), recursive=True))
    for path in files:
        got = parse_asb(path)
        if not got:
            continue
        instrs, _d1, data2 = got
        strs = _strings_by_operand(data2)
        name = os.path.basename(path)
        for i, (op, arg) in enumerate(instrs):
            if op != OP_CALL_API:
                continue
            totals[arg] += 1
            scripts[arg].add(name)
            # Walk back over this call's operand pushes. Stop at the previous
            # CALL_API: anything before that belongs to another call.
            for j in range(i - 1, max(-1, i - 8), -1):
                pop, parg = instrs[j]
                if pop == OP_CALL_API:
                    break
                if pop == OP_ADDR_B:
                    per_api[arg][strs.get(parg, f'<d2+{parg}?>')] += 1
                elif pop == OP_ADDR_A:
                    per_api[arg]['<var>'] += 1
    return per_api, totals, scripts


def suffix_of(s):
    m = re.search(r'_([A-Za-z0-9]+)$', s)
    return '_' + m.group(1) if m else s


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    by_suffix = '--suffix' in sys.argv
    dirs_only = '--dirs' in sys.argv
    wanted = {int(a) for a in args} if args else None

    per_api, totals, scripts = collect()
    print(f"# resolved string arguments per CALL_API index "
          f"({len(totals)} APIs called, {len(per_api)} receive at least one "
          f"pointer-shaped argument)\n")

    # Iterate *every* called API, not only those with ADDR_A/ADDR_B operands.
    # Before 2026-08-15 this looped over `per_api`, so any API whose arguments
    # are all PUSH_INT/PUSH_FLT literals (e.g. API[554]/[555]/[556], the
    # searchlight trio) was silently absent from the report -- which reads as
    # "0 call sites" and nearly produced a bogus "dead code" finding. See
    # todo.md (235).
    for api in sorted(totals):
        if wanted is not None and api not in wanted:
            continue
        vals = per_api[api]
        if dirs_only:
            vals = Counter({k: v for k, v in vals.items() if k.endswith('\\')})
            if not vals:
                continue
        if by_suffix:
            vals = Counter()
            for k, v in per_api[api].items():
                vals[suffix_of(k)] += v
        n_str = sum(v for k, v in vals.items() if not k.startswith('<'))
        print(f"API[{api}]  {totals[api]} sites / {len(scripts[api])} scripts"
              f"  -- {n_str} resolved string args")
        for val, c in vals.most_common(8):
            share = f"{100.0 * c / max(1, sum(vals.values())):5.1f}%"
            print(f"      {c:4}x {share}  {val!r}")
        print()


if __name__ == '__main__':
    main()
