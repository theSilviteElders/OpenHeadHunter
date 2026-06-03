#!/usr/bin/env python3
"""Extract files from Headhunter .AHF archives."""
import struct, os, sys

def unpack_ahf(ahf_path, out_dir):
    with open(ahf_path, "rb") as f:
        data = f.read()

    magic = data[:4]
    if magic != b'AHFF':
        print(f"Bad magic: {magic}")
        return False

    count = struct.unpack_from("<I", data, 8)[0]
    print(f"  Entries: {count}")

    off = 12
    for i in range(count):
        o = struct.unpack_from("<I", data, off)[0]
        s = struct.unpack_from("<I", data, off+4)[0]
        t = struct.unpack_from("<I", data, off+8)[0]

        # Path is null-terminated; check if it starts at off+12 or off+16
        if data[off+12] != 0:
            end = data.index(b'\0', off + 12)
        else:
            end = data.index(b'\0', off + 16)
        path = data[off+12:end].lstrip(b'\0').decode('ascii', errors='replace')
        entry_len = (end + 1 - off + 3) & ~3
        off += entry_len

        # Build output path
        rel = path.replace('HEADHUNTER\\', '', 1) if path.startswith('HEADHUNTER\\') else path
        out_path = os.path.join(out_dir, rel.replace('\\', os.sep))
        os.makedirs(os.path.dirname(out_path), exist_ok=True)

        if s > 0 and o + s <= len(data):
            with open(out_path, "wb") as fw:
                fw.write(data[o:o+s])
            print(f"    [{i:3d}] {rel} ({s} bytes)")
        else:
            print(f"    [{i:3d}] {rel} (SKIPPED: offset=0x{o:x} size={s})")

    return True

def main():
    if len(sys.argv) < 2:
        print(f"Usage: {sys.argv[0]} <file.AHF> [outdir]")
        return 1

    ahf = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.splitext(os.path.basename(ahf))[0]
    print(f"Unpacking {ahf} -> {out}/")
    unpack_ahf(ahf, out)
    return 0

if __name__ == "__main__":
    sys.exit(main())
