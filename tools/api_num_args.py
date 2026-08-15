#!/usr/bin/env python3
"""Numeric argument profiler for CALL_API sites across the .ASB corpus.

Companion to api_string_args.py, which only resolves *string* (ADDR_B)
arguments and therefore says nothing about the many APIs whose operands are
plain PUSH_INT/PUSH_FLT literals. Those are exactly the APIs whose meaning is
easiest to pin down from the corpus: a colour, a radius, an enum, a flag --
a value distribution over a hundred call sites is evidence, not a guess.

Method
------
For each CALL_API instruction, walk backwards over the immediately preceding
run of *pure push* instructions (PUSH_INT, PUSH_FLT, ADDR_A, ADDR_B). The run
ends at the first instruction that is not a pure push -- an arithmetic op, a
STORE, a DEREF, another CALL_API. That boundary matters: scripts routinely
compute an operand (`PUSH_INT 0; PUSH_INT 4; INT_MUL; ADDR_A 36; INT_ADD;
DEREF_INT`), and such a site must be reported as *computed*, never silently
truncated into a shorter literal tuple.

Reported per API, in the script's own push order (push1 first). The ROM pops
in the reverse order, so pushN is the handler's first pop -- see todo.md (235)
for a worked example (API[554]).

Caveats
-------
* A site whose run is shorter than the API's real arity is marked `computed`;
  its literals are still counted per position but the tuple is not.
* Floats are printed with %g, ints in hex when they look like bit patterns
  (>= 0x10000 or with the top byte set), decimal otherwise.
* This tool proves what the *scripts* pass. What the handler does with it is
  a separate question -- read the ROM for that.

Usage
-----
    python3 tools/api_num_args.py                 # every API with literal args
    python3 tools/api_num_args.py 420 421 419     # only these
    python3 tools/api_num_args.py --min-sites 50  # busy APIs only
    python3 tools/api_num_args.py --tuples 12 420 # show more distinct tuples
"""

import os
import re
import sys
import glob
import struct
from collections import Counter, defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from api_string_args import parse_asb, _strings_by_operand, ASSETS   # noqa: E402

OP_PUSH_INT, OP_PUSH_FLT = 0x00, 0x01
OP_ADDR_A, OP_ADDR_B, OP_CALL_API = 0x22, 0x23, 0x07
PURE_PUSH = {OP_PUSH_INT, OP_PUSH_FLT, OP_ADDR_A, OP_ADDR_B}


def fmt_int(v):
    if v >= 0x10000 or (v & 0xff000000):
        return f'0x{v:08x}'
    return str(v)


def fmt(kind, v, strs):
    if kind == OP_PUSH_INT:
        return fmt_int(v)
    if kind == OP_PUSH_FLT:
        f = struct.unpack('<f', struct.pack('<I', v))[0]
        return f'{f:g}f'
    if kind == OP_ADDR_B:
        s = strs.get(v)
        return repr(s) if s is not None else f'<d2+{v}>'
    return '<var>'


def collect():
    """api -> (sites, Counter of tuples, {pos: Counter}, computed_sites)."""
    tuples = defaultdict(Counter)
    per_pos = defaultdict(lambda: defaultdict(Counter))
    sites = Counter()
    computed = Counter()
    for path in sorted(glob.glob(os.path.join(ASSETS, '**', '*.ASB'),
                                 recursive=True)):
        got = parse_asb(path)
        if not got:
            continue
        instrs, _d1, data2 = got
        strs = _strings_by_operand(data2)
        for i, (op, arg) in enumerate(instrs):
            if op != OP_CALL_API:
                continue
            sites[arg] += 1
            run = []
            j = i - 1
            while j >= 0 and instrs[j][0] in PURE_PUSH:
                run.append(instrs[j])
                j -= 1
            run.reverse()                      # back into push order
            vals = [fmt(k, v, strs) for k, v in run]
            for n, v in enumerate(vals):
                per_pos[arg][n][v] += 1
            # What bounded the run? Three very different situations:
            #   'expr'  an arithmetic/STORE/DEREF sequence -> the earlier
            #           operands are computed, the tuple is a fragment.
            #   'call'  another CALL_API -> the earlier operands are THAT
            #           call's return values. Also a fragment, and it used
            #           to be reported as if complete (fixed 2026-08-15,
            #           todo.md (237)): API[206] looked like it took two
            #           arguments at 64 % of its sites, when in truth a
            #           preceding get_object_position pushed the vec3.
            #   'start' nothing before it in the script -> genuinely whole.
            if j < 0:
                bound = 'start'
            elif instrs[j][0] == OP_CALL_API:
                bound = 'call'
            else:
                bound = 'expr'
            if bound == 'expr':
                computed[arg] += 1
            else:
                tuples[arg][(bound,) + tuple(vals)] += 1
    return sites, tuples, per_pos, computed


def main():
    argv = sys.argv[1:]
    want = {int(a) for a in argv if a.isdigit()} or None
    min_sites = 0
    if '--min-sites' in argv:
        min_sites = int(argv[argv.index('--min-sites') + 1])
    n_tup = 6
    if '--tuples' in argv:
        n_tup = int(argv[argv.index('--tuples') + 1])

    sites, tuples, per_pos, computed = collect()
    print('# numeric/literal CALL_API arguments, in script push order '
          '(pushN is the handler\'s FIRST pop)')
    print('#   <-call  the run stopped at another CALL_API: any FURTHER '
          'operands are that call\'s')
    print('#           return values, so the tuple may be a fragment. '
          'Compare its length against')
    print('#           the handler\'s real pop count -- the corpus alone '
          'cannot tell you the arity.')
    print('#   <-expr  counted separately as "computed", never shown as a '
          'tuple.\n')
    for api in sorted(sites):
        if want is not None and api not in want:
            continue
        if sites[api] < min_sites:
            continue
        if not tuples[api] and not per_pos[api]:
            continue
        print(f'API[{api}]  {sites[api]} sites'
              f'  ({computed[api]} with a computed operand)')
        for tup, c in tuples[api].most_common(n_tup):
            share = 100.0 * c / max(1, sum(tuples[api].values()))
            bound, vals = tup[0], tup[1:]
            body = ', '.join(vals) if vals else '(no operands)'
            # '<-call' means the operands BEFORE these came from the
            # preceding CALL_API's return values: the tuple is a fragment.
            mark = '' if bound == 'start' else '   <-' + bound
            print(f'    {c:5}x {share:5.1f}%  ({body}){mark}')
        rest = len(tuples[api]) - n_tup
        if rest > 0:
            print(f'          ... {rest} weitere Muster')
        print()


if __name__ == '__main__':
    main()
