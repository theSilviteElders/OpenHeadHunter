#!/usr/bin/env python3
"""
Pure-Python AOB format parser (no bpy dependency).
Ported from sdk/external/aob_viewer/aob_parser.c and src/aob_loader.c.

Returns a model dict:
  vertices   : list of [x, y, z]           — global flat buffer (POIN, absolute indices)
  vert_argb  : list of int                  — per-vertex ARGB color (0xFFFFFFFF if absent)
  bones      : list of {'slot':int, 'mat':[f×12], 'parent_slot':int}  — 3DTM entries; parent_slot=-1 for roots
  objects    : list of {'name':str, 'alpha':int, 'surfaces':[...]}
               surface: {'texture':str, 'indices':[int], 'strip_lens':[int],
                          'alpha':int, 'n_dl_hints':int}
  vert_weights: dict  vi -> [(bone_slot, weight), ...]    (from BWGT)
  uv_table   : list of (u, v)               — from UVVE
  draw_verts : list of [x,y,z,u,v]          — UV-expanded vertices (may be empty)
  draw_indices: list of int                  — 0xFFFFFFFF = primitive restart
  seam_map   : dict  oob_idx -> base_idx    — from DL section
  bbox_min   : [x,y,z]
  bbox_max   : [x,y,z]
"""

import struct
import os

PRIM_RESTART = 0xFFFFFFFF

KNOWN_TAGS = {
    b'VERS', b'NAME', b'RADI', b'2DOB', b'ALPA', b'TREE', b'3DTM',
    b'PSLI', b'COLI', b'LGLI', b'LINK', b'CHLD',
    b'SURF', b'SURS', b'SURE', b'TEXT', b'TEXA', b'SLEN', b'SIND',
    b'UVVE', b'ARGB', b'POIN',
    b'DYN_', b'OBJ_', b'OBJS', b'3DND', b'2DND', b'4OBJ',
    b'EOA_', b'AOA_', b'ADDI', b'FILT', b'BILI', b'USRC', b'EEOF',
    b'BWGT', b'BONE', b'DATA',
}
IND4 = b'IND\x04'


def _is_known(data, i):
    t = data[i:i+4]
    return t == IND4 or t in KNOWN_TAGS


def _next_known(data, start):
    for i in range(start, len(data) - 3):
        if _is_known(data, i):
            return i
    return len(data)


def _r8(d, o):
    return d[o]

def _r16(d, o):
    return struct.unpack_from('<H', d, o)[0]

def _r32(d, o):
    return struct.unpack_from('<I', d, o)[0]

def _rf(d, o):
    return struct.unpack_from('<f', d, o)[0]


# ── POIN parser ────────────────────────────────────────────────────────────────
def _parse_poin(data, pos):
    """Returns ([xyz, ...], end_pos).
    Simple mode (cc=0, vc<=128): stride 12 (3 floats xyz).
    Complex mode: stride from data (comp_count * 4 bytes).
    """
    n = len(data)
    if pos + 6 > n:
        return [], pos

    vc_byte = _r8(data, pos + 4)
    cc_byte = _r8(data, pos + 5)
    p = pos + 6

    if cc_byte == 0 and 0 < vc_byte <= 128:
        vert_count = vc_byte
        comp = 3  # stride 12 — simple mode does NOT store w
    else:
        mode = _r16(data, pos + 4)
        if mode == 4:
            if p < n:
                p += 1
            mode = 3
        p += mode if 0 < mode < 4 else 0
        if p + 4 > n:
            return [], pos + 6
        vert_count = _r16(data, p); p += 2
        nc = _r16(data, p); p += 2
        if nc < 3 or nc > 4:
            return [], pos + 6
        comp = nc

    stride = comp * 4
    verts = []
    while len(verts) < vert_count and p + stride <= n:
        x = _rf(data, p)
        y = _rf(data, p + 4)
        z = _rf(data, p + 8)
        verts.append([x, y, z])
        p += stride
    return verts, p


