#!/usr/bin/env python3
"""Cross-check the ORDER of every api_NNN's pops against the order the real
scripts actually push their arguments in -- the one dimension the two older
audit tools structurally cannot see.

  tools/pop_push_audit.py   compares total pop/push COUNTS
  tools/pop_type_audit.py   compares the float/non-float BREAKDOWN
  this script               compares the POSITION of each argument

A handler can agree with both older tools and still be wrong: same arity,
same number of floats, arguments in the opposite order. That is not
hypothetical -- it is how api_088 shipped, and it crashed the game.

WHAT IT FOUND (2026-07-29, first run)
-------------------------------------
api_088/load_object_type_anim popped (kind, type, slot, name2, name1) while
all 44 corpus call sites push (int, int, int, ref, ref). The two string
pointers landed in the int slots and a small integer landed in name2, where
snprintf's %s dereferenced it: SIGSEGV in libc on S28_30_HQ_4, reproduced
under gdb. 13 further handlers disagree with 100% of their call sites but
only pop-and-discard, so they are latent rather than fatal.

HOW IT WORKS
------------
For each api_NNN in asb_api.c, the sequence of asb_pop_* calls in source
order IS the pop order, and popping is LIFO -- so reversing it gives the
push order the handler expects. For the corpus side we walk each script's
disassembly maintaining a shadow stack of value KINDS (REF/INT/FLT) and
record what is sitting on it at every CALL_API.

An entry is reported only when the shapes disagree at EVERY call site.
A partial disagreement is far more likely to be this script's approximation
failing than the port being wrong, so those are counted and not listed.

KNOWN LIMITS -- read before acting on a hit
-------------------------------------------
The shadow stack is an approximation, deliberately a cheap one:

  * It resets at JMP/JMP_IF_Z/YIELD rather than following control flow, so
    arguments pushed before a branch are lost. This under-reports; it does
    not invent mismatches.
  * DEREF_INT is always modelled as producing an INT, but a script variable
    can perfectly well hold an object handle that the port then pops as a
    ref. This is the main FALSE-POSITIVE source, and it is why a REF-vs-INT
    difference in a single position is much weaker evidence than a
    same-multiset reordering.

So rank hits by shape, not by call count:

  STRONG  same multiset of kinds, different order  (api_088 is this)
  WEAK    a REF where the corpus shows an INT, or vice versa

and treat WEAK hits as "read the Ghidra decompile", not "fix it".

Usage:  tools/pop_order_audit.py [--all] [--api N]
        --all   also list the partial-disagreement entries
        --api   restrict output to one handler
"""

import argparse
import collections
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
API_C = os.path.join(ROOT, 'src', 'asb_api.c')
CORPUS = os.path.join(ROOT, 'assets', '*', 'SCRIPT', '*.ASB')

POP_KIND = {'asb_pop_ref': 'REF', 'asb_pop_str': 'REF',
            'asb_pop_int': 'INT', 'asb_pop_float': 'FLT'}

# Opcodes that push exactly one value of a known kind.
PUSH1 = {'PUSH_INT': 'INT', 'PUSH_FLT': 'FLT', 'EVENT_ARG': 'INT',
         'ADDR_A': 'REF', 'ADDR_B': 'REF'}
# Consume one, push one.
UNARY = {'DEREF_INT': 'INT', 'DEREF_FLT': 'FLT', 'NOT': 'INT', 'INT_NEG': 'INT'}
# Consume two, push one.
BINARY = {'INT_ADD': 'INT', 'INT_SUB': 'INT', 'INT_MUL': 'INT', 'INT_DIV': 'INT',
          'FLT_ADD': 'FLT', 'FLT_SUB': 'FLT', 'FLT_MUL': 'FLT', 'FLT_DIV': 'FLT',
          'FLT_GT': 'INT', 'FLT_LT': 'INT', 'INT_GT': 'INT', 'INT_LT': 'INT',
          'INT_EQ': 'INT', 'AND': 'INT', 'OR': 'INT'}
# Anything else clears the shadow stack rather than guessing.
BARRIER = {'JMP', 'JMP_IF_Z', 'YIELD', 'SCRIPT_RESTART'}


def port_pop_orders():
    """api index -> list of kinds in POP order (source order)."""
    src = open(API_C, encoding='utf-8', errors='replace').read()
    out = {}
    for m in re.finditer(r'static void api_(\d+)\(asb_script_t \*s\)(.*?)\n\}\n',
                         src, re.S):
        body = re.sub(r'/\*.*?\*/', '', m.group(2), flags=re.S)
        seq = [POP_KIND['asb_pop_' + k]
               for k in re.findall(r'asb_pop_(ref|str|int|float)', body)]
        out[int(m.group(1))] = seq
    return out


