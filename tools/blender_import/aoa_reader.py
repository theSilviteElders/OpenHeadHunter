#!/usr/bin/env python3
"""
Pure-Python AOA/AIA animation parser (no bpy dependency).
Ported from src/aoa_loader.c.

Supports:
  .AIA  — IANI container (single clip, bone_count from NUM_)
  .AOA  — AOA_ container (multiple ANIM clips, bone_count inferred from ANGL records)

Clip dict:
  name        : str
  bone_count  : int
  frame_count : int
  fps         : int
  keyframes   : dict (bone_idx, frame_idx) -> (tx, ty, tz, qx, qy, qz, qw)
"""

import struct, os, math

def _r32(d, o): return struct.unpack_from('<I', d, o)[0]
def _r16(d, o): return struct.unpack_from('<H', d, o)[0]
def _rf(d,  o): return struct.unpack_from('<f', d, o)[0]

TAG_AOA_  = 0x5F414F41  # AOA_
TAG_IANI  = 0x494E4149  # IANI
TAG_ANIM  = 0x4D494E41  # ANIM
TAG_ANGL  = 0x4C474E41  # ANGL
TAG_POS2  = 0x32534F50  # POS2
TAG_HGT_  = 0x5F544748  # HGT_
TAG_EOA_  = 0x5F414F45  # EOA_
TAG_EOF_  = 0x5F464F45  # EOF_
TAG_USRN  = 0x4E525355  # USRN (user name, marks real EOF_ vs embedded float)
TAG_DATA  = 0x41544144  # DATA
TAG_NUM_  = 0x5F4D554E  # NUM_
TAG_LOOP  = 0x504F4F4C  # LOOP
TAG_END_  = 0x5F444E45  # END_
TAG_COMP  = 0x504D4F43  # COMP
TAG_ALPA  = 0x41504C41  # ALPA
TAG_VERS  = 0x53524556  # VERS
TAG_RADI  = 0x49444152  # RADI
TAG_DYNA  = 0x414E5944  # DYNA

ANGL_SIZE = 48
_ANGL_END_TAGS = {TAG_POS2, TAG_HGT_, TAG_EOA_, TAG_EOF_}


def _find_angl_end(data, start):
    """Byte-scan for next POS2/HGT_/EOA_/EOF_ after ANGL data."""
    n = len(data)
    for i in range(start, n - 3):
        t = _r32(data, i)
        if t in _ANGL_END_TAGS:
            return i
    return n


def _parse_angl_records(data, start, end, bone_count, frame_count):
    """Parse 48-byte ANGL keyframe records into {(bi,fi): (tx,ty,tz,qx,qy,qz,qw)}."""
    kf = {}
    off = start
    while off + ANGL_SIZE <= end:
        hdr = _r32(data, off)
        bi  = hdr & 0xFFFF
        f16 = _r16(data, off + 24)          # 1-based frame index
        fi  = (f16 - 1) if f16 > 0 else 0
        tx  = _rf(data, off + 8)
        ty  = _rf(data, off + 12)
        tz  = _rf(data, off + 16)
        qx  = _rf(data, off + 32)
        qy  = _rf(data, off + 36)
        qz  = _rf(data, off + 40)
        qw  = _rf(data, off + 44)
        ql2 = qx*qx + qy*qy + qz*qz + qw*qw
        if ql2 < 0.5 or ql2 > 1.5:
            rem = 1.0 - (qx*qx + qy*qy + qz*qz)
            qw  = math.sqrt(rem) if rem > 0 else 0.0
        if bi < bone_count and 0 <= fi < frame_count:
            kf[(bi, fi)] = (tx, ty, tz, qx, qy, qz, qw)
        off += ANGL_SIZE
    return kf


# ── IANI (.AIA) ───────────────────────────────────────────────────────────────
def _normalize_q(qx, qy, qz, qw):
    ql2 = qx*qx + qy*qy + qz*qz + qw*qw
    if ql2 > 1e-10:
        inv = 1.0 / math.sqrt(ql2)
        return qx*inv, qy*inv, qz*inv, qw*inv
    return 0.0, 0.0, 0.0, 1.0  # identity