# ── Header detection ───────────────────────────────────────────────────────────
def _find_tagstream_start(data):
    if len(data) < 4:
        return 0
    if data[:12] == b'DOWMAP01.PVR':
        return 0x05BC
    if data[:4] == b'DOWM':
        for i in range(8, len(data) - 3, 2):
            if _is_known(data, i):
                return i
        return 8
    return 0


# ── UV-seam map ────────────────────────────────────────────────────────────────
def _build_seam_map(hints_dl, hints_sind, n_verts):
    seam = {}
    for d, s in zip(hints_dl, hints_sind):
        if d >= n_verts and d < 512 and s < n_verts and d not in seam:
            seam[d] = s
        elif s >= n_verts and s < 512 and d < n_verts and s not in seam:
            seam[s] = d
    return seam


# ── UV-expanded draw vertex buffer ─────────────────────────────────────────────
def _build_draw_verts(vertices, objects, seam_map, uv_table,
                      hints_dl, hints_sind, hints_dlb):
    if not uv_table:
        return [], []

    nv = len(vertices)
    use_dl = bool(hints_dl)

    kpoin_list = []
    kuv_list   = []
    draw_verts   = []
    draw_indices = []
    hint_off = 0
    seq_uv   = 0

    for obj in objects:
        for surf in obj['surfaces']:
            sind = surf['indices']
            if not sind:
                continue
            n_dl = surf.get('n_dl_hints', 0)
            if use_dl and n_dl == 0:
                continue

            surf['draw_idx_start'] = len(draw_indices)
            n_entries = n_dl if use_dl else len(sind)
            strip_lens = surf['strip_lens'] or [n_entries]

            idx = 0
            for slen in strip_lens:
                for _ in range(slen):
                    if idx >= n_entries:
                        break
                    raw = sind[idx]
                    if raw < nv:
                        poin_idx = raw
                    elif raw in seam_map:
                        poin_idx = seam_map[raw]
                    else:
                        draw_indices.append(PRIM_RESTART)
                        if not use_dl:
                            seq_uv += 1
                        idx += 1
                        continue

                    if use_dl:
                        hi = hint_off + idx
                        uv_i = hints_dlb[hi] if hi < len(hints_dlb) else 0
                    else:
                        uv_i = seq_uv % len(uv_table)
                        seq_uv += 1

                    if uv_i >= len(uv_table):
                        uv_i = 0

                    dv = -1
                    for k in range(len(kpoin_list)):
                        if kpoin_list[k] == poin_idx and kuv_list[k] == uv_i:
                            dv = k
                            break

                    if dv < 0:
                        if len(draw_verts) >= 8192:
                            draw_indices.append(PRIM_RESTART)
                            idx += 1
                            continue
                        dv = len(draw_verts)
                        kpoin_list.append(poin_idx)
                        kuv_list.append(uv_i)
                        src = vertices[poin_idx]
                        u, v = uv_table[uv_i]
                        draw_verts.append([src[0], src[1], src[2], u, v])

                    draw_indices.append(dv)
                    idx += 1

                draw_indices.append(PRIM_RESTART)

            surf['draw_idx_count'] = len(draw_indices) - surf['draw_idx_start']
            if use_dl:
                hint_off += n_dl

    return draw_verts, draw_indices


