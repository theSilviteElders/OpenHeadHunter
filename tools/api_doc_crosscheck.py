#!/usr/bin/env python3
"""List every DC function that asb_api.c describes from more than one place.

Three times in one session (2026-08-12) a wrong claim survived a pre-check
because the contradicting statement was in *the same file*, under a different
function's comment:

  * api_271 gave the flag array's two exact memset sizes while api_274 said the
    size was "not recoverable from the decompile"  (todo.md (179))
  * api_058 read a guard flag as "avoiding a redundant snapshot" while the flag
    itself is the S52 bomb timer                   (todo.md (180))
  * api_174 correctly calls FUN_8c0204e8 "the animation blend-graph transition
    helper" while api_515, twelve hundred lines away, calls the same function
    "the confirmed real pathfinder over the AGD PATH waypoint-graph shape"
                                                    (todo.md (181))

Grepping the docs does not catch these -- the pre-check only covers the names
you think to type, and both statements look authoritative on their own. What
does catch them is asking the mechanical question: which DC function is spoken
for by more than one API entry, and do those entries agree?

The disagreement itself still needs a human read. This tool's job is to make
the list short enough that reading it is cheap.

Usage:
    python3 tools/api_doc_crosscheck.py [src/asb_api.c]
        every DC function referenced by 2+ API entries, with each entry's label

    python3 tools/api_doc_crosscheck.py --suspect
        only the groups whose labels share no subject-matter domain at all,
        i.e. the shape a misattribution has -- read these first

    python3 tools/api_doc_crosscheck.py --func FUN_8c0204e8
        the referencing entries' full comment text, for reading side by side
"""

import collections
import os
import re
import sys

DEFAULT = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                       '../src/asb_api.c')

# A handler and everything up to the next handler. The label lives on the
# header line as `/* [nnn] ... */`; the body carries the prose.
ENTRY = re.compile(r'^static void api_(\d+)\(asb_script_t \*s\)\s*'
                   r'(?:/\*(.*?)\*/)?\s*$', re.M)
FUNC = re.compile(r'FUN_8c[0-9a-f]{6}')

# Referenced everywhere as plumbing rather than as a claim about behaviour;
# listing them would bury the entries that matter.
BORING = {
    'FUN_8c0dc150', 'FUN_8c0dc162', 'FUN_8c0dc178',   # pop helpers
    'FUN_8c0dc18a', 'FUN_8c0dc1a8',                   # push helpers
    'FUN_8c0dc278', 'FUN_8c0dc7e4',                   # event dispatch
    'FUN_8c07100c', 'FUN_8c070f98',                   # flag get/set
    'FUN_8c1247d4', 'FUN_8c124748', 'FUN_8c09aeb2',   # strcpy/sprintf/getpos
    'FUN_8c09bf34', 'FUN_8c0a1ec0',                   # allocators
}


# Crude domain vocabulary. The point is not to classify correctly -- it is to
# rank 226 groups so the incompatible ones get read first. A group whose labels
# land in disjoint domains is the shape of a misattribution: "pathfind" next to
# "animation" was exactly how api_081/api_515 vs api_174 looked (todo.md (181)).
DOMAINS = {
    'anim':    ('anim', 'clip', 'blend', 'pose', 'skelet', 'bone', 'frame'),
    'camera':  ('camera', 'cam_', 'fov', 'lookat', 'viewport'),
    'audio':   ('sound', 'audio', 'music', 'voice', 'cue', 'sfx', 'digi',
                'reverb', 'track', 'speech'),
    'nav':     ('path', 'waypoint', 'patrol', 'route', 'node', 'search'),
    'ui':      ('hud', 'menu', 'text', 'font', 'widget', 'icon', 'screen',
                'radar', 'message', 'subtitle', 'dialog'),
    'enemy':   ('enemy', 'ai_', 'goal', 'subgoal', 'alert', 'npc', 'spawn_enemy'),
    'item':    ('item', 'inventory', 'weapon', 'ammo', 'gadget', 'pickup',
                'resource'),
    'phys':    ('collision', 'collide', 'physic', 'bsp', 'raycast', 'surface'),
    'level':   ('level', 'room', 'zone', 'scene', 'ahf', 'load', 'trigger'),
    'flag':    ('flag', 'bank', 'counter', 'checkpoint', 'save'),
}


def domains_of(label):
    low = label.lower()
    return {d for d, words in DOMAINS.items() if any(w in low for w in words)}


