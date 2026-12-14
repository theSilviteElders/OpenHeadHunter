#!/usr/bin/env python3
"""Recompute the three top-level progress bars tracked in AGENTS.md.

Bar 1 — ASB CALL_API coverage: of the 619 entries in src/asb_api.c's
CALL_API dispatch table, how many carry a real, ground-truthed semantic
name (not just a bare FUN_8cXXXXXX address / generic "stub" comment).

Bar 2 — Game-asset file coverage: of every file packed into the
Dreamcast AHF archives (dump/**/*.AHF, both discs), what fraction has an
extension this port actually parses/loads/renders/plays (a real, wired-in
loader exists in src/ or sdk/impl/), classified by file extension.

Bar 3 — ASB script-API EFFECT coverage: of the same 619 entries, how
many actually *do* something in this port, as opposed to merely
balancing the VM stack.  Bars 1 and 2 both saturated (100% / >99%)
while most of the game still does not happen, because both of them
measure knowledge and ingestion: Bar 1 says "we know what this entry
is", Bar 2 says "we can read this file".  Neither says "the behaviour
runs".  Bar 3 does, and it is deliberately the pessimistic reading —
an entry counts only if its body contains at least one statement that
is not a bare `asb_pop_*(s);`, `asb_push_*(s, <literal>);` or
`(void)s;`.  A handler that correctly pops three arguments and pushes
a 0 sentinel is a *correct* handler and counts for Bar 1; it changes
nothing about the running game and does not count for Bar 3.

Run after any change that adds/relabels an ASB API entry, wires an
existing entry to a real subsystem, or adds a new file format loader,
then paste the printed markdown block into AGENTS.md (replacing the
block between the PROGRESS-BARS-START/END markers).
"""
__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import glob
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# ---------------------------------------------------------------------
# Bar 2 classification — extension -> supported by this port's asset
# pipeline (loader exists and is wired into the running game/browser).
# Keep in sync with AGENTS.md's "Architecture" file-format list.
# ---------------------------------------------------------------------
SUPPORTED_EXTS = {
    ".AOB",  # src/aob_loader.c — model geometry + skinning
    ".AOA",  # src/aoa_loader.c — animation (AOA_ container)
    ".AIA",  # src/aoa_loader.c — animation (IANI container)
    ".ASW",  # src/asw_loader.c — level scene graph + BSPG collision
    ".PVR",  # sdk/impl/pvr_texture.c — texture decode
    ".ADP",  # sdk/impl/adpcm.c + src/positional_audio.c — audio decode/playback
    ".ACT",  # src/act_loader.c — .ACT resource (ActionPoint zones etc.)
    ".ASB",  # src/asb_vm.c + src/asb_api.c — script bytecode VM
    ".APT",  # src/apt_loader.c — .APT resource
    ".AGD",  # src/agd_loader.c — GameData placement; parsed since 2026-07-22 and
             #   wired to a consumer since 2026-07-31 (API[225] spawns the DYNO
             #   table via agd_dyno_spawn_all), same standing as .ACT/.APT
    ".CSV",  # src/locale.c — localization tables; locale_load_from_ahf() reads
             #   them out of the archive and ui_text.c renders via locale_get()
    ".ABD",  # src/asw_loader.c abd_parse() — backdrop panorama; wired through
             #   api_057 and the level scene's own loader path
    ".AVQ",  # sdk/impl/pvr_texture.c avq_decode_to_rgba() — decoded since
             #   2026-08-15 but only tools/pvr_to_ppm.c called it; wired into the
             #   game's own texture path 2026-08-16 (pvr_upload_texture dispatches
             #   on the AVQB magic, kmyTextureLoadFromAhf retries a missing .PVR
             #   as .AVQ). Caveat: no scene run so far actually requests one, so
             #   the path is reachable and correct-by-construction, not yet
             #   exercised end-to-end by a shipped asset.
    ".PPF",  # src/ppf_loader.c — enemy profiles; wired through api_172
             #   (create_enemy_profile), which now keeps a real (name, weapon)
             #   -keyed pool instead of returning -1. Added 2026-08-16.
    ".AAD",  # src/aad_loader.c — "Animation Sequence" manifest (ASEQ/NUMA/
             #   STAT/EVNT/END_); wired 2026-08-19 through api_082, which
             #   resolves the manifest and loads every .aoa clip it names.
             #   All 56 corpus files parse with zero leftover bytes.
    ".TXT",  # src/txt_loader.c — localized text. NOT one format: three
             #   grammars with three ROM readers (subtitle track 335 files,
             #   rich-text document 437, Leila hints 30). Wired 2026-08-19:
             #   api_597/api_598 load+activate a track, src/ui_text.c draws
             #   it. All 802 files parse with zero leftover bytes.
    ".SEQ",  # src/seq_loader.c — Klangsequenzen. `api_368` baut den Pfad
             #   `HEADHUNTER\\SAMPLES\\<Name>.SEQ`, ruft `seq_load()` und
             #   spielt das Ergebnis ueber `seq_play_at()`; `asb_vm.c` taktet
             #   `seq_tick()` je Bild und raeumt mit `seq_reset()` auf.
             #   Nachgetragen 2026-09-07, todo.md (544) — der Lader stand seit
             #   der `.SEQ`-Untersuchung, die Liste hier nicht.
    ".ACM",  # src/acm_loader.c + src/acm_play.c — CutScenes. `api_430` sucht
             #   `<Name>.acm` im laufenden Archiv, oeffnet es ueber
             #   `game_ahf_find_entry()` und parst es mit `acm_parse()` in eine
             #   64er-Registratur; `scene_manager.c` ruft `acm_play_tick()` je
             #   Bild. Nachgetragen 2026-09-07, todo.md (544).
    ".AVT",  # src/avt_loader.c — vorberechnete Schattenvolumen. `api_483`
             #   sucht `<Name>.AVT` im laufenden Archiv und parst es mit
             #   `avt_parse()`. Alle 5 echten Dateien gehen mit null
             #   Restbytes auf, 935/935 Einheitsnormalen. Der ZEICHENweg
             #   fehlt weiter (PowerVR2-Modifier-Volumes, siehe (539)) --
             #   Balken 2 misst Einlesen, nicht Darstellung. todo.md (545).
    ".AMA",  # src/ama_loader.c — Blendshape-Gewichtsspuren zu den
             #   `MIXS`-Morphzielen der `.AOB`. `api_088` verdrahtet den
             #   `kind == 2`-Zweig auf `ama_load()` und waehlt ueber
             #   `video_60hz()` zwischen den zwei Bildratenfassungen, die
             #   eine `.AMA` nebeneinander traegt. Alle 49 Dateien gehen in
             #   BEIDEN Fassungen ohne unbekannte Kennung auf; die
             #   Bedeutung der Spuren ist gemessen, nicht geraten
             #   (`tools/mixs_ama_link.py`: NUMT 21/21 gleich). Das
             #   ANWENDEN fehlt -- `aob_loader.c` legt die MIXS-Deltas
             #   nicht ab. todo.md (546).
}
# Added 2026-08-07: .CSV and .ABD were listed as unsupported while both already
# had a working, wired-in loader, so this bar under-reported by 209 files. When
# a loader lands, this set is the thing that has to move with it — a coverage
# bar whose definition of "covered" drifts behind the code measures nothing.
#
# Known-but-unsupported / unidentified formats (documented for context,
# not counted): keine mehr. Mit .AMA (todo.md 546) traegt jede Endung im
# Korpus einen Lader -- Balken 2 steht auf 100 %. Das misst EINLESEN.
# Anwenden/Darstellen misst Balken 3, und der steht deutlich tiefer.
# Corrected 2026-09-07 (todo.md 544): this line still listed .SEQ and .ACM as
# unsupported although both have had a wired-in loader for a while --
# src/seq_loader.c is called from api_368 and ticked from asb_vm.c,
# src/acm_loader.c + src/acm_play.c from api_430 and scene_manager.c. That is
# the THIRD time this set has drifted behind the code (2026-08-07: .CSV/.ABD,
# 2026-08-19: .TXT/.PPF/.AVQ). .AMA and .AVT genuinely had no loader file at
# all -- checked, not assumed. Beide haben inzwischen einen: .AVT (545), .AMA (546).
# Corrected 2026-08-19: this line still listed .TXT, .PPF and .AVQ as
# unsupported after all three had gained a wired-in loader (.AVQ 2026-08-16,
# .PPF 2026-08-16, .TXT 2026-08-19) and been added to the set above. Same
# failure mode the 2026-08-07 note warns about, one comment lower down.