# ── Tag-stream parser ──────────────────────────────────────────────────────────
def _parse_tagstream(data, start):
    n = len(data)
    pos = start

    vertices  = []
    vert_argb = []
    bones     = []
    objects   = []
    vert_weights = {}

    uv_table  = []
    hints_dl   = []
    hints_sind = []
    hints_dlb  = []

    cur_obj  = None
    cur_surf = None
    surf_remaining = 0

    # Bone hierarchy tracking.
    # CHLD val = child count for the NEXT bone (NOT a slot number).
    # Bones are numbered sequentially in depth-first traversal order.
    # LINK (bone_seq_idx, vertex_count) references this sequential index.
    _bone_seq   = 0          # sequential bone counter (0, 1, 2, ...)
    _pend_chld  = 0          # child count set by most recent CHLD tag
    _hier_stack = []         # [(parent_seq_idx, remaining_children), ...]
    _skel_done  = False      # True after first OBJS/SURF/SURS — 3DTM after that = surface transforms

    def _hier_decrement():
        """Cascade-decrement after a leaf bone (child count 0) is added."""
        while _hier_stack:
            _hier_stack[-1][1] -= 1
            if _hier_stack[-1][1] > 0:
                break
            _hier_stack.pop()

    last_link_bone = -1      # sequential bone index from most recent LINK tag

    last_poin_base = 0
    last_poin_n    = 0

    texa_names = []

    while pos + 4 <= n:
        if not _is_known(data, pos):
            nxt = _next_known(data, pos + 2)
            if nxt >= n:
                break
            pos = nxt

        tag = data[pos:pos+4]

        if tag == b'VERS':
            pos += 8

        elif tag == b'RADI':
            pos += 8

        elif tag == b'NAME':
            if pos + 6 > n: break
            slen = _r16(data, pos + 4)
            if pos + 6 + slen > n: break
            name = data[pos+6 : pos+6+slen].split(b'\x00')[0].decode('latin-1', errors='replace')
            cur_obj = {'name': name, 'alpha': 255, 'surfaces': []}
            objects.append(cur_obj)
            cur_surf = None
            pos += 6 + slen

        elif tag == b'ALPA':
            if cur_obj and pos + 5 <= n:
                cur_obj['alpha'] = _r8(data, pos + 4)
            pos += 5

        elif tag == b'3DTM':
            if pos + 52 <= n and not _skel_done:
                mat = [_rf(data, pos + 4 + i * 4) for i in range(12)]
                parent = _hier_stack[-1][0] if _hier_stack else -1
                bones.append({'slot': _bone_seq, 'mat': mat, 'parent_slot': parent})
                n_children = _pend_chld
                _pend_chld  = 0
                if n_children > 0:
                    _hier_stack.append([_bone_seq, n_children])
                else:
                    _hier_decrement()
                _bone_seq += 1
            pos += 52

        elif tag == b'TREE':
            # val = total bone count in this subtree; hierarchy depth is tracked via CHLD
            pos += 6

        elif tag == b'CHLD':
            # val = number of direct children for the NEXT 3DTM bone
            if pos + 6 <= n:
                _pend_chld = _r16(data, pos + 4)
            pos += 6

        elif tag == b'LINK':
            # (seq_bone_idx, vertex_group_size) pairs — first entry gives the controlling bone
            if pos + 6 > n: break
            cnt = _r16(data, pos + 4)
            if cnt > 0 and pos + 8 <= n:
                last_link_bone = _r16(data, pos + 6)
            pos += 6 + cnt * 4

        elif tag in (b'PSLI', b'COLI', b'LGLI'):
            if pos + 6 > n: break
            cnt = _r16(data, pos + 4)
            pos += 6 + cnt * 2

        elif tag == b'SURF':
            if pos + 6 > n: break
            surf_remaining = _r16(data, pos + 4)
            _skel_done = True
            pos += 6

        elif tag == b'TEXT':
            if pos + 6 > n: break
            slen = _r16(data, pos + 4)
            if cur_surf:
                cur_surf['texture'] = data[pos+6:pos+6+slen].split(b'\x00')[0].decode('latin-1', errors='replace')
            pos += 6 + slen

        elif tag == b'TEXA':
            p2 = pos + 4
            texa_names = []
            while p2 + 2 < n and len(texa_names) < 32:
                if p2 + 4 <= n and _is_known(data, p2):
                    break
                slen = _r16(data, p2); p2 += 2
                if slen == 0 or p2 + slen > n: break
                texa_names.append(data[p2:p2+slen].split(b'\x00')[0].decode('latin-1', errors='replace'))
                p2 += slen
                if len(texa_names) == 1 and p2 + 4 <= n and not _is_known(data, p2):
                    peek = _r16(data, p2)
                    if peek == 0 or peek > 128:
                        p2 += 4
            pos = p2

        elif tag == b'SLEN':
            if pos + 6 > n: break
            ns = _r16(data, pos + 4)
            if cur_surf:
                cur_surf['strip_lens'] = [_r8(data, pos + 6 + i) for i in range(ns)]
            pos += 6 + ns

        elif tag == b'SIND':
            if pos + 6 > n: break
            cnt = _r16(data, pos + 4)
            if cur_surf:
                cur_surf['indices'] = [_r16(data, pos + 6 + i * 2) for i in range(cnt)]
            # DL section detection
            if cur_surf and cnt > 0:
                sind_end = pos + 6 + cnt * 2
                nxt_known = _next_known(data, sind_end)
                if nxt_known > sind_end and (nxt_known - sind_end) == cnt * 4:
                    dl_start = len(hints_dl)
                    for i in range(cnt):
                        dl_a = _r16(data, sind_end + i * 4)
                        dl_b = _r16(data, sind_end + i * 4 + 2)
                        sind_i = cur_surf['indices'][i]
                        hints_dl.append(dl_a)
                        hints_sind.append(sind_i)
                        hints_dlb.append(dl_b)
                    cur_surf['n_dl_hints'] = cnt
            pos += 6 + cnt * 2

        elif tag == b'UVVE':
            if pos + 6 > n: break
            cnt = _r16(data, pos + 4)
            uv_table = []
            for i in range(cnt):
                off = pos + 6 + i * 8
                if off + 8 > n: break
                uv_table.append((_rf(data, off), _rf(data, off + 4)))
            pos += 6 + cnt * 8

        elif tag == b'ARGB':
            if pos + 6 > n: break
            cnt = _r16(data, pos + 4)
            for i in range(min(cnt, last_poin_n)):
                vert_argb[last_poin_base + i] = _r32(data, pos + 6 + i * 4)
            pos += 6 + cnt * 4

        elif tag == b'POIN':
            verts, end_pos = _parse_poin(data, pos)
            last_poin_base = len(vertices)
            last_poin_n    = len(verts)
            vertices.extend(verts)
            vert_argb.extend([0xFFFFFFFF] * len(verts))
            pos = end_pos

        elif tag == b'BWGT':
            if pos + 6 > n: break
            cnt = _r16(data, pos + 4)
            p2 = pos + 6
            vert_offset = len(vertices) - cnt
            if vert_offset < 0: vert_offset = 0
            for i in range(cnt):
                vi = vert_offset + i
                if p2 + 8 > n: break
                bone_idx = _r16(data, p2); p2 += 2
                weight   = _rf(data, p2);  p2 += 4
                child_cnt = _r16(data, p2); p2 += 2
                if vi not in vert_weights:
                    vert_weights[vi] = []
                vert_weights[vi].append((bone_idx, weight))
                for _ in range(child_cnt):
                    if p2 + 6 > n: break
                    cb = _r16(data, p2); p2 += 2
                    cw = _rf(data, p2);  p2 += 4
                    vert_weights[vi].append((cb, cw))
            pos = p2

        elif data[pos:pos+4] == IND4:
            pos += 4

        elif tag == b'SURS':
            if surf_remaining > 0 and cur_obj is not None:
                s = {'texture': '', 'indices': [], 'strip_lens': [],
                     'alpha': cur_obj['alpha'], 'n_dl_hints': 0}
                cur_obj['surfaces'].append(s)
                cur_surf = s
                surf_remaining -= 1
            pos += 4

        else:
            # Section markers + unknowns
            pos += 4

    # parent_slot already set for each bone during parsing via _hier_stack.

    return {
        'vertices': vertices,
        'vert_argb': vert_argb,
        'bones': bones,
        'objects': objects,
        'vert_weights': vert_weights,
        'uv_table': uv_table,
        '_hints_dl':   hints_dl,
        '_hints_sind': hints_sind,
        '_hints_dlb':  hints_dlb,
    }


