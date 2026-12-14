#!/usr/bin/env python3
"""Parse .AAD "Animation Sequence" manifests and dump their three real blocks.

Layout is a direct transcription of the DC loader FUN_8c0209a8's own five-case
tag dispatch (tag table at 0x8c1327dc) -- see docs/formats.md's "AAD" section.
Validated against the whole corpus: all 56 real .AAD files parse with zero
leftover bytes.

    ASEQ
    NUMA  u16 count, count x { u16 len; len raw bytes }        # clip names, no NUL
    STAT  u16 count, count x { u16 flags; u16 lenA; lenA x u16;
                               u16 lenB; lenB x u16 }          # blend-graph adjacency
    EVNT  u16 n, n x { u16 clip_index; u16 pair_count;
                       pair_count x (s16 marker_id, s16 frame) }
    END_

Note the field order inside a STAT record: the on-disk stream is
flags, lenA, A[], lenB, B[] -- the two lengths are NOT adjacent, even though
the in-memory record puts them at +4 and +6. Reading them together desyncs
every following record and the file overruns a few bytes from the end, which
is exactly how this parser failed the first time.

EVNT's `marker_id` is an opaque animation event marker, numbered sequentially
across the whole file -- NOT a clip index (BOMBCASE_HIGH_01.AAD has 2 clips and
ids 0..6). A negative `frame` means "this clip's last frame"; the loader
rewrites it from the owning clip's own length.

Usage:
    python3 tools/inspect_aad.py <file.AAD> [...]
    python3 tools/inspect_aad.py --corpus [assets_dir]   # parse+summarize all
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import glob
import hashlib
import os
import struct
import sys


class AadParseError(Exception):
    pass


def parse(data):
    p = 0

    def tag():
        nonlocal p
        t = data[p:p + 4]
        p += 4
        return t

    def u16():
        nonlocal p
        if p + 2 > len(data):
            raise AadParseError("ran off the end at %d" % p)
        v = struct.unpack_from("<H", data, p)[0]
        p += 2
        return v

    if tag() != b"ASEQ":
        raise AadParseError("missing ASEQ magic")
    names, stat, evnt = [], [], {}
    while p < len(data):
        t = tag()
        if t == b"NUMA":
            for _ in range(u16()):
                n = u16()
                names.append(data[p:p + n].decode("latin1"))
                p += n
        elif t == b"STAT":
            for _ in range(u16()):
                flags = u16()
                a = [u16() for _ in range(u16())]
                b = [u16() for _ in range(u16())]
                stat.append((flags, a, b))
        elif t == b"EVNT":
            for _ in range(u16()):
                ci = u16()
                cnt = u16()
                evnt[ci] = [struct.unpack_from("<hh", data, p + i * 4) for i in range(cnt)]
                p += cnt * 4
        elif t == b"END_":
            break
        else:
            raise AadParseError("unknown tag %r at %d" % (t, p - 4))
    return names, stat, evnt, len(data) - p


def dump(path):
    names, stat, evnt, left = parse(open(path, "rb").read())
    print("== %s   %d clip(s), %d STAT node(s), EVNT on %d clip(s), %d byte(s) left"
          % (path, len(names), len(stat), len(evnt), left))
    for i, n in enumerate(names):
        line = "   %2d  %-32s" % (i, n)
        if i < len(stat):
            flags, a, b = stat[i]
            line += " flags=0x%04x A=%s B=%s" % (flags, a, b)
        if i in evnt:
            line += "  EVNT=%s" % (evnt[i],)
        print(line)


def corpus(root):
    seen, files, bad, with_evnt = {}, 0, 0, 0
    ids, frames = {}, {}
    for f in sorted(glob.glob(os.path.join(root, "**", "*.AAD"), recursive=True)):
        raw = open(f, "rb").read()
        files += 1
        try:
            names, stat, evnt, left = parse(raw)
        except AadParseError as e:
            bad += 1
            print("  FAIL %-56s %s" % (os.path.relpath(f), e))
            continue
        if left:
            bad += 1
            print("  LEFTOVER %-52s %d byte(s)" % (os.path.relpath(f), left))
        h = hashlib.sha1(raw).hexdigest()
        if h in seen or not evnt:
            continue
        seen[h] = f
        with_evnt += 1
        print("  %-30s (%d clips)" % (os.path.basename(f), len(names)))
        run = 0
        for ci, pairs in sorted(evnt.items()):
            print("     %-32s %s" % (names[ci] if ci < len(names) else "?", pairs))
            for mid, fr in pairs:
                ids[mid] = ids.get(mid, 0) + 1
                frames[fr] = frames.get(fr, 0) + 1
                run += 1
    print("\n%d file(s), %d unparsable, %d unique file(s) with EVNT" % (files, bad, with_evnt))
    print("marker_id histogram: %s" % dict(sorted(ids.items())))
    print("frame histogram:     %s" % dict(sorted(frames.items())))


def main():
    args = sys.argv[1:]
    if not args:
        sys.exit(__doc__)
    if args[0] == "--corpus":
        corpus(args[1] if len(args) > 1 else hh_data.assets_root())
        return
    for f in args:
        dump(f)


if __name__ == "__main__":
    main()
