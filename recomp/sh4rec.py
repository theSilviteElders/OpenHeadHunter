#!/usr/bin/env python3
"""sh4rec.py -- a small static SH-4 -> C recompiler for Headhunter's 1ST_READ.BIN (1210).

Purpose: a REFERENCE, not a port.  It turns ROM functions into C that runs the
original machine code's semantics on a host, so the hand-written port can be
checked against the ROM by executing both (recomp/bench/), and open questions
can be answered by running ROM code instead of reading it.

Written from the SH-4 programming manual (Renesas/Hitachi) for this project; no
code from other recompilers or emulators.

usage:
    sh4rec.py --rom ../install/disc1/1ST_READ.BIN --out build/rom_funcs.c \\
              [--stop 8c0a1234 ...] [--max N] 8c0b6cc4 8c0a8198 ...

Every listed entry and, transitively, every statically known call target is
translated (one C function `f_8cXXXXXX(SH4 *c)` each), unless it is in --stop
(then the runtime must provide a hook, see sh4rt.h).  A table of all translated
functions is emitted for the dispatcher (`sh4_call`).

Model (see sh4rt.h for the runtime side):
  * function body = everything reachable from the entry through local branches;
    a branch to another known entry is a tail call;
  * `rts` returns from the C function (PR is assumed to be the caller's);
  * delay slots: the branch condition / target / PR is captured BEFORE the slot
    instruction runs, then the slot runs, then the branch is taken (manual 8.x);
  * literal loads `mov.l/mov.w @(disp,PC)` are folded to constants from the ROM;
  * `braf`/`jmp` to an unknown register target inside the body goes through a
    generated switch over the body's instruction addresses.
"""
import argparse
import os
import struct
import sys

BASE = 0x8c010000

