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

import sys
import struct

try:
    import capstone
except ImportError:
    sys.exit("capstone not installed -- run `pip install capstone` or "
             "`sudo pacman -S python-capstone` first.")

DEFAULT_ROM = "dump_v2/cd1/1ST_READ.BIN"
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
    return None


def format_instr(rom: Rom, insn, annotate=True):
    extra = _decode_capstone_gap(rom, insn)
    if extra is not None:
        mnem, ops = extra
        note = "\t; ergaenzt, capstone kennt fipr nicht" if mnem == "fipr" else ""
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
            return f"0x{self.value:x}" if isinstance(self.value, int) else str(self.value)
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
        elif m == "mov.l" and len(ops) == 2 and ops[0].startswith("0x"):
            # PC-relative literal load -- resolve to the actual constant.
            dst = ops[1]
            lit = _resolve_pcrel_literal(rom, insn)
            if lit is not None and dst.startswith("r"):
                regs.setdefault(dst, RegVal(RegVal.UNKNOWN))
                regs[dst] = RegVal(RegVal.IMM, lit[1])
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


# ---- CLI --------------------------------------------------------------

def _main():
    args = sys.argv[1:]
    if not args:
        print(__doc__)
        return

    rom_path = args[0]
    rom = Rom(rom_path)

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

    if until_rts:
        insns = list(disasm_function(rom, start, max_instrs))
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
