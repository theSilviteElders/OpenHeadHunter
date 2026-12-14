#!/usr/bin/env python3
"""Rank stub GETTERS by what the scripts actually do with the value they
invent -- the fourth audit dimension, and the only one that measures harm
rather than absence.

  tools/pop_push_audit.py    pop/push COUNTS
  tools/pop_type_audit.py    float/non-float BREAKDOWN
  tools/pop_order_audit.py   argument POSITION
  this script                what happens to a stub's RETURN VALUE

WHY THIS IS A DIFFERENT QUESTION
--------------------------------
`tools/wiring_inventory.py` asks whether an API does anything. That treats
every unimplemented API alike, and they are not alike:

  * a stub SETTER is inert. The script asked for an effect, got none, and
    nothing downstream can tell.
  * a stub GETTER lies. It pops its arguments, pushes a value nobody
    computed, and the script proceeds to branch on it, store it, or hand it
    to another API as an argument.

87 of the 619 handlers push a value without computing one, across 2622 real
call sites. Those are not "not yet done" -- they are actively wrong data
entering script logic, and the damage depends entirely on where the value
goes.

WHAT IT MEASURES
----------------
For every such handler, walk each call site's disassembly forward with a
shadow stack, tracking the invented value as a tainted token, and record the
first instruction that consumes it:

  BRANCH   reaches JMP_IF_Z -- the constant decides control flow. A script
           that should take one path always takes the other. This is the
           category worth fixing first, no matter the call count.
  ARG      becomes an argument to another CALL_API -- the lie propagates
           into a second handler.
  STORE    written into a script variable -- surfaces later, out of sight of
           the call site.
  DROP     consumed by arithmetic and discarded, or lost at a barrier. The
           harmless case.

Not all ARG sites are equal, and the difference is the whole point of the
LIVE column. When the consumer is another stub, the invented value dies in a
second no-op and nothing observable happens. When the consumer is
IMPLEMENTED, the stub is feeding a wrong argument into code that really runs
-- a working handler is being driven by a number nobody computed. Those are
the sites where two dead halves are keeping a live feature switched off, and
they are ranked first.

Found this way: API[176] returns a -1 placeholder into API[24]/equip_outfit
at 157 sites, and equip_outfit is fully implemented -- it just rejects every
call because `handle < 0`.

Ranking by BRANCH count rather than by call count is the point: API[105] has
480 call sites but almost none of them branch, while a handler with a tenth
of that can decide a gate every time.

LIMITS -- the same ones pop_order_audit.py documents
----------------------------------------------------
The shadow stack resets at JMP/YIELD rather than following control flow, so
a value that survives a branch is reported as DROP. That under-reports
BRANCH; it never invents one. Handlers whose push is genuinely computed
(`asb_push_int(s, g_asb_flags[...])`) are excluded -- only pushes of a
literal count as invented.

Usage:  tools/getter_audit.py [--api N] [--sink BRANCH|ARG|STORE|DROP]
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import argparse
import collections
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

API_C = os.path.join(ROOT, 'src', 'asb_api.c')
CORPUS = os.path.join(hh_data.assets_root(), '**', '*.ASB')

# A push whose argument is one of these is invented, not computed.
LITERAL = re.compile(r'^\s*(?:-?\d+(?:\.\d*)?f?|0[xX][0-9a-fA-F]+|NULL)\s*$')

PUSH1 = {'PUSH_INT', 'PUSH_FLT', 'EVENT_ARG', 'ADDR_A', 'ADDR_B'}
UNARY = {'DEREF_INT', 'DEREF_FLT', 'NOT', 'INT_NEG'}
BINARY = {'INT_ADD', 'INT_SUB', 'INT_MUL', 'INT_DIV',
          'FLT_ADD', 'FLT_SUB', 'FLT_MUL', 'FLT_DIV',
          'FLT_GT', 'FLT_LT', 'INT_GT', 'INT_LT', 'INT_EQ', 'AND', 'OR'}
BARRIER = {'JMP', 'YIELD', 'SCRIPT_RESTART'}


def stub_getters():
    """-> {api index: (label, pushed literal)} for handlers that invent a value.

    Reuses wiring_inventory's parser so the IMPL/STUB judgement stays in one
    place; a handler it considers implemented is excluded even if it pushes a
    literal, because then the literal is a real answer.
    """
    import wiring_inventory as W
    out = {}
    for n, d in W.parse_api_c().items():
        if d['impl']:
            continue
        pushes = re.findall(
            r'asb_push_(?:int|float|flt|ref)\s*\(\s*s\s*,([^;]*)\)\s*;', d['code'])
        lits = [p for p in pushes if LITERAL.match(p)]
        if not lits or len(lits) != len(pushes):
            continue
        out[n] = (d['label'], ','.join(sorted(set(x.strip() for x in lits))))
    return out


def arities():
    """-> {api index: pop count}, needed to keep the shadow stack aligned."""
    import wiring_inventory as W
    out = {}
    for n, d in W.parse_api_c().items():
        out[n] = len(re.findall(r'asb_pop_(?:ref|str|out|int|float|flt)', d['code']))
    return out


_CORPUS_CACHE_NAMES = []   # (1670)


def disassemble_corpus(cache_dir):
    import glob
    os.makedirs(cache_dir, exist_ok=True)
    tool = os.path.join(HERE, 'inspect_asb.py')
    files = sorted(glob.glob(CORPUS, recursive=True))
    for path in files:
        dst = os.path.join(cache_dir, path.replace(os.sep, '_') + '.txt')
        _CORPUS_CACHE_NAMES.append(os.path.basename(dst))
        if os.path.exists(dst):
            continue
        try:
            r = subprocess.run([sys.executable, tool, path],
                               capture_output=True, text=True, timeout=120)
            open(dst, 'w').write(r.stdout)
        except Exception as exc:
            print('  ! %s: %s' % (path, exc), file=sys.stderr)
    return files


def trace_sinks(cache_dir, getters, arity, pushes_any):
    """-> {api index: Counter of sink kinds}, plus the ARG consumers seen."""
    sinks = collections.defaultdict(collections.Counter)
    consumers = collections.defaultdict(collections.Counter)

    # (1670) nur die Skripte DIESES Korpus: der Zwischenspeicher ist nach
    # Pfad benannt und haelt sonst auch die eines anderen Wurzelordners
    # (assets/ und install/assets_view) -- jede Zahl doppelt.
    for fn in sorted(_CORPUS_CACHE_NAMES or os.listdir(cache_dir)):
        text = open(os.path.join(cache_dir, fn), encoding='utf-8',
                    errors='replace').read()
        # Shadow stack of tokens: None for an ordinary value, or the api
        # index that invented this one.
        stack = []
        for line in text.split('\n'):
            if not re.match(r'^\s+\d+\s+[A-Z]', line):
                continue
            parts = line.split()
            op = parts[1]

            if op in PUSH1:
                stack.append(None)
            elif op in UNARY:
                t = stack.pop() if stack else None
                stack.append(t)          # taint survives NOT/DEREF
            elif op in BINARY:
                a = stack.pop() if stack else None
                b = stack.pop() if stack else None
                t = a if a is not None else b
                stack.append(t)
            elif op == 'STORE':
                val = stack.pop() if stack else None
                dst = stack.pop() if stack else None
                for t in (val, dst):
                    if t is not None:
                        sinks[t]['STORE'] += 1
            elif op == 'JMP_IF_Z':
                t = stack.pop() if stack else None
                if t is not None:
                    sinks[t]['BRANCH'] += 1
                stack = []
            elif op == 'CALL_API':
                n = int(parts[2])
                k = arity.get(n, 0)
                if k and len(stack) >= k:
                    for t in stack[-k:]:
                        if t is not None:
                            sinks[t]['ARG'] += 1
                            consumers[t][n] += 1
                    del stack[-k:]
                else:
                    for t in stack:
                        if t is not None:
                            sinks[t]['DROP'] += 1
                    stack = []
                if pushes_any.get(n):
                    stack.append(n if n in getters else None)
            elif op in BARRIER:
                for t in stack:
                    if t is not None:
                        sinks[t]['DROP'] += 1
                stack = []
            else:
                for t in stack:
                    if t is not None:
                        sinks[t]['DROP'] += 1
                stack = []
        for t in stack:
            if t is not None:
                sinks[t]['DROP'] += 1
    return sinks, consumers


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--api', type=int)
    ap.add_argument('--sink', choices=('BRANCH', 'ARG', 'STORE', 'DROP'))
    args = ap.parse_args()

    import wiring_inventory as W
    getters = stub_getters()
    arity = arities()
    pushes_any = {n: bool(re.search(r'asb_push_', d['code']))
                  for n, d in W.parse_api_c().items()}

    cache = os.path.join(tempfile.gettempdir(), 'hh_asb_disasm')
    files = disassemble_corpus(cache)
    sinks, consumers = trace_sinks(cache, getters, arity, pushes_any)

    impl = {n: d['impl'] for n, d in W.parse_api_c().items()}

    rows = []
    for n, (label, lit) in getters.items():
        c = sinks.get(n, collections.Counter())
        live = sum(k for m, k in consumers.get(n, {}).items() if impl.get(m))
        rows.append((live, c['BRANCH'], c['ARG'], c['STORE'], c['DROP'],
                     n, lit, label))
    rows.sort(key=lambda r: (-r[0], -r[1], -r[2], -r[3]))

    tot = [sum(r[i] for r in rows) for i in range(5)]
    print('# Stub-getter audit — %d handlers invent a return value, %d scripts'
          % (len(getters), len(files)))
    print('#   reaches an IMPLEMENTED handler: %4d   <- a stub drives working code'
          % tot[0])
    print('#   reaches a branch   : %4d   <- a stub constant decides control flow'
          % tot[1])
    print('#   becomes an argument: %4d   <- propagates into another handler'
          % tot[2])
    print('#   stored in a var    : %4d' % tot[3])
    print('#   dropped / lost     : %4d   (includes values lost at a barrier)'
          % tot[4])
    print()
    print('%-6s %5s %6s %5s %6s %6s  %-10s %s'
          % ('API', 'LIVE', 'BRANCH', 'ARG', 'STORE', 'DROP', 'pushes', 'label'))
    print('-' * 112)
    for live, br, ar, st, dr, n, lit, label in rows:
        if args.api is not None and n != args.api:
            continue
        if args.sink == 'BRANCH' and not br:
            continue
        if args.sink == 'ARG' and not ar:
            continue
        if args.sink == 'STORE' and not st:
            continue
        if br == ar == st == dr == 0:
            continue
        print('%-6d %5d %6d %5d %6d %6d  %-10s %s'
              % (n, live, br, ar, st, dr, lit, label[:52]))
        if (args.api is not None or live) and consumers.get(n):
            top = ', '.join('API[%d]x%d%s'
                            % (m, c, ' IMPL' if impl.get(m) else '')
                            for m, c in consumers[n].most_common(8))
            print('       consumed by: %s' % top)
    return 0


if __name__ == '__main__':
    sys.exit(main())