# ---------------------------------------------------------------------
# Bar 3 follow-up: WHY the inert entries are inert.
#
# The 437 that Bar 3 counts as inert are not one pile.  Most carry a
# sentence in their own comment saying the behaviour has nowhere to land
# on this port -- "No rigid-body system exists on this port", "no menu
# system exists on this port", "Not implemented".  Those are blocked on a
# missing SUBSYSTEM, and wiring the API is the small half of the job.
# The rest have no such sentence, which makes them the candidates worth
# looking at first -- but only AFTER the fourth question below.
#
# (747) A fourth bucket, and it turned out to be the biggest part of the
# third: does any shipped script call the entry AT ALL?  An inert handler
# that no .ASB in the corpus ever reaches is not a gap in the port; it is
# a gap in the bookkeeping.  When this split was first measured, **45 of
# the 50 "look here first" entries had zero call sites** in the 456
# scripts.  The count comes from tools/api_corpus_calls.py, cached in
# docs/api_corpus_calls.md so this script does not have to walk the
# corpus itself; without that file the split is simply omitted rather
# than guessed.
#
# A third bucket matters as much as the other two: an entry whose own
# comment says the DC function is a confirmed no-op is not a gap at all.
# Bar 3 counts it as inert because its body does nothing, and that is
# exactly right -- the port is already faithful. Counting those as
# remaining work overstates the backlog.
#
# This is a measurement over the file's own prose, so it is only as good
# as the prose -- an entry whose comment never got the sentence lands in
# the wrong bucket.  It is a triage aid, not a fact about the ROM.
#
# The comment text is NORMALISED before matching: the leading `*` of each
# continuation line is stripped and whitespace collapsed.  Without that,
# a phrase that happens to wrap across a line ("exists on this\n * port")
# does not match, and the entry lands in the wrong bucket -- which is
# precisely what happened to API[117] and API[118] on the first version
# of this function, putting two entries with 92 call sites each at the
# top of a "look here first" list they did not belong on.
# ---------------------------------------------------------------------
# Every phrasing below was checked against the handler it matches, one by
# one -- see todo.md (484). The list started English-only and narrow, which
# inflated the "no stated reason" bucket by 27: this file is bilingual, and
# "that queue isn't modeled on this port" is the same statement as "no such
# system exists on this port". A worklist built on the short list sends you
# back to handlers whose reason was written down years ago.
_BLOCKED_PHRASES = (
    "exists on this port",
    "exist on this port",
    "not implemented on this port",
    "not implemented here",
    "no such system",
    "this port has no",
    "this port does not have",
    # "modeled/modelled" -- by far the most common paraphrase (15 handlers)
    "isn't modeled", "is not modeled", "not modeled on this port",
    "aren't modeled", "not modelled", "isn't modelled",
    "stays a no-op", "no-op pop", "not wired",
    # German -- the newer entries are written in it
    "nicht umgesetzt", "nicht verdrahtet", "nicht ausgefuehrt",
    "nicht nachgebaut", "gibt es hier nicht", "dieser port hat kein",
    "hat dieser port kein",
    # todo.md (487): nine handlers carried a real, checked refusal in wording
    # none of the above matched, and the --unexplained list therefore kept
    # offering settled entries as if nobody had looked at them. Every phrase
    # here was added only after reading the handler it matches; they are not
    # guesses at what a refusal might sound like.
    "no equivalent in this port",   # api_038
    "has no equivalent here",       # api_424
    "no equivalent of that",        # api_174
    "this port does not model",     # api_424
    "this port does not load",      # api_459
    "renderer has no",              # api_153
    "no consumer of that",          # api_006, api_156, api_498
    "exists to consume it",         # api_601
    # todo.md (489): a SECOND pass with a high-recall regex instead of guessed
    # substrings found 23 more already-explained handlers, ten of them sharing
    # one phrasing the list missed by a single word -- it had "not modeled on
    # this port" but not "no such X IS modeled on this port". Each entry below
    # was read before its phrase was added.
    "modeled on this port", "modelled on this port",
    "doesn't exist yet",            # api_265
    "doesn't model",                # api_545
    "no disc-swap",                 # api_561, api_596
    "not behaviorally implemented", # api_521
    "not modeled here",             # api_583
    "nothing in the shipped game",  # api_276
)

