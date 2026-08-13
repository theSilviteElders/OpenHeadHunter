#!/usr/bin/env python3
"""Find everything that can write a given global in Headhunter's 1ST_READ.BIN.

Why this exists
---------------
"No writer found" has been recorded in this project's notes at least five times,
and at least one of those was wrong.  The reason is that a global can be written
in three shapes, and a search for one shape is blind to the other two:

1.  **Direct store.**  `mov.l @(disp,pc),Rn` loads the address, then
    `mov.l Rm,@Rn`.  A grep for the address literal finds the load, and a
    decompiled `_DAT_8c...= x` finds the store.  This is the only shape the
    project's earlier scans covered.

2.  **Base + displacement.**  The compiler loads a *nearby* literal -- usually
    the base of the enclosing struct or global block -- and stores through
    `mov.l Rm,@(disp,Rn)`.  The target address appears nowhere in the
    instruction stream.  Real case: `_DAT_8c2e1a34` is written as
    `*(0x8c2e1a14 + 0x20)` inside `FUN_8c100c7c`, which is why ten follow-ups
    across four sessions failed to find it by name.

3.  **Through a pointer argument.**  A vec3 or matrix write is done by a helper
    that takes a destination pointer, so the caller contains no store at all,
    only `mov.l #addr,r4 ; jsr @Rn`.  Real case: `_DAT_8c2e1a64` is written by
    `FUN_8c0a78f0(&DAT_8c2e1a64, delta)` (`dst += src`) from exactly two sites,
    while three separate store-scan generations reported zero writers.

4.  **Indexed store.**  `*(base + index*4) = v`, where `index` is a runtime
    value.  Nothing in the instruction stream names the element, and no
    tracker without emulation can resolve it.  Real case: the per-material
    sound flags at `0x8c240168`, written only by `FUN_8c076fc4` on behalf of
    `API[378]`; each individual slot (`0x8c240170`, `0x8c240180`, ...) has no
    literal reference anywhere in the image.

5.  **Float store.**  `fmov FRm,@Rn` / `fmov FRm,@(R0,Rn)`.  Structurally this
    is shape 1, but the opcode is in the `F` group and an integer-store scanner
    matches none of it.  Added 2026-08-13 after the shared frustum plane at
    `0x8c01241c` -- written four floats at a time by `FUN_8c1158ec` every frame
    -- came back as "0 writers" (`todo.md` (205)).  Anything shaped like a
    vector, a matrix or a plane is written this way, so this was not a corner
    case; it was a blind spot over a whole data type.

6.  **Block copy with the destination in r1.**  Every vec3 and every matrix
    in this game is written by calling `FUN_8c123e20`/`FUN_8c123e14` with
    `r1` = destination -- a non-standard ABI, so the destination is not in
    any argument register and shape 3's r4-r7 check never sees it.  Added
    2026-08-14 after `0x8c235588` and `0x8c14b0d0` -- the alarm position
    and the last-known-hero position, both hand-verified as written by
    `FUN_8c02af7c` and `FUN_8c05da66` -- came back as "0 writers"
    (`todo.md` (217)).  Not a corner case either: it is how this whole
    codebase writes anything vector-shaped.

This script covers shapes 1-3, 5 and 6.  For shape 3 it can only report "the
address is passed as argument N to F" -- whether F writes through it is a
question about F's own body, so check the callee before calling it a writer.
**Shape 4 is out of reach**, and it is common: it dominates `--census`'s output
(see below).  `fmov FRm,@-Rn` is deliberately *not* matched: it is almost always
a register push onto `r15`, which is never a tracked constant, so it would only
add noise.

Method and its limits
---------------------
A linear symbolic register tracker walks the whole image: PC-relative literal
loads, `mov #imm`, `mov Rm,Rn` and `add #imm,Rn` update a value table; every
store resolves `base + disp` against it.  Registers r0-r7 are cleared after each
call (they are caller-saved, and not clearing them produces large numbers of
false hits from a stale value), and the whole table is cleared at every `rts`.

*   The walk cannot tell code from data, so literal pools are decoded as
    instructions.  False positives are therefore possible; check each hit.
*   A store through a register loaded from memory (`mov.l @Rm,Rn`) is not
    resolvable this way -- that needs emulation.  This is the one shape still
    uncovered.
*   Register state is not tracked across branches, only linearly.  A load in one
    basic block and a store in another still resolve if they are adjacent in
    address order, which is the common case, but a value carried across a
    backward branch will be missed.

Usage
-----
    python3 tools/find_writers.py <rom> <addr> [<addr> ...]
    python3 tools/find_writers.py <rom> --selftest

`--selftest` runs the three real cases above, whose answers are known
independently, and reports whether each is found.  Run it after any change --
a scan that cannot find the documented cases is refuted regardless of how
plausible its output looks.  Note what it cannot do: it checks only for false
*negatives*.  The first version passed it while reporting two invented writers.

`--census` inverts the question: which globals are read but never written, i.e.
which gate a branch that cannot fire?  **Measured verdict (2026-08-11): this
does not work on this codebase, and the mode is kept only so the result is not
re-discovered.**  107 globals are read and never written; filtering to the 26
that are actually *branched on* and hand-checking the top six found zero dead
branches -- every one is shape 4 (the material flags, the camera slot table, the
bike config block, the player context) or read-only data.  The clearest
disproof comes from inside the output: `_DAT_8c2e1ba8` is compared against
`0x4d` and `0x4e`, and a comparison against two specific magic values is
meaningless unless something writes them.  Finding dead branches here therefore
requires resolving indexed writes, i.e. emulation.
"""

