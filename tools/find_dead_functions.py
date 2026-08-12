#!/usr/bin/env python3
"""Which decompiled functions can nothing in the ROM reach?

This project keeps asking one question in different disguises: is the system I
just reverse-engineered actually *shipped*? It has been answered by hand at
least four times -- the `.ASE` spline loader (second loader, zero callers), the
`FUN_8c0bdd40` BSPG sub-object stream (dead), Sega's `am*` audio middleware
(dead), `api_480`'s blocked-edge helper -- and each time by grepping the
decompiled C for the function's name, which is the weakest available evidence:
Ghidra's own decompile is exactly the thing that misses call sites.

The strong form of the question is answerable at the byte level. On SH-4 there
are only two ways to reach a function:

  1. `bsr`/`bra` with a 12-bit displacement (`pc + 4 + disp*2`), and
  2. its 32-bit address sitting in a literal pool, loaded with
     `mov.l @(disp,PC),Rn` before a `jsr`/`jmp`, or stored into a
     function-pointer table / hook slot.

Case 2 covers every indirect call this engine makes, including the ASB
`CALL_API` table and the hook table at `0x8c1899d0`, because a 32-bit constant
has nowhere else to live: no SH-4 instruction carries one inline. So scanning
every 4-aligned word for the address, plus every `bsr`/`bra` target, is a
*complete* reachability test for normal code -- not a heuristic.

Evidence comes in three tiers, and mixing them up is how this tool briefly broke
itself. Tightening "the address appears as a word" into "the address sits in a
pool word some `mov.l @(disp,PC),Rn` really reads" looks strictly better, and it
is strictly better for direct indirect calls -- but it silently loses every
function-pointer TABLE, because a table entry is fetched as `base + index*4` and
no instruction names it. The control set below caught it immediately: API[39]
was reported dead, since its only reference is a `CALL_API` table slot. So all
three tiers are kept and reported separately:

  bsr    a direct branch -- proof
  pool   a pool word an instruction demonstrably reads -- near-proof, and enough
         to find the jsr by hand (this is how FUN_8c0bdd40, documented in
         pc_port/CLAUDE.md as "dead code, never called", was shown to be jsr'd
         from two live loaders; see todo.md (188))
  word   the value occurs as a 4-aligned word -- weak on its own, since data can
         coincide, but it is the ONLY trace a dispatch-table entry leaves

Dead means none of the three. That verdict is strong. "Reachable" via `word`
alone is not, and `--one` prints the tiers so the difference stays visible.

What it deliberately does NOT prove: `braf`/`jmp`-based switch dispatch inside
one function uses 16-bit relative offsets, which name no absolute address. That
can only jump *within* the enclosing function, so it cannot make a separate
function entry reachable -- but if Ghidra split a function in the middle (this
binary's function boundaries are only ~67% real, see
tools/find_missing_functions.py), the "dead" tail of a real function will be
reported. The `--verify` output therefore prints whether the preceding
instruction is an `rts`/`rte`, which is what distinguishes "genuinely a
function nobody calls" from "Ghidra cut a function in half here".

Usage:
    tools/find_dead_functions.py <rom> <ghidra_out_dir>
        every Ghidra function with zero incoming references

    tools/find_dead_functions.py <rom> <ghidra_out_dir> --verify
        same, plus the preceding-instruction check and a self-test against a
        control set of functions known to be called

    tools/find_dead_functions.py <rom> <ghidra_out_dir> --one 0x8c02f670
        the reachability evidence for a single address
"""

import argparse
import glob
import os
import re
import struct
import sys

BASE = 0x8C010000
NAME = re.compile(r'FUN_(8c[0-9a-f]{6})\.c$')

# Functions this project has independently confirmed are reached, spanning all
# three routes: a bsr target, an ASB CALL_API table entry, and a hook slot.
# If the scanner ever calls one of these dead, it is broken -- a scan that only
# self-tests for false negatives cannot notice that it over-reports.
CONTROL = {
    0x8C0DD3A4: 'the case-insensitive strcmp, 27 direct callers',
    0x8C01E5D2: 'the enemy A*, 14 call sites',
    0x8C021BE0: 'API[39], reached through the CALL_API table',
    0x8C090AD2: 'the resource-cache free hook, stored into 0x8c189a34',
    0x8C0ECE98: 'the pointer-list append',
}


def load(path):
    with open(path, 'rb') as fh:
        return fh.read()


