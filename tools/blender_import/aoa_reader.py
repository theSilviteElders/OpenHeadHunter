#!/usr/bin/env python3
"""
Pure-Python AOA/AIA animation parser (no bpy dependency).

Ground-truthed 2026-07-15 against the real Dreamcast loaders FUN_8c0bcf24
(.AOA, @8c0bcf24) and FUN_8c0bdaac (.AIA/IANI, @8c0bdaac), decompiled in
ghidra_output/cd1/1ST_READ.BIN/ -- see src/aoa_loader.c and
sdk/external/aob_viewer/aob_anim.c for the C ports of the same finding and
AGENTS.md's "ANGL keyframe format" / "IANI" sections for the full writeup.
This SUPERSEDES a much older, never-Ghidra-derived 48-byte-fixed-ANGL-record
guess this file used to implement (confirmed via `git log`: that guess never
cited any FUN_ address) and a multi-branch, byte-count-guessing IANI
heuristic -- both were structurally wrong, not just imprecise.

Key findings:
  - .AOA's `ANGL` tag is a per-bone, per-quaternion-component run-length
    keyframe stream (see _parse_angl_channel), NOT a fixed-size record
    array. There is NO per-bone translation channel at all.
  - `NUM_`'s two u16 fields are (frame_count, bone_count) -- not
    (frame_count, fps). fps is not encoded anywhere in either format and is
    defaulted to 30 (playback speed only, doesn't affect pose).
  - .AIA's `IANI` format is unconditionally VERS(4B) -> NUM_(u16 bone_count)
    -> DATA(12-byte world-XYZ preamble + bone_count x 16-byte quaternion
    records {qx,qy,qz,qw}) -> EOF_. The old "Format A" (16-byte preamble +
    axis-angle) never corresponded to a real code path.
  - Root motion (POSI/POS2/HGT_) uses the SAME run-length decoder as ANGL,
    just with a different (slot_count, channels) shape -- POSI=(1,3),
    POS2=(2,3), HGT_=(1,1). Not applied here (Blender import has no root
    motion consumer), but tag-stream traversal skips it via the same
    known-tag resync used elsewhere rather than trying to interpret it.

Supports:
  .AIA  — IANI container (single clip, bone_count from NUM_)
  .AOA  — AOA_ container (one ANIM clip observed in every real file so far)

Clip dict:
  name        : str
  bone_count  : int
  frame_count : int
  fps         : int
  keyframes   : dict (bone_idx, frame_idx) -> (tx, ty, tz, qx, qy, qz, qw)
                tx/ty/tz are always 0.0 for .AOA (no translation channel);
                for .AIA they hold the single clip-level world XYZ preamble
                on bone 0 only (frame 0), 0.0 elsewhere -- see _parse_iani.
"""

import struct, os, math

def _r32(d, o): return struct.unpack_from('<I', d, o)[0]
def _r16(d, o): return struct.unpack_from('<H', d, o)[0]
def _rf(d,  o): return struct.unpack_from('<f', d, o)[0]

def _tag(s):
    b = s.encode('ascii')
    return b[0] | (b[1] << 8) | (b[2] << 16) | (b[3] << 24)

TAG_AOA_ = _tag('AOA_')
TAG_ANIM = _tag('ANIM')
TAG_MANI = _tag('MANI')
TAG_DYNA = _tag('DYNA')
TAG_RADI = _tag('RADI')
TAG_EXPL = _tag('EXPL')
TAG_OBJ_ = _tag('OBJ_')
TAG_BONE = _tag('BONE')
TAG_VERS = _tag('VERS')
TAG_APOS = _tag('APOS')
TAG_LOOP = _tag('LOOP')
TAG_LOCL = _tag('LOCL')
TAG_NUM_ = _tag('NUM_')
TAG_ALLI = _tag('ALLI')
TAG_ALPA = _tag('ALPA')
TAG_COMP = _tag('COMP')
TAG_ANGL = _tag('ANGL')
TAG_POSI = _tag('POSI')
TAG_POS2 = _tag('POS2')
TAG_HGT_ = _tag('HGT_')
TAG_DATA = _tag('DATA')
TAG_EOA_ = _tag('EOA_')
TAG_EOF_ = _tag('EOF_')
TAG_IANI = _tag('IANI')
TAG_USRN = _tag('USRN')

_KNOWN_TAGS = {
    TAG_AOA_, TAG_ANIM, TAG_MANI, TAG_DYNA, TAG_RADI, TAG_EXPL, TAG_OBJ_, TAG_BONE,
    TAG_VERS, TAG_APOS, TAG_LOOP, TAG_LOCL, TAG_NUM_, TAG_ALLI, TAG_ALPA, TAG_COMP,
    TAG_ANGL, TAG_POSI, TAG_POS2, TAG_HGT_, TAG_DATA, TAG_EOA_, TAG_EOF_,
}


def _find_next_known_tag(data, start, limit):
    """Scan forward for the next tag from _KNOWN_TAGS. Returns `limit` if none found."""
    for s in range(start, limit - 3):
        if _r32(data, s) in _KNOWN_TAGS:
            return s
    return limit