# The forward-looking fix, since two rounds of widening this list have now
# both been needed: a handler comment may state its reason as an explicit
# marker instead of prose. `INERT: <reason>` is authoritative and needs no
# phrase to match, so a newly written refusal never has to guess which words
# the classifier happens to know.
_INERT_MARKER = "inert:"


_NOOP_PHRASES = (
    "confirmed genuine no-op",
    "genuine no-op",
    "is a no-op",
    "does nothing at all",
    "the dc does nothing",
    "mehr tut die dc-funktion nicht",
)


def _flatten_comment(text):
    """Comment text with continuation-line `*` markers and line breaks
    removed, so a phrase that wraps still matches."""
    text = re.sub(r"\n\s*\*", " ", text)
    return " ".join(text.split()).lower()


def _rom_hollow_set():
    """Die Handler, die schon im ORIGINAL nichts tun -- aus dem ROM, nicht
    aus der Prosa (todo.md (621)). `tools/api_hollow_census.py` liest den
    Prolog jedes der 619 Handler; ohne 1ST_READ.BIN gibt es keine Antwort,
    dann faellt der Aufrufer auf die Prosa zurueck."""
    try:
        sys.path.insert(0, os.path.join(ROOT, "tools"))
        import api_hollow_census as hc
    except SystemExit:
        return None
    return {i for i, a in hc.API_TABLE.items() if hc.classify(a)[0] != "ECHT"}


