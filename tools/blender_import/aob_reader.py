#!/usr/bin/env python3
"""
Pure-Python AOB format parser (no bpy dependency).
Ported from sdk/external/aob_viewer/aob_parser.c and src/aob_loader.c.

Returns a model dict:
  vertices   : list of [x, y, z]           — global flat buffer (POIN, absolute indices)
  vert_argb  : list of int                  — per-vertex ARGB color (0xFFFFFFFF if absent)
  bones      : list of {'slot':int, 'mat':[f×12], 'parent_slot':int}  — 3DTM entries; parent_slot=-1 for roots
  objects    : list of {'name':str, 'alpha':int, 'surfaces':[...]}
               surface: {'texture':str, 'indices':[int], 'uv_indices':[int],
                          'argb_indices':[int], 'strip_lens':[int], 'alpha':int}
                        — the three index lists are parallel: SIND stores one
                          (vertex_idx, uv_idx, argb_idx) triple per strip corner
  vert_weights: dict  vi -> [(bone_slot, weight), ...]    (from BWGT)
  uv_table   : list of (u, v)               — from UVVE
  draw_verts : list of [x,y,z,u,v]          — UV-expanded vertices (may be empty)
  draw_indices: list of int                  — 0xFFFFFFFF = primitive restart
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

    POIN is unconditionally `u16 count` + `count * 12` bytes (3 floats), with
    no mode/stride branching whatsoever. Ground truth: decompiled
    FUN_8c0b8a06, the reader shared by POIN/NVER/BPNT/VERT, which reads
    exactly `count * 0xc` bytes — see AGENTS.md's "Vertex format (POIN)"
    section and parse_poin() in aob_parser.c.

    This function previously implemented a "simple mode vs complex mode"
    header scheme with a variable component count. That scheme is real, but
    it belongs to the unrelated OBLI tag (FUN_8c0b8638) and was copied onto
    POIN by mistake — the same mix-up aob_parser.c's OBLI comment calls out.
    On JACKHALFACTION.AOB it recovered 1232 of 3506 vertices.
    """
    n = len(data)
    if pos + 6 > n:
        return [], pos

    vert_count = _r16(data, pos + 4)
    p = pos + 6
    verts = []
    while len(verts) < vert_count and p + 12 <= n:
        verts.append([_rf(data, p), _rf(data, p + 4), _rf(data, p + 8)])
        p += 12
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


# ── Post-parse rebase ──────────────────────────────────────────────────────────
def _rebase_indices(model):
    """Turn SIND's per-object-local indices into global ones.

    SIND stores each corner's vertex_idx/uv_idx/argb_idx relative to the
    owning object's own POIN/UVVE/ARGB range, and commonly appears BEFORE
    those tags within the object's block, so the bases are only final once
    the whole stream has been walked. Direct port of the post-parse loop in
    aob_parser.c's aob_load().
    """
    vertices = model['vertices']
    uv_table = model['uv_table']
    nv, nuv = len(vertices), len(uv_table)

    for obj in model['objects']:
        vb, ub, ab = obj['vert_base'], obj['uv_base'], obj['argb_base']
        for surf in obj['surfaces']:
            surf['indices'] = [i + vb for i in surf['indices']]
            surf['uv_indices'] = [(i + ub) if 0 <= i + ub < nuv else 0
                                  for i in surf['uv_indices']]
            surf['argb_indices'] = [(i + ab) if 0 <= i + ab < nv else 0
                                    for i in surf['argb_indices']]