# ---------------------------------------------------------------------------
# decoding: (pattern, mnemonic).  pattern letters: n m (4-bit regs), i (imm),
# d (disp).  First match wins, so specific patterns come first.
PAT = [
    # 0000
    ("0000000000001001", "nop"), ("0000000000001011", "rts"), ("0000000000001000", "clrt"),
    ("0000000000011000", "sett"), ("0000000000101000", "clrmac"), ("0000000001001000", "clrs"),
    ("0000000001011000", "sets"), ("0000000000011001", "div0u"), ("0000000000011011", "sleep"),
    ("0000000000101011", "rte"), ("0000000000111000", "ldtlb"),
    ("0000nnnn00101001", "movt"),
    ("0000nnnn00000010", "stc_sr"), ("0000nnnn00010010", "stc_gbr"), ("0000nnnn00100010", "stc_vbr"),
    ("0000nnnn00001010", "sts_mach"), ("0000nnnn00011010", "sts_macl"), ("0000nnnn00101010", "sts_pr"),
    ("0000nnnn01011010", "sts_fpul"), ("0000nnnn01101010", "sts_fpscr"),
    ("0000mmmm00000011", "bsrf"), ("0000mmmm00100011", "braf"),
    ("0000nnnn10000011", "pref"), ("0000nnnn10010011", "ocbi"), ("0000nnnn10100011", "ocbp"),
    ("0000nnnn10110011", "ocbwb"), ("0000nnnn11000011", "movca"),
    ("0000nnnnmmmm0100", "movb_s0"), ("0000nnnnmmmm0101", "movw_s0"), ("0000nnnnmmmm0110", "movl_s0"),
    ("0000nnnnmmmm0111", "mull"),
    ("0000nnnnmmmm1100", "movb_l0"), ("0000nnnnmmmm1101", "movw_l0"), ("0000nnnnmmmm1110", "movl_l0"),
    ("0000nnnnmmmm1111", "macl"),
    # 0001
    ("0001nnnnmmmmdddd", "movl_sd"),
    # 0010
    ("0010nnnnmmmm0000", "movb_s"), ("0010nnnnmmmm0001", "movw_s"), ("0010nnnnmmmm0010", "movl_s"),
    ("0010nnnnmmmm0100", "movb_sm"), ("0010nnnnmmmm0101", "movw_sm"), ("0010nnnnmmmm0110", "movl_sm"),
    ("0010nnnnmmmm0111", "div0s"), ("0010nnnnmmmm1000", "tst"), ("0010nnnnmmmm1001", "and"),
    ("0010nnnnmmmm1010", "xor"), ("0010nnnnmmmm1011", "or"), ("0010nnnnmmmm1100", "cmpstr"),
    ("0010nnnnmmmm1101", "xtrct"), ("0010nnnnmmmm1110", "muluw"), ("0010nnnnmmmm1111", "mulsw"),
    # 0011
    ("0011nnnnmmmm0000", "cmpeq"), ("0011nnnnmmmm0010", "cmphs"), ("0011nnnnmmmm0011", "cmpge"),
    ("0011nnnnmmmm0100", "div1"), ("0011nnnnmmmm0101", "dmulu"), ("0011nnnnmmmm0110", "cmphi"),
    ("0011nnnnmmmm0111", "cmpgt"), ("0011nnnnmmmm1000", "sub"), ("0011nnnnmmmm1010", "subc"),
    ("0011nnnnmmmm1011", "subv"), ("0011nnnnmmmm1100", "add"), ("0011nnnnmmmm1101", "dmuls"),
    ("0011nnnnmmmm1110", "addc"), ("0011nnnnmmmm1111", "addv"),
    # 0100
    ("0100nnnn00000000", "shll"), ("0100nnnn00000001", "shlr"), ("0100nnnn00000010", "stsl_mach"),
    ("0100nnnn00000011", "stcl_sr"), ("0100nnnn00000100", "rotl"), ("0100nnnn00000101", "rotr"),
    ("0100mmmm00000110", "ldsl_mach"), ("0100mmmm00000111", "ldcl_sr"), ("0100nnnn00001000", "shll2"),
    ("0100nnnn00001001", "shlr2"), ("0100mmmm00001010", "lds_mach"), ("0100mmmm00001011", "jsr"),
    ("0100mmmm00001110", "ldc_sr"),
    ("0100nnnn00010000", "dt"), ("0100nnnn00010001", "cmppz"), ("0100nnnn00010010", "stsl_macl"),
    ("0100nnnn00010011", "stcl_gbr"), ("0100nnnn00010101", "cmppl"), ("0100mmmm00010110", "ldsl_macl"),
    ("0100mmmm00010111", "ldcl_gbr"), ("0100nnnn00011000", "shll8"), ("0100nnnn00011001", "shlr8"),
    ("0100mmmm00011010", "lds_macl"), ("0100nnnn00011011", "tas"), ("0100mmmm00011110", "ldc_gbr"),
    ("0100nnnn00100000", "shal"), ("0100nnnn00100001", "shar"), ("0100nnnn00100010", "stsl_pr"),
    ("0100nnnn00100011", "stcl_vbr"), ("0100nnnn00100100", "rotcl"), ("0100nnnn00100101", "rotcr"),
    ("0100mmmm00100110", "ldsl_pr"), ("0100mmmm00100111", "ldcl_vbr"), ("0100nnnn00101000", "shll16"),
    ("0100nnnn00101001", "shlr16"), ("0100mmmm00101010", "lds_pr"), ("0100mmmm00101011", "jmp"),
    ("0100mmmm00101110", "ldc_vbr"),
    ("0100nnnn01010010", "stsl_fpul"), ("0100mmmm01010110", "ldsl_fpul"), ("0100mmmm01011010", "lds_fpul"),
    ("0100nnnn01100010", "stsl_fpscr"), ("0100mmmm01100110", "ldsl_fpscr"), ("0100mmmm01101010", "lds_fpscr"),
    ("0100nnnnmmmm1100", "shad"), ("0100nnnnmmmm1101", "shld"), ("0100nnnnmmmm1111", "macw"),
    # 0101
    ("0101nnnnmmmmdddd", "movl_ld"),
    # 0110
    ("0110nnnnmmmm0000", "movb_l"), ("0110nnnnmmmm0001", "movw_l"), ("0110nnnnmmmm0010", "movl_l"),
    ("0110nnnnmmmm0011", "mov"), ("0110nnnnmmmm0100", "movb_lp"), ("0110nnnnmmmm0101", "movw_lp"),
    ("0110nnnnmmmm0110", "movl_lp"), ("0110nnnnmmmm0111", "not"), ("0110nnnnmmmm1000", "swapb"),
    ("0110nnnnmmmm1001", "swapw"), ("0110nnnnmmmm1010", "negc"), ("0110nnnnmmmm1011", "neg"),
    ("0110nnnnmmmm1100", "extub"), ("0110nnnnmmmm1101", "extuw"), ("0110nnnnmmmm1110", "extsb"),
    ("0110nnnnmmmm1111", "extsw"),
    # 0111
    ("0111nnnniiiiiiii", "addi"),
    # 1000
    ("10000000nnnndddd", "movb_s0d"), ("10000001nnnndddd", "movw_s0d"), ("10000100mmmmdddd", "movb_l0d"),
    ("10000101mmmmdddd", "movw_l0d"), ("10001000iiiiiiii", "cmpeqi"), ("10001001dddddddd", "bt"),
    ("10001011dddddddd", "bf"), ("10001101dddddddd", "bts"), ("10001111dddddddd", "bfs"),
    # 1001..1110
    ("1001nnnndddddddd", "movw_pc"), ("1010dddddddddddd", "bra"), ("1011dddddddddddd", "bsr"),
    ("11000000dddddddd", "movb_sg"), ("11000001dddddddd", "movw_sg"), ("11000010dddddddd", "movl_sg"),
    ("11000011iiiiiiii", "trapa"), ("11000100dddddddd", "movb_lg"), ("11000101dddddddd", "movw_lg"),
    ("11000110dddddddd", "movl_lg"), ("11000111dddddddd", "mova"), ("11001000iiiiiiii", "tsti"),
    ("11001001iiiiiiii", "andi"), ("11001010iiiiiiii", "xori"), ("11001011iiiiiiii", "ori"),
    ("11001100iiiiiiii", "tstb"), ("11001101iiiiiiii", "andb"), ("11001110iiiiiiii", "xorb"),
    ("11001111iiiiiiii", "orb"),
    ("1101nnnndddddddd", "movl_pc"), ("1110nnnniiiiiiii", "movi"),
    # 1111 FPU
    ("1111001111111101", "fschg"), ("1111101111111101", "frchg"),
    ("1111nn0111111101", "ftrv"), ("1111nnn011111101", "fsca"),
    ("1111mmm010111101", "fcnvds"), ("1111nnn010101101", "fcnvsd"),
    ("1111nnmm11101101", "fipr"),
    ("1111nnnn00001101", "fsts"), ("1111mmmm00011101", "flds"), ("1111nnnn00101101", "float"),
    ("1111mmmm00111101", "ftrc"), ("1111nnnn01001101", "fneg"), ("1111nnnn01011101", "fabs"),
    ("1111nnnn01101101", "fsqrt"), ("1111nnnn01111101", "fsrra"), ("1111nnnn10001101", "fldi0"),
    ("1111nnnn10011101", "fldi1"),
    ("1111nnnnmmmm0000", "fadd"), ("1111nnnnmmmm0001", "fsub"), ("1111nnnnmmmm0010", "fmul"),
    ("1111nnnnmmmm0011", "fdiv"), ("1111nnnnmmmm0100", "fcmpeq"), ("1111nnnnmmmm0101", "fcmpgt"),
    ("1111nnnnmmmm0110", "fmov_l0"), ("1111nnnnmmmm0111", "fmov_s0"), ("1111nnnnmmmm1000", "fmov_l"),
    ("1111nnnnmmmm1001", "fmov_lp"), ("1111nnnnmmmm1010", "fmov_s"), ("1111nnnnmmmm1011", "fmov_sm"),
    ("1111nnnnmmmm1100", "fmov"), ("1111nnnnmmmm1110", "fmac"),
]


