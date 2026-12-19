#!/usr/bin/env python3
"""Generate src/level_spawns.h -- every level's real entry transform.

Where the data comes from (ground truth in todo.md (171)):

    API[234]  set_next_level_spawn(camera_slot, x, y, z, yaw_deg)
    API[229]  request_level_change(<name>)

A level transition is authored as the pair, in that order, and the staged
transform is applied by the DC's FUN_8c09568c after the destination level's
AHF has loaded -- so the arguments of an API[234] call are the *destination's*
entry point, expressed in the destination's own coordinate frame.

This walks every shipped .ASB, finds each API[234] whose five arguments are
constant pushes, pairs it with the next API[229] within a few instructions,
resolves that call's string out of data2, and emits one row per (level,
entrance).

A level commonly has several entrances -- one per neighbouring level -- so the
table keeps them all. Picking between them is the consumer's job: asb_api.c's
level_spawn_pick() keeps the one closest to a walkable polygon of the level's
own collision mesh, and declines the level entirely when even the closest is
far away (that means the room this port loaded is not the room those
entrances lead into).

Usage:  python3 tools/gen_level_spawns.py [assets_dir] [-o src/level_spawns.h]
Re-run whenever the asset corpus changes; the output is committed so a build
never depends on the assets being present.
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import os
import struct
import sys
from collections import OrderedDict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from inspect_asb import ASBScript

PUSH_INT, PUSH_FLT, CALL_API, ADDR_B = 0x00, 0x01, 0x07, 0x23
API_SPAWN, API_CHANGE = 234, 229

# How far after the API[234] a paired API[229] may sit. The authored idiom puts
# them adjacent apart from the ADDR_B that pushes the name; 6 covers every real
# pairing in the corpus without reaching into the next statement.
PAIR_WINDOW = 6


def f32(u):
    return struct.unpack('<f', struct.pack('<I', u & 0xffffffff))[0]


def data2_string(script, off):
    d = script.data2
    if off < 0 or off >= len(d):
        return None
    end = d.find(b'\0', off)
    return d[off:end if end >= 0 else len(d)].decode('latin-1')


def event3_ranges(script):
    """Instruction ranges covered by the script's event-3 handlers.

    Event 3 is the shipped-but-unfired "skip to the next chapter" dev trigger
    (todo.md (175)): its handlers stage a transform and change level exactly
    like a real exit does, so they land in this scan indistinguishably -- 40 of
    209 pairs corpus-wide. They are the developer's "drop me into this level to
    test it" point, not necessarily the level's authored entrance, so they get
    marked rather than trusted equally.
    """
    table = list(script.jumptable)
    starts = sorted({idx for _ev, idx in table})
    total = len(script.instructions)
    out = []
    for ev, idx in table:
        if ev != 3:
            continue
        nxt = next((t for t in starts if t > idx), total)
        out.append((idx, nxt))
    return out


def collect(assets_dir):
    """-> OrderedDict level_upper -> [(slot, x, y, z, yaw, source, debug)]."""
    rows = OrderedDict()
    scanned = 0
    dropped_zero = 0
    for dirpath, _dirs, names in sorted(os.walk(assets_dir)):
        for name in sorted(names):
            if not name.lower().endswith('.asb'):
                continue
            with open(os.path.join(dirpath, name), 'rb') as fh:
                script = ASBScript(fh.read(), name)
            if not script.ok:
                continue
            scanned += 1
            ins = script.instructions
            skip_ranges = event3_ranges(script)
            changes = {i for i, (op, arg) in enumerate(ins)
                       if op == CALL_API and arg == API_CHANGE}

            for i, (op, arg) in enumerate(ins):
                if op != CALL_API or arg != API_SPAWN:
                    continue
                if i < 5 or not all(ins[i - k][0] in (PUSH_INT, PUSH_FLT)
                                    for k in range(1, 6)):
                    continue

                dest = None
                for k in range(1, PAIR_WINDOW + 1):
                    j = i + k
                    if j not in changes:
                        continue
                    for m in range(j - 1, max(j - 4, -1), -1):
                        if ins[m][0] == ADDR_B:
                            dest = data2_string(script, ins[m][1])
                            break
                    break
                if not dest:
                    continue

                debug = any(lo <= i < hi for lo, hi in skip_ranges)
                entry = (ins[i - 5][1],                       # camera slot
                         f32(ins[i - 4][1]), f32(ins[i - 3][1]),
                         f32(ins[i - 2][1]), f32(ins[i - 1][1]),
                         os.path.splitext(name)[0],
                         1 if debug else 0)

                # An all-zero transform with camera slot 0 is a placeholder, not
                # an entrance -- every one in the corpus stages a `*_MOVIE`
                # destination, where the player is never placed at all. Keeping
                # them would offer the picker a candidate at the world origin.
                if entry[:5] == (0, 0.0, 0.0, 0.0, 0.0):
                    dropped_zero += 1
                    continue

                bucket = rows.setdefault(dest.upper(), [])
                # Several scripts often stage the identical transform for one
                # destination; keep one row per distinct transform. A gameplay
                # exit and a dev skip that agree collapse into one row, and it
                # is then marked as gameplay -- correctly, since the transform
                # is attested by a real exit.
                prev = next((e for e in bucket if e[:5] == entry[:5]), None)
                if prev is None:
                    bucket.append(entry)
                elif prev[6] and not debug:
                    bucket[bucket.index(prev)] = entry
    return rows, scanned, dropped_zero


def emit(rows, scanned, dropped_zero, assets_dir, out_path):
    total = sum(len(v) for v in rows.values())
    debug_rows = sum(1 for v in rows.values() for e in v if e[6])
    lines = []
    w = lines.append
    w('/* GENERATED by tools/gen_level_spawns.py -- do not edit by hand.')
    w(' *')
    w(' * Every level\'s real entry transform, recovered from the shipped ASB')
    w(' * scripts. A level transition is authored as')
    w(' *')
    w(' *     API[234] set_next_level_spawn(camera_slot, x, y, z, yaw_deg)')
    w(' *     API[229] request_level_change(<destination>)')
    w(' *')
    w(' * and the DC applies the staged transform after the destination\'s AHF')
    w(' * has loaded (FUN_8c09568c), so these are the destination\'s own')
    w(' * coordinates. Full ground truth: todo.md (171).')
    w(' *')
    w(' * A level has one entrance per neighbouring level, so several rows may')
    w(' * share a name; they are NOT interchangeable (different floors, opposite')
    w(' * ends of a corridor). The consumer picks between them -- see')
    w(' * asb_api.c\'s level_spawn_pick(), which keeps the candidate closest to')
    w(' * a walkable polygon of the level\'s own collision mesh.')
    w(' *')
    w(' * `debug_skip` marks a row staged inside an event-3 handler -- the')
    w(' * shipped-but-never-fired "skip to the next chapter" dev trigger')
    w(' * (todo.md (175)). Those are the developer\'s test-entry points, so the')
    w(' * picker only falls back to them when a level has no gameplay entrance.')
    w(' * They are kept rather than dropped because three levels have nothing')
    w(' * else. Note how few rows carry the mark: of 40 dev-skip pairs in the')
    w(' * corpus, 26 stage a transform byte-identical to a real gameplay exit')
    w(' * and collapse into it, so the dev skip usually IS the real entrance.')
    w(' *')
    w(f' * {total} entrances over {len(rows)} levels ({debug_rows} dev-skip only,')
    w(f' * {dropped_zero} all-zero placeholder(s) dropped), from {scanned} scripts under')
    w(f' * {assets_dir}/. Levels the cd1 build never loads (the second-disc')
    w(' * SXX_ and S6x..S9x set) are kept: the lookup is by name, so a row for a')
    w(' * level that is never loaded costs nothing and drops out on its own.')
    w(' */')
    w('#ifndef HH_LEVEL_SPAWNS_H')
    w('#define HH_LEVEL_SPAWNS_H')
    w('')
    w('typedef struct {')
    w('    const char *level;       /* destination name, upper case, as API[229] spells it */')
    w('    int         camera_slot; /* active camera slot to switch to on arrival */')
    w('    float       x, y, z;     /* entry position, destination coordinate frame */')
    w('    float       yaw_deg;     /* entry facing, degrees (DC stores radians) */')
    w('    const char *source;      /* script that stages it, for provenance */')
    w('    int         debug_skip;  /* 1 = staged by an event-3 dev skip only */')
    w('} LevelSpawn;')
    w('')
    w('static const LevelSpawn g_level_spawns[] = {')
    for level in sorted(rows):
        for slot, x, y, z, yaw, src, debug in rows[level]:
            w('    { "%s", %d, %.1ff, %.1ff, %.1ff, %.1ff, "%s", %d },'
              % (level, slot, x, y, z, yaw, src, debug))
    w('};')
    w('')
    w('#define HH_LEVEL_SPAWN_COUNT ((int)(sizeof(g_level_spawns) / sizeof(g_level_spawns[0])))')
    w('')
    w('#endif /* HH_LEVEL_SPAWNS_H */')

    text = '\n'.join(lines) + '\n'
    # A '*/' inside the header comment closes it early and the file stops
    # compiling -- "SXX_*/S6x" did exactly that once. Cheaper to assert than
    # to debug the resulting parse errors in a generated file.
    header_end = text.index('#ifndef')
    if '*/' in text[:header_end].replace(' */\n', '', 1):
        raise SystemExit('generated header comment contains a stray */')

    with open(out_path, 'w', encoding='utf-8') as fh:
        fh.write(text)
    print('%s: %d entrances over %d levels, %d dev-skip only, '
          '%d placeholder(s) dropped (from %d scripts)'
          % (out_path, total, len(rows), debug_rows, dropped_zero, scanned))


def main():
    args = [a for a in sys.argv[1:]]
    out = 'src/level_spawns.h'
    if '-o' in args:
        i = args.index('-o')
        out = args[i + 1]
        del args[i:i + 2]
    assets = args[0] if args else hh_data.assets_root()
    if not os.path.isdir(assets):
        sys.exit('no such assets directory: %s' % assets)
    rows, scanned, dropped_zero = collect(assets)
    if not rows:
        sys.exit('no level transitions found -- refusing to write an empty table')
    emit(rows, scanned, dropped_zero, assets, out)


if __name__ == '__main__':
    main()
