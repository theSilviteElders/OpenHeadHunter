#!/usr/bin/env python3
"""
tag_fuzzer.py -- Full-corpus FourCC tag inventory across all Headhunter AHF archives.

Performs a STRUCTURAL walk of each AOB/ASW/AOA/AIA file using a payload-size
table for all known tags. When an unknown tag is encountered, it is recorded
at the correct tag-stream position (not from noise in payload data). For
variable-payload known tags, the walker falls back to scanning forward to the
next known tag boundary (same as the C parser's default: handler).

Usage:
  python3 tag_fuzzer.py [AHFDATA_DIR]
  python3 tag_fuzzer.py --ext AOB           # filter to one extension
  python3 tag_fuzzer.py --json              # JSON output
  python3 tag_fuzzer.py --min N             # minimum file count (default 3)
  python3 tag_fuzzer.py --context           # show bytes after each unknown tag

Default: the installation (install/archives/cd1/*.lst + install/data, todo (1670)); without one ../../dump_v2/cd1/AHFDATA, else ../../dump/cd1/data/AHFDATA (relative to this script)
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import struct, sys, os, json, argparse
from collections import defaultdict, Counter

# ── helpers ────────────────────────────────────────────────────────────────────

def _r32(d, o):
    return struct.unpack_from('<I', d, o)[0]

def _r16(d, o):
    return struct.unpack_from('<H', d, o)[0]

def _tag4(b, o):
    if o + 4 > len(b): return None
    return b[o:o+4]

def _decode4(b4):
    try:
        s = b4.decode('ascii')
        return s if all(0x20 <= c <= 0x7E for c in b4) else None
    except Exception:
        return None


# ── AHF loader ─────────────────────────────────────────────────────────────────

def ahf_entries(data):
    if data[:4] != b'AHFF':
        return
    count = _r32(data, 8)
    off   = 16
    for _ in range(count):
        o   = _r32(data, off)
        s   = _r32(data, off + 4)
        end = data.index(b'\x00', off + 12)
        name = data[off + 12:end].decode('ascii', errors='replace')
        entry_len = (end + 1 - off + 3) & ~3
        off += entry_len
        if s > 0 and o + s <= len(data):
            yield name, data[o:o + s]


# ── Known tags ─────────────────────────────────────────────────────────────────

KNOWN_TAGS = {
    # AOB container / skeleton
    'DOWM', 'DYNA', 'LINK', 'TREE', 'CHLD', '3DTM', 'OBJS', 'OBJ_',
    # AOB geometry
    'POIN', 'SIND', 'SURF', 'UVVE', 'TEXT', 'SLEN', 'SURS', 'SURE',
    'ARGB', 'FILT', 'BILI', 'TEXA', 'BWGT', 'BPNT', 'NVER', 'LODM',
    '4OBJ', 'ADDI', 'PSLI', 'COLI', 'LGLI', 'USRC', 'ALPA', 'BONE',
    # AOB object-level
    'NAME', 'VERS', 'RADI', 'DATA', 'EOF_', 'EEOF',
    '2DOB', '3DND', '2DND', '2DPS', 'UVAN', 'NLNK', 'NOLK', 'FSUR',
    # ASW top-level
    'WRLD', 'OBJE', 'BSPG', 'BSPT', 'GBSP', 'WROA', 'WPED', 'HPL_',
    'GNDO', 'XUXK', 'BBOX', 'POS_', 'LMAP', 'WSND', 'MATR',
    'OMNI', 'OBLI', 'SHAD', 'SUN_', 'NOPO', 'HOTS', 'FALL',
    'INTE', 'CONT', '2BOX', 'LODM', 'SLEN',
    # AOA / AIA
    'AOA_', 'IANI', 'ANIM', 'ANGL', 'POS2', 'HGT_', 'EOA_', 'USRN',
    'NUM_', 'LOOP', 'END_', 'COMP', 'NO__', 'APOS',
    # Animation tags seen in AOB
    'MANI', 'LOOP',
}

KNOWN_TAG_BYTES = {t.encode('ascii') for t in KNOWN_TAGS if len(t) == 4}
KNOWN_TAG_BYTES.add(b'IND\x04')   # non-printable tag handled explicitly


# ── Payload-size table ─────────────────────────────────────────────────────────
# Return values:
#   int >= 0 : fixed payload bytes to skip
#   -1       : variable payload → fall back to find_next_known_tag()
#   -2       : TERMINATE parsing

def _tag_payload(b4, data, offset, n):
    """Return (skip_bytes, terminate). skip_bytes=-1 means 'find next known tag'."""
    t = b4
    # Zero-payload markers (next tag immediately follows)
    if t in (b'DYNA', b'SURS', b'SURE', b'ADDI', b'FILT', b'BILI', b'USRC',
             b'EOA_', b'AOA_', b'4OBJ', b'OBJ_', b'OBJS', b'3DND', b'2DND',
             b'BONE', b'WRLD', b'GNDO', b'XUXK', b'OMNI', b'OBLI', b'SHAD',
             b'SUN_', b'NOPO', b'HOTS', b'FALL', b'INTE', b'CONT', b'FSUR',
             b'2DOB',  # 4-byte below, update if wrong — for now treat as complex
             ):
        return 0, False

    # Fixed 4-byte payload
    if t in (b'VERS', b'RADI', b'APOS'):
        return 4, False

    # Fixed 1-byte payload
    if t in (b'ALPA',):
        return 1, False

    # Fixed 2-byte payload (u16 value)
    if t in (b'TREE', b'CHLD', b'WROA', b'WPED', b'HPL_', b'WSND'):
        return 2, False

    # 2DOB: actually 4-byte (seen in C code: offset += 4)
    if t == b'2DOB':
        return 4, False

    # Fixed 48-byte matrix
    if t == b'3DTM':
        return 48, False

    # PSLI/COLI/LGLI: u16 count + count*2 bytes
    if t in (b'PSLI', b'COLI', b'LGLI'):
        if offset + 2 <= n:
            cnt = _r16(data, offset)
            return 2 + cnt * 2, False
        return -1, False

    # Terminators
    if t in (b'EEOF', b'DATA', b'EOF_'):
        return 0, True

    # AOA terminators
    if t in (b'EOA_',):
        return 0, True

    # Everything else: variable payload, use find_next_known
    return -1, False


def find_next_known(data, start, n):
    """Stride-1 scan from 'start' for the first known tag. Returns offset or n."""
    for i in range(start, n - 3):
        if data[i:i+4] in KNOWN_TAG_BYTES:
            return i
    return n


def aob_tag_stream_start(data, n):
    """
    AOB files: scan from byte 0 for the first known top-level tag
    (matching how the C loader does it).
    """
    for i in range(n - 3):
        if data[i:i+4] in KNOWN_TAG_BYTES:
            return i
    return 0


# ── Structural walker ──────────────────────────────────────────────────────────

def walk_tags(data, file_type):
    """
    Yield (tag_str, offset) for every tag encountered during structural walk.
    Skips payloads of known tags; for unknown tags, scans forward to next known tag.
    """
    n = len(data)
    if n < 4:
        return

    # Determine where the tag stream starts
    if file_type == '.AOB':
        offset = aob_tag_stream_start(data, n)
    elif file_type == '.ASW':
        offset = 0  # starts with WRLD
    elif file_type == '.AOA':
        offset = 8  # AOA_(4) + 4-byte header
    elif file_type == '.AIA':
        offset = 4  # IANI (4) — then sub-tags
    else:
        offset = 0

    while offset + 4 <= n:
        b4 = data[offset:offset + 4]
        offset += 4

        tag_str = _decode4(b4)
        if tag_str is None:
            # Not printable ASCII — scan to next known tag
            offset = find_next_known(data, offset, n)
            continue

        yield tag_str, offset - 4

        if b4 in KNOWN_TAG_BYTES:
            skip, terminate = _tag_payload(b4, data, offset, n)
            if terminate:
                break
            if skip >= 0:
                offset += skip
            else:
                # Find next known tag (skip variable payload)
                offset = find_next_known(data, offset, n)
        else:
            # Unknown tag — scan forward to next known tag boundary,
            # which is what the C parser does in its default: case.
            offset = find_next_known(data, offset, n)


# ── Corpus scanner ─────────────────────────────────────────────────────────────

_SCAN_EXTS = {'.AOB', '.AOA', '.AIA', '.ASW'}
_SKIP_EXTS = {'.PVR', '.ADP', '.ASB', '.ADX', '.BMP', '.WAV',
              '.AAD', '.ABD', '.ACM', '.ACT', '.AGD', '.AMA',
              '.APT', '.AVQ', '.AVT', '.CSV', '.PPF', '.SEQ', '.TXT'}


class CorpusResult:
    def __init__(self):
        self.tag_files    = defaultdict(set)    # tag_str -> set of AHF basenames
        self.tag_exts     = defaultdict(Counter)  # tag_str -> {ext: file_count}
        # For unknown tags: context bytes (first 8 bytes after tag)
        self.unknown_ctx  = defaultdict(Counter)  # tag_str -> counter of hex context
        self.ext_counts   = Counter()
        self.ahf_count    = 0


def _archives_from_dir(ahf_dir):
    """-> (name, [(entry_name, entry_data), ...]) je .AHF im Ordner."""
    for ahf_name in sorted(f for f in os.listdir(ahf_dir) if f.upper().endswith('.AHF')):
        try:
            raw = open(os.path.join(ahf_dir, ahf_name), 'rb').read()
        except OSError as e:
            print(f"WARN: {ahf_name}: {e}", file=sys.stderr)
            continue
        if raw[:4] != b'AHFF':
            continue
        yield os.path.splitext(ahf_name)[0], list(ahf_entries(raw))


def _archives_from_install(disc=1):
    """(1670) Dieselben Eintraege aus install/archives/cdN/*.lst + data/."""
    for name, _d, ents in hh_data.iter_archives(disc):
        yield name, ((p, rd()) for p, sz, rd in ents if sz > 0)


def fuzz_corpus(ahf_dir, filter_ext=None):
    """ahf_dir = Ordner mit .AHF-Dateien, oder None = Installation (cd1)."""
    res = CorpusResult()
    archives = list(_archives_from_dir(ahf_dir) if ahf_dir else _archives_from_install(1))
    res.ahf_count = len(archives)

    for ahf_base, entries in archives:
        seen_in_file = defaultdict(set)  # ext -> set of tags

        for entry_name, entry_data in entries:
            ext = os.path.splitext(entry_name)[1].upper()
            res.ext_counts[ext] += 1

            if filter_ext and ext != ('.' + filter_ext.lstrip('.')).upper():
                continue
            if ext in _SKIP_EXTS or ext not in _SCAN_EXTS:
                continue

            for tag_str, tag_off in walk_tags(entry_data, ext):
                seen_in_file[ext].add(tag_str)
                if tag_str not in KNOWN_TAGS:
                    # Capture first 8 bytes after the tag for context
                    ctx_start = tag_off + 4
                    ctx = entry_data[ctx_start:ctx_start + 8]
                    res.unknown_ctx[tag_str][ctx.hex()] += 1

        for ext, tags in seen_in_file.items():
            for tag in tags:
                res.tag_files[tag].add(ahf_base)
                res.tag_exts[tag][ext] += 1

    return res


# ── Output ─────────────────────────────────────────────────────────────────────

def print_report(res, min_files=3, show_context=False):
    tags = sorted(res.tag_files.keys())

    n_known   = sum(1 for t in tags if t in KNOWN_TAGS     and len(res.tag_files[t]) >= min_files)
    n_unknown = sum(1 for t in tags if t not in KNOWN_TAGS and len(res.tag_files[t]) >= min_files)

    print(f"Corpus: {res.ahf_count} AHF archives")
    print(f"Entries by extension: " +
          '  '.join(f"{e}={c}" for e, c in sorted(res.ext_counts.items())))
    print(f"Tags (≥{min_files} files): {n_known} known handled, {n_unknown} candidates for investigation\n")

    hdr = f"{'Tag':<8}  {'St':>2}  {'Files':>5}/{res.ahf_count:<3}  Extension presence"
    print(hdr)
    print('─' * (len(hdr) + 8))

    rows = []
    for tag in tags:
        n = len(res.tag_files[tag])
        if n < min_files:
            continue
        status = 'OK' if tag in KNOWN_TAGS else '??'
        ext_str = '  '.join(f"{e}:{c}" for e, c in sorted(res.tag_exts[tag].items()))
        rows.append((status == 'OK', -n, tag, status, ext_str))

    rows.sort()
    for _, _, tag, status, ext_str in rows:
        n = len(res.tag_files[tag])
        flag = '  ' if status == 'OK' else '<<'
        print(f"{tag:<8}  {flag}  {n:>5}/{res.ahf_count:<3}  {ext_str}")
        if show_context and status != 'OK' and tag in res.unknown_ctx:
            # Show top-3 most common context byte sequences
            top = res.unknown_ctx[tag].most_common(3)
            for ctx_hex, cnt in top:
                print(f"         context ({cnt}x): {ctx_hex}")


def print_json(res, min_files=3):
    out = {}
    for tag in sorted(res.tag_files.keys()):
        n = len(res.tag_files[tag])
        if n < min_files:
            continue
        entry = {
            'known':   tag in KNOWN_TAGS,
            'n_files': n,
            'by_ext':  dict(res.tag_exts[tag]),
            'files':   sorted(res.tag_files[tag]),
        }
        if tag not in KNOWN_TAGS and tag in res.unknown_ctx:
            entry['context_examples'] = dict(res.unknown_ctx[tag].most_common(5))
        out[tag] = entry
    print(json.dumps(out, indent=2))


# ── Entry point ────────────────────────────────────────────────────────────────

def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('ahf_dir', nargs='?', default=None)
    p.add_argument('--ext',     default=None, help='Filter to one extension (AOB, ASW, etc.)')
    p.add_argument('--unknown', action='store_true', help='Print unknown tags only (ignored; all are shown)')
    p.add_argument('--json',    action='store_true', help='JSON output')
    p.add_argument('--context', action='store_true', help='Show payload context bytes for unknown tags')
    p.add_argument('--min',     type=int, default=3,
                   help='Minimum AHF file count for a tag to appear (default 3)')
    args = p.parse_args()

    if args.ahf_dir:
        ahf_dir = args.ahf_dir
    elif hh_data.install_dir():
        # (1670) aus der Installation, ohne .AHF-Dateien
        print(f"Scanning {hh_data.install_dir()} (cd1) ...", file=sys.stderr)
        res = fuzz_corpus(None, filter_ext=args.ext)
        if args.json:
            print_json(res, min_files=args.min)
        else:
            print_report(res, min_files=args.min, show_context=args.context)
        return 0
    else:
        script_dir = os.path.dirname(os.path.abspath(__file__))
        ahf_dir_v2 = os.path.join(script_dir, '..', '..', 'dump_v2', 'cd1', 'AHFDATA')
        ahf_dir_v1 = os.path.join(script_dir, '..', '..', 'dump', 'cd1', 'data', 'AHFDATA')
        ahf_dir    = ahf_dir_v2 if os.path.isdir(ahf_dir_v2) else ahf_dir_v1

    ahf_dir = os.path.realpath(ahf_dir)
    if not os.path.isdir(ahf_dir):
        print(f"Error: not a directory: {ahf_dir}", file=sys.stderr)
        return 1

    print(f"Scanning {ahf_dir} ...", file=sys.stderr)
    res = fuzz_corpus(ahf_dir, filter_ext=args.ext)

    if args.json:
        print_json(res, min_files=args.min)
    else:
        print_report(res, min_files=args.min, show_context=args.context)

    return 0


if __name__ == '__main__':
    sys.exit(main())
