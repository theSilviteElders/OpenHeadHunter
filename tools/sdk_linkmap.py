#!/usr/bin/env python3
"""Rebuild the linker map of the SDK part of 1ST_READ.BIN.

The game was linked against the Katana SDK R10.1: the build stamps in the image
(Audio64 May 16 2000 17:18:37, Shinobi Mar 02 2000 14:42:43, kamui2 Oct 25 1999
14:51:45, ADXT Mar 07 2000 19:35:16 ...) are those of the libraries to the
second.  So nothing has to be guessed: every section of every library object is
looked for in the image byte by byte, with the relocated places masked, and the
values the linker put there name the next symbols.

    python3 tools/sdk_linkmap.py [--sdk <Lib/Mwerks>] [--rom <1ST_READ.BIN>]
                                 [--out docs/sdk_linkmap.csv] [--unknown]

  1. A section with enough fixed bytes that occurs exactly once is pinned.
  2. Each relocation in a pinned section gives the address of its symbol: that
     pins the section defining it, if its own bytes agree.
  3. Repeat until nothing changes.

--unknown lists the functions of the Ghidra export that still have no name.
"""
import argparse, bisect, collections, csv, glob, os, re, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.dirname(HERE)
SDK = os.path.join(ROOT, '../../dreamcast-docs/SDK/LIBS/Lib/Mwerks')
ROM = os.path.join(ROOT, 'install/disc1/1ST_READ.BIN')
EXPORT = os.path.join(ROOT, '../ghidra_output/cd1/1ST_READ.BIN')
BASE = 0x8c010000
# debug twins and libraries for other machines; the retail one is the one linked
SKIP = ('kamui2_d', 'kmutil_d', 'pwnetd')

R_DIR32 = 1
MASK = {1: 4, 2: 4, 3: 2, 4: 2, 5: 2, 6: 2, 7: 2, 8: 2, 9: 2}


class Section:
    __slots__ = ('obj', 'name', 'data', 'rel', 'mask', 'size', 'bits', 'flags', 'syms', 'at')


class Obj:
    __slots__ = ('lib', 'name', 'sections', 'syms')


