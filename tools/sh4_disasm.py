#!/usr/bin/env python3
"""
sh4_disasm.py — reusable SH4 disassembler + lightweight register tracker for
Headhunter's 1ST_READ.BIN, built on Capstone (CS_ARCH_SH / CS_MODE_SH4).

Why this exists: Ghidra's decompiler frequently fails to recover SH4 register-
passed arguments as C parameters (jump-table selectors, R1/R2 base pointers
fed to shared utility dispatchers like FUN_8c123e20/FUN_8c123e14, raw JSR
targets hidden behind FPU-register-shuffle noise). Prior sessions resolved a
handful of these one at a time via fully-manual opcode decoding (see the
project_fun_8c123e20_dispatcher and project_bspg_collision_query_engine
memory files, and this repo's own git history for the ROAS byte-layout
investigation) -- slow and error-prone. This script replaces that by-hand
process with real Capstone disassembly plus a small symbolic register
tracker purpose-built for the exact pattern this project keeps needing:
"what does R0/R1/R2/R4-R7 hold right before this specific JSR/BSR?"

Usage (CLI):
    sh4_disasm.py <rom_file> <start_addr_hex> [end_addr_hex]
        Disassemble a fixed address range.

    sh4_disasm.py <rom_file> <start_addr_hex> --until-rts [--max N]
        Disassemble from start_addr until the first RTS (i.e. one function),
        capped at N instructions (default 2000) as a runaway guard.

    sh4_disasm.py <rom_file> <start_addr_hex> --trace-calls [--until-rts]
        Same disassembly, but additionally runs the register tracker and
        prints resolved r0/r4-r7 values at every JSR/BSR/BSRF, plus the
        literal value for every PC-relative literal-pool load
        (mov.l @(disp,PC),Rn) inline.

    sh4_disasm.py <rom_file> --find-calls <target_addr_hex> [--scan-start A --scan-end B]
        Scan a range (default: whole file) for JSR/BSR instructions whose
        resolved target is target_addr_hex, and for each hit, run the
        tracker backward from the call to report r0/r4-r7 at that point --
        i.e. "find every call site to this function and what it passed."
        This is the direct replacement for the old by-hand
        "grep raw bytes for a literal function-pointer address" technique.

    sh4_disasm.py <rom_file> --signature <func_addr_hex>
        Recover the function's REAL parameter list from its own prologue:
        integer args (r4-r7), float args (fr4-fr11, a separate bank Ghidra
        interleaves), stack args (which Ghidra never shows at all), and any
        argument passed in a callee-saved register by hand-written code.

    sh4_disasm.py <rom_file> --callargs <call_addr_hex>
        The mirror image: which argument registers a given call site last
        wrote, how many words it pushed, and the `add #N,r15` cleanup that
        states how many stack arguments it really passed.

    sh4_disasm.py <rom_file> --selftest-args
        Nine control functions whose signatures were each derived by hand
        first (todo.md (194)/(197)/(205)/(207)/(208)/(209)). Run it after any
        change: two of the nine were added later and immediately exposed two
        real bugs the first seven could not see.

Library usage (import from another script):
    from sh4_disasm import Rom, disasm_range, disasm_function, trace_registers, find_call_sites

    rom = Rom("dump_v2/cd1/1ST_READ.BIN", base=0x8c010000)
    for insn in disasm_function(rom, 0x8c018480):
        print(insn)
    regs = trace_registers(rom, 0x8c018480, 0x8c0184ba)  # dict of reg -> RegVal at that point
    hits = find_call_sites(rom, 0x8c123e20)  # every JSR/BSR whose target resolves to this addr

Notes / limitations:
  - Dreamcast SH4 code is little-endian; this script hardcodes
    CS_MODE_LITTLE_ENDIAN + CS_MODE_SH4 | CS_MODE_SHFPU. Don't change this
    for other consoles/architectures without checking.
  - The register tracker is deliberately simple (straight-line, no branch
    merging, no delay-slot reordering beyond executing it immediately after
    the branch as real SH4 hardware does) -- it's good enough for "what are
    the last known values right before this JSR" on the straight-line lead-up
    most call sites actually have, but will silently go UNKNOWN across loops,
    conditional branches into the tracked range, or delay-slot writes to the
    register being read in the same slot (rare, flagged if hit).
  - `mov.l @(disp,PC),Rn` displacement is word-aligned per SH4 semantics:
    real target = (address_of_next_instruction & ~3) + disp*4. This script
    computes it exactly the same way; verified against the APT investigation
    call site (FUN_8c018480) which was independently hand-decoded first.
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import sys
import struct

try:
    import capstone
except ImportError:
    sys.exit("capstone not installed -- run `pip install capstone` or "
             "`sudo pacman -S python-capstone` first.")

DEFAULT_ROM = hh_data.rom_path()
DEFAULT_BASE = 0x8c010000

# Mirrors ahf_manager.c's own search order (this project's established
# convention for locating dump_v2, since pc_port/ and dump_v2/ can be
# siblings or dump_v2/ can be one level up depending on cwd).
_ROM_SEARCH_PREFIXES = ["", "../", "./", "../../"]


def _resolve_rom_path(path):
    import os
    if os.path.isfile(path):
        return path
    for prefix in _ROM_SEARCH_PREFIXES:
        candidate = os.path.join(prefix, path)
        if os.path.isfile(candidate):
            return candidate
    raise FileNotFoundError(
        f"Could not find ROM file '{path}' directly or under {_ROM_SEARCH_PREFIXES} "
        f"relative to cwd={os.getcwd()!r}")

_CS_MODE = capstone.CS_MODE_SH4 | capstone.CS_MODE_SHFPU | capstone.CS_MODE_LITTLE_ENDIAN


class Rom:
    """A loaded ROM image with a fixed load base, e.g. 1ST_READ.BIN @ 0x8c010000."""

    def __init__(self, path=DEFAULT_ROM, base=DEFAULT_BASE):
        resolved = _resolve_rom_path(path)
        with open(resolved, "rb") as f:
            self.data = f.read()
        self.base = base
        self.path = resolved

    def off(self, addr):
        return addr - self.base

    def read(self, addr, size):
        o = self.off(addr)
        return self.data[o:o + size]

    def u32(self, addr):
        return struct.unpack_from("<I", self.data, self.off(addr))[0]

    def contains(self, addr):
        o = self.off(addr)
        return 0 <= o < len(self.data)


def _md():
    m = capstone.Cs(capstone.CS_ARCH_SH, _CS_MODE)
    m.detail = True
    # Without this, capstone's disasm() generator silently STOPS (no
    # exception, just fewer yielded instructions than expected) the moment it
    # hits a 16-bit word it can't decode as a valid SH4 opcode -- which any
    # inline literal-pool constant (mov.l @(disp,PC),Rn data, embedded
    # throughout every real function) can easily produce. Confirmed by
    # scanning 0x8c018000-0x8c020000 (32KB): without skipdata, disassembly
    # silently truncated after just 45 instructions (~0x58 bytes in); with
    # it, all ~16384 instructions decode and known-good jsr call sites
    # (0x8c0184b8/0x8c0184d8 -> FUN_8c123e20) are found correctly. This is
    # required for any multi-instruction scan, not just find_call_sites.
    m.skipdata = True
    return m


def disasm_range(rom: Rom, start, end):
    """Yield capstone Insn objects for [start, end)."""
    data = rom.read(start, end - start)
    yield from _md().disasm(data, start)


def disasm_function(rom: Rom, start, max_instrs=2000):
    """Yield instructions from `start` up to and including the first RTS.
    A runaway guard stops after max_instrs (a real function this size would
    be very unusual; more likely a decode desync)."""
    # Disassemble a generously-sized window, then stop yielding after the
    # first real RTS (0x000b) -- its delay-slot instruction is included.
    window = rom.read(start, min(max_instrs * 2, len(rom.data) - rom.off(start)))
    count = 0
    pending_stop = False
    for insn in _md().disasm(window, start):
        yield insn
        count += 1
        if pending_stop:
            break
        if insn.mnemonic == "rts":
            pending_stop = True  # yield exactly one more (the delay slot)
        if count >= max_instrs:
            break


PC_REL_LOAD_MNEMONICS = {"mov.l", "mov.w"}


def _resolve_pcrel_literal(rom: Rom, insn):
    """If `insn` is `mov.l @(disp,PC),Rn` / `mov.w @(disp,PC),Rn`, return the
    literal value read from the resolved address, else None.
    Capstone's op_str already shows the pre-resolved absolute address for SH
    PC-relative operands (e.g. 'mov.l 0x8c018544,r1') -- Capstone itself does
    the word-alignment + disp*4/disp*2 math, so we just need to re-read that
    literal address's contents. We parse it back out of op_str for robustness
    against capstone version differences rather than trusting an undocumented
    operand field."""
    if insn.mnemonic not in PC_REL_LOAD_MNEMONICS:
        return None
    parts = insn.op_str.split(",")
    if len(parts) != 2:
        return None
    src = parts[0].strip()
    if not src.startswith("0x"):
        return None
    try:
        lit_addr = int(src, 16)
    except ValueError:
        return None
    if not rom.contains(lit_addr):
        return None
    if insn.mnemonic == "mov.l":
        return lit_addr, rom.u32(lit_addr)
    else:
        val = struct.unpack_from("<H", rom.data, rom.off(lit_addr))[0]
        return lit_addr, val


def _decode_capstone_gap(rom: Rom, insn):
    """Decode the SH4 opcodes capstone's SH module does not know.

    Empirically (capstone as installed here) that is exactly one: **FIPR**,
    the 4-component dot product, `1111 nnmm 1110 1101`.  Every other FPU
    vector/system opcode this ROM uses decodes fine -- `ftrv`, `fsca`,
    `fsrra`, `frchg`, `fschg`, `fldi0/1`, `fmac`, `fabs` were all checked
    individually before adding anything, so this stays a one-opcode patch
    rather than a speculative table.

    Census, todo.md (475): over 0x8c010000..0x8c186000 exactly **39 `fipr`**
    and **one `fcnvsd`** are all that a second, independently written SH-4
    decoder finds in the words capstone rejects -- 99.9 % of the rest is
    unknown to it as well, i.e. data. So this table is not just non-empty,
    it is now known to be COMPLETE for this ROM. The 39 `fipr` all sit in
    0x8c0106ac..0x8c0123b4, the vector-math library; the one `fcnvsd` is at
    0x8c128e16, inside an FPSCR.PR-setting single->double promotion.

    FIPR is not exotic here: it is how this engine evaluates a plane equation
    (`fipr` of `(n.xyz, D)` against `(P.xyz, 1.0)`), so the whole per-frame
    visibility test `FUN_8c0121d8` came out as `.byte 0xed, 0xf4` and was
    read wrong twice before the bytes were decoded by hand (`todo.md` (205)).

    Returns `(mnemonic, op_str)` or `None`.  Applied only where capstone
    emitted skipdata, so it can never override a real decode.
    """
    if insn.mnemonic != ".byte" or insn.size != 2 or not rom.contains(insn.address):
        return None
    w = struct.unpack_from("<H", rom.data, rom.off(insn.address))[0]
    if (w & 0xF0FF) == 0xF0ED:                    # fipr FVm,FVn
        n = ((w >> 10) & 3) * 4
        m = ((w >> 8) & 3) * 4
        return "fipr", f"fv{m},fv{n}"
    if (w & 0xF1FF) == 0xF0AD:                    # fcnvsd FPUL,DRn
        return "fcnvsd", f"fpul,dr{(w >> 8) & 0xE}"
    return None


def format_instr(rom: Rom, insn, annotate=True):
    extra = _decode_capstone_gap(rom, insn)
    if extra is not None:
        mnem, ops = extra
        note = f"\t; ergaenzt, capstone kennt {mnem} nicht"
        return f"0x{insn.address:08x}:\t{mnem}\t{ops}{note}"
    line = f"0x{insn.address:08x}:\t{insn.mnemonic}\t{insn.op_str}"
    if annotate:
        lit = _resolve_pcrel_literal(rom, insn)
        if lit is not None:
            addr, val = lit
            sym = f" (-> looks like a code address)" if rom.contains(val) and (val & 1) == 0 else ""
            line += f"\t; [0x{addr:08x}] = 0x{val:08x}{sym}"
    return line


# ---- lightweight register tracker -----------------------------------------

class RegVal:
    """Symbolic value of a register at some program point."""
    __slots__ = ("kind", "value")

    UNKNOWN = "unknown"
    IMM = "imm"          # value is a plain known integer
    REG = "reg"          # value is the name of another (tracked) register at time of copy

    def __init__(self, kind, value=None):
        self.kind = kind
        self.value = value

    def __repr__(self):
        if self.kind == RegVal.IMM:
            # 32-Bit-UNSIGNED ausgeben. Vorher entstand bei negativen Werten
            # die Zeichenfolge "0x-1", die kein `int(..., 16)` liest -- ein
            # Auswerter faellt darueber mit ValueError, oder schlimmer: er
            # ueberspringt die Zeile still. Dieselbe Art Formatfehler wie das
            # fehlende "0x" in find_missing_functions.py (todo.md 572).
            if isinstance(self.value, int):
                return f"0x{self.value & 0xFFFFFFFF:x}"
            return str(self.value)
        if self.kind == RegVal.REG:
            return f"={self.value}"
        return "?"


ARG_REGS = ["r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7"]


def trace_registers(rom: Rom, start, stop_before, regs=None):
    """Walk instructions from `start` up to (not including) `stop_before`,
    tracking simple register state. Returns {reg_name: RegVal}. Only tracks
    a small, deliberately-conservative instruction subset; anything else
    that writes a tracked register marks it UNKNOWN rather than guessing."""
    if regs is None:
        regs = {r: RegVal(RegVal.UNKNOWN) for r in ARG_REGS}
    else:
        regs = dict(regs)

    for insn in disasm_range(rom, start, stop_before):
        m, ops = insn.mnemonic, [o.strip() for o in insn.op_str.split(",")] if insn.op_str else []

        def set_unknown(rn):
            if rn in regs:
                regs[rn] = RegVal(RegVal.UNKNOWN)

        if m == "mov" and len(ops) == 2:
            src, dst = ops
            if src.startswith("#"):
                try:
                    v = int(src[1:], 0)
                except ValueError:
                    set_unknown(dst)
                    continue
                if dst in regs or dst not in regs and dst.startswith("r"):
                    regs.setdefault(dst, RegVal(RegVal.UNKNOWN))
                    regs[dst] = RegVal(RegVal.IMM, v)
            elif src.startswith("r") and dst.startswith("r"):
                regs.setdefault(dst, RegVal(RegVal.UNKNOWN))
                regs[dst] = regs.get(src, RegVal(RegVal.UNKNOWN))
            else:
                set_unknown(dst)
        elif m in ("mov.l", "mov.w") and len(ops) == 2 and ops[0].startswith("0x"):
            # PC-relative literal load -- resolve to the actual constant.
            #
            # `mov.w` was NOT handled here until 2026-08-15 (todo.md (242)),
            # although _resolve_pcrel_literal() already supported it. The gap
            # was invisible in the worst possible way: a call site whose
            # argument is a 16-bit literal reported `r5=?`, exactly like an
            # argument the tool genuinely cannot resolve. Compilers use the
            # mov.w form for constants that fit in a signed 16-bit field, so
            # the blind spot covered precisely 0x100..0x7fff -- which is where
            # the enemy condition-flag masks 0x400/0x800/0x1000/0x2000/0x4000
            # live. Two call sites passing `Stumble` (0x400) looked like
            # "unknown mask" for months.
            #
            # SH-4 mov.w @(disp,PC),Rn SIGN-EXTENDS, so 0x8000 and up really
            # do arrive as 0xffff8000 -- reproduce that rather than the raw
            # u16, or the tool would report a mask the CPU never sees.
            dst = ops[1]
            lit = _resolve_pcrel_literal(rom, insn)
            if lit is not None and dst.startswith("r"):
                v = lit[1]
                if m == "mov.w" and (v & 0x8000):
                    v = (v | 0xffff0000) & 0xffffffff
                regs.setdefault(dst, RegVal(RegVal.UNKNOWN))
                regs[dst] = RegVal(RegVal.IMM, v)
            else:
                set_unknown(dst)
        elif m == "add" and len(ops) == 2:
            src, dst = ops
            if dst in regs:
                base = regs[dst]
                if src.startswith("#") and base.kind == RegVal.IMM:
                    try:
                        delta = int(src[1:], 0)
                        regs[dst] = RegVal(RegVal.IMM, (base.value + delta) & 0xffffffff)
                        continue
                    except ValueError:
                        pass
                set_unknown(dst)
        elif m in ("jsr", "bsr", "bsrf", "rts", "nop", "bra", "bf", "bt", "bf/s", "bt/s", "braf"):
            pass  # control flow / no-ops -- doesn't clobber GPRs by itself
        else:
            # Conservative default: any other instruction writing what looks
            # like a destination register (last operand, r-prefixed) marks
            # it unknown rather than risk a wrong guess.
            if ops and ops[-1].startswith("r") and ops[-1] in regs:
                set_unknown(ops[-1])

    return regs


def find_call_sites(rom: Rom, target_addr, scan_start=None, scan_end=None, max_hits=500):
    """Scan [scan_start, scan_end) for JSR/BSR/BSRF instructions whose
    resolved call target is target_addr. For each hit, trace registers from
    a reasonable window before it (default 64 instructions back, clamped to
    the containing function if a Rn-relative literal load for the callee
    address is found first) and report r0/r4-r7 at the call.

    Because SH4 JSR targets are register-indirect (`jsr @Rn`), this works by
    finding the PC-relative literal load of `target_addr` into some Rn
    shortly before a `jsr @Rn` -- the exact pattern every real call site in
    this codebase uses (`mov.l <lit>,rN` / `jsr @rN` / delay-slot `nop`).
    BSR (direct, PC-relative) targets are checked directly against the
    instruction's own resolved branch target.
    """
    if scan_start is None:
        scan_start = rom.base
    if scan_end is None:
        scan_end = rom.base + len(rom.data)

    hits = []
    window = []
    WINDOW = 24  # instructions of lookback for the jsr-register resolution

    for insn in disasm_range(rom, scan_start, scan_end):
        window.append(insn)
        if len(window) > WINDOW:
            window.pop(0)

        if insn.mnemonic == "bsr":
            try:
                tgt = int(insn.op_str, 16)
            except ValueError:
                continue
            if tgt == target_addr:
                hits.append(insn.address)
        elif insn.mnemonic == "jsr":
            # op_str is like "@r3" -- find which register, then look
            # backward in `window` for the most recent load into it.
            reg = insn.op_str.lstrip("@")
            for prev in reversed(window[:-1]):
                lit = _resolve_pcrel_literal(rom, prev)
                if lit is not None:
                    dst = prev.op_str.split(",")[-1].strip()
                    if dst == reg:
                        if lit[1] == target_addr:
                            hits.append(insn.address)
                        break
                # a `mov rX,reg` breaks the chain differently -- not chased
                # (kept deliberately simple; extend if a real case needs it)
                if prev.mnemonic == "mov" and "," in prev.op_str:
                    dst = prev.op_str.split(",")[-1].strip()
                    if dst == reg:
                        break

        if len(hits) >= max_hits:
            break

    results = []
    for call_addr in hits:
        lookback_start = max(rom.base, call_addr - WINDOW * 2)
        regs = trace_registers(rom, lookback_start, call_addr)
        results.append((call_addr, regs))
    return results


# ---- argument recovery (opcode level, independent of capstone) -------------
#
# Why this exists, and why it is not built on the tracker above: Ghidra's SH4
# parameter recovery is wrong often enough that five separate rounds of this
# project's journal were spent hand-decoding argument lists (todo.md (194),
# (205), (207), (208), (210)).  The cause is structural, not a Ghidra bug you
# can work around by squinting:
#
#   * The SH4 ABI has **two independent argument banks** -- integers/pointers
#     in r4-r7, floats in fr4-fr11, each counted on its own.  Ghidra numbers
#     `param_N` across both and additionally inserts phantom leading `double`
#     parameters out of its FPSCR modelling, so `param_3` may be the third
#     integer, the first float, or nothing at all.
#   * Arguments beyond the fourth go on the stack (`mov.l rN,@-r15` before the
#     call, `add #N,r15` after).  Ghidra shows none of them.  `FUN_8c097ffc`
#     takes six and displays four.
#   * Hand-written code passes arguments in callee-saved registers.
#     `FUN_8c01220e` takes its output buffer in **r8**.
#
# Two functions, deliberately kept apart:
#
#   callee_signature(rom, addr)  -- what the function READS before writing,
#                                   i.e. its real parameter list.
#   call_site_args(rom, addr)    -- what a given call site SETS UP.
#
# Both decode 16-bit opcodes directly rather than parsing capstone operand
# strings, so they also see the instructions capstone does not know (`fipr`).
#
# **The bias is deliberate.**  An unrecognised opcode contributes neither a
# read nor a write, and the count of skipped words is reported.  Missing a
# *write* would turn a later ordinary read into a phantom argument -- the
# dangerous direction -- so nothing is guessed; missing a *read* only loses an
# argument, and the skip count tells you when to distrust the answer.  For the
# prologues this is aimed at, the skip count is normally zero.
#
# Second known limit: a function that only FORWARDS its arguments reads none of
# them, and "reads nothing" is indistinguishable from "takes nothing" under a
# read-before-written rule.  Both libm wrappers `FUN_8c124120`/`FUN_8c124260`
# report `flt=-` for exactly that reason -- they hand `fr4` (and `fr5`)
# straight to the callee.  When a signature comes back empty for a function
# that plainly computes something, ask one level down (todo.md (222)).
#
# Known limit, stated rather than hidden: `fmov` moves 4 or 8 bytes depending
# on FPSCR.SZ, and `fschg`/`frchg` flip the bank.  The mode is not modelled;
# every float is treated as single.  That is correct for every function this
# was checked against, but a double-precision routine would be misread.

# How much to trust each field, measured over all 3981 Ghidra-known functions:
#   * `skipped == 0` for 3785 of them (95.1%).  A non-zero count means data was
#     decoded as instructions somewhere on the walk; treat that answer as a
#     lead, not a result.
#   * 228 functions take stack arguments and 363 take float arguments -- both
#     invisible in Ghidra's parameter lists, which is the whole point.
#   * `odd_args` needs a rule: only **one** entry with `skipped == 0` is a real
#     signal.  Corpus-wide just 4 functions report a single odd register (one is
#     the known FUN_8c01220e/r8); the other 41 report runs of two to seven,
#     which is what a mis-decoded prologue or unreachable pool data looks like,
#     never a calling convention.

INT_ARG_REGS = ["r4", "r5", "r6", "r7"]
FLT_ARG_REGS = ["fr%d" % i for i in range(4, 12)]
CALLEE_SAVED_INT = ["r%d" % i for i in range(8, 15)]


def _hw(rom, addr):
    return struct.unpack_from("<H", rom.data, rom.off(addr))[0]


def _rw_sets(w):
    """(reads, writes, recognised) for one 16-bit opcode.

    Register names are "rN" / "frN".  `recognised` is False for opcodes this
    table does not model, in which case both sets are empty by design.
    """
    n, m = (w >> 8) & 0xF, (w >> 4) & 0xF
    rn, rm, fn, fm = "r%d" % n, "r%d" % m, "fr%d" % n, "fr%d" % m
    hi, lo = w >> 12, w & 0xF
    R, W = set(), set()

    if hi == 0x6:                                   # mov / loads / unary
        R.add(rm); W.add(rn)
        if lo in (0x4, 0x5, 0x6):                   # @Rm+ post-increment
            W.add(rm)
        return R, W, True
    if hi == 0x2:
        if lo in (0x0, 0x1, 0x2):                   # mov.b/w/l Rm,@Rn (store)
            return {rn, rm}, set(), True
        if lo in (0x4, 0x5, 0x6):                   # mov.b/w/l Rm,@-Rn (push)
            return {rn, rm}, {rn}, True
        if lo in (0x7, 0x8, 0xC):                   # div0s / tst / cmp/str
            return {rn, rm}, set(), True
        return {rn, rm}, {rn}, True                 # and/xor/or/xtrct/mulu/muls
    if hi == 0x5:                                   # mov.l @(disp,Rm),Rn
        return {rm}, {rn}, True
    if hi == 0x1:                                   # mov.l Rm,@(disp,Rn)
        return {rn, rm}, set(), True
    if hi == 0xD or hi == 0x9:                      # mov.l/w @(disp,PC),Rn
        return set(), {rn}, True
    if hi == 0xE:                                   # mov #imm,Rn
        return set(), {rn}, True
    if hi == 0x7:                                   # add #imm,Rn
        return {rn}, {rn}, True
    if hi == 0x3:
        if lo in (0x0, 0x2, 0x3, 0x5, 0x6, 0x7):    # cmp/* -- T only
            return {rn, rm}, set(), True
        return {rn, rm}, {rn}, True                 # sub/add/dmul/...
    if hi == 0x0:
        if lo in (0x4, 0x5, 0x6):                   # mov.b/w/l Rm,@(R0,Rn)
            return {rn, rm, "r0"}, set(), True
        if lo in (0xC, 0xD, 0xE):                   # mov.b/w/l @(R0,Rm),Rn
            return {rm, "r0"}, {rn}, True
        if lo == 0x7:                               # mul.l
            return {rn, rm}, set(), True
        if lo == 0xA:                               # sts MACH/MACL/PR,Rn
            return set(), {rn}, True
        if w == 0x000B or w == 0x0009:              # rts / nop
            return set(), set(), True
        return set(), set(), False
    if hi == 0x4:
        if w & 0xFF == 0x22:                        # sts.l PR,@-Rn
            return {rn}, {rn}, True
        if w & 0xFF == 0x26:                        # lds.l @Rn+,PR
            return {rn}, {rn}, True
        if w & 0xFF in (0x0B, 0x2B):                # jsr/jmp @Rn
            return {rn}, set(), True
        if w & 0xFF == 0x10:                        # dt Rn
            return {rn}, {rn}, True
        return {rn}, {rn}, True                     # shifts/rotates/tas/...
    if hi == 0x8:
        if (w >> 8) == 0x80 or (w >> 8) == 0x81:    # mov.b/w R0,@(disp,Rn)
            return {rm, "r0"}, set(), True
        if (w >> 8) == 0x84 or (w >> 8) == 0x85:    # mov.b/w @(disp,Rm),R0
            return {rm}, {"r0"}, True
        return set(), set(), True                   # branches / cmp/eq #imm,R0
    if hi == 0xA or hi == 0xB:                      # bra / bsr
        return set(), set(), True
    if hi == 0xC:
        if (w >> 8) == 0xC7:                        # mova @(disp,PC),R0
            return set(), {"r0"}, True
        return set(), set(), True
    if hi == 0xF:
        if lo in (0x0, 0x1, 0x2, 0x3):              # fadd/fsub/fmul/fdiv
            return {fn, fm}, {fn}, True
        if lo in (0x4, 0x5):                        # fcmp/eq, fcmp/gt
            return {fn, fm}, set(), True
        if lo == 0x6:                               # fmov @(R0,Rm),FRn
            return {rm, "r0"}, {fn}, True
        if lo == 0x7:                               # fmov FRm,@(R0,Rn)
            return {fm, rn, "r0"}, set(), True
        if lo == 0x8:                               # fmov @Rm,FRn
            return {rm}, {fn}, True
        if lo == 0x9:                               # fmov @Rm+,FRn
            return {rm}, {fn, rm}, True
        if lo == 0xA:                               # fmov FRm,@Rn
            return {fm, rn}, set(), True
        if lo == 0xB:                               # fmov FRm,@-Rn
            return {fm, rn}, {rn}, True
        if lo == 0xC:                               # fmov FRm,FRn
            return {fm}, {fn}, True
        if lo == 0xE:                               # fmac FR0,FRm,FRn
            return {"fr0", fm, fn}, {fn}, True
        if lo == 0xD:
            sub = w & 0xFF
            if sub in (0x0D, 0x2D, 0x8D, 0x9D):     # fsts/float/fldi0/fldi1
                return set(), {fn}, True
            if sub in (0x1D, 0x3D):                 # flds/ftrc -> FPUL
                return {fn}, set(), True
            if sub in (0x4D, 0x5D, 0x6D, 0x7D):     # fneg/fabs/fsqrt/fsrra
                return {fn}, {fn}, True
            if sub == 0xED:                         # fipr FVm,FVn
                nn, mm = ((w >> 10) & 3) * 4, ((w >> 8) & 3) * 4
                rd = {"fr%d" % (nn + k) for k in range(4)}
                rd |= {"fr%d" % (mm + k) for k in range(4)}
                return rd, {"fr%d" % (nn + 3)}, True
            if (w & 0xF1FF) == 0xF0AD:              # fcnvsd FPUL,DRn
                dn = (w >> 8) & 0xE
                return {"fpul"}, {"fr%d" % dn, "fr%d" % (dn + 1)}, True
            return set(), set(), False
        return set(), set(), False
    return set(), set(), False


def callee_signature(rom: Rom, func_addr, max_instrs=400):
    """Recover a function's real parameter list from its own prologue.

    Returns a dict with `int_args`, `flt_args`, `odd_args` (arguments passed
    in callee-saved registers -- hand-written code only), `stack_args`
    (byte offsets above the frame), `frame` and `skipped`.

    Method: a small work-list walk of the function's control flow, recording
    which registers are read before they are written.  It is a *flow* walk,
    not a linear one, and that is not polish -- a linear walk decodes inline
    literal pools as instructions, and two of the seven control cases below
    fail that way.  FUN_8c097ffc's `1e-4f` epsilon sits at 0x8c098124, whose
    upper half-word `0x38d1` decodes as `subc r13,r8` and invents two
    arguments in callee-saved registers.  Following `bra` instead of walking
    through them keeps data out of the decode by construction; a distance
    heuristic was tried first and broke FUN_8c0470da, whose switch cases
    branch far forward.

    Register *saves* (`... ,@-r15`) are excluded for the callee-saved set,
    since every function pushes those and pushing is a read -- without that
    exclusion r8-r14 would look like arguments everywhere.  For r4-r7 and
    fr4-fr11 a push IS meaningful: that is a caller forwarding an argument
    onto the stack.
    """
    written, read_first = set(), []
    stack_args = []
    skipped = 0
    frame = 0

    # frame size comes from the prologue alone, walked linearly -- it is by
    # definition straight-line code before the first branch.
    a = func_addr
    for _ in range(24):
        if not rom.contains(a):
            break
        w = _hw(rom, a)
        if ((w & 0xF00F) == 0x2006 and ((w >> 8) & 0xF) == 0xF) or \
           ((w & 0xF00F) == 0xF00B and ((w >> 8) & 0xF) == 0xF) or w == 0x4F22:
            frame += 4
        elif (w & 0xFF00) == 0x7F00 and (w & 0x80):
            frame += 256 - (w & 0xFF)
            break
        else:
            break
        a += 2

    todo, visited = [func_addr], set()
    budget = max_instrs
    while todo and budget > 0:
        addr = min(todo)
        todo.remove(addr)
        r0 = None
        sp_delta = 0      # wie weit r15 unter seinem Stand nach dem Prolog liegt
        while budget > 0:
            if addr in visited or not rom.contains(addr):
                break
            visited.add(addr)
            budget -= 1
            w = _hw(rom, addr)
            R, W, ok = _rw_sets(w)
            if not ok:
                skipped += 1

            is_save = False
            if (w & 0xF00F) == 0x2006 and ((w >> 8) & 0xF) == 0xF:
                if ("r%d" % ((w >> 4) & 0xF)) in CALLEE_SAVED_INT:
                    is_save = True
            elif (w & 0xF00F) == 0xF00B and ((w >> 8) & 0xF) == 0xF:
                if ((w >> 4) & 0xF) >= 12:
                    is_save = True
            elif w == 0x4F22:
                is_save = True

            # r15 wandert im Rumpf: jedes @-r15 fuer ein Argument verschiebt
            # ALLE folgenden @(disp,r15)-Offsets. FUN_8c046e96 liest sein
            # einziges Stapelargument als @(24,r15) -- vier Byte hoeher, weil
            # eine Zeile davor ein Argument geschoben wurde. Ohne diese
            # Nachfuehrung meldet das Werkzeug drei Stapelargumente statt
            # einem und widerspricht damit todo.md (194) zu Unrecht.
            if ((w & 0xF00F) == 0x2006 or (w & 0xF00F) == 0xF00B) and ((w >> 8) & 0xF) == 0xF:
                sp_delta += 4
            elif w == 0x4F22:
                sp_delta += 4
            elif (w & 0xFF00) == 0x7F00 and not (w & 0x80):   # add #+imm,r15
                sp_delta -= (w & 0xFF)
            elif (w & 0xF0FF) == 0x4F26:                      # lds.l @r15+,pr
                sp_delta -= 4
            elif (w & 0xF00F) == 0x6006 and ((w >> 4) & 0xF) == 0xF:   # mov.l @r15+,Rn
                sp_delta -= 4
            elif (w & 0xF00F) == 0xF009 and ((w >> 4) & 0xF) == 0xF:   # fmov @r15+,FRn
                sp_delta -= 4

            if (w & 0xFF00) == 0xE000:                       # mov #imm,r0
                v = w & 0xFF
                r0 = v - 256 if v >= 128 else v
            elif (w & 0xFF00) == 0x9000:                     # mov.w @(disp,PC),r0
                # `mov #imm` is 8-bit signed, so any frame offset >= 128 --
                # i.e. every stack argument of a function with a frame that
                # big -- can only be built this way. FUN_8c0470da's stack
                # arguments sit at r15+0x88 upwards and are invisible without
                # this case.
                lit = addr + 4 + (w & 0xFF) * 2
                if rom.contains(lit):
                    v = _hw(rom, lit)
                    r0 = v - 0x10000 if v >= 0x8000 else v
                else:
                    r0 = None
            elif "r0" in W:
                r0 = None

            # NB: in `mov.l @(disp,Rm),Rn` the displacement occupies the LOW
            # nibble, so the opcode must be masked with 0xF000 and not
            # 0xF00F. The first version of this line used 0xF00F and
            # therefore only ever matched disp == 0, which silently reported
            # "no stack arguments" for FUN_8c046e96 -- a function that reads
            # three of them. Caught by cross-checking the tool's answer
            # against todo.md (194)'s hand-derived signature.
            if (w >> 12) == 0x5 and ((w >> 4) & 0xF) == 0xF:
                off = (w & 0xF) * 4 - sp_delta - frame
                if off >= 0:
                    stack_args.append(off)
            if (w & 0xF00F) == 0x000E and ((w >> 4) & 0xF) == 0xF and r0 is not None:
                off = r0 - sp_delta - frame
                if off >= 0:
                    stack_args.append(off)

            if not is_save:
                for r in sorted(R):
                    if r not in written and r not in read_first and r != "r15":
                        read_first.append(r)
            written |= W

            if w == 0x000B:                                  # rts
                break
            hi = w >> 12
            if hi == 0xA or (hi == 0x8 and (w >> 8) in (0x89, 0x8B, 0x8D, 0x8F)) \
               or (w & 0xF0FF) in (0x402B, 0x4023):
                # bra / bt / bf / bt.s / bf.s / jmp @Rn / braf
                if hi == 0xA:                                # bra: nur der Zweig
                    disp = w & 0xFFF
                    if disp & 0x800:
                        disp -= 0x1000
                    tgt = addr + 4 + disp * 2
                    addr += 2                                # Verzögerungsschlitz
                    continue_at = tgt
                elif hi == 0x8:                              # bedingt: beide Wege
                    disp = w & 0xFF
                    if disp & 0x80:
                        disp -= 0x100
                    tgt = addr + 4 + disp * 2
                    if tgt not in visited:
                        todo.append(tgt)
                    addr += 2
                    continue
                else:                                        # jmp @Rn / braf: Ziel unbekannt
                    break
                # `bra`: Verzögerungsschlitz noch auswerten, dann springen
                if rom.contains(addr):
                    dR, dW, dok = _rw_sets(_hw(rom, addr))
                    if not dok:
                        skipped += 1
                    for r in sorted(dR):
                        if r not in written and r not in read_first and r != "r15":
                            read_first.append(r)
                    written |= dW
                    visited.add(addr)
                    budget -= 1
                addr = continue_at
                continue
            addr += 2

    ints = [r for r in INT_ARG_REGS if r in read_first]
    flts = [r for r in FLT_ARG_REGS if r in read_first]
    stk = sorted(set(stack_args))
    # Free internal consistency check, and it earns its keep: the ABI only
    # spills to the stack once a bank is full, so a stack argument implies all
    # four of r4-r7 (or all eight of fr4-fr11) are in use. Anything else means
    # the frame model lost track -- typically a function that moves r15 around
    # dynamically, which this straight-line accounting cannot follow.
    # FUN_8c0e4ac6 is the worked example: no register arguments at all, yet
    # "stack@8,20", because its 1360 lines address a moving stack.
    implausible = bool(stk) and not (len(ints) == 4 or len(flts) == 8)
    return {
        "int_args":   ints,
        "flt_args":   flts,
        "odd_args":   [r for r in CALLEE_SAVED_INT if r in read_first],
        "stack_args": stk,
        "frame":      frame,
        "skipped":    skipped,
        "implausible": implausible,
    }


def call_site_args(rom: Rom, call_addr, lookback=48):
    """What a call site sets up: which argument registers it last wrote, how
    many words it pushed onto the stack, and (for integers) the resolved
    values from the existing tracker.

    The stack-argument count is taken from the `add #N,r15` that follows the
    call -- the caller's own cleanup, and the only unambiguous statement of
    how many words it pushed for this call."""
    start = call_addr - lookback * 2
    if start < rom.base:
        start = rom.base
    touched_i, touched_f, pushes = [], [], 0
    addr = start
    while addr < call_addr:
        w = _hw(rom, addr)
        _R, W, _ok = _rw_sets(w)
        for r in sorted(W):
            if r in INT_ARG_REGS and r not in touched_i:
                touched_i.append(r)
            if r in FLT_ARG_REGS and r not in touched_f:
                touched_f.append(r)
        if (w & 0xF00F) == 0x2006 and ((w >> 8) & 0xF) == 0xF:
            pushes += 1
        addr += 2
    cleanup = 0
    for k in (2, 4, 6):                       # the jsr's delay slot, then a word or two
        a = call_addr + k
        if rom.contains(a):
            w = _hw(rom, a)
            if (w & 0xFF00) == 0x7F00 and not (w & 0x80):
                cleanup = w & 0xFF
                break
    regs = trace_registers(rom, start, call_addr)
    return {
        "int_regs":  [r for r in INT_ARG_REGS if r in touched_i],
        "flt_regs":  [r for r in FLT_ARG_REGS if r in touched_f],
        "pushes":    pushes,
        "cleanup":   cleanup,
        "stack_args": cleanup // 4,
        "values":    {r: regs[r] for r in INT_ARG_REGS if r in regs},
    }


# Every expectation below was established independently, by hand, from the
# opcodes -- see the todo.md entry named next to it.  Two are float cases, two
# are stack-argument cases, one passes an argument in a callee-saved register:
# exactly the case variety whose absence let find_writers.py's self-test run
# green for months while the tool was blind to float stores (todo.md (205)).
# Kontrollen fuer die REGISTERAUFLOESUNG an Aufrufstellen (--find-calls),
# eine andere Maschinerie als ARG_CONTROLS unten (--signature). Angelegt mit
# dem mov.w-Fix, todo.md (242).
#
# Die dritte Zeile ist die wichtige: dort kommt die Maske aus dem SPEICHER
# (`mov.l @(0x8c,r5),r5`), und das Werkzeug MUSS sich weiter fuer unzustaendig
# erklaeren. Ohne diese Negativkontrolle wuerde ein spaeterer, zu eifriger
# Aufloeser einen erfundenen Wert melden, und nichts wuerde es merken --
# genau die Fehlerart, die der mov.w-Fix gerade behoben hat, nur andersherum.
CALL_ARG_CONTROLS = [
    (0x8C05DDCC, 0x8C05CB1C, "r5", 0x400,
     "mov.w-Literal: Stumble-Maske, war vor (242) unsichtbar"),
    (0x8C05DD9C, 0x8C059630, "r5", 0x80000,
     "mov.l-Literal: Noticed_Hero, ging schon immer"),
    (0x8C05DDCC, 0x8C05AAE6, "r5", None,
     "NEGATIV: Maske aus dem Speicher -- muss unbekannt bleiben"),
]


def _selftest_callargs(rom):
    bad = 0
    for target, site, reg, want, note in CALL_ARG_CONTROLS:
        hits = find_call_sites(rom, target)
        got = None
        for call_addr, regs in hits:
            if call_addr == site:
                rv = regs.get(reg)
                got = rv.value if (rv is not None and rv.kind == RegVal.IMM) else None
                break
        ok = (got == want)
        bad += 0 if ok else 1
        shown = "unbekannt" if got is None else f"0x{got:x}"
        wanted = "unbekannt" if want is None else f"0x{want:x}"
        print(f"{'OK ' if ok else 'FEHL'}  {site:08x} {reg}={shown:12} "
              f"erwartet {wanted:12} {note}")
    print("\nselftest-callargs %s (%d/%d)"
          % ("PASSED" if bad == 0 else "FAILED",
             len(CALL_ARG_CONTROLS) - bad, len(CALL_ARG_CONTROLS)))
    return bad == 0


ARG_CONTROLS = [
    (0x8C097FFC, dict(int_args=["r4", "r5", "r6", "r7"], flt_args=[], odd_args=[],
                      stack_args=[0, 4]),  "(205) out,start,end,v0 + v1,v2 auf dem Stapel"),
    (0x8C01220E, dict(int_args=["r4", "r5", "r6", "r7"], flt_args=[], odd_args=["r8"],
                      stack_args=[]),      "(207) Ausgabepuffer in r8"),
    (0x8C0121D8, dict(int_args=["r4", "r5", "r6"], flt_args=["fr4"], odd_args=[],
                      stack_args=[]),      "(205) Anzahl,Ebenen,Mittelpunkt + Radius in fr4"),
    (0x8C012348, dict(int_args=["r4", "r5", "r6"], flt_args=[], odd_args=[],
                      stack_args=[]),      "(208) Anzahl,Punkte,Ausgabe"),
    (0x8C1157E4, dict(int_args=["r4", "r5"], flt_args=["fr4"], odd_args=[],
                      stack_args=[]),      "(197) obj,obj+8 + Radius in fr4"),
    (0x8C1156CC, dict(int_args=["r4", "r5"], flt_args=["fr4", "fr5", "fr6", "fr7"],
                      odd_args=[], stack_args=[]),
                                           "(197) Knoten,Objekt + x,y,z,r"),
    (0x8C095B08, dict(int_args=[], flt_args=[], odd_args=[], stack_args=[]),
                                           "(209) void, der Takt"),
    # Beide Verteiler kamen erst NACH den ersten sechs Kontrollen dazu -- und
    # genau sie haben zwei Fehler aufgedeckt, die die anderen nicht sahen: eine
    # falsche Opcode-Maske (`mov.l @(disp,Rm),Rn` hat das Displacement im
    # NIEDERen Nibble) und die fehlende r15-Nachfuehrung durch Argument-Pushes
    # im Rumpf. Ein Kontrollfall mit genau EINEM Stapelargument war der
    # Unterschied.
    (0x8C046E96, dict(int_args=["r4", "r5", "r6", "r7"], flt_args=[], odd_args=[],
                      stack_args=[0]),     "(194) tree,start,end,mode + out_record"),
    (0x8C0470DA, dict(int_args=["r4", "r5", "r6", "r7"], flt_args=[], odd_args=[],
                      stack_args=[0]),     "(194) derselbe Zuschnitt, zweiter Verteiler"),
    # NEGATIVkontrolle: hier MUSS das Werkzeug sich selbst fuer unzustaendig
    # erklaeren. Ohne sie liefert es "stack@8,20" fuer eine Funktion, die
    # ueberhaupt keine Argumente nimmt (todo.md (214)).
    (0x8C0E4AC6, dict(implausible=True),   "(214) wandernder Rahmen -- muss als unplausibel auffallen"),
]


def _selftest_args(rom: Rom):
    bad = 0
    for addr, want, note in ARG_CONTROLS:
        got = callee_signature(rom, addr)
        ok = all(got[k] == v for k, v in want.items())
        bad += 0 if ok else 1
        print("%-10s %08x  int=%-22s flt=%-26s odd=%-6s stack=%-8s skip=%d   %s"
              % ("OK" if ok else "FEHLER", addr,
                 ",".join(got["int_args"]) or "-",
                 ",".join(got["flt_args"]) or "-",
                 ",".join(got["odd_args"]) or "-",
                 ",".join(str(x) for x in got["stack_args"]) or "-",
                 got["skipped"], note))
        if not ok:
            print("           erwartet:", want)
    print("\nselftest %s (%d/%d)" % ("PASSED" if bad == 0 else "FAILED",
                                     len(ARG_CONTROLS) - bad, len(ARG_CONTROLS)))
    return bad == 0


# ---- CLI --------------------------------------------------------------

# Jede Option, die die CLI kennt. Alles andere wird ZURUECKGEWIESEN statt
# still ignoriert -- der Grund steht in todo.md (390): `--count 16000` war
# monatelang kein Fehler, sondern wurde verworfen, und die Ausgabe blieb bei
# den voreingestellten 0x40 Bytes stehen. Ein ignoriertes Argument sieht
# genauso aus wie ein beantwortetes.
_KNOWN_OPTS = {
    "--selftest-args", "--selftest-callargs", "--signature", "--callargs",
    "--find-calls", "--scan-start", "--scan-end", "--trace-calls",
    "--until-rts", "--max", "--count", "--help", "-h",
}


def _main():
    args = sys.argv[1:]
    if not args:
        print(__doc__)
        return

    if args[0] in ("--help", "-h"):
        print(__doc__)
        return

    unknown = [a for a in args if a.startswith("--") and a not in _KNOWN_OPTS]
    if unknown:
        print("Unbekannte Option(en): %s" % ", ".join(unknown), file=sys.stderr)
        print("Bekannt sind: %s" % ", ".join(sorted(_KNOWN_OPTS)), file=sys.stderr)
        print("Laenge: `--count N` (Instruktionen), `<start> <end>` (Adressen) "
              "oder `--until-rts`.", file=sys.stderr)
        sys.exit(2)

    rom_path = args[0]
    rom = Rom(rom_path)

    if "--selftest-args" in args:
        sys.exit(0 if _selftest_args(rom) else 1)

    if "--selftest-callargs" in args:
        sys.exit(0 if _selftest_callargs(rom) else 1)

    if "--signature" in args:
        a = int(args[args.index("--signature") + 1], 16)
        sig = callee_signature(rom, a)
        print("FUN_%08x  int=%s  flt=%s  odd=%s  stack@%s  frame=%#x  skipped=%d"
              % (a, ",".join(sig["int_args"]) or "-", ",".join(sig["flt_args"]) or "-",
                 ",".join(sig["odd_args"]) or "-",
                 ",".join(str(x) for x in sig["stack_args"]) or "-",
                 sig["frame"], sig["skipped"])
              + ("   *** UNPLAUSIBEL: Stapelargumente ohne volle Registerbank"
                 " -- der Rahmen wandert, Ergebnis nicht verwendbar" if sig["implausible"] else ""))
        return

    if "--callargs" in args:
        a = int(args[args.index("--callargs") + 1], 16)
        got = call_site_args(rom, a)
        print("call @%08x  int=%s  flt=%s  pushes=%d  cleanup=%#x -> %d Stapelargumente"
              % (a, ",".join(got["int_regs"]) or "-", ",".join(got["flt_regs"]) or "-",
                 got["pushes"], got["cleanup"], got["stack_args"]))
        for r, v in got["values"].items():
            print("    %s = %s" % (r, v))
        return

    if "--find-calls" in args:
        i = args.index("--find-calls")
        target = int(args[i + 1], 16)
        scan_start = scan_end = None
        if "--scan-start" in args:
            scan_start = int(args[args.index("--scan-start") + 1], 16)
        if "--scan-end" in args:
            scan_end = int(args[args.index("--scan-end") + 1], 16)
        print(f"Scanning for calls to 0x{target:08x}...")
        results = find_call_sites(rom, target, scan_start, scan_end)
        print(f"{len(results)} call site(s) found:")
        for addr, regs in results:
            reg_str = "  ".join(f"{r}={regs[r]}" for r in ARG_REGS if r in regs)
            print(f"  0x{addr:08x}: {reg_str}")
        return

    start = int(args[1], 16)
    trace_calls = "--trace-calls" in args
    until_rts = "--until-rts" in args
    max_instrs = 2000
    if "--max" in args:
        max_instrs = int(args[args.index("--max") + 1])
    count = None
    if "--count" in args:
        count = int(args[args.index("--count") + 1])

    if until_rts:
        insns = list(disasm_function(rom, start, max_instrs))
    elif count is not None:
        # Laenge in INSTRUKTIONEN. SH-4 ist ueberwiegend 2 Byte breit; einzelne
        # Formen sind laenger, darum wird grosszuegig zerlegt und danach
        # abgeschnitten, statt eine Bytezahl zu raten.
        insns = list(disasm_range(rom, start, start + count * 2 + 64))[:count]
    elif len(args) > 2 and not args[2].startswith("--"):
        end = int(args[2], 16)
        insns = list(disasm_range(rom, start, end))
    else:
        insns = list(disasm_range(rom, start, start + 0x40))

    if not trace_calls:
        for insn in insns:
            print(format_instr(rom, insn))
    else:
        regs = {r: RegVal(RegVal.UNKNOWN) for r in ARG_REGS}
        for insn in insns:
            print(format_instr(rom, insn))
            single = {r: RegVal(RegVal.UNKNOWN) for r in ARG_REGS}
            single = trace_registers(rom, insn.address, insn.address + max(insn.size, 1) or insn.address + 2, regs)
            regs = single
            if insn.mnemonic in ("jsr", "bsr", "bsrf"):
                reg_str = "  ".join(f"{r}={regs[r]}" for r in ARG_REGS if r in regs)
                print(f"    ; call args at this point: {reg_str}")


if __name__ == "__main__":
    _main()