# ── Public API ─────────────────────────────────────────────────────────────────
def load(path):
    """Parse an AOB file. Returns model dict or None on error."""
    try:
        with open(path, 'rb') as f:
            data = f.read()
    except OSError as e:
        print(f"aob_reader: cannot open '{path}': {e}")
        return None

    start = _find_tagstream_start(data)
    model = _parse_tagstream(data, start)
    model['path'] = path

    nv = len(model['vertices'])
    seam = _build_seam_map(model['_hints_dl'], model['_hints_sind'], nv)
    model['seam_map'] = seam

    dv, di = _build_draw_verts(
        model['vertices'], model['objects'], seam, model['uv_table'],
        model['_hints_dl'], model['_hints_sind'], model['_hints_dlb']
    )
    model['draw_verts']   = dv
    model['draw_indices'] = di

    # Bounding box
    if model['vertices']:
        xs = [v[0] for v in model['vertices']]
        ys = [v[1] for v in model['vertices']]
        zs = [v[2] for v in model['vertices']]
        model['bbox_min'] = [min(xs), min(ys), min(zs)]
        model['bbox_max'] = [max(xs), max(ys), max(zs)]
    else:
        model['bbox_min'] = [0, 0, 0]
        model['bbox_max'] = [0, 0, 0]

    # Clean up internal hint arrays
    del model['_hints_dl'], model['_hints_sind'], model['_hints_dlb']

    return model