def entries(path):
    """-> [(api_index, label, body_text)] in file order."""
    with open(path, encoding='utf-8', errors='replace') as fh:
        src = fh.read()
    hits = list(ENTRY.finditer(src))
    out = []
    for i, m in enumerate(hits):
        end = hits[i + 1].start() if i + 1 < len(hits) else len(src)
        label = ' '.join((m.group(2) or '').split())
        out.append((int(m.group(1)), label, src[m.end():end]))
    return out


def main():
    args = sys.argv[1:]
    want = None
    suspect = '--suspect' in args
    if suspect:
        args.remove('--suspect')
    if '--func' in args:
        i = args.index('--func')
        want = args[i + 1]
        del args[i:i + 2]
    path = args[0] if args else DEFAULT

    rows = entries(path)
    if not rows:
        sys.exit('no api_N handlers found in %s -- has the file changed shape?' % path)
    # A handful of entries are inventories rather than claims: api_182 lists all
    # 65 subgoal-push targets, api_218 32 collision helpers. They name a function
    # without asserting anything about it, so counting them as a second opinion
    # buries the real disagreements -- api_218 alone showed up in most groups of
    # the first --suspect run. The corpus median is 2 functions per entry, so a
    # cutoff of 8 separates claims from catalogues without tuning.
    CATALOGUE = 8
    refs = collections.defaultdict(list)
    catalogues = []
    for idx, label, body in rows:
        found = sorted(set(FUNC.findall(body)) | set(FUNC.findall(label)))
        if len(found) > CATALOGUE:
            catalogues.append((idx, len(found)))
            continue
        for fn in found:
            if fn in BORING:
                continue
            refs[fn].append((idx, label, body))

    if want:
        if want not in refs:
            sys.exit('%s is referenced by %d API entr(y/ies)'
                     % (want, len(refs.get(want, []))))
        for idx, label, body in refs[want]:
            print('=' * 72)
            print('api_%d  %s' % (idx, label))
            print('-' * 72)
            for line in body.splitlines():
                t = line.strip()
                if t.startswith(('*', '/*')) and want.split('_')[1][:6] in line \
                        or want in line:
                    print('   %s' % t)
        return

    # A function named by many entries is shared plumbing (spawn_object,
    # get_game_mode); the labels there differ because the *callers* differ, and
    # that is not a contradiction. A misattribution lives where exactly two or
    # three entries claim one function and describe it as different kinds of
    # thing -- so that is the band worth printing. PLUMBING is the cutoff, not
    # a judgement about the function.
    PLUMBING = 5
    shared = {k: v for k, v in refs.items() if len(v) > 1}
    narrow = {k: v for k, v in shared.items() if len(v) < PLUMBING}

    if suspect:
        # Rank by disjointness: groups where no two labels share a domain, and
        # at least two labels are classifiable at all, come first.
        scored = []
        for fn, group in narrow.items():
            doms = [domains_of(label) for _i, label, _b in group]
            known = [d for d in doms if d]
            if len(known) < 2:
                continue
            union = set().union(*known)
            inter = set(known[0]).intersection(*known[1:]) if len(known) > 1 else set()
            if inter:
                continue                     # they agree on something
            scored.append((len(union), fn, group, known))
        scored.sort(key=lambda t: (-t[0], t[1]))
        print('%d group(s) in the reviewable band whose labels share no domain '
              'at all -- read these first:' % len(scored))
        print()
        for _n, fn, group, known in scored:
            print('%s  domains: %s' % (fn, ' vs '.join(sorted(','.join(sorted(d)) for d in known))))
            for idx, label, _b in group:
                print('    api_%-4d %s' % (idx, label[:92] or '(no label)'))
        return
    print('%d API entr(ies) parsed, %d distinct DC function(s) referenced.'
          % (len(rows), len(refs)))
    print('%d function(s) named by 2+ entries; %d of those by fewer than %d '
          '(the reviewable band -- the rest is shared plumbing).'
          % (len(shared), len(narrow), PLUMBING))
    print()
    for fn in sorted(narrow, key=lambda f: (len(narrow[f]), f)):
        print('%s  (%d entries)' % (fn, len(narrow[fn])))
        for idx, label, _body in narrow[fn]:
            print('    api_%-4d %s' % (idx, label[:96] or '(no label)'))
    print()
    print('Read each group and ask whether the labels can both be true. '
          'Use --func <name> to see the surrounding prose.')


if __name__ == '__main__':
    main()
