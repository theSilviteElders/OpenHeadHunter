#!/usr/bin/env python3
"""Rank IMPLEMENTED api_NNN handlers by how little evidence backs what they do.

The four audit tools before this one all check a handler against the scripts:
argument count, argument type, argument order, and where its return value
goes. None of them can see the failure mode that actually shipped in
`api_024`, because that handler agreed with the corpus on every one of those
axes and still did the wrong thing.

  API[24] was labelled "equip_outfit" from its position in the dispatch table
  alone. The port then *implemented that label*: it swapped the object's AOB
  for one found by name-matching filenames inside HERO.AHF, load-swapping the
  whole archive and back on every call. The real FUN_8c021864 binds an object
  to a named light. 308 of ~350 call sites pass "Sunlight".

A stub that does nothing is a known gap. A handler that confidently does the
wrong thing is worse: it is invisible to every other check, it burns real
side effects, and its presence in the "implemented" column hides the gap.

WHAT THIS RANKS
---------------
For every handler `wiring_inventory.py` calls implemented:

  provenance   CITED    the comment names a FUN_8c... address
               CLAIMED  it says "ground-truthed" but names no address
               NONE     neither -- the behaviour has no stated source
  risk         calls that reach outside the VM: archive loads, file/model
               parsing, allocation, object creation/destruction. A wrong
               guess here does damage rather than nothing.
  hits         real corpus call sites

NONE + risky + heavily used is the api_024 shape, and that is the sort order.

It also prints, for each handler, the calls its *real* DC function makes,
taken straight from the Ghidra export at the address in inspect_asb.py's
API_TABLE. That is the cross-check: if the port allocates and parses a model
while the DC function only calls a string compare and writes three fields,
the two are not the same function, and no amount of corpus agreement will
say so.

NOT AN ACCUSATION. A NONE row is a handler whose comment does not cite its
source, which is common for the genuinely obvious ones (`sleep_frames`).
Verify before changing anything -- the technique that settled API[24] was
resolving the real string argument at every call site (ADDR_B operand plus
the script's own data1_size against its string table), not the ranking.

CAVEAT, 2026-07-31: the provenance column is now saturated -- every
implemented handler reads as CITED. Two reasons, and neither means the
handlers are trustworthy. First, this tool used to miss citations that live
in the *header* comment (`[295] FUN_8c0266ac register_...`), because
parse_api_c strips the address out of `label`; that is fixed, and it moved a
large block from NONE to CITED without anything about those handlers
changing. Second, naming a DC address was never much of a bar: API[25],
API[172] and API[211] all cited theirs and were still doing something the DC
never does. So rank by `risk` and `hits` now, and settle questions by reading
the DC function and the real call sites -- the citation check has done its
job and retired.

Usage:  tools/impl_provenance.py [--all] [--api N] [--min-hits N]
"""

import argparse
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

GHIDRA = os.path.join(os.path.dirname(os.path.dirname(ROOT)),
                      'Headhunter', 'ghidra_output', 'cd1', '1ST_READ.BIN')

# Calls whose effects leave the VM. Ordered most- to least-alarming; a wrong
# guess about any of them costs more than a no-op would have.
RISKY = [
    ('archive', r'\bgame_ahf_load\b|\bahf_\w*load\w*\b'),
    ('fileio',  r'\baob_load\b|\baoa_\w*parse\b|\bfopen\b|\b\w+_parse\b|\b\w+_load\b'),
    ('alloc',   r'\bmalloc\b|\bcalloc\b|\brealloc\b|\bfree\b'),
    ('spawn',   r'\bobjman_create\w*\b|\bobj_destroy\b|\bspawn_\w+\b'),
]


# The VM's own argument readers, as they appear in the Ghidra export. Counting
# them in the real handler gives its arity straight from the ROM -- a check the
# corpus-side tools cannot make, because a handler that pops the wrong NUMBER
# of arguments still agrees with whatever the scripts happen to push.
DC_POPS = ('FUN_8c0dc150', 'FUN_8c0dc162', 'FUN_8c0dc178')
# TWO push helpers, not one: FUN_8c0dc18a takes an int/ref, FUN_8c0dc1a8 takes
# a float. Knowing only the first made every float-returning handler (cos_deg,
# sin_deg) look like it pushed nothing on the ROM side.
DC_PUSH = ('FUN_8c0dc18a', 'FUN_8c0dc1a8')


def dc_shape(addr):
    """-> (pop count, pushes) read from the DC function, or None."""
    path = os.path.join(GHIDRA, 'FUN_%08x.c' % addr)
    if not os.path.exists(path):
        return None
    src = open(path, encoding='utf-8', errors='replace').read()
    pops = sum(len(re.findall(r'\b%s\s*\(' % f, src)) for f in DC_POPS)
    push = any(re.search(r'\b%s\s*\(' % f, src) for f in DC_PUSH)
    return pops, push