def _normalize_q(qx, qy, qz, qw):
    ql2 = qx*qx + qy*qy + qz*qz + qw*qw
    if ql2 > 1e-10:
        inv = 1.0 / math.sqrt(ql2)
        return qx*inv, qy*inv, qz*inv, qw*inv
    return 0.0, 0.0, 0.0, 1.0  # identity


# ── ANGL run-length channel decoder ──────────────────────────────────────────
def _parse_angl_channel(data, pos, end, frame_count):
    """Decode one RLE channel stream into a dense frame_count-length list.
    See src/aoa_loader.c's parse_angl_channel() for the ground-truthed
    layout (RANGE vs COMPACT/cubic-polynomial segments)."""
    out = [0.0] * frame_count
    if pos + 4 > end:
        return out, pos
    n = _r32(data, pos); pos += 4
    for _ in range(n):
        if pos + 4 > end:
            break
        h0 = _r16(data, pos)
        h1 = _r16(data, pos + 2)
        pos += 4
        start = h0 & 0x7fff
        if not (h0 & 0x8000):
            rng = h1 - start + 1
            if rng < 0:
                rng = 0
            for i in range(rng):
                if pos + 4 > end:
                    break
                v = _rf(data, pos); pos += 4
                fi = start + i
                if 0 <= fi < frame_count:
                    out[fi] = v
        else:
            a = [0.0, 0.0, 0.0, 0.0]
            for i in range(4):
                if pos + 4 > end:
                    break
                a[i] = _rf(data, pos); pos += 4
            endf = h1
            fi = start
            while fi <= endf and fi < frame_count:
                if fi >= 0:
                    dt = float(fi - start)
                    out[fi] = a[0] + a[1]*dt + a[2]*dt*dt + a[3]*dt*dt*dt
                fi += 1
    return out, pos


def _parse_angl_block(data, pos, end, bone_count, frame_count):
    """Decode a full ANGL block (bone_count bones x 4 quaternion-component
    channels) into {(bone,frame): (0,0,0,qx,qy,qz,qw)}."""
    kf = {}
    for b in range(bone_count):
        ch = [None] * 4
        for c in range(4):
            ch[c], pos = _parse_angl_channel(data, pos, end, frame_count)
        for f in range(frame_count):
            kf[(b, f)] = (0.0, 0.0, 0.0, ch[0][f], ch[1][f], ch[2][f], ch[3][f])
    return kf, pos


def _parse_root_group(data, pos, end, slot_count, channels, frame_count):
    """Decode a root-motion RLE run-group (POSI/POS2/HGT_) -- same shared
    decoder as ANGL, different (slot_count, channels) shape. Result is
    parsed for correct tag-stream traversal but not returned/used (no root
    motion consumer in Blender import)."""
    for _s in range(slot_count):
        for _c in range(channels):
            _vals, pos = _parse_angl_channel(data, pos, end, frame_count)
    return pos


# ── IANI (.AIA) ───────────────────────────────────────────────────────────────
def _parse_iani(data, off, sz):
    """Parse IANI clip (.AIA files). off points past the IANI tag.
    Ground-truthed 2026-07-15 against FUN_8c0bdaac (@8c0bdaac) and its
    5-entry tag table {IANI, VERS, NUM_, DATA, EOF_} (found as an isolated
    literal pointer array at vaddr 0x8c13dba0). Unconditional structure, no
    format branching: VERS(4B) -> NUM_(u16 bone_count) -> DATA(12-byte world
    XYZ preamble + bone_count x 16-byte quaternion records) -> EOF_.
    Validated byte-exact on real files: parse lands exactly on EOF_ with 0
    leftover bytes, every quaternion has norm^2 ~= 1.0000.
    """
    bone_count = 0
    kf = {}
    have_data = False

    while off + 4 <= sz:
        tag = _r32(data, off); off += 4
        if tag == TAG_VERS:
            off += 4  # version string, e.g. "0100"
        elif tag == TAG_NUM_:
            if off + 2 <= sz:
                bone_count = _r16(data, off)
            off += 2
        elif tag == TAG_DATA:
            if off + 12 > sz or bone_count <= 0:
                break
            wx, wy, wz = _rf(data, off), _rf(data, off + 4), _rf(data, off + 8)
            off += 12
            for i in range(bone_count):
                if off + 16 > sz:
                    break
                qx, qy, qz, qw = _normalize_q(
                    _rf(data, off), _rf(data, off + 4), _rf(data, off + 8), _rf(data, off + 12))
                tx, ty, tz = (wx, wy, wz) if i == 0 else (0.0, 0.0, 0.0)
                kf[(i, 0)] = (tx, ty, tz, qx, qy, qz, qw)
                off += 16
            have_data = True
        elif tag == TAG_EOF_:
            break
        else:
            break  # unexpected -- bail rather than misread further

    if not have_data:
        return None

    return {
        'name': '', 'bone_count': bone_count,
        'frame_count': 1, 'fps': 30, 'keyframes': kf,
    }