def reachability(rom):
    """-> (dict address -> [pool sites actually read], dict target -> [branch sites])

    The address side is deliberately NOT "this 32-bit value appears somewhere in
    the image" -- any data word can coincide with a function address. It is
    "this value sits in a pool word that some `mov.l @(disp,PC),Rn` really
    reads": every such instruction is enumerated, its pool address computed as
    `((pc + 4) & ~3) + disp*4`, and only those words count. That turns the
    reachable verdict from suggestive into evidence, and it is how
    FUN_8c0bdd40 -- documented in pc_port/CLAUDE.md as "dead code, never
    called" -- was shown to be jsr'd from two live loaders (todo.md (188)).

    Note the two verdicts are not equally strong even so. "Dead" is complete for
    ordinary code: a 32-bit address has nowhere to live but a pool word, so no
    pool reference and no bsr means nothing can reach it. "Reachable" is weaker,
    because the pool word may be loaded and then only compared, printed, or
    stored somewhere never invoked -- confirming an actual call still needs to
    read the jsr, which `--one` prints the site for."""
    words = set()
    for i in range(0, len(rom) - 3, 4):
        words.add(struct.unpack_from('<I', rom, i)[0])

    reads = {}
    for i in range(0, len(rom) - 1, 2):
        w = struct.unpack_from('<H', rom, i)[0]
        if (w >> 12) != 0xD:                 # mov.l @(disp,PC),Rn
            continue
        pc = BASE + i
        pool = ((pc + 4) & ~3) + (w & 0xFF) * 4
        off = pool - BASE
        if 0 <= off <= len(rom) - 4:
            reads.setdefault(struct.unpack_from('<I', rom, off)[0], []).append(pc)

    branches = {}
    for i in range(0, len(rom) - 1, 2):
        w = struct.unpack_from('<H', rom, i)[0]
        top = w >> 12
        if top not in (0xA, 0xB):            # bra, bsr
            continue
        d = w & 0xFFF
        if d & 0x800:
            d -= 0x1000
        tgt = BASE + i + 4 + d * 2
        branches.setdefault(tgt, []).append(BASE + i)
    return words, reads, branches


def prev_is_return(rom, addr):
    """Is the instruction 4 bytes before addr an rts/rte? (i.e. is this a real
    function start rather than a point Ghidra cut a function at)

    Advisory only, and it has a known blind spot worth naming: this binary
    contains code blocks with SEVERAL entry points and ONE shared epilogue. The
    `.ACT` BSP leaf tests are the confirmed case -- 0x8c046460, 0x8c046530 and
    0x8c0465cc all `bra 0x8c046648` and only the last carries an `rts`, so two
    of the three are real, `jsr`-reached entry points that no `rts` precedes
    (todo.md (190)). That is also why Ghidra never made functions of them: its
    partitioner leans on return boundaries. The dead/alive verdict itself does
    not use this check, so the blind spot cannot produce a wrong verdict -- it
    only makes the printed hint misleading for such entries."""
    off = addr - BASE - 4
    if off < 0 or off + 2 > len(rom):
        return None
    w = struct.unpack_from('<H', rom, off)[0]
    return w in (0x000B, 0x002B)             # rts, rte  (delay slot follows)