def compute_inert_reasons():
    """-> (blocked, faithful, open_, contradicted)

    `faithful` kommt aus dem ROM, wo es geht: ein Handler ist treu, wenn sein
    Original hohl ist -- egal, was sein Kommentar sagt. Die Prosa entscheidet
    nur noch zwischen `blocked` und `open_`. `contradicted` sind die Eintraege,
    deren Kommentar „no-op" sagt, obwohl das ROM dort Code hat: vor (621)
    lagen API[182] und [219] so im treuen Topf, weil das Wort in einem
    Nebensatz vorkam („0x30 genuine no-op (empty case body)")."""
    path = os.path.join(ROOT, "src", "asb_api.c")
    with open(path) as f:
        content = f.read()

    _, _, inert = compute_bar3()
    inert_set = set(inert)
    hollow = _rom_hollow_set()

    blocked, faithful, open_, contradicted = [], [], [], []
    for idx, body in _api_bodies(content):
        if idx not in inert_set:
            continue
        flat = _flatten_comment(body)
        says_noop = any(ph in flat for ph in _NOOP_PHRASES)
        if hollow is not None:
            if idx in hollow:
                faithful.append(idx)
                continue
            if says_noop:
                contradicted.append(idx)
        elif says_noop:
            faithful.append(idx)
            continue
        if _INERT_MARKER in flat or any(ph in flat for ph in _BLOCKED_PHRASES):
            blocked.append(idx)
        else:
            open_.append(idx)
    return blocked, faithful, open_, contradicted

def bar(pct, width=24):
    filled = round(width * pct / 100)
    return "`" + "▓" * filled + "░" * (width - filled) + "`"


def compute_bar1():
    path = os.path.join(ROOT, "src", "asb_api.c")
    with open(path) as f:
        content = f.read()

    pattern = re.compile(
        r"static void api_(\d+)\(asb_script_t \*s\)\s*/\*\s*\[\s*(\d+)\]\s*"
        r"(FUN_[0-9a-fA-F]+)?\s*(.*?)\*/",
        re.DOTALL,
    )
    total = 0
    named = 0
    for m in pattern.finditer(content):
        total += 1
        if m.group(4).strip():
            named += 1

    # Bare-stub count: how many entries still have an un-ground-truthed
    # "(void)s; /* stub */" placeholder body (distinct from "named" above --
    # a stack-correct-but-unnamed entry is not a bare stub).
    bare_stubs = content.count("(void)s; /* stub */")
    return named, total, bare_stubs