# ── AOA_ clip ─────────────────────────────────────────────────────────────────
def _parse_aoa_anim(data, off, sz):
    """Parse one ANIM block inside an AOA_ container. `off` points past the
    ANIM tag. Ground-truthed 2026-07-15 against FUN_8c0bcf24 (@8c0bcf24) and
    its 23-entry tag dispatch table (literal pointer array at vaddr
    0x8c13da54) -- sequential per-tag dispatch, matching the real loader's
    own control flow, not a two-phase lookahead.
    """
    bone_count = 0
    frame_count = 0
    kf = None
    have_angl = False

    while off + 4 <= sz:
        tag = _r32(data, off); off += 4
        if tag in (TAG_MANI, TAG_DYNA, TAG_EXPL, TAG_OBJ_, TAG_BONE, TAG_COMP):
            pass  # bare markers, no payload
        elif tag in (TAG_APOS, TAG_LOOP):
            off += 4  # nested sub-tag marker, e.g. "NO__"/"END_", always 4 bytes
        elif tag == TAG_VERS:
            off += 4  # ASCII version string, e.g. "0201"
        elif tag == TAG_RADI:
            off += 4  # bounding radius float, not needed here
        elif tag == TAG_LOCL:
            off += 4
        elif tag == TAG_NUM_:
            if off + 4 <= sz:
                frame_count = _r16(data, off)
                bone_count  = _r16(data, off + 2)
            off += 4
        elif tag == TAG_ALLI:
            n = _r16(data, off) if off + 2 <= sz else 0
            off += 2 + n
        elif tag == TAG_ALPA:
            off += 1
        elif tag == TAG_DATA:
            pass  # bare marker immediately preceding ANGL
        elif tag == TAG_ANGL:
            if kf is None and bone_count > 0 and frame_count > 0:
                end = _find_next_known_tag(data, off, sz)
                kf, off = _parse_angl_block(data, off, end, bone_count, frame_count)
                have_angl = True
            else:
                off = _find_next_known_tag(data, off, sz)
        elif tag in (TAG_POSI, TAG_POS2):
            if frame_count > 0:
                slots = 1 if tag == TAG_POSI else 2
                end = _find_next_known_tag(data, off, sz)
                off = _parse_root_group(data, off, end, slots, 3, frame_count)
            else:
                off = _find_next_known_tag(data, off, sz)
        elif tag == TAG_HGT_:
            if frame_count > 0:
                end = _find_next_known_tag(data, off, sz)
                off = _parse_root_group(data, off, end, 1, 1, frame_count)
            else:
                off = _find_next_known_tag(data, off, sz)
        elif tag in (TAG_EOA_, TAG_EOF_):
            break
        else:
            off = _find_next_known_tag(data, off, sz)
            if off >= sz:
                break

    if not have_angl:
        return None

    return {
        'name': '', 'bone_count': bone_count,
        'frame_count': frame_count, 'fps': 30, 'keyframes': kf,
    }


# ── Public API ─────────────────────────────────────────────────────────────────
def load_bytes(data, name='unknown'):
    """Parse AOA/AIA from bytes. Returns list of clip dicts (may be empty)."""
    n     = len(data)
    clips = []
    if n < 4:
        return clips

    magic = _r32(data, 0)

    if magic == TAG_IANI:
        clip = _parse_iani(data, 4, n)
        if clip:
            clips = [clip]
    else:
        # Matches src/aoa_loader.c's aoa_parse(): the AOA_ magic + 4-byte
        # pad is optional -- some real files (e.g. CROUCH_STAND_ROTATE.AOA,
        # STRAFE_RIGHT.AOA) start directly with ANIM, no AOA_ header at
        # all. Skip the magic+pad only if present; either way the tag loop
        # below is identical.
        off = 8 if magic == TAG_AOA_ else 0
        while off + 4 <= n:
            tag = _r32(data, off); off += 4
            if tag == TAG_ANIM:
                clip = _parse_aoa_anim(data, off, n)
                if clip:
                    clips.append(clip)
                while off + 4 <= n:
                    t = _r32(data, off); off += 4
                    if t == TAG_EOA_ or t == TAG_EOF_: break
            elif tag == TAG_EOF_:
                break

    for i, c in enumerate(clips):
        if not c['name']:
            c['name'] = f"{name}_{i}" if len(clips) > 1 else name

    return clips


def load(path):
    """Load .AOA or .AIA animation file. Returns list of clip dicts (may be empty)."""
    try:
        with open(path, 'rb') as f:
            data = f.read()
    except OSError as e:
        print(f"aoa_reader: cannot open '{path}': {e}")
        return []
    base = os.path.splitext(os.path.basename(path))[0]
    return load_bytes(data, base)


if __name__ == '__main__':
    import sys
    if len(sys.argv) < 2:
        print(f"Usage: {sys.argv[0]} <file.AOA|.AIA>"); sys.exit(1)
    clips = load(sys.argv[1])
    print(f"{len(clips)} clip(s) in '{sys.argv[1]}'")
    for c in clips:
        kf = c['keyframes']
        print(f"  '{c['name']}': {c['bone_count']} bones, "
              f"{c['frame_count']} frames @ {c['fps']}fps, {len(kf)} keyframes")
