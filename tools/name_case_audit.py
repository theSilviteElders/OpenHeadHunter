#!/usr/bin/env python3
"""Does the engine's case-insensitive name matching carry real weight?

Every name lookup in Headhunter goes through `FUN_8c0dd3a4`, which is a
case-INSENSITIVE strcmp: it length-checks, then folds 'A'-'Z' by +0x20 on both
sides before each character compare. 27 functions call it directly, plus the
generic named-list lookup `FUN_8c0a1c68` (9 callers of its own) that resolves
through it -- so there is no case-sensitive name compare anywhere in the
engine's data path.

`src/agd_loader.c` once did the opposite, because `docs/formats.md` described
`FUN_8c0dd3a4` as an "exact match" and the loader implemented the description
(todo.md (185)). That fix raised the obvious question this tool answers: is the
engine's case-insensitivity defensive, or does the shipped data actually depend
on it? If it is load-bearing, then every future port-side name lookup has a
hard constraint, not a nicety.

Only names stored *inside* binary assets are measured. Filenames are useless
here: ISO9660 upper-cased every path on the GD-ROM, so every mixed-case script
string "mismatches" its file by construction -- an extraction artifact, not a
statement about the game. Names inside .AGD/.ASW keep the case their author
typed, which is exactly what a name registry compares.

Pairing is per archive: the strings an archive's own .ASB scripts pass, against
the names that same archive's binary assets declare. A string that resolves
case-insensitively but not exactly is a lookup a strcmp() port loses.

    tools/name_case_audit.py              # all namespaces
    tools/name_case_audit.py --api 173    # only one API's arguments
    tools/name_case_audit.py --variants   # in-asset names spelled >1 way
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import collections
import glob
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import api_string_args as A                                    # noqa: E402

ASSETS = hh_data.assets_root()


def u16(b, o):
    return struct.unpack_from('<H', b, o)[0]


# --------------------------------------------------------------------------
# in-asset name spaces
# --------------------------------------------------------------------------

def agd_names(b):
    """PATH group names and DYNO object names, per the byte layout in
    docs/formats.md's AGD section. Both tags are parsed properly (walking the
    real record shapes), so a name here is a name, not a string-scan hit."""
    out = collections.defaultdict(set)

    i = b.find(b'PATH')
    if i >= 0 and b[i + 4:i + 8] == b'VERS':
        o = i + 12
        n = u16(b, o)
        o += 2
        try:
            for _ in range(n):
                ln = u16(b, o)
                o += 2
                out['AGD PATH'].add(b[o:o + ln].split(b'\0')[0].decode('latin-1'))
                o += ln
                cnt = u16(b, o)
                o += 2
                for _p in range(cnt):
                    o += 16                     # pos vec3 + field
                    lc = u16(b, o)
                    o += 2 + lc * 2             # link count + links
        except (struct.error, IndexError):
            pass

    # DYNO: total_instance_count, then named groups until that many instances
    # have been consumed; 27-byte instance records.
    i = b.find(b'DYNO')
    if i >= 0 and b[i + 4:i + 8] == b'VERS':
        o = i + 12
        total = u16(b, o)
        o += 2
        done = 0
        try:
            while done < total:
                ln = u16(b, o)
                o += 2
                out['AGD DYNO'].add(b[o:o + ln].split(b'\0')[0].decode('latin-1'))
                o += ln
                cnt = u16(b, o)
                o += 2
                o += cnt * 27
                done += cnt
        except (struct.error, IndexError):
            pass
    return out


def asw_names(b):
    """.ASW NAME tags (u16 length + bytes). This is a flat tag scan, not a
    structural parse, so a stray 'NAME' in binary payload can invent an entry.
    Reported as its own namespace for exactly that reason -- its noise must not
    be mixed into the structurally-parsed AGD figures."""
    out = set()
    pos = 0
    while True:
        pos = b.find(b'NAME', pos)
        if pos < 0:
            break
        o = pos + 4
        if o + 2 <= len(b):
            ln = u16(b, o)
            if 1 <= ln <= 64 and o + 2 + ln <= len(b):
                s = b[o + 2:o + 2 + ln].split(b'\0')[0]
                if s and all(32 <= c < 127 for c in s):
                    out.add(s.decode('latin-1'))
        pos += 4
    return out


def archive_of(path):
    return os.path.relpath(path, ASSETS).split(os.sep)[0]


def collect_declared():
    """archive -> {namespace -> set(names)}"""
    declared = collections.defaultdict(lambda: collections.defaultdict(set))
    for p in glob.glob(os.path.join(ASSETS, '**', '*.AGD'), recursive=True):
        with open(p, 'rb') as fh:
            for ns, names in agd_names(fh.read()).items():
                declared[archive_of(p)][ns] |= names
    for p in glob.glob(os.path.join(ASSETS, '**', '*.ASW'), recursive=True):
        with open(p, 'rb') as fh:
            declared[archive_of(p)]['ASW NAME'] |= asw_names(fh.read())
    return declared


def collect_requested(only_api=None):
    """archive -> Counter of (api_index, string) the archive's scripts pass."""
    requested = collections.defaultdict(collections.Counter)
    for p in sorted(glob.glob(os.path.join(ASSETS, '**', '*.ASB'), recursive=True)):
        got = A.parse_asb(p)
        if not got:
            continue
        instrs, _d1, data2 = got
        strs = A._strings_by_operand(data2)
        arc = archive_of(p)
        for i, (op, arg) in enumerate(instrs):
            if op != A.OP_CALL_API:
                continue
            if only_api is not None and arg != only_api:
                continue
            # Same backward walk api_string_args.py uses: stop at the previous
            # CALL_API, since anything earlier belongs to another call.
            for j in range(i - 1, max(-1, i - 12), -1):
                pop, parg = instrs[j]
                if pop == A.OP_CALL_API:
                    break
                if pop == A.OP_ADDR_B:
                    s = strs.get(parg)
                    if s:
                        requested[arc][(arg, s)] += 1
    return requested


