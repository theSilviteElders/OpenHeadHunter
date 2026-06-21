#!/usr/bin/env python3
"""
dump_aoa.py -- Headhunter AOA/AIA animation file inspector.

Usage:
  python3 dump_aoa.py <file.AOA|file.AIA>
  python3 dump_aoa.py <file.AHF> [ENTRY/PATH.AOA]
  python3 dump_aoa.py --csv  <file.AOA>   # keyframes as CSV
  python3 dump_aoa.py --json <file.AOA>   # full JSON dump
  python3 dump_aoa.py --all  <file.AHF>   # summarise every AOA/AIA in archive

Default output: per-clip summary with per-bone keyframe ranges.
"""
import struct, sys, os, json, csv, io
sys.path.insert(0, os.path.join(os.path.dirname(__file__), 'blender_import'))
import aoa_reader


# ── AHF loader ─────────────────────────────────────────────────────────────────

def _r32(d, o): return struct.unpack_from('<I', d, o)[0]

def ahf_entries(data):
    if data[:4] != b'AHFF':
        return
    count = _r32(data, 8)
    off = 16
    for _ in range(count):
        o   = _r32(data, off)
        s   = _r32(data, off + 4)
        end = data.index(b'\x00', off + 12)
        path = data[off + 12:end].decode('ascii', errors='replace')
        entry_len = (end + 1 - off + 3) & ~3
        off += entry_len
        if s > 0 and o + s <= len(data):
            yield path, data[o:o + s]


def load_from_path(path, entry_name=None):
    """Return list of (label, clip_list) to dump."""
    raw = open(path, 'rb').read()
    ext = os.path.splitext(path)[1].upper()

    if ext == '.AHF':
        results = []
        for name, data in ahf_entries(raw):
            ext2 = os.path.splitext(name)[1].upper()
            if ext2 not in ('.AOA', '.AIA'):
                continue
            if entry_name and name.upper() != entry_name.upper():
                continue
            base = os.path.splitext(os.path.basename(name))[0]
            clips = aoa_reader.load_bytes(data, base)
            if clips:
                results.append((name, clips))
        return results

    base = os.path.splitext(os.path.basename(path))[0]
    clips = aoa_reader.load_bytes(raw, base)
    return [(os.path.basename(path), clips)] if clips else []


# ── Output formatters ──────────────────────────────────────────────────────────

def print_summary(label, clips):
    print(f"── {label} ──")
    if not clips:
        print("  (no clips parsed)")
        return
    for clip in clips:
        kf = clip['keyframes']
        bones_used = sorted(set(bi for bi, fi in kf))
        print(f"  Clip '{clip['name']}': "
              f"{clip['bone_count']} bones, "
              f"{clip['frame_count']} frames @ {clip['fps']} fps, "
              f"{len(kf)} keyframes, "
              f"bones used: {len(bones_used)}")
        # Per-bone range summary
        bone_frames = {}
        for (bi, fi), vals in kf.items():
            bone_frames.setdefault(bi, []).append(fi)
        for bi in sorted(bone_frames):
            frames = bone_frames[bi]
            fi_min, fi_max = min(frames), max(frames)
            # Sample first keyframe quaternion
            sample = kf.get((bi, fi_min), (0,)*7)
            qx,qy,qz,qw = sample[3], sample[4], sample[5], sample[6]
            print(f"    bone {bi:3d}: frames {fi_min}..{fi_max} "
                  f"  q=({qx:6.3f},{qy:6.3f},{qz:6.3f},{qw:6.3f})")


def write_csv(clips, out=sys.stdout):
    w = csv.writer(out)
    w.writerow(['clip', 'bone', 'frame', 'tx', 'ty', 'tz', 'qx', 'qy', 'qz', 'qw'])
    for clip in clips:
        for (bi, fi), (tx, ty, tz, qx, qy, qz, qw) in sorted(clip['keyframes'].items()):
            w.writerow([clip['name'], bi, fi,
                        f'{tx:.6f}', f'{ty:.6f}', f'{tz:.6f}',
                        f'{qx:.6f}', f'{qy:.6f}', f'{qz:.6f}', f'{qw:.6f}'])


def clips_to_json(clips):
    out = []
    for clip in clips:
        kf_list = []
        for (bi, fi), (tx, ty, tz, qx, qy, qz, qw) in sorted(clip['keyframes'].items()):
            kf_list.append({'bone': bi, 'frame': fi,
                            'tx': tx, 'ty': ty, 'tz': tz,
                            'qx': qx, 'qy': qy, 'qz': qz, 'qw': qw})
        out.append({'name': clip['name'],
                    'bone_count': clip['bone_count'],
                    'frame_count': clip['frame_count'],
                    'fps': clip['fps'],
                    'keyframes': kf_list})
    return out


# ── Entry point ────────────────────────────────────────────────────────────────

def main():
    args      = sys.argv[1:]
    do_csv    = '--csv'  in args
    do_json   = '--json' in args
    do_all    = '--all'  in args
    args = [a for a in args if not a.startswith('--')]

    if not args:
        print(__doc__)
        return 1

    path = args[0]
    entry_name = args[1] if len(args) > 1 else None

    try:
        results = load_from_path(path, entry_name)
    except OSError as e:
        print(f"Error: {e}", file=sys.stderr)
        return 1

    if not results:
        print("No AOA/AIA clips found.", file=sys.stderr)
        return 1

    if do_json:
        combined = []
        for label, clips in results:
            for c in clips_to_json(clips):
                c['source'] = label
                combined.append(c)
        print(json.dumps(combined if len(combined) > 1 else combined[0], indent=2))
    elif do_csv:
        all_clips = [c for _, clips in results for c in clips]
        write_csv(all_clips)
    elif do_all:
        print(f"{'Source':<60} {'Clips':>5} {'Bones':>6} {'Frames':>7} {'KFs':>7}")
        print(f"{'------':<60} {'-----':>5} {'-----':>6} {'------':>7} {'---':>7}")
        for label, clips in results:
            for clip in clips:
                print(f"{label:<60} {1:>5} {clip['bone_count']:>6} "
                      f"{clip['frame_count']:>7} {len(clip['keyframes']):>7}")
    else:
        for label, clips in results:
            print_summary(label, clips)

    return 0


if __name__ == '__main__':
    sys.exit(main())