def parse_elf(lib, name, d):
    if d[:4] != b'\x7fELF':
        return None
    shoff, = struct.unpack_from('<I', d, 32)
    shnum, shstr = struct.unpack_from('<HH', d, 48)
    H = [struct.unpack_from('<10I', d, shoff + 40 * i) for i in range(shnum)]
    cstr = lambda o: d[o:d.index(b'\0', o)].decode('latin1')
    o = Obj(); o.lib, o.name, o.sections, o.syms = lib, name, {}, []
    for i, h in enumerate(H):
        if h[1] in (1, 8) and h[2] & 2:
            s = Section(); s.obj, s.name, s.size, s.flags = o, cstr(H[shstr][4] + h[0]), h[5], h[2]
            s.data = d[h[4]:h[4] + h[5]] if h[1] == 1 else None
            s.rel, s.syms, s.at = [], [], None
            o.sections[i] = s
    for h in H:
        if h[1] == 2:
            st = H[h[6]][4]
            for k in range(h[5] // 16):
                n, v, sz, info, oth, shn = struct.unpack_from('<IIIBBH', d, h[4] + 16 * k)
                nm = cstr(st + n) if n else ''
                o.syms.append((nm, v, info & 15, info >> 4, shn))
                if shn in o.sections and (info & 15) != 3 and nm:
                    o.sections[shn].syms.append((v, nm, info >> 4))
    for h in H:
        if h[1] in (4, 9) and h[7] in o.sections:
            es = 12 if h[1] == 4 else 8
            for k in range(h[5] // es):
                f = struct.unpack_from('<IIi' if es == 12 else '<II', d, h[4] + es * k)
                o.sections[h[7]].rel.append((f[0], f[1] & 255, f[1] >> 8, f[2] if es == 12 else 0))
    for s in o.sections.values():
        if s.data is not None:
            m = bytearray(b'\1' * len(s.data))
            for off, t, _, _ in s.rel:
                for q in range(MASK.get(t, 4)):
                    if off + q < len(m): m[off + q] = 0
            s.mask = bytes(m)
    return o


def objects(path):
    lib = re.sub(r'(\.elf)?\.(lib|obj)(\.elf)?$', '', os.path.basename(path))
    d = open(path, 'rb').read()
    if d[:4] == b'\x7fELF':
        yield parse_elf(lib, lib, d); return
    if d[:8] != b'!<arch>\n': return
    p, names = 8, b''
    while p + 60 <= len(d):
        h = d[p:p + 60]; size = int(h[48:58]); nm = h[:16].decode('latin1').strip(); b = d[p + 60:p + 60 + size]
        p += 60 + size + (size & 1)
        if nm == '//': names = b; continue
        if nm in ('/', '/SYM64/'): continue
        if nm[0] == '/' and nm[1:].isdigit():
            q = int(nm[1:]); nm = names[q:names.index(b'\n', q)].decode('latin1')
        o = parse_elf(lib, re.sub(r'(_\.obj)?(\.o)?/?$', '', nm), b)
        if o: yield o


def agrees(rom, s, a):
    p = a - BASE
    if s.data is None: return True
    if p < 0 or p + len(s.data) > len(rom): return False
    return all(rom[p + i] == s.data[i] for i in range(len(s.data)) if s.mask[i])


def occurrences(rom, s, limit=3):
    """addresses where the fixed bytes fit; searched by the longest fixed run"""
    best = (0, 0); i = 0; m = s.mask
    while i < len(m):
        if not m[i]: i += 1; continue
        j = i
        while j < len(m) and m[j]: j += 1
        if j - i > best[1]: best = (i, j - i)
        i = j
    key = s.data[best[0]:best[0] + best[1]]; r = []; q = -1
    if best[1] < 6: return None
    while len(r) < limit and (q := rom.find(key, q + 1)) >= 0:
        a = BASE + q - best[0]
        if a % 2 == 0 and agrees(rom, s, a): r.append(a)
    return r


def link(rom, objs, log):
    defs = collections.defaultdict(list)
    for o in objs:
        for nm, v, t, b, shn in o.syms:
            if b == 1 and shn in o.sections and nm: defs[nm].append((o.sections[shn], v))
    sym, clash, work = {}, [], []

    def pin(s, a, why):
        if s.at is not None: return s.at == a
        if not agrees(rom, s, a): return False
        s.at = a; work.append(s); return True

    for o in objs:
        for s in o.sections.values():
            if s.data is None or sum(s.mask) < 16 or len(set(s.data)) < 6: continue
            r = occurrences(rom, s)
            if r is not None and len(r) == 1: pin(s, r[0], 'bytes')
    n0 = len(work); late = []
    known = {}                                   # name -> address, from pinned sections as well
    many = {}
    while True:
        if not work:
            # equal-looking shells (cos, sin, tan ...): told apart by what they call
            for o in objs:
                for s in o.sections.values():
                    if s.at is not None:
                        for v, nm, b in s.syms:
                            if b: known.setdefault(nm, (s.at + v) & 0xffffffff)
            known.update(sym)
            for o in objs:
                for s in o.sections.values():
                    if s.at is not None or s.data is None or not s.rel or len(s.data) < 8: continue
                    if s not in many: many[s] = occurrences(rom, s, 400) or []
                    fit = []
                    for a in many[s]:
                        yes = no = 0
                        for off, t, si, add in s.rel:
                            nm, sv, st, b, shn = o.syms[si]
                            if t == R_DIR32 and shn == 0 and nm in known:
                                v = struct.unpack_from('<I', rom, a - BASE + off)[0] - add - struct.unpack_from('<I', s.data, off)[0]
                                if v & 0xffffffff == known[nm]: yes += 1
                                else: no += 1
                        if yes and not no: fit.append(a)
                    if len(fit) == 1: pin(s, fit[0], 'target'); late.append(s)
            if not work: break
        s = work.pop()
        if s.data is None: continue
        for off, t, si, add in s.rel:
            if t != R_DIR32: continue
            v = struct.unpack_from('<I', rom, s.at - BASE + off)[0]
            inpl = struct.unpack_from('<I', s.data, off)[0]
            nm, sv, st, b, shn = s.obj.syms[si]
            a = (v - add - inpl) & 0xffffffff
            if shn in s.obj.sections:
                pin(s.obj.sections[shn], (a - sv) & 0xffffffff, 'reloc')
            elif shn == 0 and nm:
                if sym.setdefault(nm, a) != a: clash.append((nm, sym[nm], a)); continue
                D = [d for d in defs.get(nm, []) if d[0].at is None]
                D.sort(key=lambda d: d[0].obj.lib != s.obj.lib)
                for d, dv in D:
                    if pin(d, (a - dv) & 0xffffffff, 'reloc') and d.data is not None: break
    log('sections pinned by their bytes: %d, by relocation: %d, by their call targets: %d' %
        (n0, sum(s.at is not None for o in objs for s in o.sections.values()) - n0 - len(late), len(late)))
    # shells linked twice (asin and asinf are the same bytes and call the same
    # function): the place is certain, which of the names it bears is not
    twin = collections.defaultdict(set)
    for o in objs:
        for s in o.sections.values():
            if s.at is not None or s not in many: continue
            for a in many[s]:
                ok = [struct.unpack_from('<I', rom, a - BASE + off)[0] == known.get(o.syms[si][0]) for off, t, si, add in s.rel if t == R_DIR32]
                if ok and all(ok):
                    for v, nm, b in s.syms: twin[a + v].add(nm)
    return sym, clash, twin


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--sdk', action='append'); ap.add_argument('--rom', default=ROM); ap.add_argument('--out')
    ap.add_argument('--export', default=EXPORT); ap.add_argument('--unknown', action='store_true')
    a = ap.parse_args(); log = lambda *x: print(*x, file=sys.stderr)
    rom = open(a.rom, 'rb').read(); objs = []
    for d in a.sdk or [SDK]:
        for p in sorted(glob.glob(d + '/*')):
            if any(os.path.basename(p).startswith(k) for k in SKIP): continue
            objs += [o for o in objects(p) if o]
    log('%d objects, %d sections' % (len(objs), sum(len(o.sections) for o in objs)))
    sym, clash, twin = link(rom, objs, log)
    # Two objects can be equal but for their relocations.  A symbol named by a
    # relocation from elsewhere is certain; otherwise every candidate is kept.
    proof = collections.defaultdict(set)
    for nm, ad in sym.items(): proof[ad].add(nm)
    cand = collections.defaultdict(dict)
    for o in objs:
        for s in o.sections.values():
            if s.at is not None:
                for v, nm, b in s.syms: cand[(s.at + v) & 0xffffffff].setdefault(nm, o.lib)
    names = {}                                   # address -> (name, lib, object, section, kind)
    for o in objs:
        for s in o.sections.values():
            if s.at is None: continue
            kind = 'code' if s.name.startswith(('P', '.text')) else 'bss' if s.data is None else 'data'
            for v, nm, b in sorted(s.syms):
                ad = (s.at + v) & 0xffffffff
                if proof[ad] and nm not in proof[ad] and proof[ad] & set(cand[ad]): continue
                names.setdefault(ad, (nm, o.lib, o.name, s.name, kind))
    amb = {ad: sorted(c) for ad, c in cand.items() if len(c) > 1 and not proof[ad]}
    for ad, c in twin.items(): names.setdefault(ad, ('|'.join(sorted(c)), '', '', '', 'code'))
    for nm, ad in sym.items(): names.setdefault(ad, (nm, '', '', '', 'extern'))
    secs = sorted({(s.at, s.size, o.lib, o.name, s.name) for o in objs for s in o.sections.values() if s.at is not None and s.data})
    log('%d named addresses, %d bytes covered, %d contradictions' % (len(names), sum(s[1] for s in secs), len(clash)))
    log('names proved by a relocation elsewhere: %d; addresses with several candidates and no proof: %d' % (sum(1 for x in names if proof[x]), len(amb)))
    for c in clash[:10]: log('  contradiction %s: %#x / %#x' % c)
    G = {}
    for p in glob.glob(a.export + '/*.c'):
        m = re.search(r'//\s*(\S+)\s*@\s*([0-9a-f]{8})', open(p, errors='ignore').read(300))
        if m: G[int(m[2], 16)] = m[1]
    F = {k: v for k, v in G.items() if k >= 0x8c120000}; un = [k for k, v in F.items() if re.match(r'(thunk_)?FUN_', v)]
    st = [s[0] for s in secs]
    def inside(x):
        i = bisect.bisect_right(st, x) - 1
        return secs[i] if i >= 0 and x < secs[i][0] + secs[i][1] else None
    ex = [k for k in un if k in names]; ins = [k for k in un if k not in names and inside(k)]
    log('Ghidra functions from 0x8c120000: %d, unnamed there %d -> named now %d, inside a known section %d, open %d' %
        (len(F), len(un), len(ex), len(ins), len(un) - len(ex) - len(ins)))
    old = [(k, F[k], names[k][0]) for k in F if k in names and k not in un and F[k].lstrip('_') != names[k][0].lstrip('_')]
    log('Ghidra names that differ from the linker: %d' % len(old))
    if a.out:
        with open(a.out, 'w', newline='') as f:
            w = csv.writer(f, lineterminator='\n'); w.writerow('address name library object section kind proof others'.split())
            rows = [['0x%08x' % ad, *names[ad], 'reloc' if proof[ad] else 'bytes', ' '.join(x for x in amb.get(ad, []) if x != names[ad][0])] for ad in names]
            for k in ins:
                s = inside(k); rows.append(['0x%08x' % k, '%s+0x%x' % (s[3], k - s[0]), s[2], s[3], s[4], 'local', 'bytes', ''])
            w.writerows(sorted(rows))
    if a.unknown:
        for k in sorted(set(un) - set(ex)): print('%08x %s' % (k, ' '.join(map(str, inside(k)[2:])) if inside(k) else 'OPEN'))
    return names, secs, old, amb, objs, rom


if __name__ == '__main__': main()