# ── UV-expanded draw vertex buffer ─────────────────────────────────────────────
def _build_draw_verts(vertices, objects, uv_table):
    """Expand strips into (position, uv) draw vertices.

    Each SIND corner already carries its own uv_idx, so a UV seam simply
    produces two corners that share a vertex_idx but differ in uv_idx — no
    seam reconstruction is needed. The previous implementation here tried to
    recover seams from an "OOB SIND index -> separate DL section" model that
    was retracted long ago for the C parsers; that model only ever appeared
    necessary because SIND was being misparsed (see the SIND handler).
    """
    if not uv_table:
        return [], []

    nv = len(vertices)
    key_to_dv = {}
    draw_verts = []
    draw_indices = []

    for obj in objects:
        for surf in obj['surfaces']:
            sind = surf['indices']
            if not sind:
                continue

            surf['draw_idx_start'] = len(draw_indices)
            n_entries = len(sind)
            uvs = surf['uv_indices']
            strip_lens = surf['strip_lens'] or [n_entries]

            idx = 0
            for slen in strip_lens:
                for _ in range(slen):
                    if idx >= n_entries:
                        break
                    poin_idx = sind[idx]
                    if not (0 <= poin_idx < nv):
                        draw_indices.append(PRIM_RESTART)
                        idx += 1
                        continue

                    uv_i = uvs[idx] if idx < len(uvs) else 0
                    if not (0 <= uv_i < len(uv_table)):
                        uv_i = 0

                    key = (poin_idx, uv_i)
                    dv = key_to_dv.get(key, -1)
                    if dv < 0:
                        dv = len(draw_verts)
                        key_to_dv[key] = dv
                        src = vertices[poin_idx]
                        u, v = uv_table[uv_i]
                        draw_verts.append([src[0], src[1], src[2], u, v])

                    draw_indices.append(dv)
                    idx += 1

                draw_indices.append(PRIM_RESTART)

            surf['draw_idx_count'] = len(draw_indices) - surf['draw_idx_start']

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
    argb_total = 0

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
            # vert_base/uv_base/argb_base: SIND's three per-corner indices are
            # LOCAL to this object's own POIN/UVVE/ARGB data, and SIND commonly
            # appears BEFORE them in the file, so the bases can only be filled
            # in when each table first contributes and applied in a post-parse
            # rebase pass. Mirrors aob_parser.c's aob_object_t fields exactly.
            cur_obj = {'name': name, 'alpha': 255, 'surfaces': [],
                       'vert_base': 0, 'vert_count': 0,
                       'uv_base': 0,   'uv_count': 0,
                       'argb_base': 0, 'argb_count': 0}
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
            # u16 point-count `n`, then n*3 u16s: every strip "point" (corner)
            # is an independent (vertex_idx, uv_idx, argb_idx) TRIPLE, not a
            # flat vertex-index list. Ground truth is the decompiled SURF
            # reader FUN_8c0b935c, and both C parsers (aob_parser.c's
            # build_draw_verts, src/aob_loader.c) already implement it this
            # way. Reading n flat u16s and advancing 6 + n*2 -- as this file
            # did until 2026-07-25 -- consumed only the first third of the
            # payload and desynchronized the tag stream after every SIND.
            if pos + 6 > n: break
            cnt = _r16(data, pos + 4)
            if cur_surf:
                base = pos + 6
                cur_surf['indices']      = [_r16(data, base + i * 6)     for i in range(cnt)]
                cur_surf['uv_indices']   = [_r16(data, base + i * 6 + 2) for i in range(cnt)]
                cur_surf['argb_indices'] = [_r16(data, base + i * 6 + 4) for i in range(cnt)]
            pos += 6 + cnt * 6

        elif tag == b'UVVE':
            # A file holds one or more UVVE tables (typically one per object);
            # they are APPENDED into a model-wide table, with each object
            # recording where its own contribution starts. The previous code
            # reassigned uv_table = [] here, so only the last object's UVs
            # survived and every earlier object indexed into the wrong table.
            if pos + 6 > n: break
            cnt = _r16(data, pos + 4)
            if cur_obj is not None and cur_obj['uv_count'] == 0:
                cur_obj['uv_base'] = len(uv_table)
            added = 0
            for i in range(cnt):
                off = pos + 6 + i * 8
                if off + 8 > n: break
                uv_table.append((_rf(data, off), _rf(data, off + 4)))
                added += 1
            if cur_obj is not None:
                cur_obj['uv_count'] += added
            pos += 6 + cnt * 8

        elif tag == b'ARGB':
            if pos + 6 > n: break
            cnt = _r16(data, pos + 4)
            if cur_obj is not None and cur_obj['argb_count'] == 0:
                cur_obj['argb_base'] = argb_total
            for i in range(min(cnt, last_poin_n)):
                vert_argb[last_poin_base + i] = _r32(data, pos + 6 + i * 4)
            if cur_obj is not None:
                cur_obj['argb_count'] += cnt
            argb_total += cnt
            pos += 6 + cnt * 4

        elif tag == b'POIN':
            verts, end_pos = _parse_poin(data, pos)
            last_poin_base = len(vertices)
            last_poin_n    = len(verts)
            if cur_obj is not None and cur_obj['vert_count'] == 0:
                cur_obj['vert_base'] = len(vertices)
            vertices.extend(verts)
            vert_argb.extend([0xFFFFFFFF] * len(verts))
            if cur_obj is not None:
                cur_obj['vert_count'] += len(verts)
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
                s = {'texture': '', 'indices': [], 'uv_indices': [],
                     'argb_indices': [], 'strip_lens': [],
                     'alpha': cur_obj['alpha']}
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

    _rebase_indices(model)

    dv, di = _build_draw_verts(
        model['vertices'], model['objects'], model['uv_table'])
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

    return model


def strips_to_tris(indices, strip_lens, n_verts):
    """Convert SIND triangle strips to a triangle list.

    `indices` are already global (rebased) vertex indices. The old
    `seam_map` parameter is gone: with SIND parsed as triples, an index that
    is genuinely out of range is a real error, not a seam to be remapped.
    """
    tris = []
    idx_pos = 0
    strips = strip_lens if strip_lens else [len(indices)]

    for slen in strips:
        strip = []
        for _ in range(slen):
            if idx_pos >= len(indices): break
            raw = indices[idx_pos]; idx_pos += 1
            if 0 <= raw < n_verts:
                strip.append(raw)
            else:
                # Genuinely out of range — flush and restart the strip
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
    for o in m['objects']:
        print(f"  Object '{o['name']}': {len(o['surfaces'])} surfaces")
