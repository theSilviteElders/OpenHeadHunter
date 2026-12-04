#!/usr/bin/env python3
"""Verify tools/blender_import/aob_reader.py against the C parser.

The Blender importer has no test coverage and needs Blender to exercise its
actual import path, which made past bugs in it hard to fix with confidence.
This closes that gap WITHOUT Blender: `aob_viewer --export-split` writes the
already-validated C parser's finished geometry to plain files
(manifest.json + .bin), so the pure-Python reader can be diffed straight
against it.

Usage:
    ./aob_viewer <model.AOB> --export-split <outdir>
    python3 tools/blender_import/verify_against_c.py <model.AOB> <outdir>
"""

import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import aob_reader  # noqa: E402


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    aob_path, split_dir = sys.argv[1], sys.argv[2]

    with open(os.path.join(split_dir, 'manifest.json')) as f:
        man = json.load(f)

    py = aob_reader.load(aob_path)
    if py is None:
        print('FEHLER: Python-Parser konnte die Datei nicht lesen')
        return 1

    fails = []

    def check(label, got, want):
        ok = got == want
        print(f'  {"OK " if ok else "ABW"}  {label:<34} python={got:<8} c={want}')
        if not ok:
            fails.append(label)

    print(f'{os.path.basename(aob_path)}')
    check('total_vertices', len(py['vertices']), man['total_vertices'])
    check('total_uv',       len(py['uv_table']), man['total_uv'])
    check('object count',   len(py['objects']),  len(man['objects']))

    n = min(len(py['objects']), len(man['objects']))
    mismatched_objs = 0
    idx_total_py = idx_total_c = 0
    for i in range(n):
        po, co = py['objects'][i], man['objects'][i]
        bad = []
        if po['name'] != co['name']:                bad.append('name')
        for key in ('vert_base', 'vert_count', 'uv_base', 'uv_count'):
            if po[key] != co[key]:                  bad.append(key)
        if len(po['surfaces']) != len(co['surfaces']):
            bad.append('surface count')
        else:
            for ps, cs in zip(po['surfaces'], co['surfaces']):
                idx_total_py += len(ps['indices'])
                idx_total_c  += cs['index_count']
                if len(ps['indices']) != cs['index_count']:
                    bad.append('index_count')
                if len(ps['strip_lens']) != cs['strip_count']:
                    bad.append('strip_count')
        if bad:
            mismatched_objs += 1
            if mismatched_objs <= 5:
                print(f'    ABW  obj[{i}] {po["name"]!r} vs {co["name"]!r}: '
                      f'{", ".join(sorted(set(bad)))}')
    check('objects matching', n - mismatched_objs, n)
    check('total SIND corners', idx_total_py, idx_total_c)

    # Every rebased vertex index must be in range — the single strongest
    # signal that the triple parse and the rebase pass are both right.
    nv = len(py['vertices'])
    oob = sum(1 for o in py['objects'] for s in o['surfaces']
              for i in s['indices'] if not (0 <= i < nv))
    check('out-of-range vertex idx', oob, 0)
    nuv = len(py['uv_table'])
    oob_uv = sum(1 for o in py['objects'] for s in o['surfaces']
                 for i in s['uv_indices'] if not (0 <= i < nuv))
    check('out-of-range uv idx', oob_uv, 0)

    print(f'\n{"BESTANDEN" if not fails else "FEHLGESCHLAGEN: " + ", ".join(fails)}')
    return 0 if not fails else 1


if __name__ == '__main__':
    sys.exit(main())
