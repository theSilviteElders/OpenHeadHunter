#!/usr/bin/env python3
"""Symbolic ASB stack simulator -- resolve the arguments of a CALL_API site.

Positional guessing ("the operand three instructions before the call is the
third argument") only works when every argument is a literal push. It silently
gives up -- or worse, mis-reads -- as soon as one argument is computed, comes
out of a getter API, or is an address push. That is exactly the population you
care about when you are asking "does anything, anywhere, pass value X here?",
because a negative answer is only worth stating if the unresolved remainder was
actually resolved and not just dropped.

So: run the bytecode. Stack effects come from

  * the VM opcode table (inspect_asb.py's docstring, confirmed against
    FUN_8c0dc278's switch), and
  * per-API pop/push counts derived from the decompiled C the same way
    tools/pop_push_audit.py does it -- by counting calls to the three confirmed
    pop helpers (FUN_8c0dc150/62/78) and the two push helpers
    (FUN_8c0dc18a/1a8).

Control flow is handled conservatively: the stack is poisoned at every jump
target, so a value is only ever reported as constant when it was pushed on the
straight-line path leading into the call. Unknowns are reported as unknowns.

Usage:
    python3 tools/asb_stack_sim.py --api 162 [--arg 1] [assets_dir]
        histogram of argument `--arg` (0-based, left to right) over every
        CALL_API <n> site in the corpus, with the unresolved count called out.

    python3 tools/asb_stack_sim.py --api 162 --value 3 [assets_dir]
        list every site whose any-argument equals a given int.
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from inspect_asb import ASBScript, API_TABLE

GHIDRA = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                      '../../ghidra_output/cd1/1ST_READ.BIN')

POP_HELPERS = ('FUN_8c0dc150(', 'FUN_8c0dc162(', 'FUN_8c0dc178(')
PUSH_HELPERS = ('FUN_8c0dc18a(', 'FUN_8c0dc1a8(')

UNKNOWN = object()


def api_stack_effects():
    """-> ({api_index: (pops, pushes)}, {api_index: reason}).

    Counting helper calls textually is only right when each call executes once.
    API[182] pops eleven values from inside a `for` loop, so the text count says
    two -- and a wrong stack effect silently corrupts every argument read after
    that call, which is the one failure mode that would make a "nothing passes
    value X" answer worthless. So any API whose helper call sits inside a loop
    is reported as uncertain rather than quietly trusted.
    """
    eff = {}
    suspect = {}
    for idx, addr in API_TABLE.items():
        path = os.path.join(GHIDRA, 'FUN_%08x.c' % addr)
        try:
            with open(path, encoding='utf-8', errors='replace') as fh:
                src = fh.read()
        except OSError:
            continue
        eff[idx] = (sum(src.count(h) for h in POP_HELPERS),
                    sum(src.count(h) for h in PUSH_HELPERS))
        if eff[idx] != (0, 0):
            depth = 0
            for line in src.splitlines():
                if re.match(r'\s*(for|while|do)\b', line):
                    depth += 1
                if depth and any(h in line for h in POP_HELPERS + PUSH_HELPERS):
                    suspect[idx] = 'stack helper inside a loop'
                    break
                depth += line.count('{') - line.count('}') if depth else 0
                if depth < 0:
                    depth = 0
    return eff, suspect


# opcode -> (pops, pushes); None = handled specially
BINARY = set(list(range(0x08, 0x11)) + list(range(0x16, 0x21)))
UNARY = {0x03, 0x04, 0x12, 0x13, 0x14}
PUSH_CONST = {0x00, 0x01}
PUSH_OTHER = {0x22, 0x23, 0x24}


def simulate(script, eff, api_index):
    """Yield (instr_index, [args]) for every CALL_API `api_index` site.

    Each arg is an int (a literal push, left-to-right order) or UNKNOWN.
    """
    ins = script.instructions
    targets = {arg for op, arg in ins if op in (0x05, 0x06)}
    for _ev, start in getattr(script, 'jump_table', []) or []:
        targets.add(start)

    stack = []
    for i, (op, arg) in enumerate(ins):
        if i in targets:
            stack = []                      # poisoned: unknown entry state
        if op in PUSH_CONST:
            stack.append(arg)
        elif op in PUSH_OTHER:
            stack.append(UNKNOWN)
        elif op == 0x02 or op == 0x05:
            if stack:
                stack.pop()
        elif op in UNARY:
            if stack:
                stack.pop()
            stack.append(UNKNOWN)
        elif op in BINARY:
            for _ in range(2):
                if stack:
                    stack.pop()
            stack.append(UNKNOWN)
        elif op == 0x11:
            for _ in range(2):
                if stack:
                    stack.pop()
        elif op == 0x07:
            pops, pushes = eff.get(arg, (0, 0))
            args = []
            for _ in range(pops):
                args.append(stack.pop() if stack else UNKNOWN)
            args.reverse()                  # popped last-to-first
            if arg == api_index:
                yield i, args
            for _ in range(pushes):
                stack.append(UNKNOWN)
        # 0x06 JMP, 0x15 YIELD: no stack effect


def main():
    args = sys.argv[1:]

    def opt(name, cast=int, default=None):
        if name in args:
            i = args.index(name)
            v = cast(args[i + 1], 0) if cast is int else args[i + 1]
            del args[i:i + 2]
            return v
        return default

    api_index = opt('--api')
    arg_no = opt('--arg')
    value = opt('--value')
    assets = args[0] if args else hh_data.assets_root()
    if api_index is None:
        sys.exit(__doc__)

    eff, suspect = api_stack_effects()
    pops, pushes = eff.get(api_index, (0, 0))
    print('API[%d] takes %d argument(s), pushes %d (from the decompiled C)'
          % (api_index, pops, pushes))
    if api_index in suspect:
        print('  !! API[%d]: %s -- its own count is unreliable'
              % (api_index, suspect[api_index]))

    seen_suspect = set()
    sites = 0
    files = 0
    hist = {}
    unresolved = 0
    matches = []
    for dirpath, _dirs, names in os.walk(assets):
        for name in sorted(names):
            if not name.lower().endswith('.asb'):
                continue
            with open(os.path.join(dirpath, name), 'rb') as fh:
                script = ASBScript(fh.read(), name)
            if not script.ok:
                continue
            files += 1
            for op, arg in script.instructions:
                if op == 0x07 and arg in suspect:
                    seen_suspect.add((name, arg))
            for i, vals in simulate(script, eff, api_index):
                sites += 1
                if value is not None:
                    if any(v is not UNKNOWN and v == value for v in vals):
                        matches.append((name, i, vals))
                if arg_no is not None:
                    v = vals[arg_no] if arg_no < len(vals) else UNKNOWN
                    if v is UNKNOWN:
                        unresolved += 1
                    else:
                        hist.setdefault(v, []).append(name)
    print('%d scripts, %d call site(s)' % (files, sites))
    print('%d API(s) have an unreliable stack effect corpus-wide; %d actually '
          'appear in a scanned script%s'
          % (len(suspect), len({a for _n, a in seen_suspect}),
             (': ' + ', '.join('API[%d]' % a
                               for a in sorted({a for _n, a in seen_suspect})))
             if seen_suspect else ''))

    if arg_no is not None:
        print('\nargument %d:' % arg_no)
        for v in sorted(hist):
            names = sorted(set(hist[v]))
            sv = v if v < 0x80000000 else v - 0x100000000
            print('  %-12s %4d  in %d script(s), e.g. %s'
                  % ('0x%x' % v if sv >= 0 else str(sv), len(hist[v]),
                     len(names), ', '.join(names[:3])))
        print('  %-12s %4d' % ('UNRESOLVED', unresolved))

    if value is not None:
        print('\n%d site(s) pass %d as some argument:' % (len(matches), value))
        for name, i, vals in matches:
            print('  %-34s instr %5d  args=%s'
                  % (name, i, ['?' if v is UNKNOWN else v for v in vals]))


if __name__ == '__main__':
    main()
