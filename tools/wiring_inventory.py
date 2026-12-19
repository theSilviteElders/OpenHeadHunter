#!/usr/bin/env python3
"""Wiring inventory — which ground-truthed ASB APIs could actually be wired
to an existing PC-side subsystem, ranked by real corpus usage.

Background: `tools/progress_bars.py`'s Bar 1 reached 100% (all 619 CALL_API
entries carry a real ground-truthed name), but naming an API is not the same
as implementing it — the large majority are still stack-balanced no-ops. The
earlier ranking pass ("corpus usage vs. stub triviality") answered *which
stubs are most used*; it could not answer *which of those this port is even
capable of implementing*, which is the question that actually decides what to
work on next.

This tool answers that second question by cross-referencing three things:

  1. every `api_NNN` body in `src/asb_api.c`, classified IMPL vs STUB by
     whether the code does anything beyond `asb_pop_*`/`asb_push_*`
  2. real call-site counts across every `.ASB` in `assets/`
  3. whether the API's ground-truthed label/doc maps onto a subsystem that
     actually exists in `src/` or `sdk/impl/` on this port

Category (3) is the point. An API is only "wirable" if this port already has
somewhere to put the effect. `hide_object` was wirable because `object.c`
already had `OBJ_FLAG_VISIBLE` with `obj_render()` gating on it; a per-object
dynamic-light setter is not, because `kamui2.c` has no per-object light
concept at all. Both are equally well ground-truthed — only one is
actionable, and that distinction is what this ranks.

Usage:
    python3 tools/wiring_inventory.py            # ranked wirable candidates
    python3 tools/wiring_inventory.py --all      # every API, all categories
    python3 tools/wiring_inventory.py --summary  # counts per category only
    python3 tools/wiring_inventory.py --disc1    # count only cd1 archives
    python3 tools/wiring_inventory.py --unexplained --disc1

`--disc1` exists because ranking candidates by whole-corpus usage puts
disc-2-only APIs at the top of a list of things to work on next, and disc 2
is out of scope. Filter by disc first, then rank -- otherwise the list keeps
recommending work that cannot be tested here. Real case: API[554]
spawn_searchlight ranks 4th over the whole corpus with 10 call sites, of
which **one** is on cd1.
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import os
import re
import sys
import glob

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

from inspect_asb import ASBScript  # noqa: E402
from progress_bars import (_INERT_BODY, _strip_comments_and_strings,   # noqa: E402
                           compute_inert_reasons)

API_C = os.path.join(ROOT, 'src', 'asb_api.c')
ASSETS = hh_data.assets_root()

# Where the extracted discs live, for --disc1. An archive directory under
# assets/ is cd1 material exactly when cd1's AHFDATA holds an .AHF of that
# name -- the same case-insensitive rule ahf_manager.c uses.
DUMP_ROOTS = [os.path.join(ROOT, '..', 'dump_v2', 'cd1', 'AHFDATA'),
              os.path.join(ROOT, '..', 'dump', 'cd1', 'data', 'AHFDATA')]


def disc1_archives():
    """-> set of upper-case archive names present on cd1, or None if the
    dump is not there (in which case --disc1 must not silently pretend)."""
    names = hh_data.disc_archives(1)   # (1670) install/archives/cd1/*.lst
    if names:
        return names
    for d in DUMP_ROOTS:
        if os.path.isdir(d):
            out = set()
            for f in os.listdir(d):
                if f.upper().endswith('.AHF'):
                    out.add(os.path.splitext(f)[0].upper())
            if out:
                return out
    return None

# Calls that do not by themselves constitute a real effect — a body made up
# only of these is still a pure stack-shape stub.
# `asb_pop_str`/`asb_pop_out` are guarded pop helpers added 2026-07-29; they
# range-check the popped reference and return NULL instead of doing anything.
# Leaving them out of this set silently promoted every handler that uses one
# to IMPLEMENTED and inflated both this tool's own count and getter_audit.py's
# LIVE column. Any future pop helper belongs here too.
NEUTRAL_CALLS = {
    'asb_pop_int', 'asb_pop_flt', 'asb_pop_float', 'asb_pop_ref',
    'asb_pop_str', 'asb_pop_out',
    'asb_push_int', 'asb_push_flt', 'asb_push_float', 'asb_push_ref',
    'asb_pop', 'asb_push', 'sizeof', 'memset', 'if', 'for', 'while',
    'switch', 'return', 'void',
}

# ---------------------------------------------------------------------------
# Subsystem capability map.
#
# Each entry: (subsystem name, where it lives, regex over the API's label+doc).
# Order matters — first match wins, so put narrow patterns before broad ones.
# HAVE = this port has a real place to put the effect.
# ---------------------------------------------------------------------------
HAVE = [
    # NB: `show_*`/`hide_*` alone is NOT enough — far more APIs show/hide a
    # HUD/menu/subtitle element than a world object, and those belong to
    # subsystems this port does not have. Require an object noun.
    ('object.visibility',  'object.c OBJ_FLAG_VISIBLE / render_mode',
     r'\b(hide|show)_(object|obj|entity|actor|model|mesh)\b'
     r'|\bvisib\w*_(object|obj)|\b(object|obj)_visib\w*'
     r'|\brender_mode\b|\bkill_object\b|\bdespawn\w*'),
    ('object.transform',   'object.c GameObject pos/rot/scale',
     r'\b(set|get)_(object|obj|player|entity)_(position|pos|rotation|rot|heading|scale|angle)'
     r'|\bmove_object|\bteleport|\bplace_object'),
    ('object.anim',        'object.c obj_play_anim / aoa_loader.c',
     r'\b(play|stop|set|get)_\w*(anim|clip)\w*|\banimation_(play|stop|speed|frame)'),
    ('object.spawn',       'object.c objman_create_* / asw_loader.c',
     r'\bspawn_\w+|\bcreate_object\b|\bdestroy_object\b'),
    ('object.state',       'object.c state / linked_scripts / flags',
     r'\b(set|get)_obj\w*_(state|flag)|\blink_script|\bunlink_\w*script'),
    ('camera',             'sdk/impl/camera.c',
     r'\bcamera\b|\bcam_\w+|\bfov\b|\bview_?point'),
    ('audio.positional',   'src/positional_audio.c (OpenAL) / audio64.c',
     r'\b(play|stop)_\w*(sound|sfx|voice)\b|\bsound_emitter\b'),
    ('scene',              'src/scene_manager.c',
     r'\bscene_\w+|\bload_level\b|\bchange_room\b'),
    ('ahf.fileio',         'src/ahf_manager.c / ahf_fileio.c',
     r'\bahf\b|\b(load|swap)_archive\b'),
    ('texture',            'sdk/impl/pvr_texture.c',
     r'\btexture\b|\bpvr\b'),
    ('script.vm',          'src/asb_vm.c (script pool, events)',
     r'\b(load|create|kill|stop|start)_script\b|\bfire_event\b|\bscript_slot\b'),
    ('collision',          'src/asw_loader.c BSP query engine',
     r'\bcollision\b|\braycast\b|\bground_snap\b|\bbsp\b'),
    ('rng',                'api_048 rand()',
     r'\brandom_\w+|\brand_int\b'),
]

# NONE = ground-truthed, but this port has no subsystem for it at all.
# These are documented deliberately so the report can say *why* something
# high-usage is nonetheless not actionable.
#
# IMPORTANT: these are matched against an underscore-split haystack (see
# `_words()`), so they are written as whole words, not snake_case fragments.
# `\bpedestrian\b` does NOT match inside `get_pedestrian_type_field_0` —
# `_` is a word character, so there is no word boundary before `pedestrian`.
# That silently misfiled every snake_case identifier in this table until it
# was caught by eyeballing the ranked output.
NONE = [
    ('ui.hud',        r'\b(hud|widget|counter|gauge|radar|icon|banner|crosshair)\b'),
    ('ui.menu',       r'\b(menu|tab|pause|savegame|vmu|save)\b'),
    ('ui.text',       r'\b(subtitle|font|text|label|message box|locale|dialogue)\b'),
    ('lighting',      r'\b(light|lights|lighting|lightmap|shadow|shadows)\b'),
    ('crowd',         r'\b(pedestrian|pedestrians|crowd)\b'),
    ('ai',            r'\b(enemy|enemies|npc|goal|patrol|alert|squad)\b'),
    ('resource_tbl',  r'\b(resource|inventory|item|ammo|weapon|pickup)\b'),
    ('physics',       r'\b(rigid|grenade|projectile|explosion|blast|debris)\b'),
    ('streaming',     r'\b(stream|adx|movie|cutscene|fmv)\b'),
    ('grid',          r'\b(grid)\b'),
    ('minigame',      r'\b(bike|race|checkpoint|puzzle|speedo)\b'),
]


def parse_api_c():
    """-> {index: dict(label, doc, body, impl)}"""
    src = open(API_C, encoding='utf-8', errors='replace').read()
    out = {}
    # Each definition: `static void api_NNN(asb_script_t *s)  /* [ NNN] ... */`
    # Body is taken as everything up to the next definition rather than up to
    # the next line-start `}` — a handful of stubs are written entirely on one
    # line (`{ asb_pop_int(s); ... }`, e.g. api_046), and a `^\}` terminator
    # silently swallows the *following* function whole for those.
    pat = re.compile(
        r'^static void api_(\d+)\s*\([^)]*\)\s*(?:/\*(.*?)\*/)?\s*\n?\{'
        r'(.*?)(?=^static void api_\d|\Z)',
        re.S | re.M)
    for m in pat.finditer(src):
        idx = int(m.group(1), 10)
        header = (m.group(2) or '').strip()
        body = m.group(3)
        # Trim the close brace (plus anything after it, e.g. blank lines or a
        # file-level block comment sitting between two definitions).
        #
        # Cut at the FIRST line-start `}`, not the last `}` anywhere: a
        # free-standing block comment between two handlers is captured as part
        # of the preceding handler's region, and if that comment contains a
        # brace -- prose like "the {1,2,3} that FUN_8c0e5fde tests", or
        # pseudo-code with a switch in it -- `rfind` cuts inside the comment
        # and leaves the rest of it in the body, which then reads as code and
        # misclassifies the handler as implemented. Real handler bodies only
        # ever have a line-start `}` at their own end (nested blocks are
        # indented); the one-line stubs that motivated the lax terminator
        # (`{ asb_pop_int(s); ... }`, e.g. api_046) have none at all, so they
        # fall back to the first `}` rather than the last.
        m_end = re.search(r'^\}', body, re.M)
        cut = m_end.start() if m_end else body.find('}')
        if cut != -1:
            body = body[:cut]
        # Header shape: "[ 17] FUN_8c02169c  get_object_position (tentative)"
        label = header
        hm = re.match(r'\[\s*\d+\]\s*(?:FUN_[0-9a-fA-F]+)?\s*(.*)', header, re.S)
        if hm:
            label = hm.group(1).strip()
        label = re.sub(r'\s+', ' ', label)
        # Several headers carry a trailing correction note ("-- was mislabeled
        # get_obj_flag", "— FUN_8c0…"). Those quote the *old, wrong* name, which
        # then classifies the API into the subsystem it was wrongly assigned to.
        label = re.split(r'\s+(?:--|—)\s+', label)[0].strip()

        # Split the body into doc comments vs. actual code.
        doc = ' '.join(re.findall(r'/\*(.*?)\*/', body, re.S))
        doc = re.sub(r'\s+', ' ', doc)
        code = re.sub(r'/\*.*?\*/', '', body, flags=re.S)
        code = re.sub(r'//[^\n]*', '', code)

        # Real effect = any called identifier outside the neutral set, or a
        # write through a struct pointer (obj->x = , cam->x = , g_state.x = ).
        calls = set(re.findall(r'\b([A-Za-z_]\w*)\s*\(', code))
        interesting = calls - NEUTRAL_CALLS
        # A handler counts as implemented if it writes through a pointer
        # (`obj->field =`) or writes a `g_`-prefixed global.  The global half
        # used to be written `\bg_\w+\.` -- requiring a STRUCT FIELD -- so a
        # plain `g_flag = x` or an array element `g_vec[0] = x` scored as a
        # pure stack-shape stub.  That silently under-counted real work:
        # API[150] has stashed its camera target in `g_cam_track_target[0..2]`
        # since 2026-07-25 and still appeared on this tool's own "not yet
        # wired" list months later.  Both suffixes are optional now.
        writes = re.search(
            r'(->\s*\w+|\bg_\w+(\[[^\]]*\])?(\.\w+)?)\s*(=|\|=|&=|\+=)[^=]', code)
        # A handler that only READS module state still does more than balance
        # the stack -- API[105] returns a real handle by looking one up in
        # g_vehicle_types and has no assignment anywhere, so the write test
        # above scores it as a stub. Reading `g_...` counts too, EXCEPT for
        # the two guard globals that appear in genuinely empty handlers.
        if not writes:
            reads = [m for m in re.findall(r'\bg_\w+', code)
                     if m not in ('g_asb_manager', 'g_asb_player_slot')]
            writes = bool(reads)
        # ONE rule, not two. This tool used to decide "implemented" from its
        # own heuristic (a non-neutral call, or a `->`/`g_` access), and that
        # disagreed with progress_bars.py on ten of the 619: it missed the
        # handlers whose entire effect is a COMPUTATION on the stack
        # (API[11]/int_to_float, 441 cd1 call sites, sat at the very top of
        # this tool's own work list while being fully implemented), and it
        # counted three getters the other tool missed. Neither copy was right;
        # both are fixed and there is now only one. See todo.md (476), and
        # (475) for the same lesson one layer down -- a rule that already
        # exists gets imported, not rebuilt.
        impl = not bool(_INERT_BODY.match(_strip_comments_and_strings(body)))
        # `header` is the raw comment, kept alongside the cleaned `label`
        # because the FUN_8c… address is stripped out of the latter. A
        # handler whose only citation is in its header -- which is the
        # normal case for the older, well-traced ones -- otherwise scores
        # as uncited in impl_provenance.py.
        out[idx] = dict(label=label, header=header, doc=doc,
                        code=code.strip(), impl=impl,
                        calls=sorted(interesting))
    return out


def corpus_counts(only=None):
    """-> (counts, scripts, uniq, n_files)

    `only` is a set of upper-case archive-directory names to restrict the
    scan to (see --disc1). Counting the whole corpus is the better
    denominator for a *measurement*; restricting it is what you want when
    the question is "what should I work on next", because a candidate whose
    call sites all live on a disc that is out of scope is not a candidate.

    CORRECTED (todo.md 537). This used to count one FILE per archive copy
    and call the result "distinct scripts". The extracted tree holds one
    copy of a shared prop script per archive that packs it -- `DECOY.ASB`
    exists 68 times, `DSO_GRENADE.ASB` 68 times -- so a handler called once
    from one shared prop reported "68 hits / 68 scripts" and outranked
    handlers used by seventeen genuinely different levels. `API[590]` was
    the case that exposed it: 78 hits / 69 files, but only TWO distinct
    scripts (`DECOY.ASB` once, `SXX_SHIP_DECK_BOSS.ASB` ten times).

    So now: `counts` is still every occurrence (the raw measurement),
    `scripts` counts distinct BASENAMES, and `uniq` counts occurrences
    once per distinct basename -- the number the ranking uses, because
    duplication is packaging, not usage.
    """
    counts = {}
    scripts = {}
    uniq = {}
    seen_name = {}
    files = glob.glob(os.path.join(ASSETS, '**', '*.ASB'), recursive=True)
    files += glob.glob(os.path.join(ASSETS, '**', '*.asb'), recursive=True)
    n_ok = 0
    for path in files:
        if only is not None:
            rel = os.path.relpath(path, ASSETS)
            if rel.split(os.sep)[0].upper() not in only:
                continue
        try:
            data = open(path, 'rb').read()
        except OSError:
            continue
        base = os.path.basename(path).upper()
        s = ASBScript(data, name=os.path.basename(path))
        if not s.ok:
            continue
        n_ok += 1
        first_copy = base not in seen_name
        seen_name[base] = 1
        seen = set()
        for op, arg in s.instructions:
            if op == 0x07:  # CALL_API
                counts[arg] = counts.get(arg, 0) + 1
                if first_copy:
                    uniq[arg] = uniq.get(arg, 0) + 1
                seen.add(arg)
        for a in seen:
            if first_copy:
                scripts[a] = scripts.get(a, 0) + 1
    return counts, scripts, uniq, (n_ok, len(seen_name))


def _words(s):
    """Underscore-split copy of `s`, so whole-word patterns can match inside
    snake_case identifiers (`get_pedestrian_type` -> `get pedestrian type`)."""
    return re.sub(r'[_\d]+', ' ', s)


def _first_match(table, hay):
    for entry in table:
        if re.search(entry[-1], hay):
            return entry
    return None


def classify(label, doc):
    """-> (verdict, subsystem, where)

    verdict: 'HAVE'    port has somewhere to put this effect
             'NONE'    the subsystem does not exist on this port at all
             'AMBIG'   label/doc matches both tables — needs a human read
             'UNKNOWN' no keyword matched either way

    The API's *label* is weighted far above its doc comment: the docs are long
    and quote DC-side terminology for neighbouring systems, which reliably
    drags unrelated keywords in. Only if the label alone decides nothing does
    the doc get consulted.

    Ambiguity is reported rather than resolved by table order. Silently
    preferring one table would either invent actionable work (false HAVE) or
    hide it (false NONE); both are worse than saying so.
    """
    for hay in (label.lower(), doc[:600].lower()):
        if not hay.strip():
            continue
        # HAVE patterns are snake_case identifiers, matched raw; NONE patterns
        # are whole-word concepts, matched against an underscore-split copy.
        h = _first_match(HAVE, hay)
        n = _first_match(NONE, _words(hay))
        if h and n:
            return 'AMBIG', f'{h[0]}?/{n[0]}?', h[1]
        if h:
            return 'HAVE', h[0], h[1]
        if n:
            return 'NONE', n[0], '-'
    return 'UNKNOWN', '-', '-'


def main():
    show_all = '--all' in sys.argv
    summary_only = '--summary' in sys.argv
    disc1 = '--disc1' in sys.argv

    only = None
    if disc1:
        only = disc1_archives()
        if only is None:
            print('# --disc1: cd1 dump not found under ../dump_v2 or ../dump '
                  '-- refusing to rank as if it were there', file=sys.stderr)
            return 1

    apis = parse_api_c()
    counts, scripts, uniq, (n_files, n_names) = corpus_counts(only)

    if '--unexplained' in sys.argv:
        # progress_bars.py already splits the inert handlers three ways;
        # its third bucket -- "no decline sentence anywhere in the comment"
        # -- is the one worklist nothing ever ranked, because it is printed
        # to stderr as a diagnostic. It is a different axis from the HAVE
        # list above: not "does the subsystem exist here" but "has anyone
        # ever said why this is inert". See todo.md (482).
        _blocked, _faithful, open_, _contradicted = compute_inert_reasons()
        rows = sorted(((uniq.get(i, 0), scripts.get(i, 0), i) for i in open_),
                      reverse=True)
        used = sum(1 for c, _s, _i in rows if c > 0)
        scope = f' (cd1 only, {len(only)} archives)' if only is not None else ''
        print(f'## INERT WITH NO STATED REASON — {len(rows)} entries{scope}')
        print(f'#   {used} of them have call sites here; {len(rows) - used} have none\n')
        print(f'{"API":>5} {"hits":>5} {"scr":>4}  label')
        print('-' * 78)
        for c, sc, i in rows:
            if c == 0:
                continue
            print(f'{i:>5} {c:>5} {sc:>4}  {apis.get(i, {}).get("label", "?")[:56]}')
        return 0

    rows = []
    for idx in sorted(apis):
        a = apis[idx]
        verdict, sub, where = classify(a['label'], a['doc'])
        rows.append(dict(idx=idx, label=a['label'], impl=a['impl'],
                         hits=uniq.get(idx, 0), used_in=scripts.get(idx, 0),
                         raw=counts.get(idx, 0),
                         verdict=verdict, sub=sub, where=where))

    n_impl = sum(1 for r in rows if r['impl'])
    scope = f' (cd1 only, {len(only)} archives)' if only is not None else ''
    print(f'# Wiring inventory — {len(rows)} APIs, {n_names} distinct .ASB '
          f'scripts in {n_files} files scanned{scope}')
    print('#   hits/scr count DISTINCT script names, not archive copies '
          '(todo.md 537)')
    print(f'#   implemented (real effect): {n_impl}')
    print(f'#   stack-shape stub only:     {len(rows) - n_impl}')
    for v in ('HAVE', 'AMBIG', 'NONE', 'UNKNOWN'):
        n = sum(1 for r in rows if r['verdict'] == v and not r['impl'])
        used = sum(r['hits'] for r in rows if r['verdict'] == v and not r['impl'])
        print(f'#   stubs classified {v:<8}: {n:>3}  ({used} corpus call sites)')
    print()
    if summary_only:
        return

    if show_all:
        sel = rows
        title = 'ALL APIs'
    else:
        # A handler whose own label records it as a confirmed no-op is not a
        # candidate -- there is nothing to wire, and it outranked everything
        # else on both lists purely on call count (API[139], 81 sites). The
        # classifier reads labels, so a label that already answers the
        # question has to be honoured. Reported separately, not silently.
        noop = [r for r in rows
                if not r['impl'] and r['verdict'] == 'HAVE' and r['hits'] > 0
                and re.search(r'no-?op', r['label'], re.I)]
        sel = [r for r in rows
               if not r['impl'] and r['verdict'] == 'HAVE' and r['hits'] > 0
               and not re.search(r'no-?op', r['label'], re.I)]
        title = 'WIRABLE CANDIDATES (stub + corpus usage + subsystem exists)'
        if noop:
            print('## CONFIRMED NO-OPS — counted, not candidates')
            for r in sorted(noop, key=lambda r: -r['hits']):
                print(f'{r["idx"]:>5} {r["hits"]:>5} {r["used_in"]:>4}  '
                      f'{"NOOP":<8} {r["sub"]:<20} {r["label"][:52]}')
            print()

    sel.sort(key=lambda r: (-r['hits'], r['idx']))
    print(f'## {title} — {len(sel)} entries')
    print(f'{"API":>5} {"hits":>5} {"scr":>4}  {"verdict":<8} {"subsystem":<20} label')
    print('-' * 110)
    for r in sel:
        flag = 'IMPL' if r['impl'] else r['verdict']
        print(f'{r["idx"]:>5} {r["hits"]:>5} {r["used_in"]:>4}  {flag:<8} '
              f'{r["sub"]:<20} {r["label"][:52]}')
        if not show_all and r['where'] != '-':
            print(f'{"":>5} {"":>5} {"":>4}  {"":8} -> {r["where"]}')


if __name__ == '__main__':
    main()
