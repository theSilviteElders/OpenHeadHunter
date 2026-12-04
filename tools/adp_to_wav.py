#!/usr/bin/env python3
"""
adp_to_wav.py -- Convert Headhunter .ADP (Dreamcast AICA ADPCM) to .WAV

Usage:
  python3 adp_to_wav.py <file.ADP> [output.wav]
  python3 adp_to_wav.py <file.AHF> [outdir/]   # batch-convert all ADP entries
  python3 adp_to_wav.py --info <file.ADP>       # print header info only

ADP files are standard RIFF/WAV containers with 4-bit AICA ADPCM data
in the "data" chunk. Output is 16-bit PCM mono WAV at the same sample rate.
"""
import struct, sys, os

# ── AICA ADPCM decoder (ported from sdk/impl/adpcm.c) ─────────────────────────

_STEP_TABLE = [230, 230, 230, 230, 307, 409, 512, 614]


def _clamp(x, lo, hi):
    return lo if x < lo else (hi if x > hi else x)


def adpcm_decode(data):
    """Decode AICA ADPCM bytes to list of int16 PCM samples."""
    history   = 0
    step_size = 127
    pcm       = []
    nibble    = 0
    bi        = 0
    n         = len(data)

    while bi < n:
        b = data[bi]
        if nibble == 0:
            step_val = b & 0x0F
        else:
            step_val = (b >> 4) & 0x0F
            bi += 1
        nibble ^= 1

        # Leaky integrator: slight DC-drain so predictor never saturates
        history = (history * 254) >> 8   # arithmetic right shift = C truncation for int16 range

        sign  = step_val & 8
        delta = step_val & 7
        diff  = ((1 + (delta << 1)) * step_size) >> 3
        diff  = _clamp(diff, 0, 32767)

        newval    = history - diff if sign else history + diff
        nstep     = (_STEP_TABLE[delta] * step_size) >> 8
        step_size = _clamp(nstep, 127, 24576)
        history   = _clamp(newval, -32768, 32767)
        pcm.append(history)

    return pcm


# ── WAV header parser ──────────────────────────────────────────────────────────

def parse_adp_header(data):
    """
    Parse a RIFF/WAVE file and return (sample_rate, channels, bits_per_sample,
    data_offset, data_size) or raise ValueError.
    """
    n = len(data)
    if n < 12 or data[:4] != b'RIFF' or data[8:12] != b'WAVE':
        raise ValueError("Not a RIFF/WAVE file")

    sample_rate     = 44100  # defaults if fmt chunk absent/unreadable
    channels        = 1
    bits_per_sample = 4
    data_offset     = 0
    data_size       = 0

    off = 12
    while off + 8 <= n:
        chunk_id   = data[off:off+4]
        chunk_size = struct.unpack_from('<I', data, off + 4)[0]
        off += 8

        if chunk_id == b'fmt ':
            if chunk_size >= 16 and off + 16 <= n:
                channels        = struct.unpack_from('<H', data, off + 2)[0]
                sample_rate     = struct.unpack_from('<I', data, off + 4)[0]
                bits_per_sample = struct.unpack_from('<H', data, off + 14)[0]
            off += chunk_size
            if off & 1: off += 1  # word-align

        elif chunk_id == b'data':
            data_offset = off
            data_size   = min(chunk_size, n - off)
            break

        else:
            off += chunk_size
            if off & 1: off += 1

    if data_offset == 0 or data_size == 0:
        # Fallback: audio64.c just scans for "data" anywhere after offset 12
        for j in range(12, n - 8):
            if data[j:j+4] == b'data':
                data_size   = struct.unpack_from('<I', data, j + 4)[0]
                data_offset = j + 8
                data_size   = min(data_size, n - data_offset)
                break

    if data_offset == 0:
        raise ValueError("No 'data' chunk found")

    return sample_rate, channels, bits_per_sample, data_offset, data_size


# ── WAV writer ─────────────────────────────────────────────────────────────────

