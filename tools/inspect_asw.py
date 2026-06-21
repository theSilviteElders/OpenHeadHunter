#!/usr/bin/env python3
"""
inspect_asw.py -- Headhunter ASW level file inspector.

Usage:
  python3 inspect_asw.py <file.ASW>
  python3 inspect_asw.py <file.AHF> [ENTRY/NAME.ASW]
  python3 inspect_asw.py --json <file.ASW>
  python3 inspect_asw.py --tags <file.ASW>

Prints scene graph, object list, tag histogram and collision stats.
"""
import struct, sys, os, json
from collections import Counter

# ── Helpers ────────────────────────────────────────────────────────────────────

def r16(d, o):  return struct.unpack_from('<H', d, o)[0]
def r32(d, o):  return struct.unpack_from('<I', d, o)[0]
def rf(d, o):   return struct.unpack_from('<f', d, o)[0]


# ── AHF loader ─────────────────────────────────────────────────────────────────

def ahf_entries(data):
    """Yield (name_str, entry_data) for every entry in an AHF archive."""
    if data[:4] != b'AHFF':
        return
    count     = r32(data, 8)
    off = 16
    for _ in range(count):
        o   = r32(data, off)
        s   = r32(data, off + 4)
        end = data.index(b'\x00', off + 12)
        path = data[off + 12:end].decode('ascii', errors='replace')
        entry_len = (end + 1 - off + 3) & ~3
        off += entry_len
        if s > 0 and o + s <= len(data):
            yield path, data[o:o + s]


def load_asw_data(path, entry_name=None):
    """Return (label, bytes) for an ASW file or an ASW inside an AHF."""
    data = open(path, 'rb').read()
    ext  = os.path.splitext(path)[1].upper()

    if ext == '.AHF':
        entries = list(ahf_entries(data))
        asw_entries = [(n, d) for n, d in entries if n.upper().endswith('.ASW')]
        if not asw_entries:
            raise SystemExit(f"No .ASW entries found in {path}")
        if entry_name:
            match = [d for n, d in asw_entries if n.upper() == entry_name.upper()]
            if not match:
                raise SystemExit(f"Entry '{entry_name}' not found in {path}")
            return entry_name, match[0]
        # No specific entry: dump all
        return [(n, d) for n, d in asw_entries]

    # Bare ASW file
    return os.path.basename(path), data


# ── Top-level tag boundary set ─────────────────────────────────────────────────

TOP_LEVEL = {b'WRLD', b'VERS', b'OBJS', b'OBJE', b'NAME',
             b'BSPG', b'BSPT', b'GBSP', b'WROA', b'WPED',
             b'HPL_', b'GNDO', b'EEOF', b'EOF_', b'DATA',
             b'XUXK', b'3DTM'}


def _find_next_top(block):
    """Return offset of first top-level 4CC in block, or len(block)."""
    n = len(block)
    for i in range(n - 3):
        if block[i:i+4] in TOP_LEVEL:
            return i
    return n


# ── Inline block extractor ─────────────────────────────────────────────────────

def _parse_inline(block):
    """
    Lightweight scan of an object's inline data block.
    Returns dict with keys: pos, has_geo, has_pos, textures, type_hints.
    """
    result = {
        'pos': (0.0, 0.0, 0.0),
        'has_geo': False,
        'has_pos': False,
        'textures': [],
        'type_hints': set(),
    }
    n = len(block)

    # Look for POS_ (4-byte header + 3 floats)
    i = 0
    while i <= n - 4:
        tag = block[i:i+4]
        if tag == b'POS_' and i + 16 <= n:
            result['pos'] = (rf(block, i+4), rf(block, i+8), rf(block, i+12))
            result['has_pos'] = True
        elif tag == b'MATR' and i + 52 <= n:
            # 3x4 row-major: translation at [3],[7],[11] (offsets 12,28,44 within matrix)
            result['pos'] = (rf(block, i+4+12), rf(block, i+4+28), rf(block, i+4+44))
            result['has_pos'] = True
        elif tag == b'POIN':
            result['has_geo'] = True
        elif tag == b'SURF':
            result['has_geo'] = True
        elif tag == b'TEXT' and i + 6 <= n:
            strlen = r16(block, i + 4)
            if strlen > 0 and i + 6 + strlen <= n:
                tex = block[i+6:i+6+strlen].rstrip(b'\x00').decode('ascii', errors='replace')
                if tex:
                    result['textures'].append(tex)
        elif tag == b'OMNI':
            result['type_hints'].add('light')
        elif tag == b'LMAP':
            result['type_hints'].add('lightmap')
        elif tag == b'2DOB':
            result['type_hints'].add('billboard')
        elif tag == b'LODM':
            result['type_hints'].add('LOD')
        i += 1

    return result