def _compile():
    out = []
    for pat, name in PAT:
        mask = val = 0
        fields = {}
        for k, ch in enumerate(pat):
            bit = 15 - k
            if ch in "01":
                mask |= 1 << bit
                val |= int(ch) << bit
            else:
                fields.setdefault(ch, []).append(bit)
        out.append((mask, val, name, fields))
    return out


DEC = _compile()


def decode(op):
    for mask, val, name, fields in DEC:
        if op & mask == val:
            f = {}
            for ch, bits in fields.items():
                v = 0
                for b in bits:  # bits listed high to low
                    v = (v << 1) | ((op >> b) & 1)
                f[ch] = v
            return name, f
    return None, {}


def s8(v): return v - 0x100 if v & 0x80 else v
def s12(v): return v - 0x1000 if v & 0x800 else v


class Rom:
    def __init__(self, path):
        self.d = open(path, "rb").read()

    def inside(self, a):
        return BASE <= a < BASE + len(self.d)

    def u16(self, a): return struct.unpack_from("<H", self.d, a - BASE)[0]
    def u32(self, a): return struct.unpack_from("<I", self.d, a - BASE)[0]


DELAYED = {"bra", "bsr", "braf", "bsrf", "jmp", "jsr", "rts", "rte", "bts", "bfs"}
ENDS = {"bra", "braf", "jmp", "rts", "rte"}   # no fallthrough after the slot


def target(name, f, a):
    if name in ("bt", "bf", "bts", "bfs"):
        return a + 4 + s8(f["d"]) * 2
    if name in ("bra", "bsr"):
        return a + 4 + s12(f["d"]) * 2
    return None


# ---------------------------------------------------------------------------
# per-instruction C.  R(n) = c->r[n]; memory through RD8/RD16/RD32/WR*.
def R(n): return "c->r[%d]" % n


