#!/usr/bin/env python3
"""Find every field access made on a pointer that was loaded from a fixed offset.

Motivation
----------
Half the open questions in this project have the same shape: "field `+0xNN` of
struct X is written by the loader -- who reads it?". The naive answer is to
grep the disassembly for the literal `0xNN`, but that offset is shared by every
other struct in the image, so the result is noise (see `todo.md` (247)/(248),
where `0x160` alone had 157 literal sites and only two of them were the struct
in question).

This tool inverts the search. Instead of looking for the *offset*, it looks for
the *base pointer*: every `mov.l @(SEED,Rm),Rn` is treated as "Rn may now hold
the struct", the register is tracked forward through moves until it is
clobbered, and every access made through it is recorded with its offset. The
output is therefore keyed by "reached from a `@(SEED,·)` load", not by a bare
number.

For the enemy TYPE record (`_DAT_8c235734`, stride `0x8644`) the seed is 24
(`enemy+0x18`).

The noise problem, and the control
----------------------------------
`mov.l @(24,Rm),Rn` is a common idiom and this tool cannot know whether `Rm`
was an enemy. So a raw offset histogram over the whole image is still a
*candidate* set, not a result. `--known` supplies the offsets that are already
established for the struct; a function is then scored by how many of its own
hits land on known offsets. A function whose `@(SEED,·)` reads cluster on
documented fields really is a consumer of this struct -- and its *unknown*
offsets are the interesting ones. A function with zero known offsets is
probably a different struct entirely and is reported separately.

That control is the whole point: it turns "here are 400 candidate sites" into
"here are the 12 functions that demonstrably handle this struct".

Usage
-----
    python3 tools/find_field_reads.py --seed 24 \
        --known 0x18,0x1c,0x20,0x22,0x23,0x24,0x28,0x2a,0x2c,0x2e,0x30,0x34 \
        --offset 0x58              # only report sites hitting this offset
    python3 tools/find_field_reads.py --seed 24 --known ... --summary
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import argparse
import os
import re
import subprocess
import sys

ROM = hh_data.rom_path()
BASE = 0x8c010000

INSN_RE = re.compile(r'^0x([0-9a-f]+):\t(\S+)\t?(.*?)(?:\s*;.*)?$')
LIT_RE = re.compile(r'= 0x([0-9a-f]{8})')
REG_RE = re.compile(r'\br(\d{1,2})\b')


def load_asm(path):
    out = []
    for line in open(path, encoding='utf-8', errors='replace'):
        m = INSN_RE.match(line.rstrip('\n'))
        if m:
            lit = LIT_RE.search(line)
            out.append((int(m.group(1), 16), m.group(2), m.group(3),
                        int(lit.group(1), 16) if lit else None))
    return out


def dest_regs(mnem, ops):
    """Registers this instruction writes. Deliberately over-approximates:
    a missed clobber would let a stale tracked register produce a phantom
    hit, which is exactly the failure mode this tool must not have."""
    if not ops:
        return []
    parts = [p.strip() for p in ops.split(',')]
    last = parts[-1]
    if mnem.startswith(('mov', 'fmov')) and last.startswith('@'):
        return []                     # store: destination is memory
    if mnem in ('mul.l', 'muls.w', 'mulu.w', 'cmp/eq', 'cmp/gt', 'cmp/ge',
                'cmp/hi', 'cmp/hs', 'tst', 'fcmp/eq', 'fcmp/gt'):
        return []
    if mnem in ('jsr', 'jmp', 'bsr', 'bra', 'rts'):
        return []
    m = REG_RE.fullmatch(last)
    return ['r' + m.group(1)] if m else []


def scan(asm, seed, window):
    """Yield (site_addr, offset, seed_addr) for accesses through a tracked reg."""
    seed_pat = re.compile(r'^@\((%d),r(\d{1,2})\),r(\d{1,2})$' % seed)
    hits = []
    for i, (addr, mnem, ops, _lit) in enumerate(asm):
        if mnem != 'mov.l':
            continue
        m = seed_pat.match(ops.replace(' ', ''))
        if not m:
            continue
        # `@(SEED,r15)` is a stack slot, never a struct field. Leaving it in
        # made the very first run report `FUN_8c058cfc` as a TYPE-record
        # consumer when it only ever touches `enemy+0x1c/+0x20/+0x24` through
        # a spilled pointer -- three "unknown" offsets in one function, which
        # is exactly the shape a real find would have. Excluded on purpose.
        if 'r' + m.group(2) == 'r15':
            continue
        tracked = {'r' + m.group(3)}
        seed_addr = addr
        r0_lit = None
        for j in range(i + 1, min(i + 1 + window, len(asm))):
            a2, mn2, ops2, lit2 = asm[j]
            flat = ops2.replace(' ', '')
            # remember a literal parked in r0 -- that is how offsets >= 0x40
            # are formed on SH-4 (`mov.w <lit>,r0; mov.l @(r0,Rn),Rm`)
            if mn2 in ('mov.w', 'mov.l') and flat.endswith(',r0') and lit2 is not None:
                r0_lit = lit2
            # ... and offsets 0x40..0x7f arrive as a plain `mov #imm,r0`, with
            # no literal pool entry to pick up. Missing this form is the same
            # blind spot `todo.md` (242) found in --find-calls: the first run
            # of this tool silently skipped `mov #42,r0; mov.w @(r0,r1),r1`
            # -- the tag-12 read at 0x8c059122, i.e. one of the very sites it
            # was written to find.
            elif mn2 == 'mov' and flat.endswith(',r0') and flat.startswith('#'):
                try:
                    v = int(flat[1:flat.index(',')], 0)
                except ValueError:
                    v = None
                r0_lit = v & 0xff if v is not None and 0 <= v < 0x80 else None
            # displacement form
            md = re.match(r'^@\((\d+),r(\d{1,2})\)', flat)
            if md and 'r' + md.group(2) in tracked and mn2.startswith(('mov', 'fmov')):
                hits.append((a2, int(md.group(1)), seed_addr))
            # r0-indexed form
            mr = re.match(r'^@\(r0,r(\d{1,2})\)', flat)
            if mr and 'r' + mr.group(1) in tracked and r0_lit is not None \
                    and mn2.startswith(('mov', 'fmov')):
                hits.append((a2, r0_lit, seed_addr))
            # propagate `mov rA,rB`
            mm = re.fullmatch(r'r(\d{1,2}),r(\d{1,2})', flat)
            if mn2 == 'mov' and mm and 'r' + mm.group(1) in tracked:
                tracked.add('r' + mm.group(2))
                continue
            for d in dest_regs(mn2, ops2):
                tracked.discard(d)
            if not tracked:
                break
    return hits


def func_of(addr, starts):
    """Nearest preceding entry in a sorted list of function starts."""
    lo, hi = 0, len(starts) - 1
    best = None
    while lo <= hi:
        mid = (lo + hi) // 2
        if starts[mid] <= addr:
            best = starts[mid]
            lo = mid + 1
        else:
            hi = mid - 1
    return best


def find_starts(asm):
    """Crude function starts: a `sts.l pr,@-r15` or a `mov.l rN,@-r15` run
    that is not itself preceded by one. Good enough for grouping."""
    starts = []
    prev_push = False
    for addr, mnem, ops, _ in asm:
        push = (mnem in ('sts.l', 'mov.l', 'fmov') and ops.endswith('@-r15'))
        if push and not prev_push:
            starts.append(addr)
        prev_push = push
    return starts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--asm', help='cached disassembly; regenerated if absent')
    ap.add_argument('--seed', type=int, default=24,
                    help='struct pointer lives at this displacement (default 24 = enemy+0x18)')
    ap.add_argument('--window', type=int, default=24,
                    help='instructions to track the loaded register for')
    ap.add_argument('--known', default='',
                    help='comma-separated offsets already established for this struct')
    ap.add_argument('--offset', default='', help='only report this offset')
    ap.add_argument('--summary', action='store_true')
    ap.add_argument('--min-known', type=int, default=1,
                    help='a function counts as a consumer at this many known-offset hits')
    args = ap.parse_args()

    path = args.asm
    if not path or not os.path.exists(path):
        path = os.path.join(os.environ.get('TMPDIR', '/tmp'), 'hh_full.asm')
        if not os.path.exists(path):
            here = os.path.dirname(os.path.abspath(__file__))
            with open(path, 'w') as fh:
                subprocess.run([sys.executable, os.path.join(here, 'sh4_disasm.py'),
                                ROM, '0x8c010000', '0x8c130000'], stdout=fh, check=True)
    asm = load_asm(path)
    starts = find_starts(asm)
    known = {int(x, 0) for x in args.known.split(',') if x.strip()}
    want = int(args.offset, 0) if args.offset else None

    hits = scan(asm, args.seed, args.window)
    by_func = {}
    for a, off, seed_addr in hits:
        by_func.setdefault(func_of(a, starts), []).append((a, off, seed_addr))

    consumers, others = [], []
    for f, hs in by_func.items():
        n_known = sum(1 for _, off, _ in hs if off in known)
        (consumers if n_known >= args.min_known else others).append((f, hs, n_known))
    consumers.sort(key=lambda t: -t[2])

    print('# seed @(%d,·)  window %d  -> %d access sites in %d functions'
          % (args.seed, args.window, len(hits), len(by_func)))
    print('# %d functions hit >=%d known offset(s) -- treated as real consumers'
          % (len(consumers), args.min_known))
    if args.summary:
        agg = {}
        for f, hs, nk in consumers:
            for _, off, _ in hs:
                agg[off] = agg.get(off, 0) + 1
        print('\n# offset histogram over CONSUMER functions only')
        for off in sorted(agg):
            mark = '' if off in known else '   <-- NOT in --known'
            print('  +0x%-6x %4d%s' % (off, agg[off], mark))
        return

    # A `--offset` query must NOT go through the consumer filter. The filter
    # keeps functions that touch *known* fields, so a function whose only hit
    # is the one unknown offset you are hunting gets thrown away -- which is
    # exactly backwards. Found the hard way: `--offset 0x58` reported 1 of the
    # 4 real sites, because the other three functions read nothing but `+0x58`
    # through this pointer. The histogram still uses the filter (it needs the
    # noise gone); a targeted query does not.
    listing = (consumers + [(f, hs, nk) for f, hs, nk in others]) if want is not None \
        else consumers
    for f, hs, nk in listing:
        offs = sorted({off for _, off, _ in hs})
        if want is not None and want not in offs:
            continue
        print('\nFUN_%08x  (%d known / %d hits)  offsets: %s'
              % (f or 0, nk, len(hs), ', '.join('0x%x' % o for o in offs)))
        for a, off, seed_addr in hs:
            if want is None or off == want:
                print('    0x%08x  +0x%-5x   (base loaded at 0x%08x)' % (a, off, seed_addr))
    if others and want is None:
        print('\n# %d functions with no known offset -- probably a different struct'
              % len(others))


if __name__ == '__main__':
    main()
