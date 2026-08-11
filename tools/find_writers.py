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

This script covers all three.  For shape 3 it can only report "the address is
passed as argument N to F" -- whether F writes through it is a question about
F's own body, so check the callee before calling it a writer.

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
plausible its output looks.
"""

import struct
import sys

BASE = 0x8C010000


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
        if hi == 0x4000:                    # shifts, rotates, sts, cmp/pz -- all write Rn
            return n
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
        elif (w & 0xFF00) == 0xC700:                      # mova @(disp,pc),r0
            regs[0] = ((a + 4) & ~3) + (w & 0xFF) * 4

        # calls: record argument passes, then invalidate the scratch registers
        callee = None
        if (w & 0xF0FF) == 0x400B:                        # jsr @Rn
            callee = regs.get((w >> 8) & 0xF)
        elif (w & 0xF000) == 0xB000:                      # bsr disp
            disp = w & 0xFFF
            callee = a + 4 + (disp - 0x1000 if disp >= 0x800 else disp) * 2
        if callee is not None or (w & 0xF0FF) == 0x400B:
            for argno in (4, 5, 6, 7):
                if regs.get(argno) in targets:
                    args.append((a, callee, argno, regs[argno]))
            for r in range(8):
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


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    d = load(sys.argv[1])
    if sys.argv[2] == "--selftest":
        sys.exit(selftest(d))
    report(d, {int(x, 16) for x in sys.argv[2:]})


if __name__ == "__main__":
    main()