def sem(name, f, a, rom):
    n, m, i, d = f.get("n"), f.get("m"), f.get("i", 0), f.get("d", 0)
    Rn, Rm = (R(n) if n is not None else None), (R(m) if m is not None else None)
    T = "c->t"
    x = {
        "nop": "", "clrt": "c->t = 0;", "sett": "c->t = 1;", "clrmac": "c->mach = c->macl = 0;",
        "clrs": "c->s = 0;", "sets": "c->s = 1;",
        "div0u": "c->m = c->q = c->t = 0;",
        "movt": f"{Rn} = c->t;",
        "stc_sr": f"{Rn} = sh4_get_sr(c);", "stc_gbr": f"{Rn} = c->gbr;", "stc_vbr": f"{Rn} = c->vbr;",
        "sts_mach": f"{Rn} = c->mach;", "sts_macl": f"{Rn} = c->macl;", "sts_pr": f"{Rn} = c->pr;",
        "sts_fpul": f"{Rn} = c->fpul;", "sts_fpscr": f"{Rn} = c->fpscr;",
        "pref": f"sh4_pref(c, {Rn});", "ocbi": "", "ocbp": "", "ocbwb": "",
        "movca": f"WR32(c, {Rn}, c->r[0]);",
        "movb_s0": f"WR8(c, {Rn} + c->r[0], {Rm});", "movw_s0": f"WR16(c, {Rn} + c->r[0], {Rm});",
        "movl_s0": f"WR32(c, {Rn} + c->r[0], {Rm});",
        "mull": f"c->macl = {Rn} * {Rm};",
        "movb_l0": f"{Rn} = (int32_t)(int8_t)RD8(c, {Rm} + c->r[0]);",
        "movw_l0": f"{Rn} = (int32_t)(int16_t)RD16(c, {Rm} + c->r[0]);",
        "movl_l0": f"{Rn} = RD32(c, {Rm} + c->r[0]);",
        "macl": f"sh4_macl(c, {n}, {m});",
        "movl_sd": f"WR32(c, {Rn} + {d * 4}, {Rm});",
        "movb_s": f"WR8(c, {Rn}, {Rm});", "movw_s": f"WR16(c, {Rn}, {Rm});", "movl_s": f"WR32(c, {Rn}, {Rm});",
        "movb_sm": f"{{ uint32_t v = {Rm}; {Rn} -= 1; WR8(c, {Rn}, v); }}",
        "movw_sm": f"{{ uint32_t v = {Rm}; {Rn} -= 2; WR16(c, {Rn}, v); }}",
        "movl_sm": f"{{ uint32_t v = {Rm}; {Rn} -= 4; WR32(c, {Rn}, v); }}",
        "div0s": f"c->q = {Rn} >> 31; c->m = {Rm} >> 31; c->t = c->q ^ c->m;",
        "tst": f"c->t = ({Rn} & {Rm}) == 0;", "and": f"{Rn} &= {Rm};", "xor": f"{Rn} ^= {Rm};",
        "or": f"{Rn} |= {Rm};", "cmpstr": f"c->t = sh4_cmpstr({Rn}, {Rm});",
        "xtrct": f"{Rn} = ({Rn} >> 16) | ({Rm} << 16);",
        "muluw": f"c->macl = (uint32_t)(uint16_t){Rn} * (uint32_t)(uint16_t){Rm};",
        "mulsw": f"c->macl = (uint32_t)((int32_t)(int16_t){Rn} * (int32_t)(int16_t){Rm});",
        "cmpeq": f"c->t = {Rn} == {Rm};", "cmphs": f"c->t = {Rn} >= {Rm};",
        "cmpge": f"c->t = (int32_t){Rn} >= (int32_t){Rm};", "div1": f"sh4_div1(c, {n}, {m});",
        "dmulu": f"{{ uint64_t p = (uint64_t){Rn} * {Rm}; c->mach = p >> 32; c->macl = (uint32_t)p; }}",
        "dmuls": f"{{ int64_t p = (int64_t)(int32_t){Rn} * (int32_t){Rm}; c->mach = (uint32_t)((uint64_t)p >> 32); c->macl = (uint32_t)p; }}",
        "cmphi": f"c->t = {Rn} > {Rm};", "cmpgt": f"c->t = (int32_t){Rn} > (int32_t){Rm};",
        "sub": f"{Rn} -= {Rm};", "add": f"{Rn} += {Rm};",
        "subc": f"{{ uint64_t r = (uint64_t){Rn} - {Rm} - c->t; c->t = (r >> 32) & 1; {Rn} = (uint32_t)r; }}",
        "addc": f"{{ uint64_t r = (uint64_t){Rn} + {Rm} + c->t; c->t = (uint32_t)(r >> 32); {Rn} = (uint32_t)r; }}",
        "subv": f"{{ int64_t r = (int64_t)(int32_t){Rn} - (int32_t){Rm}; c->t = r != (int32_t)r; {Rn} = (uint32_t)r; }}",
        "addv": f"{{ int64_t r = (int64_t)(int32_t){Rn} + (int32_t){Rm}; c->t = r != (int32_t)r; {Rn} = (uint32_t)r; }}",
        "shll": f"c->t = {Rn} >> 31; {Rn} <<= 1;", "shal": f"c->t = {Rn} >> 31; {Rn} <<= 1;",
        "shlr": f"c->t = {Rn} & 1; {Rn} >>= 1;",
        "shar": f"c->t = {Rn} & 1; {Rn} = (uint32_t)((int32_t){Rn} >> 1);",
        "rotl": f"c->t = {Rn} >> 31; {Rn} = ({Rn} << 1) | c->t;",
        "rotr": f"c->t = {Rn} & 1; {Rn} = ({Rn} >> 1) | (c->t << 31);",
        "rotcl": f"{{ uint32_t o = {Rn} >> 31; {Rn} = ({Rn} << 1) | c->t; c->t = o; }}",
        "rotcr": f"{{ uint32_t o = {Rn} & 1; {Rn} = ({Rn} >> 1) | (c->t << 31); c->t = o; }}",
        "shll2": f"{Rn} <<= 2;", "shlr2": f"{Rn} >>= 2;", "shll8": f"{Rn} <<= 8;", "shlr8": f"{Rn} >>= 8;",
        "shll16": f"{Rn} <<= 16;", "shlr16": f"{Rn} >>= 16;",
        "dt": f"{Rn} -= 1; c->t = {Rn} == 0;",
        "cmppz": f"c->t = (int32_t){Rn} >= 0;", "cmppl": f"c->t = (int32_t){Rn} > 0;",
        "tas": f"{{ uint8_t b = RD8(c, {Rn}); c->t = b == 0; WR8(c, {Rn}, b | 0x80); }}",
        "stsl_mach": f"{Rn} -= 4; WR32(c, {Rn}, c->mach);", "stsl_macl": f"{Rn} -= 4; WR32(c, {Rn}, c->macl);",
        "stsl_pr": f"{Rn} -= 4; WR32(c, {Rn}, c->pr);", "stsl_fpul": f"{Rn} -= 4; WR32(c, {Rn}, c->fpul);",
        "stsl_fpscr": f"{Rn} -= 4; WR32(c, {Rn}, c->fpscr);",
        "stcl_sr": f"{Rn} -= 4; WR32(c, {Rn}, sh4_get_sr(c));", "stcl_gbr": f"{Rn} -= 4; WR32(c, {Rn}, c->gbr);",
        "stcl_vbr": f"{Rn} -= 4; WR32(c, {Rn}, c->vbr);",
        "ldsl_mach": f"c->mach = RD32(c, {Rm}); {Rm} += 4;", "ldsl_macl": f"c->macl = RD32(c, {Rm}); {Rm} += 4;",
        "ldsl_pr": f"c->pr = RD32(c, {Rm}); {Rm} += 4;", "ldsl_fpul": f"c->fpul = RD32(c, {Rm}); {Rm} += 4;",
        "ldsl_fpscr": f"sh4_set_fpscr(c, RD32(c, {Rm})); {Rm} += 4;",
        "ldcl_sr": f"sh4_set_sr(c, RD32(c, {Rm})); {Rm} += 4;", "ldcl_gbr": f"c->gbr = RD32(c, {Rm}); {Rm} += 4;",
        "ldcl_vbr": f"c->vbr = RD32(c, {Rm}); {Rm} += 4;",
        "lds_mach": f"c->mach = {Rm};", "lds_macl": f"c->macl = {Rm};", "lds_pr": f"c->pr = {Rm};",
        "lds_fpul": f"c->fpul = {Rm};", "lds_fpscr": f"sh4_set_fpscr(c, {Rm});",
        "ldc_sr": f"sh4_set_sr(c, {Rm});", "ldc_gbr": f"c->gbr = {Rm};", "ldc_vbr": f"c->vbr = {Rm};",
        "shad": f"{Rn} = sh4_shad({Rn}, {Rm});", "shld": f"{Rn} = sh4_shld({Rn}, {Rm});",
        "macw": f"sh4_macw(c, {n}, {m});",
        "movl_ld": f"{Rn} = RD32(c, {Rm} + {d * 4});",
        "movb_l": f"{Rn} = (int32_t)(int8_t)RD8(c, {Rm});", "movw_l": f"{Rn} = (int32_t)(int16_t)RD16(c, {Rm});",
        "movl_l": f"{Rn} = RD32(c, {Rm});", "mov": f"{Rn} = {Rm};",
        "movb_lp": f"{{ uint32_t v = (int32_t)(int8_t)RD8(c, {Rm}); if ({n} != {m}) {Rm} += 1; {Rn} = v; }}",
        "movw_lp": f"{{ uint32_t v = (int32_t)(int16_t)RD16(c, {Rm}); if ({n} != {m}) {Rm} += 2; {Rn} = v; }}",
        "movl_lp": f"{{ uint32_t v = RD32(c, {Rm}); if ({n} != {m}) {Rm} += 4; {Rn} = v; }}",
        "not": f"{Rn} = ~{Rm};", "swapb": f"{Rn} = ({Rm} & 0xffff0000u) | (({Rm} & 0xff) << 8) | (({Rm} >> 8) & 0xff);",
        "swapw": f"{Rn} = ({Rm} << 16) | ({Rm} >> 16);",
        "negc": f"{{ uint64_t r = (uint64_t)0 - {Rm} - c->t; c->t = (r >> 32) & 1; {Rn} = (uint32_t)r; }}",
        "neg": f"{Rn} = 0u - {Rm};", "extub": f"{Rn} = (uint8_t){Rm};", "extuw": f"{Rn} = (uint16_t){Rm};",
        "extsb": f"{Rn} = (uint32_t)(int32_t)(int8_t){Rm};", "extsw": f"{Rn} = (uint32_t)(int32_t)(int16_t){Rm};",
        "addi": f"{Rn} += (uint32_t){s8(i) if i is not None else 0};",
        "movb_s0d": f"WR8(c, {Rn} + {d}, c->r[0]);", "movw_s0d": f"WR16(c, {Rn} + {d * 2 if d is not None else 0}, c->r[0]);",
        "movb_l0d": f"c->r[0] = (int32_t)(int8_t)RD8(c, {Rm} + {d});",
        "movw_l0d": f"c->r[0] = (int32_t)(int16_t)RD16(c, {Rm} + {d * 2 if d is not None else 0});",
        "cmpeqi": f"c->t = c->r[0] == (uint32_t){s8(i) if i is not None else 0};",
        "movb_sg": f"WR8(c, c->gbr + {d}, c->r[0]);", "movw_sg": f"WR16(c, c->gbr + {(d or 0) * 2}, c->r[0]);",
        "movl_sg": f"WR32(c, c->gbr + {(d or 0) * 4}, c->r[0]);",
        "movb_lg": f"c->r[0] = (int32_t)(int8_t)RD8(c, c->gbr + {d});",
        "movw_lg": f"c->r[0] = (int32_t)(int16_t)RD16(c, c->gbr + {(d or 0) * 2});",
        "movl_lg": f"c->r[0] = RD32(c, c->gbr + {(d or 0) * 4});",
        "tsti": f"c->t = (c->r[0] & {i}u) == 0;", "andi": f"c->r[0] &= {i}u;", "xori": f"c->r[0] ^= {i}u;",
        "ori": f"c->r[0] |= {i}u;",
        "tstb": f"c->t = (RD8(c, c->gbr + c->r[0]) & {i}u) == 0;",
        "andb": f"WR8(c, c->gbr + c->r[0], RD8(c, c->gbr + c->r[0]) & {i}u);",
        "xorb": f"WR8(c, c->gbr + c->r[0], RD8(c, c->gbr + c->r[0]) ^ {i}u);",
        "orb": f"WR8(c, c->gbr + c->r[0], RD8(c, c->gbr + c->r[0]) | {i}u);",
        "movi": f"{Rn} = (uint32_t){s8(i) if i is not None else 0};",
        # FPU -- all through helpers that honour FPSCR.PR/SZ at run time
        "fschg": "sh4_set_fpscr(c, c->fpscr ^ 0x00100000u);", "frchg": "sh4_set_fpscr(c, c->fpscr ^ 0x00200000u);",
        "fsts": f"c->fr[{n}] = c->fpul;", "flds": f"c->fpul = c->fr[{m}];",
        "float": f"sh4_float(c, {n});", "ftrc": f"sh4_ftrc(c, {m});",
        "fneg": f"sh4_fneg(c, {n});", "fabs": f"sh4_fabs(c, {n});", "fsqrt": f"sh4_fsqrt(c, {n});",
        "fsrra": f"sh4_fsrra(c, {n});", "fldi0": f"c->fr[{n}] = 0x00000000u;", "fldi1": f"c->fr[{n}] = 0x3f800000u;",
        "fadd": f"sh4_farith(c, 0, {n}, {m});", "fsub": f"sh4_farith(c, 1, {n}, {m});",
        "fmul": f"sh4_farith(c, 2, {n}, {m});", "fdiv": f"sh4_farith(c, 3, {n}, {m});",
        "fcmpeq": f"sh4_fcmp(c, 0, {n}, {m});", "fcmpgt": f"sh4_fcmp(c, 1, {n}, {m});",
        "fmac": f"sh4_fmac(c, {n}, {m});",
        "fmov": f"sh4_fmov_rr(c, {n}, {m});",
        "fmov_l": f"sh4_fmov_load(c, {n}, {Rm});",
        "fmov_l0": f"sh4_fmov_load(c, {n}, {Rm} + c->r[0]);",
        "fmov_lp": f"{{ uint32_t ad = {Rm}; {Rm} += sh4_fsz(c); sh4_fmov_load(c, {n}, ad); }}",
        "fmov_s": f"sh4_fmov_store(c, {Rn}, {m});",
        "fmov_s0": f"sh4_fmov_store(c, {Rn} + c->r[0], {m});",
        "fmov_sm": f"{{ {Rn} -= sh4_fsz(c); sh4_fmov_store(c, {Rn}, {m}); }}",
    }
    if name in x:
        return x[name]
    if name == "fsca":
        return f"sh4_fsca(c, {n * 2});"
    if name == "fcnvds":
        return f"sh4_fcnvds(c, {m * 2});"
    if name == "fcnvsd":
        return f"sh4_fcnvsd(c, {n * 2});"
    if name == "fipr":
        return f"sh4_fipr(c, {n * 4}, {m * 4});"
    if name == "ftrv":
        return f"sh4_ftrv(c, {n * 4});"
    if name == "movw_pc":
        ad = a + 4 + d * 2
        v = rom.u16(ad) if rom.inside(ad) else None
        if v is None:
            return f"{Rn} = (uint32_t)(int32_t)(int16_t)RD16(c, 0x{ad:08x}u);"
        return f"{Rn} = 0x{(v - 0x10000 if v & 0x8000 else v) & 0xffffffff:08x}u;   /* @{ad:08x} */"
    if name == "movl_pc":
        ad = (a & ~3) + 4 + d * 4
        v = rom.u32(ad) if rom.inside(ad) else None
        if v is None:
            return f"{Rn} = RD32(c, 0x{ad:08x}u);"
        return f"{Rn} = 0x{v:08x}u;   /* @{ad:08x} */"
    if name == "mova":
        return f"c->r[0] = 0x{(a & ~3) + 4 + d * 4:08x}u;"
    return None