import struct
import sys

BASE = 0x8C010000

# The compiler's block-copy helpers, and the reason shape 6 in the header
# exists. Their ABI is non-standard -- r1 = destination, r2 = source,
# r0 = byte count -- which is why Ghidra renders all ~500 call sites as
# `FUN_8c123e20()` with no arguments at all (established in todo.md (194)).
BLOCK_COPY = {0x8C123E20, 0x8C123E14}

# 0x4nXX forms that do NOT write Rn. This list exists because of a real,
# long-standing bug: the 0x4000 family was killed wholesale, which meant
# `jsr @Rn` (0x4n0B) cleared the very register holding the callee address
# BEFORE the callee was read out of it. Every `jsr` call site therefore
# reported its callee as `???`, and shape 6 could never fire at all --
# the symptom was sitting in the tool's own output as a wall of question
# marks (todo.md (217)).
NO_WRITE_4XXX = {0x0B,   # jsr @Rn
                 0x2B,   # jmp @Rn
                 0x03,   # bsrf Rn
                 0x23,   # braf Rn
                 0x1B}   # tas.b @Rn -- writes T, not Rn


def load(path):
    return open(path, "rb").read()


def scan(d, targets, base=BASE):
    """Return (stores, arg_passes) for every address in `targets`."""

    def u16(a):
        o = a - base
        return struct.unpack_from("<H", d, o)[0] if 0 <= o < len(d) - 1 else None

    def u32(a):
        o = a - base
        return struct.unpack_from("<I", d, o)[0] if 0 <= o < len(d) - 3 else None

    def kills_reg(w):
        """Destination register of a form whose value this tracker does NOT model.

        Leaving these alone is the tool's most dangerous failure mode: a register
        loaded *from memory* keeps whatever literal it happened to hold earlier,
        and a later `mov.l Rm,@(disp,Rn)` then resolves to a completely unrelated
        address.  Both of the first two "new writers" this script reported were
        that bug, not findings -- `mov.l @(r0,r3),r2` at 0x8c01b2f2 left a stale
        0x8c14b0e0 in r2 and manufactured a hit on 0x8c14b0f0.
        """
        hi = w & 0xF000
        n = (w >> 8) & 0xF
        lo = w & 0xF
        lo_byte = w & 0xFF
        if hi == 0x6000 and lo != 0x3:      # mov.b/w/l loads, post-inc, exts, neg, not, swap
            return n
        if hi == 0x5000:                    # mov.l @(disp,Rm),Rn
            return n
        if hi == 0x0000 and lo in (0xC, 0xD, 0xE):   # mov.b/w/l @(R0,Rm),Rn
            return n
        if hi == 0x0000 and lo in (0x9, 0xA):        # movt Rn, sts MACH/MACL,Rn
            return n
        if hi == 0x3000 and lo in (0x0, 0x2, 0x3, 0x7, 0x8, 0xA, 0xB, 0xC, 0xD, 0xE, 0xF):
            return n                        # add/sub/addc/subc/addv/div/cmp-family writing Rn
        if hi == 0x2000 and lo in (0x9, 0xA, 0xB, 0xD, 0xE):
            return n                        # and/xor/or/xtrct/mulu writing Rn
        if hi == 0x4000 and lo_byte not in NO_WRITE_4XXX:
            return n                        # shifts, rotates, sts, cmp/pz write Rn

        if hi == 0x9000:                    # mov.w @(disp,pc),Rn (sign-extended u16, unmodelled)
            return n
        if (w & 0xFF00) in (0x8400, 0x8500, 0xC400, 0xC500, 0xC600, 0xC900, 0xCA00, 0xCB00):
            return 0                        # forms writing r0 we do not model
        return None

    stores, args = [], []
    regs = {}
    a = base
    end = base + len(d)
    while a < end - 1:
        w = u16(a)
        if w is None:
            break
        hi = w & 0xF000

        dead = kills_reg(w)
        if dead is not None:
            regs.pop(dead, None)

        if hi == 0xD000:                                  # mov.l @(disp,pc),Rn
            regs[(w >> 8) & 0xF] = u32(((a + 4) & ~3) + (w & 0xFF) * 4)
        elif hi == 0xE000:                                # mov #imm,Rn
            i = w & 0xFF
            regs[(w >> 8) & 0xF] = i - 256 if i >= 128 else i
        elif (w & 0xF00F) == 0x6003:                      # mov Rm,Rn
            regs[(w >> 8) & 0xF] = regs.get((w >> 4) & 0xF)
        elif hi == 0x7000:                                # add #imm,Rn
            rn = (w >> 8) & 0xF
            i = w & 0xFF
            if isinstance(regs.get(rn), int):
                regs[rn] = regs[rn] + (i - 256 if i >= 128 else i)
        elif (w & 0xF00C) == 0x2000 and (w & 3) != 3:      # mov.b/w/l Rm,@Rn
            t = regs.get((w >> 8) & 0xF)
            if t in targets:
                stores.append((a, t, 0, "mov.%s Rm,@Rn" % "bwl"[w & 3]))
        elif (w & 0xF000) == 0x1000:                      # mov.l Rm,@(disp,Rn)
            rn = (w >> 8) & 0xF
            disp = (w & 0xF) * 4
            b = regs.get(rn)
            if isinstance(b, int) and b + disp in targets:
                stores.append((a, b + disp, disp, "mov.l Rm,@(%#x,Rn)" % disp))
        elif (w & 0xF00C) == 0x0004 and (w & 3) != 3:     # mov.b/w/l Rm,@(R0,Rn)
            b, i = regs.get((w >> 8) & 0xF), regs.get(0)
            if isinstance(b, int) and isinstance(i, int) and b + i in targets:
                stores.append((a, b + i, i, "mov.%s Rm,@(R0,Rn)" % "bwl"[w & 3]))
        elif (w & 0xFF00) in (0x8000, 0x8100):            # mov.b/w R0,@(disp,Rn)
            sz = 1 if (w & 0xFF00) == 0x8000 else 2
            b = regs.get((w >> 4) & 0xF)
            disp = (w & 0xF) * sz
            if isinstance(b, int) and b + disp in targets:
                stores.append((a, b + disp, disp,
                               "mov.%s R0,@(%#x,Rn)" % ("b" if sz == 1 else "w", disp)))
        elif (w & 0xF00F) == 0xF00A:                      # fmov FRm,@Rn
            t = regs.get((w >> 8) & 0xF)
            if t in targets:
                stores.append((a, t, 0, "fmov FRm,@Rn"))
        elif (w & 0xF00F) == 0xF007:                      # fmov FRm,@(R0,Rn)
            b, i = regs.get((w >> 8) & 0xF), regs.get(0)
            if isinstance(b, int) and isinstance(i, int) and b + i in targets:
                stores.append((a, b + i, i, "fmov FRm,@(R0,Rn)"))
        elif (w & 0xFF00) == 0xC700:                      # mova @(disp,pc),r0
            regs[0] = ((a + 4) & ~3) + (w & 0xFF) * 4

        # calls: record argument passes, then invalidate the scratch registers
        callee = None
        if (w & 0xF0FF) == 0x400B:                        # jsr @Rn
            callee = regs.get((w >> 8) & 0xF)
        elif (w & 0xF000) == 0xB000:                      # bsr disp
            disp = w & 0xFFF
            callee = a + 4 + (disp - 0x1000 if disp >= 0x800 else disp) * 2
        if callee in BLOCK_COPY and regs.get(1) in targets:
            n = regs.get(0)
            stores.append((a, regs[1], 0,
                           "block copy via FUN_%08x (r1=dst%s)"
                           % (callee, ", r0=%d bytes" % n if isinstance(n, int) else "")))
        if callee is not None or (w & 0xF0FF) == 0x400B:
            for argno in (4, 5, 6, 7):
                if regs.get(argno) in targets:
                    args.append((a, callee, argno, regs[argno]))
            # The block-copy helpers are the one callee whose clobber set is
            # known exactly (read in todo.md (194)): they touch r0, r1 and r2
            # and nothing else. That matters here, not as a nicety: the
            # compiler loads the helper's address into r3 ONCE and reuses it
            # for a whole run of copies, so clearing r3 after the first call
            # makes every later `jsr @r3` resolve to an unknown callee -- and
            # shape 6 then never fires. FUN_8c05da66 does exactly that three
            # times in a row.
            for r in ((0, 1, 2) if callee in BLOCK_COPY else range(8)):
                regs.pop(r, None)
        elif w == 0x000B:                                 # rts
            regs.clear()
        a += 2
    return stores, args