def dc_callees(addr):
    """-> sorted list of functions the real DC handler calls, or None."""
    path = os.path.join(GHIDRA, 'FUN_%08x.c' % addr)
    if not os.path.exists(path):
        return None
    src = open(path, encoding='utf-8', errors='replace').read()
    own = 'FUN_%08x' % addr
    names = set(re.findall(r'\b([A-Za-z_][A-Za-z0-9_]*)\s*\(', src))
    names -= {own, 'if', 'for', 'while', 'switch', 'return', 'sizeof',
              'CONCAT44', 'CONCAT17', 'SUB84', 'undefined4', 'undefined8'}
    return sorted(names)


def helper_pushes(src):
    """-> {helper name: True} for file-level statics whose body pushes.

    Needed because a handler can delegate: `asb_emitter_register()` does the
    push for API[368]/[370]/[371]/[372], so scanning only the handler's own
    body reports four false "the ROM pushes and the port does not" mismatches.
    One level of expansion is enough for every case in this file.
    """
    out = {}
    for m in re.finditer(
            r'^static [\w *]+?\b(\w+)\s*\([^;{]*\)\s*\n?\{(.*?)^\}',
            src, re.S | re.M):
        if re.search(r'asb_push_', m.group(2)):
            out[m.group(1)] = True
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--all', action='store_true',
                    help='also list CITED handlers')
    ap.add_argument('--api', type=int)
    ap.add_argument('--min-hits', type=int, default=0)
    args = ap.parse_args()

    import wiring_inventory as W
    from inspect_asb import API_TABLE

    apis = W.parse_api_c()
    counts, _scripts, _n = W.corpus_counts()
    pushers = helper_pushes(open(W.API_C, encoding='utf-8',
                                 errors='replace').read())

    rows = []
    for n, d in apis.items():
        if not d['impl']:
            continue
        # Include the raw header: `[295] FUN_8c0266ac register_...` is a
        # citation, and parse_api_c strips the address out of `label`.
        blob = d.get('header', '') + ' ' + d['label'] + ' ' + d['doc']
        if re.search(r'FUN_8c[0-9a-f]{4,6}', blob):
            prov = 'CITED'
        elif re.search(r'[Gg]round-?truth', blob):
            prov = 'CLAIMED'
        else:
            prov = 'NONE'
        risk = [tag for tag, pat in RISKY if re.search(pat, d['code'])]

        # Arity, port side vs ROM side. A pop inside a loop is counted once
        # textually and is not the handler's real arity -- the same trap
        # pop_order_audit.py documents -- so those are reported as unknown
        # rather than as a mismatch.
        looped = any('asb_pop_' in d['code'][m.start():m.start() + 220]
                     for m in re.finditer(r'\b(?:for|while)\s*\(', d['code']))
        port_pops = len(re.findall(
            r'asb_pop_(?:ref|str|out|int|float|flt)', d['code']))
        port_push = bool(re.search(r'asb_push_', d['code'])) or any(
            re.search(r'\b%s\s*\(' % h, d['code']) for h in pushers)
        shape = dc_shape(API_TABLE.get(n, 0))
        if shape is None:
            mismatch = '?'
        elif looped and shape[1] == port_push:
            mismatch = ''
        elif shape[0] != port_pops or shape[1] != port_push:
            mismatch = 'DC %d%s / port %d%s' % (
                shape[0], '+push' if shape[1] else '',
                port_pops, '+push' if port_push else '')
        else:
            mismatch = ''
        rows.append((prov, risk, counts.get(n, 0), n, d['label'], mismatch))

    order = {'NONE': 0, 'CLAIMED': 1, 'CITED': 2}
    rows.sort(key=lambda r: (not r[5], order[r[0]], -len(r[1]), -r[2]))

    by_prov = {}
    for r in rows:
        by_prov[r[0]] = by_prov.get(r[0], 0) + 1

    print('# Implementation-provenance audit — %d implemented handlers' % len(rows))
    for k in ('CITED', 'CLAIMED', 'NONE'):
        print('#   %-8s %3d' % (k, by_prov.get(k, 0)))
    print('#')
    print('# NONE + risky + heavily used is the api_024 shape. Verify before acting:')
    print('# resolve the real string arguments at the call sites, do not trust the label.')
    print()
    n_mis = sum(1 for r in rows if r[5] and r[5] != '?')
    print('#   arity disagrees with the ROM: %d' % n_mis)
    print()
    print('%-6s %-8s %-20s %6s %-18s %s'
          % ('API', 'source', 'reaches outside VM', 'hits', 'arity', 'label'))
    print('-' * 116)
    for prov, risk, hits, n, label, mismatch in rows:
        if args.api is not None and n != args.api:
            continue
        if hits < args.min_hits:
            continue
        if prov == 'CITED' and not mismatch and not args.all and args.api is None:
            continue
        print('%-6d %-8s %-20s %6d %-18s %s'
              % (n, prov, ','.join(risk) or '-', hits,
                 mismatch if mismatch != '?' else 'no export', label[:40]))
        if (prov != 'CITED' and risk) or args.api is not None:
            callees = dc_callees(API_TABLE.get(n, 0))
            if callees is None:
                print('       DC FUN_%08x: not in the Ghidra export'
                      % API_TABLE.get(n, 0))
            else:
                print('       DC calls: %s' % (', '.join(callees[:10]) or '(none)'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