# ---------------------------------------------------------------------
# Bar 3 classification — an ASB API handler is INERT if its whole body
# consists of nothing but stack bookkeeping.  Everything else counts as
# effective.  Two deliberate choices:
#
#   * `asb_pop_<anything>(s);` is matched generically, not by an explicit
#     list of helpers.  The first version of this listed pop_int/pop_float/
#     pop_str and missed `asb_pop_ref`, which put 275 pure-`asb_pop_ref`
#     handlers on the effective side and inflated the bar from 27.8% to
#     68.0%.  Any future `asb_pop_*` helper is covered automatically.
#   * `asb_push_*(s, <literal>)` only counts as inert when the pushed value
#     is a literal/constant.  `asb_push_int(s, hud_radar_get_alert())`
#     queries real state and is effective.
#
# Comments and string literals are stripped first, so a handler documented
# in exhaustive prose still measures as inert if that is what it is.
# ---------------------------------------------------------------------
# A pushed value counts as inert only when it is a NUMERIC LITERAL. The old
# pattern `[-+\w.]+f?` also swallowed identifiers, so `asb_push_int(s,
# g_config.language)` -- a real getter returning real module state -- read as
# "pushes a constant". Three handlers (API[212]/[228]/[332]) were undercounted
# that way; see todo.md (476).
_INERT_LITERAL = r"[-+]?(?:0[xX][0-9a-fA-F]+|\d+(?:\.\d*)?f?)"
_INERT_STMT = (
    r"(?:\(void\)\s*s\s*;"
    r"|(?:\(void\)\s*)?asb_pop_\w+\s*\(\s*s\s*\)\s*;"
    r"|asb_push_\w+\s*\(\s*s\s*,\s*" + _INERT_LITERAL + r"\s*\)\s*;"
    # A pop repeated by a loop is still only a pop. Five handlers write their
    # stack-shape stub as `for (int i = 0; i < 8; i++) asb_pop_int(s);` and
    # scored as implemented purely because of the `for`.
    r"|for\s*\([^)]*\)\s*(?:\(void\)\s*)?asb_pop_\w+\s*\(\s*s\s*\)\s*;)"
)
_INERT_BODY = re.compile(r"^\s*(?:%s\s*)*$" % _INERT_STMT)


def _strip_comments_and_strings(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.DOTALL)
    text = re.sub(r"//[^\n]*", " ", text)
    return re.sub(r'"(\\.|[^"\\])*"', '""', text)


def _api_bodies(content):
    """Yield (index, body) for every api_N handler, via brace matching."""
    for m in re.finditer(r"^static void api_(\d+)\(asb_script_t \*s\)", content, re.M):
        start = content.index("{", m.end())
        depth = 0
        i = start
        while True:
            if content[i] == "{":
                depth += 1
            elif content[i] == "}":
                depth -= 1
                if depth == 0:
                    break
            i += 1
        yield int(m.group(1)), content[start + 1:i]


def compute_bar3():
    path = os.path.join(ROOT, "src", "asb_api.c")
    with open(path) as f:
        content = f.read()
    total = 0
    effective = 0
    inert_indices = []
    for idx, body in _api_bodies(content):
        total += 1
        if _INERT_BODY.match(_strip_comments_and_strings(body)):
            inert_indices.append(idx)
        else:
            effective += 1
    return effective, total, inert_indices


def compute_bar2():
    ext_counts = {}
    total = 0
    # (1670) Aus der Installation: install/archives/cd{1,2}/*.lst fuehren
    # jeden Archiveintrag beider Discs (141 Archive), wie die .AHF-Koepfe.
    inst = hh_data.install_dir()
    if inst:
        lsts = sorted(glob.glob(os.path.join(inst, "archives", "cd*", "*.lst")))
        for lst in lsts:
            for _i, _sz, path in hh_data.read_lst(lst):
                ext = os.path.splitext(path)[1].upper()
                ext_counts[ext] = ext_counts.get(ext, 0) + 1
                total += 1
        supported = sum(c for e, c in ext_counts.items() if e in SUPPORTED_EXTS)
        return supported, total, ext_counts, len(lsts)
    archives = glob.glob(os.path.join(ROOT, "dump", "**", "*.AHF"), recursive=True)
    archives += glob.glob(os.path.join(ROOT, "dump", "**", "*.ahf"), recursive=True)
    for ahf in archives:
        with open(ahf, "rb") as f:
            data = f.read()
        if data[:4] != b"AHFF":
            continue
        count = struct.unpack_from("<I", data, 8)[0]
        off = 16
        for _ in range(count):
            try:
                end = data.index(b"\0", off + 12)
                path = data[off + 12:end].decode("ascii", errors="replace")
                entry_len = (end + 1 - off + 3) & ~3
                off += entry_len
            except Exception:
                break
            ext = os.path.splitext(path)[1].upper()
            ext_counts[ext] = ext_counts.get(ext, 0) + 1
            total += 1

    supported = sum(c for e, c in ext_counts.items() if e in SUPPORTED_EXTS)
    return supported, total, ext_counts, len(archives)