def report(d, targets):
    stores, args = scan(d, targets)
    print("stores resolving to the target(s): %d" % len(stores))
    for site, t, disp, how in stores:
        print("  %08x  ->  %08x   %s" % (site, t, how))
    print("\ncall sites passing a target as an argument: %d" % len(args))
    for site, callee, argno, val in args:
        print("  %08x  ->  %s in r%d   (%08x)"
              % (site, ("FUN_%08x" % callee) if callee else "???", argno, val))
    return stores, args


CONTROLS = [
    # (address, what must be found, how it is written -- all three independently known)
    (0x8C2E1A34, "store", "base+disp: *(0x8c2e1a14+0x20)=1 in FUN_8c100c7c"),
    (0x8C2E1A64, "arg",   "FUN_8c0a78f0(&dst, src) from FUN_8c03f7ac and FUN_8c0f1d84"),
    (0x8C14B0F4, "store", "DAT_8c14b0f4 = 1 in FUN_8c059384"),
    (0x8C01241C, "store", "float store: fmov fr3,@r2 in FUN_8c1158ec (the shared frustum plane)"),
    (0x8C235588, "store", "block copy: r1 = &alarm position in FUN_8c02af7c/FUN_8c05da66"),
    (0x8C14B0D0, "store", "block copy: r1 = &last-known hero position, same two functions"),
]