# ---------------------------------------------------------------------------
class Func:
    def __init__(self, entry):
        self.entry = entry
        self.insns = {}        # addr -> (name, f)
        self.labels = set()
        self.calls = set()     # static call targets
        self.tails = set()     # tail-call targets (bra to another entry)
        self.indirect = False
        self.problems = []
        self.jtables = []


def explore(rom, entry, known_entries):
    fn = Func(entry)
    work = [entry]
    fn.labels.add(entry)
    consts = {}
    tables = {}
    tables16 = {}
    movas = {}
    while work:
        a = work.pop()
        while True:
            if a in fn.insns or not rom.inside(a):
                break
            op = rom.u16(a)
            name, f = decode(op)
            if name is None:
                fn.problems.append(f"undecodable {op:04x} at {a:08x}")
                fn.insns[a] = ("bad", {"op": op})
                break
            fn.insns[a] = (name, f)
            # constant tracking for jsr @rn targets (straight-line only)
            tbl_hit = None
            tbl16_hit = None
            if name == "movl_l0" and f["m"] in consts:
                tbl_hit = (f["n"], consts[f["m"]])
            # (1216) -O0 switch: mova T,r0 ; mov.w @(r0,rX),rN ; braf rN
            if name == "movw_l0" and 0 in movas:
                tbl16_hit = (f["n"], movas[0])
            if name == "movl_pc":
                ad = (a & ~3) + 4 + f["d"] * 4
                if rom.inside(ad):
                    consts[f["n"]] = rom.u32(ad)
                    if rom.u32(ad) in known_entries and rom.u32(ad) != entry:
                        fn.calls.add(rom.u32(ad))   # over-approximation: a literal entry may be called
            elif "n" in f and name not in ("movb_s", "movw_s", "movl_s", "movl_sd", "movb_s0", "movw_s0",
                                            "movl_s0", "fmov_s", "fmov_s0", "tst", "cmpeq", "cmphs", "cmpge",
                                            "cmphi", "cmpgt", "cmpstr"):
                consts.pop(f["n"], None)
                tables.pop(f["n"], None)
                tables16.pop(f["n"], None)
            if name == "mova":
                movas[0] = (a & ~3) + 4 + f["d"] * 4
            elif "n" in f and f["n"] == 0 or name in ("movl_pc", "movw_pc") and f.get("n") == 0:
                movas.pop(0, None)
            if tbl_hit:
                tables[tbl_hit[0]] = tbl_hit[1]
            if tbl16_hit:
                tables16[tbl16_hit[0]] = tbl16_hit[1]
            if name == "braf" and f["m"] in tables16:
                base = tables16[f["m"]]
                for k in range(256):
                    ad = base + 2 * k
                    if not rom.inside(ad):
                        break
                    e = rom.u16(ad); e = e - 0x10000 if e & 0x8000 else e
                    v = a + 4 + e
                    if v & 1 or not (entry - 0x2000 <= v <= entry + 0x4000) or not rom.inside(v) or decode(rom.u16(v))[0] is None:
                        break
                    if v not in fn.labels:
                        fn.labels.add(v)
                        work.append(v)
                fn.jtables.append(base)
            if name == "jmp" and f["m"] in tables:
                # jump table: code addresses near this function, read until one is not
                base = tables[f["m"]]
                for k in range(512):
                    ad = base + 4 * k
                    if not rom.inside(ad):
                        break
                    v = rom.u32(ad)
                    if v & 1 or not (entry - 0x2000 <= v <= entry + 0x4000) or not rom.inside(v):
                        break
                    if v not in fn.labels:
                        fn.labels.add(v)
                        work.append(v)
                fn.jtables.append(base)
            if name in ("bt", "bf", "bts", "bfs"):
                t = target(name, f, a)
                fn.labels.add(t)
                work.append(t)
            if name in ("bra",):
                t = target(name, f, a)
                if t in known_entries and t != entry:
                    fn.tails.add(t)
                else:
                    fn.labels.add(t)
                    work.append(t)
            if name == "bsr":
                fn.calls.add(target(name, f, a))
            if name in ("jsr", "jmp") and f["m"] in consts:
                (fn.calls if name == "jsr" else fn.tails).add(consts[f["m"]])
            if name in ("jmp", "braf", "bsrf") and not (name == "jmp" and f["m"] in consts):
                if name != "bsrf":
                    fn.indirect = True
            if name in DELAYED:
                slot = a + 2
                if slot not in fn.insns and rom.inside(slot):
                    sop = rom.u16(slot)
                    sname, sf = decode(sop)
                    fn.insns[slot] = (sname or "bad", sf if sname else {"op": sop})
                    if sname in DELAYED:
                        fn.problems.append(f"branch in delay slot at {slot:08x}")
                if name in ENDS:
                    break
                a += 4
                consts.clear()
                tables.clear()
                tables16.clear()
                movas.clear()
                continue
            if name in ("bt", "bf"):
                consts.clear()
            a += 2
    return fn


