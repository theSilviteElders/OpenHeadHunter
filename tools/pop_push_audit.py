#!/usr/bin/env python3
"""Cross-check every api_NNN's pop/push call count in src/asb_api.c against
the ground-truth Ghidra decompile of its labeled FUN_addr.

Methodology (matches this session's established convention): a real DC
CALL_API target pops/pushes exactly as many times as it calls one of the
confirmed void(void) stack-pop-helpers (FUN_8c0dc150/78/62) or push-helpers
(FUN_8c0dc18a/FUN_8c0dc1a8) as a *distinct call-site statement* -- shown
"arguments" at those call sites are decompiler noise (already proven: all
three pop-helpers and the int push-helper are genuinely void()/1-param).

This is a *candidate generator*, not a verdict: many api_NNN were correctly
implemented by tracing one or more levels *below* the labeled FUN_addr
(a thin wrapper), in which case the top-level file's helper-call count will
legitimately be 0 while the port's pop/push count is correct. Every flagged
entry needs a manual look at the real (possibly deeper) ground truth before
concluding it's a bug -- this script only narrows down where to look.

Two known false-positive shapes seen in practice (2026-07 audit, 21 real
bugs found and fixed out of 39 initial candidates -- see todo.md Phase 4):
  - LOOP-suspect: the ground truth calls a pop/push helper N times via a
    C for/while loop; this script's naive text search only counts the
    literal source occurrence once. Flagged with [LOOP-suspect] when the
    api_NNN body contains a for/while -- verify by hand, don't trust the
    raw delta.
  - Branch double-counting: the ground truth calls a push-helper from two
    (or more) mutually-exclusive if/else branches: real runtime pushes
    once, but this script counts every textual call site. Shows up as a
    "gt" push count roughly double the real one; check the ghidra source
    for an if/else around the calls before concluding anything.

A third false-positive shape found in a later re-run (2026-07, all 18
flagged candidates checked by hand, zero new real bugs -- the 21-bug fix
above already covers everything this method can catch):
  - Branch double-counting on the PORT side: the mirror image of the shape
    above, but in api_NNN's own C body instead of the ghidra source --
    e.g. an early-return guard clause that does `asb_push_int(s, -1); return;`
    followed later by the real success-path push. Only one of them executes
    per call, but this script counts every `asb_push_*` call-site statement
    in the port body regardless of control flow, so a "port" count of 2-3
    against a ground truth of 1 is often this, not an over-push bug. Same
    fix as always: read the actual api_NNN body and check whether the extra
    push sites are mutually exclusive with the "real" one before concluding
    anything -- this script counts textual call sites on BOTH sides, not
    runtime behavior on either.
"""
import glob
import os
import re

ROOT = "/home/robino/Coding/Reverse Engineering/Headhunter/pc_port"
GHIDRA_ROOTS = [
    "/home/robino/Coding/Reverse Engineering/Headhunter/ghidra_output/cd1/1ST_READ.BIN",
    "/home/robino/Coding/Reverse Engineering/Headhunter/ghidra_output/cd2/1ST_READ.BIN",
]

POP_HELPERS = ["FUN_8c0dc150(", "FUN_8c0dc162(", "FUN_8c0dc178("]
PUSH_HELPERS = ["FUN_8c0dc18a(", "FUN_8c0dc1a8("]

with open(os.path.join(ROOT, "src", "asb_api.c")) as f:
    content = f.read()

# Split into per-api_NNN chunks using the header comment as anchor.
#
# The FUN_addr used to always appear immediately after "[NNN]" (the original
# labeling convention), but a later convention -- "descriptive_name -- FUN_a
# -> FUN_b" -- puts a name *before* the address. Match the header comment as
# a whole and then pull out the *first* FUN_addr appearing anywhere in it,
# so both conventions resolve to the same (correct) primary target. Getting
# this wrong doesn't corrupt asb_api.c itself, just silently drops that
# entry from this script's ground-truth coverage -- confirmed happened to
# ~35 entries during a 2026-07 relabeling pass before this fix.
pattern = re.compile(
    r"static void api_(\d+)\(asb_script_t \*s\)\s*/\*\s*\[\s*(\d+)\]\s*"
    r"(.*?)\*/",
    re.DOTALL,
)
matches = list(pattern.finditer(content))
FUN_ADDR_RE = re.compile(r"FUN_[0-9a-fA-F]+")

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
for i, m in enumerate(matches):
    api_idx = int(m.group(1))
    header = m.group(3).strip()
    addr_match = FUN_ADDR_RE.search(header)
    fun_addr = addr_match.group(0) if addr_match else None
    label = header
    body_start = m.end()
    body_end = matches[i + 1].start() if i + 1 < len(matches) else len(content)
    body = content[body_start:body_end]

    port_pops = (body.count("asb_pop_int(s)") + body.count("asb_pop_ref(s)")
                 + body.count("asb_pop_float(s)"))
    port_pushes = (body.count("asb_push_int(s") + body.count("asb_push_ref(s")
                   + body.count("asb_push_float(s"))

    if not fun_addr:
        continue  # no ground-truth address to check against
    ghidra_src = load_ghidra(fun_addr)
    if ghidra_src is None:
        continue  # file not found, skip

    gt_pops = sum(ghidra_src.count(h) for h in POP_HELPERS)
    gt_pushes = sum(ghidra_src.count(h) for h in PUSH_HELPERS)

    pop_delta = port_pops - gt_pops
    push_delta = port_pushes - gt_pushes
    has_loop = bool(re.search(r"\b(for|while)\s*\(", body))
    if pop_delta != 0 or push_delta != 0:
        results.append({
            "api": api_idx, "fun": fun_addr, "label": label,
            "port_pops": port_pops, "gt_pops": gt_pops, "pop_delta": pop_delta,
            "port_pushes": port_pushes, "gt_pushes": gt_pushes, "push_delta": push_delta,
            "has_loop": has_loop,
        })

results.sort(key=lambda r: (r["has_loop"], -(abs(r["pop_delta"]) + abs(r["push_delta"]))))

print(f"Checked {len(matches)} entries, {len(results)} have a pop/push count mismatch "
      f"against their labeled FUN_addr's direct ghidra body.\n")
for r in results:
    flag = " [LOOP-suspect]" if r["has_loop"] else ""
    print(f"API[{r['api']:3d}] {r['fun']}  label={r['label'][:50]!r:52s} "
          f"pops: port={r['port_pops']} gt={r['gt_pops']} (delta {r['pop_delta']:+d})  "
          f"pushes: port={r['port_pushes']} gt={r['gt_pushes']} (delta {r['push_delta']:+d}){flag}")