def selftest(d):
    ok = True
    for addr, kind, note in CONTROLS:
        stores, args = scan(d, {addr})
        found = bool(stores) if kind == "store" else bool(args)
        print("%-10s %08x  %s   (%s)"
              % ("FOUND" if found else "MISSING", addr,
                 "%d stores / %d arg passes" % (len(stores), len(args)), note))
        ok = ok and found
    print("\nselftest %s" % ("PASSED" if ok else "FAILED -- do not trust this tool's negatives"))
    return 0 if ok else 1


def census(d, base=BASE, lo=0x8C140000, hi=0x8C300000, min_reads=2):
    """List globals that are READ but never written -- candidate dead branches.

    Same tracker, run once over the whole image, tallying loads and stores per
    resolved address instead of matching a target.  A gate global that nothing
    ever sets means the branch behind it cannot fire; that is how the dead
    fourth-alert-channel (`DAT_8c14b0f0`) was found, and this asks the question
    corpus-wide instead of one address at a time.

    Read the output as candidates, not findings.  Two systematic sources of
    false positives:
    *   **Bulk initialisation.**  A `memset`/struct-copy over a whole block
        writes every member without a single per-address store -- the sound
        group cache (`0x8c240084`, cleared with one `memset(.., -1, 0xe0)`) is
        exactly this shape.
    *   **Const data read through a computed index.**  A table read as
        `base + i*4` resolves only when `i` happens to be tracked.
    Both are usually obvious from the neighbourhood: check whether an adjacent
    address is bulk-written, and disassemble the reader.
    """
    def u16(a):
        o = a - base
        return struct.unpack_from("<H", d, o)[0] if 0 <= o < len(d) - 1 else None

    def u32(a):
        o = a - base
        return struct.unpack_from("<I", d, o)[0] if 0 <= o < len(d) - 3 else None

    def is_gate_read(at, rn):
        """Is the value loaded into `rn` at `at` used as a branch condition?

        This is the distinction that makes the census mean anything.  A global
        that is never written and is *branched on* gates a branch that cannot
        fire -- that is a dead-code finding.  A global that is never written and
        is merely *passed by value* says nothing at all: an always-zero handle
        just means "default", and the read sites behave normally.  The first
        run of this census reported a 5-address cluster at 0x8c2e2fd0-0x8c2e3020
        with 2-9 reads each and no writer anywhere; all 15 read sites pass the
        value straight to a text-draw call and not one branches on it, so
        nothing followed from it.  Without this filter the output is a list of
        ordinary data.
        """
        for k in range(1, 7):
            x = u16(at + 2 * k)
            if x is None:
                return False
            # tst Rn,Rn  /  cmp/eq Rm,Rn  /  cmp/xx Rm,Rn on the loaded register
            touches = (((x & 0xF00F) == 0x2008 and ((x >> 8) & 0xF) == rn)
                       or ((x & 0xF000) == 0x3000 and (x & 0xF) in (0x0, 0x2, 0x3, 0x6, 0x7)
                           and (((x >> 8) & 0xF) == rn or ((x >> 4) & 0xF) == rn))
                       or ((x & 0xFF00) == 0x8800 and rn == 0))     # cmp/eq #imm,r0
            if touches:
                nxt = u16(at + 2 * (k + 1))
                if nxt is not None and (nxt & 0xFF00) in (0x8900, 0x8B00, 0x8D00, 0x8F00):
                    return True
        return False

    reads, writes, passes, gates = {}, {}, {}, {}
    regs = {}
    a, end = base, base + len(d)
    while a < end - 1:
        w = u16(a)
        if w is None:
            break
        hi_n = w & 0xF000
        # --- reads whose effective address we can resolve --------------------
        t = None
        if (w & 0xF00F) == 0x6002:                        # mov.l @Rm,Rn
            t = regs.get((w >> 4) & 0xF)
        elif hi_n == 0x5000:                              # mov.l @(disp,Rm),Rn
            b = regs.get((w >> 4) & 0xF)
            t = b + (w & 0xF) * 4 if isinstance(b, int) else None
        if isinstance(t, int) and lo <= t < hi:
            reads[t] = reads.get(t, 0) + 1
            if is_gate_read(a, (w >> 8) & 0xF):
                gates[t] = gates.get(t, 0) + 1
        # --- writes ----------------------------------------------------------
        if (w & 0xF00C) == 0x2000 and (w & 3) != 3:       # mov.b/w/l Rm,@Rn
            t = regs.get((w >> 8) & 0xF)
            if isinstance(t, int) and lo <= t < hi:
                writes[t] = writes.get(t, 0) + 1
        elif hi_n == 0x1000:                              # mov.l Rm,@(disp,Rn)
            b = regs.get((w >> 8) & 0xF)
            if isinstance(b, int):
                t = b + (w & 0xF) * 4
                if lo <= t < hi:
                    writes[t] = writes.get(t, 0) + 1

        dead = None
        # reuse the shared invalidation logic by re-deriving it here
        n = (w >> 8) & 0xF
        low = w & 0xF
        if (hi_n == 0x6000 and low != 3) or hi_n == 0x5000 or hi_n == 0x4000 \
           or hi_n == 0x9000 or (hi_n == 0x0000 and low in (0x9, 0xA, 0xC, 0xD, 0xE)) \
           or (hi_n == 0x3000 and low not in (0x0, 0x2, 0x3, 0x5, 0x6)) \
           or (hi_n == 0x2000 and low in (0x9, 0xA, 0xB, 0xD, 0xE)):
            dead = n
        if dead is not None:
            regs.pop(dead, None)

        if hi_n == 0xD000:
            regs[n] = u32(((a + 4) & ~3) + (w & 0xFF) * 4)
        elif hi_n == 0xE000:
            i = w & 0xFF
            regs[n] = i - 256 if i >= 128 else i
        elif (w & 0xF00F) == 0x6003:
            regs[n] = regs.get((w >> 4) & 0xF)
        elif hi_n == 0x7000:
            i = w & 0xFF
            if isinstance(regs.get(n), int):
                regs[n] = regs[n] + (i - 256 if i >= 128 else i)
        elif (w & 0xFF00) == 0xC700:
            regs[0] = ((a + 4) & ~3) + (w & 0xFF) * 4

        if (w & 0xF0FF) == 0x400B or hi_n == 0xB000:
            for argno in (4, 5, 6, 7):
                v = regs.get(argno)
                if isinstance(v, int) and lo <= v < hi:
                    passes[v] = passes.get(v, 0) + 1
            for r in range(8):
                regs.pop(r, None)
        elif w == 0x000B:
            regs.clear()
        a += 2

    cand = [(gates.get(t, 0), n, t) for t, n in reads.items()
            if n >= min_reads and not writes.get(t) and not passes.get(t)]
    cand.sort(reverse=True)
    gated = [c for c in cand if c[0]]
    print("never written, never passed as an argument, read >= %d times: %d globals"
          % (min_reads, len(cand)))
    print("of those, %d are BRANCHED ON somewhere -- only those imply a dead branch\n"
          % len(gated))
    print("  %-10s %6s %6s   %s" % ("address", "reads", "gates", "note"))
    for g, n, t in cand:
        near = [t + o for o in (-8, -4, 4, 8) if writes.get(t + o)]
        print("  %08x   %5d  %5d   %s" % (t, n, g,
              "neighbour written: " + " ".join("%08x" % x for x in near) if near
              else "no written neighbour within +/-8"))
    return cand


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    d = load(sys.argv[1])
    if sys.argv[2] == "--selftest":
        sys.exit(selftest(d))
    if sys.argv[2] == "--census":
        census(d)
        return
    report(d, {int(x, 16) for x in sys.argv[2:]})


if __name__ == "__main__":
    main()