def main():
    named, total_api, bare_stubs = compute_bar1()
    pct1 = named / total_api * 100

    supported, total_files, ext_counts, n_archives = compute_bar2()
    pct2 = supported / total_files * 100 if total_files else 0.0

    effective, total_api3, inert_indices = compute_bar3()
    pct3 = effective / total_api3 * 100 if total_api3 else 0.0

    print("<!-- PROGRESS-BARS-START (generated by tools/progress_bars.py — do not hand-edit) -->")
    print()
    print("## Progress")
    print()
    print(f"**1. ASB script-API coverage** — CALL_API entries with a real, ground-truthed name")
    print(f"{bar(pct1)} **{pct1:.1f}%** ({named}/{total_api})")
    if bare_stubs == 0:
        print(f"_Milestone: all {total_api} entries have a stack-correct pop/push shape — zero bare `(void)s; /* stub */` placeholders remain._")
    else:
        print(f"_{bare_stubs} entries still have an un-ground-truthed bare `(void)s; /* stub */` placeholder (stack shape not yet verified)._")
    print()
    print(f"**2. Game-asset file coverage** — files across {n_archives} AHF archives (both discs) with a working loader")
    print(f"{bar(pct2)} **{pct2:.1f}%** ({supported}/{total_files})")
    print()
    print(f"**3. ASB script-API effect coverage** — CALL_API entries that actually *do* something, not just balance the stack")
    print(f"{bar(pct3)} **{pct3:.1f}%** ({effective}/{total_api3})")
    print(f"_The gap between Bar 1 and Bar 3 is the real remaining work: {len(inert_indices)} entries are correctly"
          f" identified and stack-correct, but inert — the DC does something there and this port does not._")
    print()
    print("_Methodology: Bar 1 counts `asb_api.c` CALL_API entries whose header comment carries a real semantic"
          " name, not just a bare `FUN_addr` — see `tools/progress_bars.py`. Bar 2 counts files packed into every"
          " `dump/**/*.AHF` archive whose extension has a working, wired-in loader in this port ("
          + " ".join("`%s`" % e for e in sorted(SUPPORTED_EXTS)) +
          "); it measures asset-pipeline ingestion only. Bar 3 counts the same 619 entries as Bar 1, but by whether the"
          " handler body contains any statement beyond `asb_pop_*(s);` / `asb_push_*(s, <numeric literal>);` / `for (…) asb_pop_*(s);` / `(void)s;` —"
          " i.e. whether the behaviour runs, not whether it is understood. Bars 1 and 2 measure knowledge and"
          " ingestion and both saturated; Bar 3 is the one that still has room, and it is deliberately the"
          " pessimistic reading. None of the three implies the game is playable at 100%; all are necessary, none is"
          " sufficient. Regenerate: `python3 tools/progress_bars.py` (`--verbose` also lists the extension breakdown"
          " and the inert API indices). `--verbose` also splits the inert handlers by WHY they are inert; that split"
          " reads the handler comments, so a handler whose reason is written in wording the phrase list does not know"
          " counts as unexplained and lands back on the work queue. Write a new refusal as an explicit `INERT: <reason>`"
          " marker in the comment -- that is recognised outright and needs no phrase to match."
          " Recompute after implementing/relabeling ASB APIs, wiring an existing API to a"
          " real subsystem, or adding a new file-format loader."
          )
    print()
    print("<!-- PROGRESS-BARS-END -->")

    if "--verbose" in sys.argv:
        print("\n--- extension breakdown ---", file=sys.stderr)
        for e, c in sorted(ext_counts.items(), key=lambda kv: -kv[1]):
            mark = "✓" if e in SUPPORTED_EXTS else " "
            print(f"[{mark}] {e or '(none)':8s} {c:6d}  {c/total_files*100:5.1f}%", file=sys.stderr)
        print(f"\n--- inert ASB APIs ({len(inert_indices)}) ---", file=sys.stderr)
        print(" ".join(str(i) for i in inert_indices), file=sys.stderr)

        blocked, faithful, open_, contradicted = compute_inert_reasons()
        total_inert = len(blocked) + len(faithful) + len(open_)
        if total_inert:
            print(f"\n--- why inert ---", file=sys.stderr)
            print(f"blocked on a missing subsystem: {len(blocked)} "
                  f"({len(blocked)/total_inert*100:.0f}%)", file=sys.stderr)
            # (769) Seit (759)/(768) sind die anderen drei Eimer fuer cd1
            # leer; die ARBEITSSCHLANGE sind jetzt die blockierten Eintraege,
            # die ein cd1-Skript wirklich ruft -- nach dieser Nachfrage sortiert.
            on_cd1_b = load_corpus_call_counts(1)
            if on_cd1_b is not None:
                ranked = sorted(((on_cd1_b.get(str(i), 0), i) for i in blocked),
                                reverse=True)
                live = [(c, i) for c, i in ranked if c > 0]
                print(f"  davon auf cd1 gerufen: {len(live)} Eintraege, "
                      f"{sum(c for c, _ in live)} Aufrufe -- nach Nachfrage:",
                      file=sys.stderr)
                print("  " + " ".join(f"{i}({c})" for c, i in live),
                      file=sys.stderr)
            print(f"faithful: the DC function is hollow too (ROM census): {len(faithful)} "
                  f"({len(faithful)/total_inert*100:.0f}%)", file=sys.stderr)
            print(" ".join(str(i) for i in faithful), file=sys.stderr)
            never = load_corpus_call_counts()
            if never is not None:
                unused = [i for i in open_ if never.get(str(i), 0) == 0]
                print(f"no such sentence (look here first): {len(open_)} "
                      f"({len(open_)/total_inert*100:.0f}%) -- davon "
                      f"{len(unused)} OHNE jeden Aufrufer im Korpus",
                      file=sys.stderr)
                print(" ".join(str(i) for i in open_), file=sys.stderr)
                if unused:
                    print("  ohne Aufrufer: " + " ".join(str(i) for i in unused),
                          file=sys.stderr)
                    real = [i for i in open_ if i not in unused]
                    # (759) `assets/` traegt beide Platten, der Katalog des
                    # Spiels nur die erste. Ein Eintrag, den nur cd2-Skripte
                    # rufen, laeuft hier nie -- er gehoert nicht in eine
                    # Schlange, die "als naechstes" heisst.
                    on_cd1 = load_corpus_call_counts(1)
                    if on_cd1 is not None:
                        cd2only = [i for i in real if on_cd1.get(str(i), 0) == 0]
                        real = [i for i in real if i not in cd2only]
                        print("  ECHTE Schlange: "
                              + (" ".join(str(i) for i in real) or "(leer)"),
                              file=sys.stderr)
                        if cd2only:
                            print("  nur cd2, hier nie erreichbar: "
                                  + " ".join(str(i) for i in cd2only),
                                  file=sys.stderr)
                    else:
                        print("  ECHTE Schlange: "
                              + (" ".join(str(i) for i in real) or "(leer)")
                              + "  (ohne cd1-Filter -- zweiter JSON-Block fehlt)",
                              file=sys.stderr)
            else:
                print(f"no such sentence (look here first): {len(open_)} "
                      f"({len(open_)/total_inert*100:.0f}%) -- "
                      f"Aufruferzahlen fehlen, erst "
                      f"`python3 tools/api_corpus_calls.py --write` laufen lassen",
                      file=sys.stderr)
                print(" ".join(str(i) for i in open_), file=sys.stderr)
            if contradicted:
                print(f"comment says no-op, ROM has code: {len(contradicted)} -- "
                      + " ".join(str(i) for i in contradicted), file=sys.stderr)


def load_corpus_call_counts(which=0):
    """(747) docs/api_corpus_calls.md, von tools/api_corpus_calls.py --write.

    Fehlt die Datei, wird None zurueckgegeben und der Split entfaellt --
    eine fehlende Messung wird nicht durch eine Annahme ersetzt.

    (759) Die Datei traegt zwei JSON-Bloecke: 0 = alle Aufrufe, 1 = die auf
    cd1 erreichbaren. Ein aelterer Bestand hat nur den ersten; dann liefert
    `which=1` None und die Zeile entfaellt, statt alles fuer erreichbar zu
    halten."""
    import json, re
    try:
        txt = open("docs/api_corpus_calls.md", encoding="utf-8").read()
    except OSError:
        return None
    blocks = re.findall(r"```json\s*(\{.*?\})\s*```", txt, re.S)
    if len(blocks) <= which:
        return None
    try:
        return json.loads(blocks[which])
    except ValueError:
        return None


if __name__ == "__main__":
    main()