def strips_to_tris(indices, strip_lens, seam_map, n_verts):
    """Convert SIND triangle strips to triangle list.
    Returns list of (i0, i1, i2) with resolved indices.
    """
    tris = []
    idx_pos = 0
    strips = strip_lens if strip_lens else [len(indices)]

    for slen in strips:
        strip = []
        for _ in range(slen):
            if idx_pos >= len(indices): break
            raw = indices[idx_pos]; idx_pos += 1
            if raw < n_verts:
                strip.append(raw)
            elif raw in seam_map:
                strip.append(seam_map[raw])
            else:
                # OOB without seam mapping — restart strip
                for j in range(len(strip) - 2):
                    a, b, c = strip[j], strip[j+1], strip[j+2]
                    if j % 2 == 0: tris.append((a, b, c))
                    else:          tris.append((b, a, c))
                strip = []
        for j in range(len(strip) - 2):
            a, b, c = strip[j], strip[j+1], strip[j+2]
            if j % 2 == 0: tris.append((a, b, c))
            else:          tris.append((b, a, c))

    return [(a, b, c) for a, b, c in tris if a != b and b != c and a != c]


def prim_restart_to_tris(draw_indices):
    """Convert primitive-restart strip (draw_indices) to triangle list."""
    tris = []
    strip = []
    for idx in draw_indices:
        if idx == PRIM_RESTART:
            for j in range(len(strip) - 2):
                a, b, c = strip[j], strip[j+1], strip[j+2]
                if j % 2 == 0: tris.append((a, b, c))
                else:          tris.append((b, a, c))
            strip = []
        else:
            strip.append(idx)
    for j in range(len(strip) - 2):
        a, b, c = strip[j], strip[j+1], strip[j+2]
        if j % 2 == 0: tris.append((a, b, c))
        else:          tris.append((b, a, c))
    return [(a, b, c) for a, b, c in tris if a != b and b != c and a != c]


if __name__ == '__main__':
    import sys
    if len(sys.argv) < 2:
        print(f"Usage: {sys.argv[0]} <file.AOB>")
        sys.exit(1)
    m = load(sys.argv[1])
    if not m:
        sys.exit(1)
    print(f"AOB: {m['path']}")
    print(f"  Vertices : {len(m['vertices'])}")
    print(f"  Bones    : {len(m['bones'])}")
    print(f"  Objects  : {len(m['objects'])}")
    print(f"  UV table : {len(m['uv_table'])}")
    print(f"  Draw verts: {len(m['draw_verts'])}")
    print(f"  Seam map : {len(m['seam_map'])} entries")
    for o in m['objects']:
        print(f"  Object '{o['name']}': {len(o['surfaces'])} surfaces")