def disassemble_corpus(cache_dir):
    """Run inspect_asb.py over every script once, caching the text."""
    import glob
    os.makedirs(cache_dir, exist_ok=True)
    tool = os.path.join(ROOT, 'tools', 'inspect_asb.py')
    files = sorted(glob.glob(CORPUS))
    for path in files:
        dst = os.path.join(cache_dir, path.replace(os.sep, '_') + '.txt')
        if os.path.exists(dst):
            continue
        try:
            r = subprocess.run([sys.executable, tool, path],
                               capture_output=True, text=True, timeout=120)
            open(dst, 'w').write(r.stdout)
        except Exception as exc:
            print('  ! %s: %s' % (path, exc), file=sys.stderr)
    return files, cache_dir


def corpus_push_shapes(cache_dir, arity):
    """api index -> Counter of observed push-order shapes."""
    shapes = collections.defaultdict(collections.Counter)
    for fn in sorted(os.listdir(cache_dir)):
        text = open(os.path.join(cache_dir, fn), encoding='utf-8',
                    errors='replace').read()
        stack = []
        for line in text.split('\n'):
            if not re.match(r'^\s+\d+\s+[A-Z]', line):
                continue
            parts = line.split()
            op = parts[1]
            if op in PUSH1:
                stack.append(PUSH1[op])
            elif op in UNARY:
                if stack:
                    stack.pop()
                stack.append(UNARY[op])
            elif op in BINARY:
                for _ in range(2):
                    if stack:
                        stack.pop()
                stack.append(BINARY[op])
            elif op == 'STORE':
                for _ in range(2):
                    if stack:
                        stack.pop()
            elif op == 'CALL_API':
                n = int(parts[2])
                k = arity.get(n, 0)
                if k and len(stack) >= k:
                    shapes[n][tuple(stack[-k:])] += 1
                    del stack[-k:]
                else:
                    stack = []
            elif op in BARRIER:
                stack = []
            else:
                stack = []
    return shapes


def classify(expected, actual):
    """STRONG when the same kinds are merely reordered, else WEAK."""
    return 'STRONG' if sorted(expected) == sorted(actual) else 'WEAK'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--all', action='store_true',
                    help='also list partial-disagreement entries')
    ap.add_argument('--api', type=int, help='restrict output to one handler')
    args = ap.parse_args()

    pops = port_pop_orders()
    arity = {n: len(v) for n, v in pops.items()}

    cache = os.path.join(tempfile.gettempdir(), 'hh_asb_disasm')
    files, cache = disassemble_corpus(cache)
    shapes = corpus_push_shapes(cache, arity)

    full, partial = [], []
    for n, counter in shapes.items():
        if not pops.get(n):
            continue
        expected = tuple(reversed(pops[n]))      # LIFO: pop order reversed
        total = sum(counter.values())
        wrong = sum(c for shape, c in counter.items() if shape != expected)
        if wrong == 0:
            continue
        top = counter.most_common(1)[0][0]
        row = (total, wrong, n, expected, top, classify(expected, top))
        (full if wrong == total else partial).append(row)

    full.sort(key=lambda r: (r[5] != 'STRONG', -r[0]))
    partial.sort(key=lambda r: -r[1])

    print('# Pop-order audit — %d handlers with pops, %d scripts scanned'
          % (len(arity), len(files)))
    print('#   disagree with EVERY call site : %d  (%d strong, %d weak)'
          % (len(full), sum(1 for r in full if r[5] == 'STRONG'),
             sum(1 for r in full if r[5] == 'WEAK')))
    print('#   disagree with SOME call sites : %d  (approximation noise, '
          '--all to list)' % len(partial))
    print()
    print('%-6s %5s  %-4s  %-34s %s'
          % ('API', 'sites', 'rank', 'port expects (push order)', 'corpus shows'))
    print('-' * 104)
    for total, _wrong, n, expected, actual, rank in full:
        if args.api is not None and n != args.api:
            continue
        print('%-6d %5d  %-6s %-34s %s'
              % (n, total, rank, ' '.join(expected), ' '.join(actual)))

    if args.all and partial:
        print()
        print('# Partial disagreements (likely this script\'s approximation, '
              'not the port)')
        for total, wrong, n, expected, actual, rank in partial:
            if args.api is not None and n != args.api:
                continue
            print('%-6d %5d  %-6s %-34s %s   (%d/%d sites differ)'
                  % (n, total, rank, ' '.join(expected), ' '.join(actual),
                     wrong, total))

    return 0


if __name__ == '__main__':
    sys.exit(main())