def emit_fn(rom, fn, out):
    order = sorted(fn.insns)
    slots = set()
    for a in order:
        if fn.insns[a][0] in DELAYED:
            slots.add(a + 2)
    out.append(f"void f_{fn.entry:08x}(SH4 *c)\n{{")
    out.append("    uint32_t tgt = 0, cond = 0; (void)tgt; (void)cond;")
    if fn.entry != order[0]:
        out.append(f"    goto L_{fn.entry:08x};")
    prev_end = True
    prev = None
    for a in order:
        name, f = fn.insns[a]
        if prev is not None and a != prev + 2 and not prev_end:
            out.append(f"    goto L_{prev + 2:08x};   /* fallthrough gap */")
        is_slot = a in slots
        if is_slot and a not in fn.labels:
            prev = a
            prev_end = True   # slot code is emitted with its branch
            continue
        out.append(f"L_{a:08x}:")
        if name == "bad":
            out.append(f"    sh4_unimpl(c, 0x{a:08x}u, 0x{f['op']:04x}u);")
            prev, prev_end = a, True
            continue
        if name in DELAYED:
            sname, sf = fn.insns.get(a + 2, ("bad", {"op": 0}))
            if sname == "bad" or sname is None:
                slot_c = f"sh4_unimpl(c, 0x{a + 2:08x}u, 0);"
            else:
                slot_c = sem(sname, sf, a + 2, rom)
                if slot_c is None:
                    slot_c = f"sh4_unimpl(c, 0x{a + 2:08x}u, 0x{rom.u16(a + 2):04x}u);   /* {sname} */"
            t = target(name, f, a)
            if name in ("bts", "bfs"):
                want = "1" if name == "bts" else "0"
                out.append(f"    cond = c->t; {slot_c}")
                out.append(f"    if (cond == {want}) goto L_{t:08x};")
                prev_end = False
                prev = a + 2
                out.append(f"    goto L_{a + 4:08x};" if (a + 4) in fn.insns else "    return;")
                prev_end = True
                continue
            if name == "bra":
                out.append(f"    {slot_c}")
                if t in fn.tails:
                    out.append(f"    sh4_call(c, 0x{t:08x}u); return;   /* tail */")
                else:
                    out.append(f"    goto L_{t:08x};")
            elif name == "bsr":
                out.append(f"    c->pr = 0x{a + 4:08x}u; {slot_c}")
                out.append(f"    sh4_call(c, 0x{t:08x}u);")
                if (a + 4) in fn.insns:
                    out.append(f"    goto L_{a + 4:08x};")
            elif name == "jsr":
                out.append(f"    tgt = {R(f['m'])}; c->pr = 0x{a + 4:08x}u; {slot_c}")
                out.append("    sh4_call(c, tgt);")
                if (a + 4) in fn.insns:
                    out.append(f"    goto L_{a + 4:08x};")
            elif name == "bsrf":
                out.append(f"    tgt = 0x{a + 4:08x}u + {R(f['m'])}; c->pr = 0x{a + 4:08x}u; {slot_c}")
                out.append("    sh4_call(c, tgt);")
                if (a + 4) in fn.insns:
                    out.append(f"    goto L_{a + 4:08x};")
            elif name == "rts":
                out.append(f"    {slot_c}")
                out.append("    return;")
            elif name == "rte":
                out.append(f"    sh4_unimpl(c, 0x{a:08x}u, 0x002b);")
            elif name == "jmp":
                out.append(f"    tgt = {R(f['m'])}; {slot_c}")
                out.append("    goto dyn;")
            elif name == "braf":
                out.append(f"    tgt = 0x{a + 4:08x}u + {R(f['m'])}; {slot_c}")
                out.append("    goto dyn;")
            prev, prev_end = a + 2, True
            continue
        s = "" if name in ("bt", "bf") else sem(name, f, a, rom)
        if s is None:
            s = f"sh4_unimpl(c, 0x{a:08x}u, 0x{rom.u16(a):04x}u);   /* {name} */"
        out.append(f"    {s}" if s else "    ;")
        if name in ("bt", "bf"):
            t = target(name, f, a)
            out.append(f"    if (c->t == {1 if name == 'bt' else 0}) goto L_{t:08x};")
        prev, prev_end = a, False
    if not prev_end:
        nxt = prev + 2
        out.append(f"    sh4_call(c, 0x{nxt:08x}u); return;   /* falls into the next function */")
    # dynamic jumps: a local label, else a tail call
    out.append("dyn:")
    if fn.indirect:
        out.append("    switch (tgt) {")
        for a in order:
            if a not in slots or a in fn.labels:
                out.append(f"    case 0x{a:08x}u: goto L_{a:08x};")
        out.append("    default: break;")
        out.append("    }")
    out.append("    sh4_call(c, tgt); return;")
    out.append("}\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rom", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--entries-file", help="known function entries (hex per line), for tail calls")
    ap.add_argument("--extra", action="append", help="additional entry file(s), '#' comments")
    ap.add_argument("--stop", nargs="*", default=[], help="do not translate these (runtime hooks)")
    ap.add_argument("--max", type=int, default=400)
    ap.add_argument("entries", nargs="+")
    a = ap.parse_args()
    rom = Rom(a.rom)
    known = set()
    for path in [a.entries_file] + (a.extra or []):
        if not path:
            continue
        for ln in open(path):
            ln = ln.split("#")[0].strip()
            if ln:
                known.add(int(ln, 16))
    stop = {int(x, 16) for x in a.stop}
    todo = [int(x, 16) for x in a.entries]
    known |= set(todo)
    done = {}
    while todo and len(done) < a.max:
        e = todo.pop(0)
        if e in done or e in stop or not rom.inside(e):
            continue
        fn = explore(rom, e, known)
        done[e] = fn
        for t in sorted(fn.calls | fn.tails):
            if t not in done and t not in stop:
                known.add(t)
                todo.append(t)
    out = ["/* generated by recomp/sh4rec.py -- do not edit */", '#include "sh4rt.h"', ""]
    for e in sorted(done):
        out.append(f"void f_{e:08x}(SH4 *c);")
    out.append("")
    for e in sorted(done):
        emit_fn(rom, done[e], out)
    out.append("const SH4Func sh4_funcs[] = {")
    for e in sorted(done):
        out.append(f"    {{ 0x{e:08x}u, f_{e:08x} }},")
    out.append("};")
    out.append(f"const int sh4_nfuncs = {len(done)};")
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    open(a.out, "w").write("\n".join(out) + "\n")
    probs = [(e, p) for e, fn in done.items() for p in fn.problems]
    ext = sorted({t for fn in done.values() for t in fn.calls | fn.tails} - set(done))
    print(f"[sh4rec] {len(done)} Funktionen, {sum(len(f.insns) for f in done.values())} Befehle -> {a.out}")
    if ext:
        print("[sh4rec] nicht uebersetzt (Haken noetig): " + " ".join(f"{t:08x}" for t in ext))
    for e, p in probs[:20]:
        print(f"[sh4rec] {e:08x}: {p}")
    if todo:
        print(f"[sh4rec] --max erreicht, {len(todo)} offen")


if __name__ == "__main__":
    main()