def phantoms(rom, out_dir, have, words, reads, branches):
    r"""Literal-pool words that a bare `FUN_8c......` grep will mistake for
    functions.

    Ghidra is not at fault here and the name "phantom" is about the reader, not
    the tool: when a pool word holds a code address, Ghidra labels it
    **`PTR_FUN_8c......`** -- pointer, explicitly. All 511 such words in this
    image are named that way and not one is ever emitted as a bare call. But
    the idiom this project reaches for, `grep -o "FUN_8c[0-9a-f]\{6\}"`, matches
    *inside* `PTR_FUN_8c046660` and hands back a function name with Ghidra's
    warning label stripped off.

    That is exactly how `FUN_8c046460`/`8c046530`/`8c0465cc`/`8c046660` became
    "four .ACT leaf helpers missing from Ghidra" for three rounds (todo.md
    (189)-(191), retracted in (192)). All four hold the identical word
    `0x8c0a06f4`, each read by exactly one `mov.l @(disp,PC)`: one real
    function -- `FUN_8c045f7c`, which Ghidra decompiled all along -- calling
    `FUN_8c0a06f4` from four sites, each with its own pool copy of the address.

    So: grep for `(?<!PTR_)FUN_8c`, or check candidates against this list.
    Reachability tells the two cases apart, since a pool word is not code:
      * reachable (bsr, or a pool word an instruction reads) -> a REAL function
        Ghidra failed to decompile; tools/find_missing_functions.py's territory.
      * unreachable by every route -> a pool word. Not a function.
    """
    named = set()
    for p in glob.glob(os.path.join(out_dir, '*.c')):
        with open(p, encoding='utf-8', errors='replace') as fh:
            for m in re.finditer(r'FUN_(8c[0-9a-f]{6})', fh.read()):
                named.add(int(m.group(1), 16))
    missing = sorted(named - have)
    real, fake = [], []
    for a in missing:
        if a in branches or a in reads or a in words:
            real.append(a)
        else:
            fake.append(a)
    print('%d FUN_-shaped name(s) in the decompiled C with no .c file of their '
          'own.' % len(missing))
    print('  %d are reachable -> real functions Ghidra did not decompile.' % len(real))
    print('  %d are unreachable by every route -> literal-pool words. Ghidra '
          'names these PTR_FUN_; a bare-FUN_ grep strips that and invents a '
          'function:' % len(fake))
    for a in fake:
        print('    %x' % a)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('rom')
    ap.add_argument('ghidra_out')
    ap.add_argument('--verify', action='store_true')
    ap.add_argument('--one')
    ap.add_argument('--phantoms', action='store_true')
    args = ap.parse_args()

    rom = load(args.rom)
    words, reads, branches = reachability(rom)

    if args.one:
        a = int(args.one, 16)
        print('0x%08x' % a)
        print('  bsr/bra targets   [proof] : %s'
              % ([hex(x) for x in branches.get(a, [])] or 'none'))
        print('  read from a pool   [near] : %s'
              % ([hex(x) for x in reads.get(a, [])] or 'no instruction reads such a word'))
        print('  occurs as a word   [weak] : %s'
              % ('yes -- may be a dispatch-table entry, or coincidence'
                 if a in words else 'no'))
        r = prev_is_return(rom, a)
        print('  preceded by rts/rte         : %s'
              % ({True: 'yes (real function start)',
                  False: 'NO -- Ghidra may have cut a function here',
                  None: 'out of range'}[r]))
        return

    funcs = []
    for p in sorted(glob.glob(os.path.join(args.ghidra_out, 'FUN_8c*.c'))):
        m = NAME.search(p)
        if m:
            funcs.append(int(m.group(1), 16))
    if not funcs:
        sys.exit('no FUN_8c*.c files under %s' % args.ghidra_out)

    if args.phantoms:
        phantoms(rom, args.ghidra_out, set(funcs), words, reads, branches)
        return

    dead = [a for a in funcs
            if a not in words and a not in reads and a not in branches]

    if args.verify:
        bad = [a for a in CONTROL
               if a not in words and a not in reads and a not in branches]
        print('self-test: %d/%d control function(s) correctly seen as reachable'
              % (len(CONTROL) - len(bad), len(CONTROL)))
        for a in bad:
            print('  BROKEN: 0x%08x (%s) reported dead' % (a, CONTROL[a]))
        print()

    print('%d decompiled function(s); %d with no incoming reference (%.1f%%)'
          % (len(funcs), len(dead), 100.0 * len(dead) / len(funcs)))
    # Splitting by address matters more than it looks: everything from about
    # 0x8c110000 up is linked-in SDK/library code (libaudio64, libshinobi,
    # libkamui2, the SH-4 math library), where an unreferenced function is the
    # normal state of a static library and says nothing about the game. Four of
    # them even name themselves through their own assertion strings
    # (acDigiSetLfoRegisters, acMidiPause, acMidiReset, acCdInit). Only the
    # lower range is evidence about what the game shipped.
    SDK_FROM = 0x8C110000
    print('  %d of those are in game code (below 0x%x); %d are SDK/library '
          'leftovers, where unreferenced is unremarkable.'
          % (len([a for a in dead if a < SDK_FROM]),
             SDK_FROM, len([a for a in dead if a >= SDK_FROM])))
    if args.verify:
        weak = [a for a in funcs
                if a not in branches and a not in reads and a in words]
        print('%d more are reachable only via the WEAK tier (a bare word, i.e. '
              'a dispatch-table entry or a coincidence) -- treat with care:'
              % len(weak))
        print('  %s' % ' '.join('%x' % a for a in weak[:24]))
    print()
    if args.verify:
        cut = [a for a in dead if prev_is_return(rom, a) is False]
        print('of those, %d are NOT preceded by an rts/rte -- most likely the '
              'tail of a function Ghidra split, not a dead function:' % len(cut))
        print('  %s' % ' '.join('%x' % a for a in cut[:24]))
        print()
        real = [a for a in dead if prev_is_return(rom, a) is True]
        print('%d are preceded by an rts/rte, i.e. genuine unreferenced '
              'functions:' % len(real))
        dead = real
    for a in dead:
        print('  %x' % a)


if __name__ == '__main__':
    main()
