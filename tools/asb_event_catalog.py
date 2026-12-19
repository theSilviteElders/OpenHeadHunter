#!/usr/bin/env python3
"""Regenerate the complete ASB event catalogue: producers vs. handlers.

The catalogue has been assembled by hand across todo.md (114), (116), (117),
(125), (175) and (176), each pass re-deriving part of it with a slightly
different method -- which is how a stale row survives. This does the whole
thing in one run, from the ROM and the asset corpus, so the table can be
checked instead of remembered.

An event reaches a script through exactly five routes. Four are C functions in
the ROM; the fifth is the script VM itself:

    FUN_8c0dc278(script, event, a0, a1)   the dispatcher itself; script == 0
                                          means "broadcast to every registered
                                          script" (ROM-verified: tst r3,r3 at
                                          0x8c0dc28a picks up DAT_8c295eac /
                                          DAT_8c151d3c)
    FUN_8c0dc7e4(target, event, a0, a1)   slot selection -1/-2/-3, -4 = all
    FUN_8c0ca93e(obj, event, a0, a1)      broadcast to obj+0x18c's scripts
    FUN_8c0df55c(_, target, event, ...)   argument shifter
    API[162] / API[44]                    fire_event / broadcast_to_linked

plus one data-driven route: an enemy `.PPF` profile's subgoal tag 8 can carry
a `Script_Message` whose event number lives in the profile text.

FUN_8c0ce44c -- the jump-table search every handler dispatch goes through --
has exactly one caller, FUN_8c0dc278, so "every call site of these four
functions" really is "every event source in the game".

Call sites inside those four functions themselves are forwarders, not
producers: they pass on an event they were handed. They are reported
separately rather than counted as unresolved, which is the difference between
"11 sites I could not resolve" and "11 sites that cannot carry a constant".

Usage:  python3 tools/asb_event_catalog.py [assets_dir]
        python3 tools/asb_event_catalog.py --event 0x19 [assets_dir]
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sh4_disasm as S
from inspect_asb import ASBScript

ROM = hh_data.rom_path()

# dispatcher -> (register holding the event number, function's own extent)
# The extent is what tells a forwarding call site apart from a producer: a
# call to the dispatcher from inside the dispatcher family can only be passing
# an event it received in a register.
DISPATCHERS = {
    0x8c0dc278: ('r5', 'FUN_8c0dc278'),
    0x8c0dc7e4: ('r5', 'FUN_8c0dc7e4'),
    0x8c0ca93e: ('r5', 'FUN_8c0ca93e'),
    0x8c0df55c: ('r6', 'FUN_8c0df55c'),
}

# Functions whose call sites forward rather than originate: the four
# dispatchers themselves plus the two script-VM entry points, which take the
# event off the VM stack (their constants are recovered from the corpus
# instead, by asb_stack_sim).
FORWARDERS = {
    0x8c0dc278: (0x8c0dc278, 0x8c0dc7e4),
    0x8c0dc7e4: (0x8c0dc7e4, 0x8c0dcaf0),
    0x8c0ca93e: (0x8c0ca93e, 0x8c0ca9a0),
    0x8c0df55c: (0x8c0df55c, 0x8c0df58c),
    0x8c023d80: (0x8c023d80, 0x8c023e74),   # API[162] fire_event
    0x8c021d38: (0x8c021d38, 0x8c021d80),   # API[44]  broadcast_to_linked
    0x8c05afcc: (0x8c05af00, 0x8c05b000),   # subgoal push -> .PPF data
}

EVENT_MAX = 0x24        # 0x24/0x25 are empty on both sides; the space is 0..0x23


def in_forwarder(addr):
    for lo, hi in FORWARDERS.values():
        if lo <= addr < hi:
            return True
    return False


def rom_producers():
    """-> (event -> [(addr, dispatcher)], forwarding site count)."""
    rom = S.Rom(ROM)
    out = collections.defaultdict(list)
    forwarding = 0
    for target, (reg, name) in DISPATCHERS.items():
        for addr, regs in S.find_call_sites(rom, target):
            if in_forwarder(addr):
                forwarding += 1
                continue
            v = regs.get(reg)
            if v is None or str(v) == '?':
                # A producer whose event is genuinely not a constant would show
                # up here. Loud on purpose: the catalogue's completeness claim
                # rests on this staying empty.
                out['UNRESOLVED'].append((addr, name))
                continue
            out[int(str(v), 0)].append((addr, name))
    return out, forwarding


def script_producers(assets):
    """-> (event -> {api: count}, script count, unresolved count)."""
    from asb_stack_sim import api_stack_effects, simulate, UNKNOWN
    eff, _suspect = api_stack_effects()
    out = collections.defaultdict(collections.Counter)
    unresolved = 0
    handlers = collections.Counter()
    handler_scripts = collections.defaultdict(set)
    n = 0
    for dirpath, _dirs, names in os.walk(assets):
        for name in sorted(names):
            if not name.lower().endswith('.asb'):
                continue
            with open(os.path.join(dirpath, name), 'rb') as fh:
                script = ASBScript(fh.read(), name)
            if not script.ok:
                continue
            n += 1
            for ev, _idx in script.jumptable:
                handlers[ev] += 1
                handler_scripts[ev].add(name)
            for api in (162, 44):
                for _i, vals in simulate(script, eff, api):
                    v = vals[1] if len(vals) > 1 else UNKNOWN
                    if v is UNKNOWN:
                        unresolved += 1
                    else:
                        out[v][api] += 1
    return out, n, unresolved, handlers, handler_scripts


def ppf_producers(assets):
    """-> event -> [(file, line)] for `Script_Message` subgoal pushes.

    Tag 8 appends a subgoal-push record via FUN_8c054f54(record, 1, arg0..arg9),
    so within the 0x2c-byte record arg0 sits at +4, arg1 at +8, and so on.
    FUN_8c05c234 switches on +4 (the subgoal type); type 0x3a == 58 is
    Script_Message, and FUN_8c0e2674 reads its target from +0xc and its event
    from +0x10 -- arg2 and arg3. Real line, GLADIATOR.PPF:

        8 58 , 0 , -2 , 30 , 0 , 0

    i.e. type 58, queue 0, target -2 (the level's main script), event 30/0x1e.
    Whitespace surrounds the commas, so the argument list has to be rejoined
    before splitting -- tokenising on spaces alone silently finds nothing.
    """
    out = collections.defaultdict(list)
    for dirpath, _dirs, names in os.walk(assets):
        for name in sorted(names):
            if not name.lower().endswith('.ppf'):
                continue
            path = os.path.join(dirpath, name)
            with open(path, encoding='latin-1') as fh:
                for lineno, line in enumerate(fh, 1):
                    parts = line.split(None, 1)
                    if len(parts) < 2 or parts[0] != '8':
                        continue
                    fields = [f.strip() for f in parts[1].split(',')]
                    if fields and fields[0] == '58' and len(fields) >= 4:
                        try:
                            out[int(fields[3])].append((name, lineno))
                        except ValueError:
                            pass
    return out


NAMES = {
    0x00: 'scheduled timer fired',
    0x01: 'go / level start',
    0x03: 'dev "skip to next chapter" (no producer)',
    0x04: 'API[161] one-shot (no handler)',
    0x05: 'bike-licence checkpoint passed',
    0x06: 'shared report channel',
    0x07: 'level teardown / reset',
    0x08: 'script-to-script message',
    0x09: 'ambience zone entered',
    0x0a: 'ambience zone left',
    0x0b: 'audio listener in map zone (FUN_8c04ef1c, every frame)',
    0x0c: 'audio listener left map zone',
    0x0d: 'teardown cascade',
    0x0e: 'AHF load finished',
    0x0f: 'requested hero action finished',
    0x10: 'trigger',
    0x11: 'item used',
    0x12: 'rigid body impact (FUN_8c0a4484: arg0 speed, arg1 material) / tripwire+flagged hit (arg0 object)',
    0x13: 'progress report',
    0x14: 'cutscene beat',
    0x16: 'global alert level changed',
    0x17: 'ambience zone change',
    0x18: 'self-delivered continuation',
    0x19: 'VRMenu prompt answered (no handler)',
    0x1a: 'enemy in ambience zone (FUN_8c04ec14, every frame; arg1 enemy)',
    0x1b: 'enemy left ambience zone',
    0x1c: 'enemy roster empty (no handler)',
    0x1d: 'object interaction',
    0x1e: 'object-to-object message',
    0x1f: 'thrown device detonated',
    0x20: 'object cue track marker',
    0x21: 'living enemy was hit',
    0x22: 'current room cleared',
    0x23: 'map region changed (active map grid cell; reveals Map%02d)',
}

# Every name above is sourced from a todo.md entry, so a blank here means "no
# entry names it" and not "nobody has looked". Getting that backwards once cost
# a wrong "still unnamed" claim in (176) for 0x21/0x22/0x23, all three of which
# had been named in (117) -- see (177).


def main():
    args = sys.argv[1:]
    only = None
    if '--event' in args:
        i = args.index('--event')
        only = int(args[i + 1], 0)
        del args[i:i + 2]
    assets = args[0] if args else hh_data.assets_root()

    rom, forwarding = rom_producers()
    scr, n_scripts, unresolved, handlers, handler_scripts = script_producers(assets)
    ppf = ppf_producers(assets)

    print('%d .ASB scripts scanned; %d forwarding call site(s) skipped; '
          '%d unresolved script site(s)' % (n_scripts, forwarding, unresolved))
    if 'UNRESOLVED' in rom:
        print('!! %d ROM producer(s) with a non-constant event:' % len(rom['UNRESOLVED']))
        for addr, name in rom['UNRESOLVED']:
            print('     0x%08x in %s' % (addr, name))
    print()
    print('%-6s %-4s %-4s %-4s %-6s  %s'
          % ('event', 'ROM', 'ASB', 'PPF', 'handl', 'name'))
    for ev in range(EVENT_MAX):
        if only is not None and ev != only:
            continue
        nr = len(rom.get(ev, ()))
        ns = sum(scr.get(ev, {}).values())
        np = len(ppf.get(ev, ()))
        nh = handlers.get(ev, 0)
        if nr == ns == np == nh == 0:
            flag = 'does not exist'
        elif nr + ns + np == 0:
            flag = 'HANDLER ONLY'
        elif nh == 0:
            flag = 'PRODUCER ONLY'
        else:
            flag = NAMES.get(ev, '')
        print('  0x%02x %5d %4d %4d %6d  %s' % (ev, nr, ns, np, nh, flag))

    if only is not None:
        print('\nROM producers of 0x%02x:' % only)
        for addr, name in rom.get(only, ()):
            print('  0x%08x  via %s' % (addr, name))
        print('script producers: %s' % dict(scr.get(only, {})))
        print('.PPF producers:   %s' % ppf.get(only, []))
        print('%d handler(s) in %d script(s)'
              % (handlers.get(only, 0), len(handler_scripts.get(only, ()))))


if __name__ == '__main__':
    main()
