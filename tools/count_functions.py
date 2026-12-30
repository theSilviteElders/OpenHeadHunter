#!/usr/bin/env python3
"""Count the ROM's functions: known, unknown, and cited by the port.

    python3 tools/count_functions.py              # the README table
    python3 tools/count_functions.py --unknown    # list the unknown game functions
    python3 tools/count_functions.py --sample 40  # random cited functions, to judge by hand

Population: the Ghidra export ../ghidra_output/cd1/1ST_READ.BIN (one .c file per
function, "// NAME @ ADDRESS" on top).  It is a lower limit, see
tools/find_missing_functions.py.

  known    the function has a real name, or an address inside it stands in the
           source or the documentation, or the SDK linker map names it (its
           static functions only by object and offset).  Not the same as fully understood.
  in port  src/ or sdk/impl/ cites it; a script API handler counts only if
           progress_bars.py's bar 3 finds an effect.  An UPPER limit: a
           citation is not an implementation (2026-12-16: 36 of 40 sampled).
"""
import bisect, csv, glob, os, random, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
os.chdir(ROOT)
sys.path.insert(0, HERE)
import progress_bars

EXPORT = '../ghidra_output/cd1/1ST_READ.BIN'
SDK_START = 0x8c120000
LINKMAP = 'docs/sdk_linkmap.csv'            # tools/sdk_linkmap.py
CITE = re.compile(r'(?:0[xX]|_|\b|@)(8[cC][01][0-9a-fA-F]{5})(?![0-9a-fA-F])')
AUTO = re.compile(r'(thunk_)?(FUN|LAB|SUB)_')


def read(path):
    with open(path, errors='ignore') as f:
        return f.read()


def load_functions():
    funcs = {}
    for p in glob.glob(EXPORT + '/*.c'):
        m = re.search(r'//\s*(\S+)\s*@\s*([0-9a-f]{8})', read(p)[:300])
        if m:
            funcs[int(m[2], 16)] = m[1]
    return funcs


def cited(paths, starts):
    """Functions whose start, or an address within them, is cited."""
    known, hit = set(starts), set()
    for p in paths:
        for a in {int(x, 16) for x in CITE.findall(read(p))}:
            if a in known:
                hit.add(a)
                continue
            i = bisect.bisect_right(starts, a) - 1
            if i >= 0 and a - starts[i] < 0x8000 and not a & 1:
                hit.add(starts[i])
    return hit


def api_handlers(funcs):
    """(all handlers, handlers with an effect)"""
    inert = set(progress_bars.compute_bar3()[2])
    every, effective = set(), set()
    for m in re.finditer(r'static void api_(\d+)\(asb_script_t \*s\)([^\n]*(?:\n[^\n]*){0,6})',
                         read('src/asb_api.c')):
        a = re.search(r'FUN_(8c02[0-9a-f]{4})', m[2])
        if a and int(a[1], 16) in funcs:
            every.add(int(a[1], 16))
            if int(m[1]) not in inert:
                effective.add(int(a[1], 16))
    return every, effective


def main():
    funcs = load_functions()
    if not funcs:
        sys.exit('no export in %s -- see the ghidra-decompile skill' % EXPORT)
    starts = sorted(funcs)
    src_files = [p for d in ('src', 'sdk/impl') for p in glob.glob(d + '/**/*.[ch]', recursive=True)]
    # README.md is left out: it carries the result
    doc_files = ['todo.md', 'AGENTS.md'] + glob.glob('docs/**/*.md', recursive=True) + \
        glob.glob('../docs/*.md') + glob.glob('../*.md')
    src = cited(src_files, starts)
    known = src | cited(doc_files, starts) | {a for a, n in funcs.items() if not AUTO.match(n)}
    if os.path.exists(LINKMAP):
        with open(LINKMAP) as f:
            known |= {int(r['address'], 16) for r in csv.DictReader(f)} & set(funcs)
    api, api_eff = api_handlers(funcs)
    game = {a for a in funcs if a < SDK_START}
    sdk = set(funcs) - game
    port = (api_eff | (src - api)) & game

    if '--unknown' in sys.argv:
        for a in sorted(game - known):
            print('%08x  %s' % (a, funcs[a]))
        return
    if '--sample' in sys.argv:
        n = int(sys.argv[sys.argv.index('--sample') + 1])
        for a in sorted(random.sample(sorted(port - api), n)):
            print('%08x  grep -rni %08x src sdk/impl' % (a, a))
        return

    print('| | Total | Known | of which in the port | Unknown |')
    print('|---|---:|---:|---:|---:|')
    print('| Game code (below `0x8c120000`) | %d | %d | %d | %d |'
          % (len(game), len(game & known), len(port), len(game - known)))
    print('| SDK and runtime library (from `0x8c120000`) | %d | %d | n/a | %d |'
          % (len(sdk), len(sdk & known), len(sdk - known)))
    t, k = len(funcs), len(known)
    print('| **All** | **%d** | **%d (%.0f %%)** | | **%d (%.0f %%)** |'
          % (t, k, 100 * k / t, t - k, 100 * (t - k) / t))
    print('\nscript API handlers with an effect: %d of %d; known game functions not in the port: %d'
          % (len(api_eff), len(api), len((game & known) - port)))


if __name__ == '__main__':
    main()
