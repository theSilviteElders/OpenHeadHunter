#!/usr/bin/env python3
"""
sh4_lift.py -- lift a range of Headhunter's -O0 SH-4 code into readable
pseudo-C with tracked expressions.  (908)

Why: Ghidra mis-decompiles the FPU code of this binary (it cannot decide the
FPSCR SZ/PR mode and emits CONCAT44/SUB84 noise for every float).  The game
code, however, is compiled without optimisation and in single precision:
every value takes a round trip through a stack slot, constants come from
`mova`/`mov.w`/`mov.l @(disp,PC)`, and r0 is the index register.  A small
symbolic tracker over the existing disassembler output is enough to turn
that back into statements like

    rec->[0x18] = (S[0x158] - 0.25)

Usage:
    sh4_lift.py <rom> <start_hex> <end_hex> [--name 0x258=rec ...]
                [--names-file F]

`--name OFF=NAME` names a stack slot (r15+OFF).  A slot that holds a
pointer is printed as NAME, and loads through it as NAME[0xOFF].  Globals
(0x8c......) are printed as G_8cxxxxxx unless named in a names file
("0x8c2e1584 bike.speed" per line).

Limits, deliberately: no data-flow across branches (register expressions
are reset at every label), delay slots are assumed to be `nop` (the -O0
code here uses them so), and anything not understood is emitted verbatim
as a comment so nothing is silently dropped.
"""
import re
import struct
import subprocess
import sys
import os

HERE = os.path.dirname(os.path.abspath(__file__))
BASE = 0x8c010000


def split_ops(ops):
    """Split operands on top-level commas only: '@(r0,r15),fr2' -> 2 parts."""
    out, depth, cur = [], 0, ""
    for ch in ops:
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur.strip()); cur = ""
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def fmt_f(v):
    if v == int(v) and abs(v) < 1e7:
        return "%.1f" % v
    return "%.7g" % v


