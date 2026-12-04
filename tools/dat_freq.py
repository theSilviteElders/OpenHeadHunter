#!/usr/bin/env python3
"""Scan Ghidra decompiled .c files and report _DAT_* / DAT_* global frequency."""

import re
import glob
import sys
from collections import Counter

def scan_dir(path):
    counter = Counter()
    # Pattern matches _DAT_8cXXXXXX or DAT_8cXXXXXX
    pat = re.compile(r'\b_DAT_8c[0-9a-fA-F]{6}\b')
    pat2 = re.compile(r'\bDAT_8c[0-9a-fA-F]{6}\b')
    
    files = glob.glob(path + '/**/*.c', recursive=True)
    total = len(files)
    
    for i, f in enumerate(files):
        if i % 500 == 0:
            print(f"  [{i}/{total}]", file=sys.stderr)
        try:
            with open(f, 'r') as fh:
                content = fh.read()
            for m in pat.findall(content):
                counter[m] += 1
            for m in pat2.findall(content):
                counter[m] += 1
        except Exception as e:
            print(f"  Error reading {f}: {e}", file=sys.stderr)
    
    return counter

if __name__ == '__main__':
    path = sys.argv[1] if len(sys.argv) > 1 else '.'
    print(f"Scanning {path}...", file=sys.stderr)
    c = scan_dir(path)
    print(f"Found {len(c)} unique globals, {sum(c.values())} total references", file=sys.stderr)
    print()
    print(f"{'#':>5} {'Refs':>6} {'Global':<24} {'Cumul%':>7}")
    print("-" * 50)
    total = sum(c.values())
    cumulative = 0
    for idx, (name, count) in enumerate(c.most_common(200), 1):
        cumulative += count
        pct = cumulative * 100 / total
        print(f"{idx:5d} {count:6d} {name:<24} {pct:6.1f}%")