def write_wav(path, pcm_samples, sample_rate, channels=1):
    """Write int16 PCM samples as a standard WAV file."""
    n_samples   = len(pcm_samples)
    bits        = 16
    byte_rate   = sample_rate * channels * bits // 8
    block_align = channels * bits // 8
    data_size   = n_samples * block_align
    riff_size   = 36 + data_size

    with open(path, 'wb') as f:
        f.write(b'RIFF')
        f.write(struct.pack('<I', riff_size))
        f.write(b'WAVE')
        f.write(b'fmt ')
        f.write(struct.pack('<IHHIIHH', 16, 1, channels, sample_rate,
                            byte_rate, block_align, bits))
        f.write(b'data')
        f.write(struct.pack('<I', data_size))
        f.write(struct.pack(f'<{n_samples}h', *pcm_samples))


# ── AHF loader ─────────────────────────────────────────────────────────────────

def ahf_entries(data):
    if data[:4] != b'AHFF':
        return
    count = struct.unpack_from('<I', data, 8)[0]
    off = 16
    for _ in range(count):
        o   = struct.unpack_from('<I', data, off)[0]
        s   = struct.unpack_from('<I', data, off + 4)[0]
        end = data.index(b'\x00', off + 12)
        path = data[off + 12:end].decode('ascii', errors='replace')
        entry_len = (end + 1 - off + 3) & ~3
        off += entry_len
        if s > 0 and o + s <= len(data):
            yield path, data[o:o + s]


# ── Conversion helpers ─────────────────────────────────────────────────────────

def convert_adp(src_data, dst_path):
    try:
        sr, ch, bps, doff, dsz = parse_adp_header(src_data)
    except ValueError as e:
        print(f"  ERROR: {e}", file=sys.stderr)
        return False

    adpcm_bytes = src_data[doff:doff + dsz]
    pcm = adpcm_decode(adpcm_bytes)
    write_wav(dst_path, pcm, sr, channels=1)
    duration_s = len(pcm) / sr
    print(f"  {sr} Hz, {len(adpcm_bytes)} ADPCM bytes -> "
          f"{len(pcm)} samples ({duration_s:.2f}s) -> {dst_path}")
    return True


# ── Entry point ────────────────────────────────────────────────────────────────

def main():
    args      = sys.argv[1:]
    info_only = '--info' in args
    args = [a for a in args if not a.startswith('--')]

    if not args:
        print(__doc__)
        return 1

    path = args[0]
    try:
        raw = open(path, 'rb').read()
    except OSError as e:
        print(f"Error: {e}", file=sys.stderr)
        return 1

    ext = os.path.splitext(path)[1].upper()

    # ── AHF batch mode ──
    if ext == '.AHF':
        outdir = args[1] if len(args) > 1 else os.path.splitext(os.path.basename(path))[0]
        os.makedirs(outdir, exist_ok=True)
        converted = 0
        for name, data in ahf_entries(raw):
            if not name.upper().endswith('.ADP'):
                continue
            base = os.path.splitext(os.path.basename(name))[0]
            dst  = os.path.join(outdir, base + '.wav')
            print(f"{name}")
            if convert_adp(data, dst):
                converted += 1
        print(f"\nConverted {converted} ADP file(s) to {outdir}/")
        return 0

    # ── Single file mode ──
    if info_only:
        try:
            sr, ch, bps, doff, dsz = parse_adp_header(raw)
            print(f"File      : {path}")
            print(f"Sample rate: {sr} Hz")
            print(f"Channels  : {ch}")
            print(f"Bits/samp : {bps} (ADPCM)")
            print(f"Data offset: 0x{doff:x}")
            print(f"Data size : {dsz} bytes -> ~{dsz*2} samples "
                  f"({dsz*2/sr:.2f}s)")
        except ValueError as e:
            print(f"Error: {e}", file=sys.stderr)
            return 1
        return 0

    # Default: convert single file
    if len(args) > 1:
        dst = args[1]
    else:
        dst = os.path.splitext(path)[0] + '.wav'

    print(f"{os.path.basename(path)}")
    return 0 if convert_adp(raw, dst) else 1


if __name__ == '__main__':
    sys.exit(main())