def _parse_iani(data, off, sz):
    """Parse IANI clip (AIA files). off points past the IANI tag.
    Two sub-formats detected from real_avail (data_off to EOF_):
      Format A (real_avail = (bc+1)*16): 16-byte XYZ preamble + bc axis-angle records.
        Encoding: {unit_axis_x, unit_axis_y, unit_axis_z, cos(half_angle)}.
        EOF_ bytes at end of last record are embedded float data (not a real tag).
      Format B (real_avail = 12 + bc*16): 12-byte XYZ preamble + bc raw-quaternion records.
        EOF_ is a real tag followed by USRN (exporter metadata).
    Both formats normalize the resulting quaternion.
    """
    bone_count = 0
    data_off   = -1

    while off + 4 <= sz:
        tag = _r32(data, off); off += 4
        if tag == TAG_VERS:
            if off + 4 <= sz: off += 4
        elif tag == TAG_NUM_:
            if off + 2 <= sz:
                bone_count = _r16(data, off); off += 2
        elif tag == TAG_DATA:
            data_off = off
            break  # stop here — data section is raw floats, not more tags
        elif tag == TAG_EOF_:
            break

    if data_off < 0 or bone_count <= 0:
        return None

    # Determine real data_end: scan for EOF_ followed by USRN (exporter metadata).
    # If EOF_ is followed by USRN → real EOF_, data ends there.
    # If not → EOF_ bytes are embedded in bone 22's last float (false positive), data goes to sz.
    data_end = sz
    for scan_off in range(data_off, sz - 3, 4):
        if _r32(data, scan_off) == TAG_EOF_:
            after = _r32(data, scan_off + 4) if scan_off + 8 <= sz else 0
            if after == TAG_USRN:
                data_end = scan_off
            break

    real_avail = data_end - data_off
    kf = {}
    bc = bone_count

    if real_avail == (bc + 1) * 16:
        # Format A: 16-byte XYZ preamble + bc axis-angle {unit_axis, cos(half_angle)} records.
        # Last bone's cos component happens to be 'EOF_' bytes (1.43e19) → normalize fixes it.
        for i in range(bc):
            p = data_off + 16 + i * 16
            if p + 16 > data_end: break
            ax = _rf(data, p + 0); ay = _rf(data, p + 4)
            az = _rf(data, p + 8); cw = _rf(data, p + 12)
            sw2 = 1.0 - cw * cw
            s   = math.sqrt(sw2) if sw2 > 0.0 else 0.0
            kf[(i, 0)] = (0.0, 0.0, 0.0) + _normalize_q(s*ax, s*ay, s*az, cw)

    elif real_avail == 12 + bc * 16:
        # Format B: 12-byte XYZ preamble + bc raw quaternion records (already unit or near-unit).
        for i in range(bc):
            p = data_off + 12 + i * 16
            if p + 16 > data_end: break
            kf[(i, 0)] = (0.0, 0.0, 0.0) + _normalize_q(
                _rf(data, p), _rf(data, p+4), _rf(data, p+8), _rf(data, p+12))

    elif real_avail >= bc * 16:
        # Fallback for unknown layouts: raw 16-byte record per bone from data_off
        for i in range(bc):
            p = data_off + i * 16
            if p + 16 > data_end: break
            kf[(i, 0)] = (0.0, 0.0, 0.0) + _normalize_q(
                _rf(data, p), _rf(data, p+4), _rf(data, p+8), _rf(data, p+12))

    return {
        'name': '', 'bone_count': bone_count,
        'frame_count': 1, 'fps': 30, 'keyframes': kf,
    }


# ── AOA_ clip ─────────────────────────────────────────────────────────────────
def _parse_aoa_anim(data, off, sz):
    """Parse one ANIM block inside AOA_ container. off points past ANIM tag.
    Scans by 4-byte steps; handles known tags with their payloads.
    """
    frame_count = 0
    fps         = 30
    data_off    = -1

    look = off
    while look + 4 <= sz:
        lt = _r32(data, look); look += 4
        if lt == TAG_EOA_ or lt == TAG_EOF_:
            break
        if lt in (TAG_LOOP, TAG_END_, TAG_COMP, TAG_DYNA):
            pass  # 4-byte marker, no payload; already advanced past it
        elif lt == TAG_NUM_:
            if look + 4 <= sz:
                frame_count = _r16(data, look)
                fps         = _r16(data, look + 2)
                look += 4
        elif lt == TAG_ALPA:
            look += 1
        elif lt in (TAG_VERS, TAG_RADI):
            look += 4
        elif lt == TAG_DATA:
            data_off = look   # content starts right after DATA tag
            break

    if data_off < 0 or frame_count <= 0:
        return None

    # Scan data section for ANGL blocks
    max_bone    = -1
    total_angl  = 0
    angl_start  = -1
    angl_end    = -1

    dp = data_off
    while dp + 8 <= sz:
        dt = _r32(data, dp); dp += 4
        if dt == TAG_EOA_ or dt == TAG_EOF_:
            break
        if dt == TAG_ANGL:
            sec_end = _find_angl_end(data, dp)
            sec_bytes = sec_end - dp
            recs = sec_bytes // ANGL_SIZE
            if recs > 0:
                for i in range(recs):
                    rp = dp + i * ANGL_SIZE
                    if rp + 4 > sec_end: break
                    bi = _r32(data, rp) & 0xFFFF
                    if bi < 64 and bi > max_bone:
                        max_bone = bi
                total_angl += recs
                angl_start = dp
                angl_end   = sec_end
            dp = sec_end
        elif dt in (TAG_POS2, TAG_HGT_):
            sec_end = _find_angl_end(data, dp)
            dp = sec_end

    if total_angl == 0 or max_bone < 0:
        return None

    bone_count = max_bone + 1
    kf = _parse_angl_records(data, angl_start, angl_end, bone_count, frame_count)

    return {
        'name': '', 'bone_count': bone_count,
        'frame_count': frame_count, 'fps': fps, 'keyframes': kf,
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

    elif magic == TAG_AOA_:
        off = 8  # skip AOA_ (4) + 4-byte header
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
