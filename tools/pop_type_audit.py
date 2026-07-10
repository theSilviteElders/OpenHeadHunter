#!/usr/bin/env python3
"""Cross-check the float-vs-non-float breakdown of every api_NNN's pops
against its ground-truth Ghidra decompile -- a finer-grained follow-up to
tools/pop_push_audit.py, which only compares total pop/push counts and can't
see a same-total type swap (e.g. port pops 2 int + 1 float where the DC
really pops 1 int + 2 float).

IMPORTANT, established 2026-07 while writing this script's first version:
the three DC stack-pop helper *addresses* do NOT map 1:1 to int/ref/float.
FUN_8c0dc178 genuinely is a distinct float-pop path (confirmed repeatedly:
every call site does FPSCR_SZ/paired-single double-reconstruction, e.g.
FUN_8c02164c/FUN_8c0213d4/FUN_8c022c3c) -- that part of the ground truth
holds. But FUN_8c0dc150 vs FUN_8c0dc162 do NOT distinguish int from ref:
direct reads of FUN_8c021802/FUN_8c024428/FUN_8c022334 etc. show FUN_8c0dc150
used both for a plain scalar AND for a value immediately cast to and
dereferenced as a pointer, in the very same function -- e.g. FUN_8c024428
pops two values via FUN_8c0dc150 back-to-back, one used as a plain int, the
other cast to `undefined4 *` and written through. So a first version of this
script that also compared int-vs-ref counts flagged 5 candidates
(API[23]/171/183/189/251) that turned out to be false positives on manual
verification -- the port's own existing comments on those already say
"DC: pop_int used as ptr", i.e. a prior session already found this and
deliberately chose asb_pop_ref on the PORT side for C-ergonomics only, not
because the DC ground truth used a different helper. Do NOT resurrect an
int-vs-ref check from this data; it isn't there. Only float-vs-non-float is
real signal, hence this script now only checks that split.

This is a *candidate generator*, not a verdict -- same caveats as
pop_push_audit.py apply (LOOP-suspect undercounting, branch double-counting,
thin-wrapper false positives where the real body is one level deeper). Only
entries where the *total* pop count already matches (so pop_push_audit.py
would report nothing) are interesting here; if totals differ this script
just repeats that script's finding, so those are suppressed by default.
"""
import os
import re

ROOT = "/home/robino/Coding/Reverse Engineering/Headhunter/pc_port"
GHIDRA_ROOTS = [
    "/home/robino/Coding/Reverse Engineering/Headhunter/ghidra_output/cd1/1ST_READ.BIN",
    "/home/robino/Coding/Reverse Engineering/Headhunter/ghidra_output/cd2/1ST_READ.BIN",
]

POP_FLOAT = "FUN_8c0dc178("
POP_NONFLOAT = ["FUN_8c0dc150(", "FUN_8c0dc162("]  # int/ref -- not distinguishable, see docstring

with open(os.path.join(ROOT, "src", "asb_api.c")) as f:
    content = f.read()

pattern = re.compile(
    r"static void api_(\d+)\(asb_script_t \*s\)\s*/\*\s*\[\s*(\d+)\]\s*"
    r"(FUN_[0-9a-fA-F]+)?\s*(.*?)\*/",
    re.DOTALL,
)
matches = list(pattern.finditer(content))

ghidra_cache = {}
def load_ghidra(fun_addr):
    if fun_addr in ghidra_cache:
        return ghidra_cache[fun_addr]
    for root in GHIDRA_ROOTS:
        path = os.path.join(root, fun_addr + ".c")
        if os.path.exists(path):
            with open(path, errors="replace") as f:
                text = f.read()
            ghidra_cache[fun_addr] = text
            return text
    ghidra_cache[fun_addr] = None
    return None

results = []
suppressed_total_mismatch = 0
for i, m in enumerate(matches):
    api_idx = int(m.group(1))
    fun_addr = m.group(3)
    label = m.group(4).strip()
    body_start = m.end()
    body_end = matches[i + 1].start() if i + 1 < len(matches) else len(content)
    body = content[body_start:body_end]

    port_float = body.count("asb_pop_float(s)")
    port_nonfloat = body.count("asb_pop_int(s)") + body.count("asb_pop_ref(s)")

    if not fun_addr:
        continue
    ghidra_src = load_ghidra(fun_addr)
    if ghidra_src is None:
        continue

    gt_float = ghidra_src.count(POP_FLOAT)
    gt_nonfloat = sum(ghidra_src.count(h) for h in POP_NONFLOAT)

    port_total = port_float + port_nonfloat
    gt_total = gt_float + gt_nonfloat
    if port_total != gt_total:
        suppressed_total_mismatch += 1
        continue  # already covered by pop_push_audit.py

    if (port_float, port_nonfloat) != (gt_float, gt_nonfloat):
        has_loop = bool(re.search(r"\b(for|while)\s*\(", body))
        results.append({
            "api": api_idx, "fun": fun_addr, "label": label,
            "port": (port_float, port_nonfloat),
            "gt": (gt_float, gt_nonfloat),
            "has_loop": has_loop,
        })

results.sort(key=lambda r: r["has_loop"])

print(f"Checked {len(matches)} entries ({suppressed_total_mismatch} already flagged by "
      f"pop_push_audit.py's total-count check, suppressed here).\n"
      f"{len(results)} entries have matching TOTAL pop count but a different "
      f"float/non-float breakdown -- a type-swap bug invisible to the total-count check.\n")
for r in results:
    flag = " [LOOP-suspect]" if r["has_loop"] else ""
    pf_, pn = r["port"]
    gf_, gn = r["gt"]
    print(f"API[{r['api']:3d}] {r['fun']}  label={r['label'][:50]!r:52s} "
          f"port(float={pf_},nonfloat={pn})  gt(float={gf_},nonfloat={gn}){flag}")