class Lifter:
    def __init__(self, rom_path, names, gnames):
        self.rom = open(rom_path, "rb").read()
        self.names = names            # stack slot -> name
        self.gnames = gnames          # global addr -> name
        self.reset()
        self.out = []
        self.sp = 0       # pushes since the frame was set up (stack args)

    def reset(self):
        self.r = {}       # int regs  'rN' -> expr string
        self.f = {}       # float regs 'frN' -> expr string
        self.const = {}   # 'rN' -> int value when known
        self.mova = None  # address in r0 from mova
        self.T = "T"
        self.fpul = "fpul"

    # ---- helpers -------------------------------------------------------
    def f32(self, addr):
        o = addr - BASE
        if 0 <= o <= len(self.rom) - 4:
            return struct.unpack_from("<f", self.rom, o)[0]
        return None

    def gname(self, v):
        if v in self.gnames:
            return self.gnames[v]
        # A global inside the image carries its load-time value; show it as a
        # float when that looks like one (data written at runtime is
        # usually 0 here, so the annotation is a hint, not a fact).
        f = self.f32(v)
        if f is not None and f != 0.0 and 1e-6 < abs(f) < 1e7:
            return "G_%08x{%s}" % (v, fmt_f(f))
        return "G_%08x" % v

    def R(self, n):
        return self.r.get(n, n)

    def F(self, n):
        return self.f.get(n, n)

    def setr(self, n, expr, const=None):
        self.r[n] = expr
        if const is None:
            self.const.pop(n, None)
        else:
            self.const[n] = const
        if n == "r0":
            self.mova = None

    def addr_expr(self, base, off):
        """Expression for memory at base-register + offset."""
        if base == "r15":
            off += self.sp            # @(d,r15) after a push = the frame's slot d-4
            if off in self.names:
                return self.names[off]
            return "S[0x%x]" % off
        b = self.R(base)
        if base in self.const and self.const[base] >= 0x8c000000:
            return self.gname(self.const[base] + off)
        if off == 0:
            return "*(%s)" % b
        return "%s[0x%x]" % (b, off)

    def emit(self, addr, s):
        self.out.append("%s  %s" % (addr, s))

    # ---- one instruction ------------------------------------------------
    def step(self, addr, mn, ops, lit):
        o = split_ops(ops)

        def regoff(op):  # @(disp,rN) / @(r0,rN) / @rN
            m = re.match(r"@\((-?\d+|0x[0-9a-f]+),(r\d+)\)", op)
            if m:
                return m.group(2), int(m.group(1), 0)
            m = re.match(r"@\(r0,(r\d+)\)", op)
            if m:
                if "r0" in self.const:
                    return m.group(1), self.const["r0"]
                return m.group(1), None
            m = re.match(r"@(r\d+)$", op)
            if m:
                return m.group(1), 0
            return None, None

        if mn == "nop":
            return
        if mn == "mova":
            self.mova = int(o[0], 16)
            self.r["r0"] = "&0x%x" % self.mova
            self.const.pop("r0", None)
            return
        if mn in ("mov.w", "mov.l") and lit is not None and o[0].startswith("0x"):
            v = lit
            if mn == "mov.w" and v >= 0x8000 and v < 0x10000:
                v -= 0x10000
            self.setr(o[1], ("0x%x" % v) if v >= 0x8c000000 else str(v), v)
            return
        if mn == "mov" and o[0].startswith("#"):
            v = int(o[0][1:])
            self.setr(o[1], str(v), v)
            return
        if mn == "mov" and o[0].startswith("r"):
            self.r[o[1]] = self.R(o[0])
            if o[0] in self.const:
                self.const[o[1]] = self.const[o[0]]
            else:
                self.const.pop(o[1], None)
            return
        if mn == "add" and o[1] == "r15" and o[0].startswith("#"):
            k = int(o[0][1:])
            self.sp = 0 if k < 0 else min(0, self.sp + k)   # frame setup / arg cleanup
            return
        if mn == "add" and o[0].startswith("#"):
            v = int(o[0][1:])
            if o[1] in self.const:
                self.setr(o[1], str(self.const[o[1]] + v), self.const[o[1]] + v)
            else:
                self.setr(o[1], "(%s + %d)" % (self.R(o[1]), v))
            return
        if mn in ("add", "sub", "and", "or", "xor") and o[0].startswith("r"):
            sym = {"add": "+", "sub": "-", "and": "&", "or": "|", "xor": "^"}[mn]
            if o[0] in self.const and o[1] in self.const and mn == "add":
                v = self.const[o[0]] + self.const[o[1]]
                self.setr(o[1], str(v), v)
            elif mn == "add" and o[0] == "r15" and o[1] in self.const:
                off = self.const[o[1]]
                self.setr(o[1], "&" + self.addr_expr("r15", off))
            elif mn == "add" and o[1] == "r15":
                pass
            else:
                self.setr(o[1], "(%s %s %s)" % (self.R(o[1]), sym, self.R(o[0])))
            return
        if mn in ("shll", "shll2", "shll8", "shll16", "shar", "shlr", "shlr2"):
            k = {"shll": "<<1", "shll2": "<<2", "shll8": "<<8", "shll16": "<<16",
                 "shar": ">>1", "shlr": ">>>1", "shlr2": ">>>2"}[mn]
            self.setr(o[0], "(%s %s)" % (self.R(o[0]), k))
            return
        if mn in ("extu.b", "extu.w", "exts.b", "exts.w"):
            self.setr(o[1], self.R(o[0]))
            return
        if mn in ("mul.l", "mulu.w", "muls.w"):
            self.macl = "(%s * %s)" % (self.R(o[0]), self.R(o[1]))
            return
        if mn == "sts" and o[0] == "macl":
            self.setr(o[1], getattr(self, "macl", "macl"))
            return
        if mn == "sts" and o[0] == "fpul":
            self.setr(o[1], self.fpul)
            return
        if mn == "lds" and o[1] == "fpul":
            self.fpul = self.R(o[0])
            self.fpul_bits = self.const.get(o[0])
            return
        if mn == "fsts":
            b = getattr(self, "fpul_bits", None)
            if b is not None:
                self.f[o[1]] = fmt_f(struct.unpack("<f", struct.pack("<I", b & 0xffffffff))[0])
            else:
                self.f[o[1]] = self.fpul
            return
        if mn == "float":
            self.f[o[1]] = "(float)%s" % self.fpul
            return
        if mn == "ftrc":
            self.fpul = "(int)%s" % self.F(o[0])
            return
        if mn in ("fldi0", "fldi1"):
            self.f[o[0]] = "0.0" if mn == "fldi0" else "1.0"
            return
        if mn == "fmov" and o[0].startswith("fr") and o[1].startswith("fr"):
            self.f[o[1]] = self.F(o[0])
            return
        if mn == "fmov" and o[1].startswith("fr"):          # load
            if o[0] == "@r0" and self.mova is not None:
                v = self.f32(self.mova)
                self.f[o[1]] = fmt_f(v) if v is not None else "*(float*)0x%x" % self.mova
                return
            base, off = regoff(o[0])
            if base is not None and off is not None:
                self.f[o[1]] = self.addr_expr(base, off)
                return
            if base is not None:
                self.f[o[1]] = "F[%s + %s]" % (self.R(base), self.R("r0"))
                return
        if mn == "fmov" and o[0].startswith("fr"):          # store
            base, off = regoff(o[1])
            if base is not None and off is not None:
                self.emit(addr, "%s = %s" % (self.addr_expr(base, off), self.F(o[0])))
                return
            if base is not None:
                self.emit(addr, "F[%s + %s] = %s" % (self.R(base), self.R("r0"), self.F(o[0])))
                return
        if mn in ("mov.l", "mov.w", "mov.b") and o[1].startswith("r") and o[0].startswith("@"):  # load
            base, off = regoff(o[0])
            if base is not None and off is not None:
                e = self.addr_expr(base, off)
                self.setr(o[1], e)
                return
            if base is not None:
                self.setr(o[1], "M[%s + %s]" % (self.R(base), self.R("r0")))
                return
        if mn in ("mov.l", "mov.w", "mov.b") and o[0].startswith("r") and o[1].startswith("@"):  # store
            if o[1].startswith("@-r15"):
                self.emit(addr, "push %s" % self.R(o[0]))
                self.sp -= 4
                return
            base, off = regoff(o[1])
            if base is not None and off is not None:
                self.emit(addr, "%s = %s" % (self.addr_expr(base, off), self.R(o[0])))
                return
        if mn in ("fadd", "fsub", "fmul", "fdiv"):
            sym = {"fadd": "+", "fsub": "-", "fmul": "*", "fdiv": "/"}[mn]
            self.f[o[1]] = "(%s %s %s)" % (self.F(o[1]), sym, self.F(o[0]))
            return
        if mn == "fneg":
            self.f[o[0]] = "-%s" % self.F(o[0])
            return
        if mn == "fabs":
            self.f[o[0]] = "fabs(%s)" % self.F(o[0])
            return
        if mn == "fsqrt":
            self.f[o[0]] = "sqrt(%s)" % self.F(o[0])
            return
        if mn == "fmac":                                    # FRn += FR0*FRm
            self.f[o[2]] = "(%s + %s * %s)" % (self.F(o[2]), self.F(o[0]), self.F(o[1]))
            return
        if mn == "fcmp/gt":
            self.T = "(%s > %s)" % (self.F(o[1]), self.F(o[0]))
            return
        if mn == "fcmp/eq":
            self.T = "(%s == %s)" % (self.F(o[1]), self.F(o[0]))
            return
        if mn.startswith("cmp/"):
            k = mn[4:]
            if o[0].startswith("#"):
                a, b = o[0][1:], self.R(o[1])
                self.T = "(%s == %s)" % (b, a)
                return
            sym = {"eq": "==", "gt": ">", "ge": ">=", "hi": ">u", "hs": ">=u"}.get(k)
            if sym:
                self.T = "(%s %s %s)" % (self.R(o[1]), sym, self.R(o[0]))
                return
            if k in ("pl", "pz"):
                self.T = "(%s %s 0)" % (self.R(o[0]), ">" if k == "pl" else ">=")
                return
        if mn == "tst":
            if o[0] == o[1]:
                self.T = "(%s == 0)" % self.R(o[0])
            else:
                self.T = "((%s & %s) == 0)" % (self.R(o[1]), self.R(o[0]))
            return
        if mn == "movt":
            self.setr(o[0], self.T)
            return
        if mn in ("bt", "bf", "bt/s", "bf/s"):
            cond = self.T if mn.startswith("bt") else "!" + self.T
            self.emit(addr, "if %s goto %s" % (cond, o[0]))
            return
        if mn == "bra":
            self.emit(addr, "goto %s" % o[0])
            return
        if mn in ("jsr", "bsr"):
            tgt = self.R(o[0][1:]) if mn == "jsr" else o[0]
            # Pure library helpers become expressions (libgcc on SH-4).
            helper = {"0x8c123c94": "%", "0x8c123b38": "/"}.get(tgt)
            if helper:
                self.setr("r0", "(%s %s %s)" % (self.R("r1"), helper, self.R("r0")))
                return
            if tgt == "0x8c123e20":                  # block copy, r0 bytes r2 -> r1
                self.emit(addr, "memcpy(%s, %s, %s)" % (self.R("r1"), self.R("r2"), self.R("r0")))
                self.r.pop("r0", None); self.const.pop("r0", None)
                return
            args = ", ".join(x for x in (
                self.R("r4"), self.R("r5"), self.R("r6"), self.R("r7"),
                self.F("fr4"), self.F("fr5"), self.F("fr6"), self.F("fr7"))
                if not re.match(r"^f?r\d+$", x))
            self.emit(addr, "call %s(%s)" % (tgt, args))
            for k in ("r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7"):
                self.r.pop(k, None); self.const.pop(k, None)
            for k in list(self.f):
                if k in ("fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7"):
                    self.f.pop(k)
            self.r["r0"] = "ret"
            self.f["fr0"] = "fret"
            return
        if mn in ("rts",):
            self.emit(addr, "return")
            return
        if mn in ("sts.l", "lds.l") or (mn == "add" and o[1] == "r15"):
            return
        self.emit(addr, "/* %s %s */" % (mn, ops))


