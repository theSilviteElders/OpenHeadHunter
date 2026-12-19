#!/usr/bin/env python3
"""Parse .SEQ "Sound Sequence" files and decode all of their fields.

Layout is a transcription of the DC loader FUN_8c0d4c90's read order; the field
*meanings* come from the per-frame ticker at the tail of FUN_8c0d3798 (see
docs/formats.md's "SEQ" section). Validated against the whole corpus: all 25
unique .SEQ files (92 on disk) parse with zero leftover bytes.

    u16  entry_count
    u16  loop_restart      -- 0-based entry index the sequence restarts at when
                              it loops. NOT a boolean "loop_flag": the ticker
                              does `cursor = desc->loop_restart + 1`. Whether a
                              sequence loops at all is the *caller's* repeat
                              flag, not this field. 0 in all 25 real files.
    entry_count x {
      u8       name_len    -- INCLUDES the trailing embedded NUL
      char[]   sample_name -- e.g. "Leila\\LOPHONE\\0"
      u16      duration    -- in TENTHS OF A SECOND. The ticker reloads its
                              frame countdown as duration*5 (50 Hz) or
                              duration*6 (60 Hz), branching on the video-standard
                              flag DAT_8c151d7c -- both are duration/10 seconds.
      f32      volume
      u16      sample_loop -- nonzero selects the position-wrapping playback
                              state (1/5/10 instead of 2/6/9), i.e. the sample
                              loops for this step's whole duration.
      u16      pitch       -- added to the instance's base pitch; the engine's
                              own debug HUD (FUN_8c0d3540) prints the sum as
                              " PIT %.3d".
    }

A step whose sample is "Misc\\EmptySample" is a pure rest -- its only content is
its duration.

Usage:
    python3 tools/inspect_seq.py <file.SEQ> [...]
    python3 tools/inspect_seq.py --corpus [assets_dir]   # parse+summarize all
"""

__import__('sys').path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import hh_data  # noqa: E402  (1670) Datenpfade aus install/, sonst dump_v2/assets
import glob
import hashlib
import os
import struct
import sys


class SeqParseError(Exception):
    pass


def parse(data):
    if len(data) < 4:
        raise SeqParseError("too short for a header")
    entry_count, loop_restart = struct.unpack_from("<HH", data, 0)
    p = 4
    entries = []
    for i in range(entry_count):
        if p >= len(data):
            raise SeqParseError("ran off the end at entry %d" % i)
        n = data[p]
        p += 1
        name = data[p:p + n]
        p += n
        if p + 10 > len(data):
            raise SeqParseError("truncated fields at entry %d" % i)
        duration, volume, sample_loop, pitch = struct.unpack_from("<HfHH", data, p)
        p += 10
        entries.append({
            "name": name.rstrip(b"\0").decode("latin1"),
            "duration": duration,
            "volume": volume,
            "sample_loop": sample_loop,
            "pitch": pitch,
        })
    return loop_restart, entries, len(data) - p


def dump(path):
    loop_restart, entries, left = parse(open(path, "rb").read())
    total = sum(e["duration"] for e in entries) / 10.0
    print("== %s   %d step(s), loop_restart=%d, %.1fs total, %d byte(s) left"
          % (path, len(entries), loop_restart, total, left))
    for i, e in enumerate(entries):
        print("   %2d  %-34s %5.1fs  vol=%-5.3g %s%s"
              % (i, e["name"], e["duration"] / 10.0, e["volume"],
                 "LOOP " if e["sample_loop"] else "     ",
                 "pitch=%+d" % e["pitch"] if e["pitch"] else ""))


def corpus(root):
    seen = {}
    for f in sorted(glob.glob(os.path.join(root, "**", "*.SEQ"), recursive=True)):
        seen.setdefault(hashlib.sha1(open(f, "rb").read()).hexdigest(), f)
    files = len(glob.glob(os.path.join(root, "**", "*.SEQ"), recursive=True))
    bad = 0
    steps = 0
    loop_named = [0, 0]   # [sample_loop==0, sample_loop!=0]
    restarts = set()
    for f in sorted(seen.values()):
        try:
            loop_restart, entries, left = parse(open(f, "rb").read())
        except SeqParseError as e:
            bad += 1
            print("  FAIL %-52s %s" % (os.path.relpath(f), e))
            continue
        if left:
            bad += 1
            print("  LEFTOVER %-48s %d byte(s)" % (os.path.relpath(f), left))
        restarts.add(loop_restart)
        dump(f)
        for e in entries:
            steps += 1
            if "loop" in e["name"].lower():
                loop_named[1 if e["sample_loop"] else 0] += 1
    print("\n%d file(s), %d unique, %d unparsable/leftover, %d step(s)"
          % (files, len(seen), bad, steps))
    print("loop_restart values seen: %s" % sorted(restarts))
    # The corpus check that pins down `sample_loop`: a sample whose *name* says
    # "loop" should be exactly the one the flag marks.
    print("samples named '*loop*' with sample_loop set: %d; without: %d"
          % (loop_named[1], loop_named[0]))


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
