#!/usr/bin/env python3
"""Value profiler for the .PPF enemy-profile corpus.

The grammar is documented in AGENTS.md ("Enemy Profile Format (.PPF)"); this
walks it as a *token stream*, which is the only way that works: the format is
whitespace-delimited with no statement terminator, so a line-based or
"skip until token 6" reader desynchronises the moment a block body uses 6 as
an ARGUMENT -- and real files do, e.g. DEFAULTBIKER.PPF's `7 6 , 22 , 99999999`.
A desynced parse does not fail loudly; it silently reports argument values as
if they were tag values (seen: a bare "," counted 87 times as tag 2's value).

Reported per flat tag: how many profiles set it, and its value distribution.
The point is the exceptions -- a field that is one constant in 94 profiles and
something else in three names those three profiles.
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import glob
import os
import sys
from collections import Counter, defaultdict

FLAT1 = {2, 3, 4, 9, 10, 11, 12, 13, 14, 15}   # one numeric token
FLAT2 = {16, 17, 18}                            # two comma-separated floats
NOARG = {19, 20, 21}                            # presence-only flags
BLOCK_BODY = {7, 8, 22}                         # up to 10 comma-separated ints


def tokens(path):
    text = open(path, 'rb').read().decode('latin1')
    return text.replace(',', ' , ').replace('|', ' | ').split()


def comma_list(toks, i):
    """Consume `v [, v]*` starting at i; returns (values, next_index)."""
    out = []
    while i < len(toks):
        out.append(toks[i]); i += 1
        # a value may itself be an OR-expression: a | b | c
        while i + 1 < len(toks) and toks[i] == '|':
            out[-1] += '|' + toks[i + 1]; i += 2
        if i < len(toks) and toks[i] == ',':
            i += 1
            continue
        break
    return out, i


def parse(path):
    toks = tokens(path)
    name = os.path.basename(path)
    flat = {}            # tag -> value string
    flags = set()
    blocks = []
    i = 0
    while i < len(toks):
        t = toks[i]
        try:
            tag = int(t)
        except ValueError:
            i += 1
            continue
        if tag == 0:
            break
        if tag == 1:
            name = toks[i + 1] if i + 1 < len(toks) else name
            i += 2
        elif tag == 5:
            hdr, i = comma_list(toks, i + 1)
            body = []
            while i < len(toks):
                if toks[i] == '6':
                    i += 1
                    break
                try:
                    bt = int(toks[i])
                except ValueError:
                    i += 1
                    continue
                if bt in BLOCK_BODY:
                    args, i = comma_list(toks, i + 1)
                    body.append((bt, args))
                else:
                    i += 1
            blocks.append((hdr, body))
        elif tag in NOARG:
            flags.add(tag); i += 1
        elif tag in FLAT1:
            flat[tag] = toks[i + 1] if i + 1 < len(toks) else None
            i += 2
        elif tag in FLAT2:
            a, i = comma_list(toks, i + 1)
            flat[tag] = ','.join(a)
        else:
            i += 1
    return name, flat, flags, blocks


def main():
    files = sorted(glob.glob(sys.argv[1] if len(sys.argv) > 1
                             else os.path.join(hh_data.assets_root(), '*', 'ENEMYPROFILES', '*.PPF')))
    vals = defaultdict(list)
    setflags = defaultdict(list)
    names = {}
    nblocks = Counter()
    for f in files:
        name, flat, flags, blocks = parse(f)
        names[f] = name
        nblocks[name] = len(blocks)
        for tag, v in flat.items():
            vals[tag].append((v, name))
        for tag in flags:
            setflags[tag].append(name)
    print(f'{len(files)} .PPF-Profile, {len(set(names.values()))} verschiedene Profilnamen\n')
    for tag in sorted(set(list(vals) + list(setflags))):
        if tag in setflags:
            who = sorted(set(setflags[tag]))
            print(f'Tag {tag:2} (Flagge): gesetzt in {len(who)} Profilen: {", ".join(who)}')
            print()
            continue
        c = Counter(v for v, _ in vals[tag])
        print(f'Tag {tag:2}: gesetzt in {len(vals[tag])}/{len(files)} Profilen, '
              f'{len(c)} verschiedene Werte')
        for v, n in c.most_common(8):
            who = sorted({nm for vv, nm in vals[tag] if vv == v})
            shown = ', '.join(who[:4]) + (f' (+{len(who)-4})' if len(who) > 4 else '')
            print(f'      {n:3}x  {str(v):14}  {shown}')
        if len(c) > 8:
            print(f'      ... {len(c)-8} weitere')
        print()


if __name__ == '__main__':
    main()