# ── BSPG/BSPT/GBSP quick-parse ─────────────────────────────────────────────────

def parse_bspg_count(data, offset, size):
    """Return (poly_count, bytes_consumed) from BSPG payload."""
    if offset + 2 > size:
        return 0, 0
    poly_count = r16(data, offset)
    return poly_count, 2  # full skip is handled by caller

def parse_bspt_count(data, offset, size):
    if offset + 2 > size:
        return 0, 0
    plane_count = r16(data, offset)
    return plane_count, 2 + plane_count * 22

def parse_gbsp_count(data, offset, size):
    if offset + 2 > size:
        return 0, 0
    node_count = r16(data, offset)
    return node_count, 2


# ── Main parser ────────────────────────────────────────────────────────────────

def inspect_asw(name, data):
    """
    Parse ASW byte string. Returns a result dict:
      version, objects, bspg_polys, bspt_planes, gbsp_nodes, tag_hist
    """
    n         = len(data)
    version   = ''
    objects   = []   # list of dicts: name, pos, has_geo, has_pos, type_hints, textures
    bspg_polys  = 0
    bspt_planes = 0
    gbsp_nodes  = 0
    tag_hist  = Counter()
    obj_open  = False
    expect_name = False
    level_name  = ''

    offset = 0
    while offset + 4 <= n:
        tag = data[offset:offset+4]
        offset += 4
        tag_hist[tag.decode('ascii', errors='replace')] += 1

        if tag == b'WRLD':
            pass

        elif tag == b'VERS':
            if offset + 4 <= n:
                version = data[offset:offset+4].decode('ascii', errors='replace')
                offset += 4

        elif tag == b'OBJS':
            expect_name = True
            obj_open    = False

        elif tag == b'OBJE':
            obj_open    = False
            expect_name = True

        elif tag == b'NAME':
            # u16 name length + name bytes
            if offset + 2 > n:
                break
            nlen = r16(data, offset)
            offset += 2
            raw_name = data[offset:offset + nlen].decode('ascii', errors='replace')
            offset  += nlen
            if not level_name:
                level_name = raw_name

            # Inline data block extends until the next top-level tag
            block_end = _find_next_top(data[offset:])
            block = data[offset:offset + block_end]
            inline = _parse_inline(block)

            if expect_name:
                obj = {
                    'name':       raw_name,
                    'pos':        inline['pos'],
                    'has_geo':    inline['has_geo'],
                    'has_pos':    inline['has_pos'],
                    'type_hints': inline['type_hints'],
                    'textures':   inline['textures'],
                }
                objects.append(obj)
                obj_open    = True
                expect_name = False

            offset += block_end

        elif tag == b'3DTM':
            offset += 48

        elif tag == b'BSPG':
            bspg_polys, _ = parse_bspg_count(data, offset, n)
            # Skip to next top-level tag (BSPG payload is large and complex)
            skip = _find_next_top(data[offset:])
            offset += skip

        elif tag == b'BSPT':
            bspt_planes, skip = parse_bspt_count(data, offset, n)
            if offset + skip <= n:
                offset += skip

        elif tag == b'GBSP':
            gbsp_nodes, _ = parse_gbsp_count(data, offset, n)
            skip = _find_next_top(data[offset:])
            offset += skip

        elif tag in (b'WROA', b'WPED', b'HPL_'):
            # u16 payload (always 0)
            offset += 2

        elif tag in (b'EEOF', b'EOF_', b'DATA'):
            break

        elif tag == b'GNDO':
            pass

        else:
            # Unknown top-level tag: scan forward to next known tag
            skip = _find_next_top(data[offset:])
            offset += skip

    return {
        'file':         name,
        'version':      version,
        'level_name':   level_name,
        'objects':      objects,
        'bspg_polys':   bspg_polys,
        'bspt_planes':  bspt_planes,
        'gbsp_nodes':   gbsp_nodes,
        'tag_hist':     dict(tag_hist),
    }


