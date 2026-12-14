#!/usr/bin/env python3
"""Recover Dreamcast SDK function names from their own assertion messages.

Ghidra's SDK symbol matching (DreamcastRE.java) identifies library functions by
CRC32 over their bytes. That only fires on an exact byte match against a known
SDK object, so it silently misses every function the game was linked against
from a different SDK build -- which in this ROM is most of them.

Those functions name themselves anyway. Sega's `libaudio64` builds its error
paths around string literals that start with the function's own name:

    "acDspLoadPrograms - address is NULL"
    "acDigiOpen - port is out of range"

The attribution is done **entirely from the ROM image**, not from Ghidra's
function list -- that matters, because the functions worth naming are exactly
the ones Ghidra never discovered. The chain is:

    message VA  ->  the 4-aligned literal-pool word holding it
                ->  the `mov.l @(disp,PC)` within 1020 bytes that loads it
                ->  the enclosing function

and the function boundaries come from the ROM too: every `rts` ends a function,
and the next one starts at the first prologue opcode (`sts.l pr,@-r15` /
`mov.l rN,@-r15`) after the literal pool that follows it. Ghidra's own function
starts, addresses taken as literals, and `bsr` targets are then used only to
**cross-check** that partition -- printed as G/P/B flags per row.

    tools/find_sdk_names.py                  # the function map
    tools/find_sdk_names.py --messages       # every message under its function
    tools/find_sdk_names.py --prefix sd --range 0x8c0f0000-0x8c100000
    tools/find_sdk_names.py --errcode --range 0x8c15f000-0x8c186000

`--errcode` swaps the message grammar for the numbered form Sega's Sofdec /
MultiWare library uses, where the name is *not* at the start of the string:

    "E1250:mwSetupAudio64 Illigal parameter sound_ram_ptr=0x%x"
    "E1228:acDigiMultiPlay fail in mwSndPlay"

The second form names two functions -- the callee that failed and the frame it
failed in -- and only the trailing one is the enclosing function, so "... in Y"
is matched before "Ennnn: X". A third form, "... (LSC_Create)", is deliberately
*not* matched: the same parentheses also hold plain parameter names
("(MAXNCH)", "(FXCH)", "(MWRNA)"), and nothing in the string tells the two
apart.

Three things this ROM taught the method, all of which it now reports rather
than hides:

* **A function is compiled as a hot body plus an out-of-line cold tail** placed
  *after* its own `rts`. So the `rts` partition splits one function in two, and
  the tail is merged back by name. That is also the mechanical reason a function
  can appear to "have two names".
* **A self-naming message can be a stale copy.** Five sibling accessors here all
  print `acSystemGetIntArrayStartOffset`; only their *parameter* names differ
  (`baseOfSoundMemory`, `interruptArray`, ...). The parameter is the reliable
  discriminator, the function name is not. Any name appearing at more than one
  entry is flagged for exactly this reason.
* **Either half of the pair can be the stale copy.** Three envelope setters share
  one body message while their `can't send` tails say `acDigiSetFilterEnvelope` /
  `acDigiSetAmplitudeEnvelope` / `acDigiSetLfoRegisters` -- there the tail is
  right. At `0x8c121672` and `0x8c121108` it is the other way round. The message
  alone cannot always decide, so this tool flags and never picks.

Cross-check it against Ghidra's CRC matcher, which is an independent source:
those functions are written out under `r10.libaudio64.a._<name>.c`, *not* under
`FUN_*.c` -- a glob of `FUN_*.c` therefore sees only the functions CRC could not
name, which is a corpus definition disguised as a directory listing. On this ROM
CRC names 23 in the block against this tool's 62; they overlap on 19 and agree on
17. Where they disagree, CRC (a byte-exact match) wins.
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import bisect
import collections
import glob
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
BASE = 0x8c010000
ROMS = [hh_data.rom_path(), "../dump_v2/cd1/1ST_READ.BIN", "dump_v2/cd1/1ST_READ.BIN",
        os.path.join(HERE, "..", "..", "dump_v2", "cd1", "1ST_READ.BIN")]
DECOMP = [os.path.join(HERE, "..", "..", "ghidra_output", "cd1", "1ST_READ.BIN"),
          os.path.join(HERE, "..", "ghidra_output", "cd1", "1ST_READ.BIN")]

# libaudio64 occupies one contiguous linker block in this image.
DEFAULT_RANGE = (0x8c1204e0, 0x8c123420)

PROLOGUE = {0x4f22: "sts.l pr", 0x2fe6: "push r14", 0x2fd6: "push r13",
            0x2fc6: "push r12", 0x2fb6: "push r11", 0x2fa6: "push r10",
            0x2f96: "push r9", 0x2f86: "push r8"}
RTS = 0x000b


def load_rom():
    for p in ROMS:
        if os.path.exists(p):
            return open(p, "rb").read()
    sys.exit("1ST_READ.BIN not found (looked in %s)" % ", ".join(ROMS))


def main():
    argv = sys.argv[1:]
    prefix = argv[argv.index("--prefix") + 1] if "--prefix" in argv else "ac"
    show_msgs = "--messages" in argv
    errcode = "--errcode" in argv
    if "--range" in argv:
        lo, hi = (int(x, 16) for x in argv[argv.index("--range") + 1].split("-"))
    else:
        lo, hi = DEFAULT_RANGE

    rom = load_rom()
    end = BASE + len(rom)
    u16 = lambda a: struct.unpack_from("<H", rom, a - BASE)[0]

    # 1. self-naming messages, each at the start of a NUL-terminated string
    msgs = []
    if errcode:
        # `Ennnn:`-numbered messages (Sofdec/MultiWare `mw*`, `lsc_*`).  Here the
        # name is NOT at the start -- it follows the error number, or, when the
        # message reports a failed callee, sits at the very end after "in".
        # "E1228:acDigiMultiPlay fail in mwSndPlay" names TWO functions and only
        # the second one is the enclosing frame, so that form is checked first.
        noun = r"[A-Za-z_][A-Za-z0-9_]{3,40}"
        for m in re.finditer(rb"E\d{3,4}:[ -~]{4,90}", rom):
            text = m.group().decode("latin1")
            g = (re.search(r" in (%s)$" % noun, text)
                 or re.match(r"E\d+:\s*(%s) " % noun, text))
            if not g:
                continue
            name = g.group(1)
            if name in ("Illigal", "Illegal", "Not", "Can", "Cannot", "Could"):
                continue
            msgs.append((BASE + m.start(), name, text))
    else:
        pat = re.compile((r"(%s[A-Z][A-Za-z0-9]{2,40}) [-:] [^\x00]*" % prefix).encode())
        for m in pat.finditer(rom):
            s = m.start()
            if s == 0 or rom[s - 1] in (0, 0xff):
                msgs.append((BASE + s, m.group(1).decode(), m.group(0).decode("latin1")))

    # 2. literal-pool words, and which of them are plausible code pointers
    pool = collections.defaultdict(list)
    taken = set()
    for off in range(0, len(rom) - 3, 4):
        v = struct.unpack_from("<I", rom, off)[0]
        if BASE <= v < end:
            pool[v].append(BASE + off)
            if lo <= v < hi and v % 2 == 0:
                taken.add(v)

    # 3. cross-check sources: Ghidra's function starts and bsr targets
    ghidra = set()
    for d in DECOMP:
        if os.path.isdir(d):
            for f in glob.glob(os.path.join(d, "FUN_8c*.c")):
                a = int(os.path.basename(f)[4:-2], 16)
                if lo <= a < hi:
                    ghidra.add(a)
            break
    bsr = set()
    for p in range(BASE, end - 1, 2):
        op = u16(p)
        if op >> 12 == 0xb:
            d = op & 0xfff
            t = p + 4 + (d - 0x1000 if d & 0x800 else d) * 2
            if lo <= t < hi:
                bsr.add(t)

    # 4. function partition straight out of the ROM
    entries = []
    p = lo
    while p < hi and u16(p) not in PROLOGUE:
        p += 2
    if p < hi:
        entries.append(p)
    for a in range(lo, hi, 2):
        if u16(a) == RTS:
            q = a + 4                       # skip the delay slot, then the pool
            while q < hi and u16(q) not in PROLOGUE:
                q += 2
            if q < hi:
                entries.append(q)
    entries = sorted(set(entries))

    # 5. message -> loading instruction -> enclosing entry
    def loaders(msg_pool_va):
        out = []
        for q in range(max(BASE, msg_pool_va - 1024), msg_pool_va, 2):
            op = u16(q)
            if op >> 12 == 0xd or op >> 8 == 0xc7:      # mov.l @(disp,PC) / mova
                if ((q + 4) & ~3) + (op & 0xff) * 4 == msg_pool_va:
                    out.append(q)
        return out

    at = collections.OrderedDict((e, []) for e in entries)
    for va, name, text in msgs:
        for pv in pool.get(va, []):
            for q in loaders(pv):
                if lo <= q < hi:
                    i = bisect.bisect_right(entries, q) - 1
                    if i >= 0:
                        at[entries[i]].append((q, name, text))

    seen = collections.Counter()
    for e in entries:
        for _, n, _ in at[e]:
            seen[(n, e)] = 1
    repeats = collections.Counter(n for n, _ in seen)

    named = 0
    for e in entries:
        items = at[e]
        if not items:
            continue
        named += 1
        names = sorted(set(n for _, n, _ in items))
        flag = ("G" if e in ghidra else "-") + ("P" if e in taken else "-") \
             + ("B" if e in bsr else "-")
        note = ""
        if len(names) > 1:
            note = "   <- body + cold tail, or a copied name; read the messages"
        elif repeats[names[0]] > 1:
            note = "   <- this name also appears at %d other entries (copied assert)" \
                   % (repeats[names[0]] - 1)
        print("%s %s %-9s  %s%s"
              % (hex(e), flag, PROLOGUE[u16(e)], ", ".join(names), note))
        if show_msgs or len(names) > 1:
            for q, _, t in items:
                print("        %s  %s" % (hex(q), t))

    all_names = set(n for _, n, _ in msgs)
    print("\n%d entries in %s-%s, %d carry messages, %d distinct names."
          % (len(entries), hex(lo), hex(hi), named, len(all_names)))
    print("flags: G = Ghidra found this function, P = its address is taken as a "
          "literal, B = a bsr targets it")
    stray = sorted(x for x in (taken | ghidra | bsr) if x not in set(entries)
                   and not any(abs(x - e) <= 4 for e in entries))
    if stray:
        print("%d entry candidates the rts partition missed (leaf functions that "
              "start with a PC-relative load): %s"
              % (len(stray), " ".join(hex(x) for x in stray)))


if __name__ == "__main__":
    main()