def main():
    a = sys.argv[1:]
    if len(a) < 3:
        sys.exit(__doc__)
    rom, start, end = a[0], a[1], a[2]
    names, gnames = {}, {}
    i = 3
    while i < len(a):
        if a[i] == "--name":
            k, v = a[i + 1].split("=")
            names[int(k, 0)] = v
            i += 2
        elif a[i] == "--names-file":
            for line in open(a[i + 1]):
                p = line.split()
                if len(p) >= 2 and not line.startswith("#"):
                    gnames[int(p[0], 0)] = p[1]
            i += 2
        else:
            i += 1
    dis = subprocess.run([sys.executable, os.path.join(HERE, "sh4_disasm.py"), rom, start, end],
                         capture_output=True, text=True).stdout
    lines = [l for l in dis.split("\n") if l.startswith("0x")]
    # branch targets reset the tracked state
    targets = set()
    for l in lines:
        m = re.search(r"\t(bt|bf|bra|bt/s|bf/s)\t(0x[0-9a-f]+)", l)
        if m:
            targets.add(m.group(2))
    L = Lifter(rom, names, gnames)
    dead = 0          # 0 live, 1 = delay slot of bra/rts pending, 2 = literal pool
    for l in lines:
        addr, rest = l.split(":", 1)
        rest = rest.strip()
        lit = None
        m = re.search(r"; \[0x[0-9a-f]+\] = (0x[0-9a-f]+)", rest)
        if m:
            lit = int(m.group(1), 16)
        ins = rest.split(";")[0].strip()
        if ins.startswith(".byte"):
            continue
        parts = ins.split(None, 1)
        mn = parts[0]
        ops = parts[1].replace(" ", "") if len(parts) > 1 else ""
        if addr in targets:
            L.out.append("%s:" % addr)
            L.reset()
            L.sp = 0
            dead = 0
        if dead == 2:
            continue
        if dead == 1:
            dead = 2
        if mn in ("bra", "rts", "jmp"):
            dead = 1
        try:
            L.step(addr, mn, ops, lit)
        except Exception as e:   # never drop an instruction silently
            L.emit(addr, "/* %s %s  (lift error: %s) */" % (mn, ops, e))
    print("\n".join(L.out))


if __name__ == "__main__":
    main()