# ── Output formatters ──────────────────────────────────────────────────────────

def classify(obj):
    hints = obj['type_hints']
    if 'light' in hints:   return 'OMNI'
    if 'billboard' in hints: return '2DOB'
    if obj['has_geo']:     return 'GEO'
    if obj['has_pos']:     return 'POS'
    return 'META'


def print_report(result, show_tags=False):
    r = result
    print(f"── ASW: {r['file']} ──────────────────────────────")
    print(f"  Version   : {r['version']}")
    print(f"  Level name: {r['level_name']}")
    print(f"  Objects   : {len(r['objects'])}")
    print(f"  BSPG polys: {r['bspg_polys']}")
    print(f"  BSPT planes: {r['bspt_planes']}")
    print(f"  GBSP nodes : {r['gbsp_nodes']}")

    # Object breakdown by type
    by_type = Counter(classify(o) for o in r['objects'])
    print(f"\n  Type breakdown: " +
          "  ".join(f"{t}={c}" for t, c in sorted(by_type.items())))

    print(f"\n  {'Name':<48} {'Type':<6} {'Position'}")
    print(f"  {'────':<48} {'────':<6} {'────────'}")
    for obj in r['objects'][:200]:
        cls = classify(obj)
        px, py, pz = obj['pos']
        pos_str = f"({px:9.1f},{py:9.1f},{pz:9.1f})" if obj['has_pos'] else ''
        hints   = ','.join(sorted(obj['type_hints'])) if obj['type_hints'] else ''
        extra   = f"[{hints}]" if hints else ''
        print(f"  {obj['name']:<48} {cls:<6} {pos_str} {extra}")

    if len(r['objects']) > 200:
        print(f"  … ({len(r['objects']) - 200} more objects not shown)")

    if show_tags:
        print(f"\n  Tag histogram:")
        for tag, cnt in sorted(r['tag_hist'].items(), key=lambda x: -x[1]):
            print(f"    {tag}  {cnt}")


# ── Entry point ────────────────────────────────────────────────────────────────

def main():
    args      = sys.argv[1:]
    show_json = '--json' in args
    show_tags = '--tags' in args
    args = [a for a in args if not a.startswith('--')]

    if not args:
        print(__doc__)
        return 1

    path = args[0]
    entry_name = args[1] if len(args) > 1 else None

    try:
        loaded = load_asw_data(path, entry_name)
    except (OSError, SystemExit) as e:
        print(f"Error: {e}", file=sys.stderr)
        return 1

    # load_asw_data returns either (name, bytes) or list[(name, bytes)]
    if isinstance(loaded, list):
        results = [inspect_asw(n, d) for n, d in loaded]
    else:
        results = [inspect_asw(*loaded)]

    if show_json:
        out = []
        for r in results:
            r2 = dict(r)
            r2['objects'] = [
                {**o, 'type': classify(o), 'type_hints': list(o['type_hints'])}
                for o in r2['objects']
            ]
            out.append(r2)
        print(json.dumps(out if len(out) > 1 else out[0], indent=2))
    else:
        for r in results:
            print_report(r, show_tags=show_tags)

    return 0


if __name__ == '__main__':
    sys.exit(main())