def main():
    args = sys.argv[1:]
    only_api = None
    if '--api' in args:
        only_api = int(args[args.index('--api') + 1])
    want_variants = '--variants' in args

    declared = collect_declared()

    if want_variants:
        per_ns = collections.defaultdict(lambda: collections.defaultdict(set))
        for _arc, spaces in declared.items():
            for ns, names in spaces.items():
                for nm in names:
                    per_ns[ns][nm.lower()].add(nm)
        for ns in sorted(per_ns):
            groups = {k: v for k, v in per_ns[ns].items() if len(v) > 1}
            print('%s: %d name(s) spelled more than one way' % (ns, len(groups)))
            for k in sorted(groups):
                print('    %s' % ' | '.join(sorted(groups[k])))
            print()
        return

    requested = collect_requested(only_api)

    # namespace -> [exact, ci_only]; a string is charged to every namespace it
    # resolves in, because a script argument does not say which registry it is
    # meant for -- the point is per-namespace reliance, not classification.
    tally = collections.defaultdict(lambda: [0, 0])
    ci_rows = collections.defaultdict(collections.Counter)
    for arc, want in sorted(requested.items()):
        spaces = declared.get(arc, {})
        for (api, s), n in want.items():
            for ns, names in spaces.items():
                if s in names:
                    tally[ns][0] += n
                    continue
                lower = {x.lower(): x for x in names}
                if s.lower() in lower:
                    tally[ns][1] += n
                    ci_rows[ns][(api, s, lower[s.lower()])] += n

    if not tally:
        print('no script string resolved against any in-asset name -- has the '
              'asset tree moved, or is --api too narrow?')
        return

    hdr = 'API[%d] argument' % only_api if only_api is not None else 'script string'
    print('%ss resolving against in-asset names, per namespace:' % hdr)
    print()
    print('  %-12s %8s %8s %8s   %s' % ('namespace', 'exact', 'ci-only', 'total',
                                        'share needing case-insensitivity'))
    for ns in sorted(tally):
        ex, ci = tally[ns]
        tot = ex + ci
        print('  %-12s %8d %8d %8d   %5.1f%%'
              % (ns, ex, ci, tot, 100.0 * ci / tot if tot else 0.0))
    print()
    for ns in sorted(ci_rows):
        if not ci_rows[ns]:
            continue
        print('%s -- case-only mismatches (script spelling -> asset spelling):' % ns)
        for (api, s, real), n in ci_rows[ns].most_common(30):
            print('  %4dx  API[%-3d]  %-22s -> %s' % (n, api, s, real))
        print()


if __name__ == '__main__':
    main()
