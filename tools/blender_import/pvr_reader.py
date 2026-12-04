#!/usr/bin/env python3
"""
Pure-Python Dreamcast PVR texture decoder (no bpy dependency).
Ported from sdk/impl/pvr_texture.c.

Supports:
  VQ (Vector Quantization) — codebook 256×8 bytes + Morton-indexed body
  Twiddled — direct Morton-order pixel array (not VQ)

Pixel formats: ARGB1555, RGB565, ARGB4444, RGB555

Returns (width, height, rgba_bytes) or None.
rgba_bytes is a bytes object of width*height*4 RGBA bytes.
"""

import struct
import os

PVR_MAGIC   = 0x54525650   # 'PVRT'
GBIX_MAGIC  = 0x58494247   # 'GBIX'
PVR_HEADER_SZ = 16

KM_TEXTURE_VQ       = 0x0300
KM_TEXTURE_VQ_MIP   = 0x0400

KM_TEXTURE_ARGB1555 = 0x00
KM_TEXTURE_RGB565   = 0x01
KM_TEXTURE_ARGB4444 = 0x02
KM_TEXTURE_RGB555   = 0x05


def _r16(data, o):
    return struct.unpack_from('<H', data, o)[0]

def _r32(data, o):
    return struct.unpack_from('<I', data, o)[0]


def _decode_morton(code, bits):
    x = y = 0
    for i in range(bits):
        x |= ((code >> (2*i))     & 1) << i
        y |= ((code >> (2*i + 1)) & 1) << i
    return x, y


def _rot90_cw(x, y, stride):
    return x * stride + (stride - 1 - y)


def _argb1555(p):
    a = 255 if (p >> 15) else 0
    r = ((p >> 10) & 0x1F) * 255 // 31
    g = ((p >>  5) & 0x1F) * 255 // 31
    b = (p & 0x1F) * 255 // 31
    return bytes([r, g, b, a])

def _rgb565(p):
    r = ((p >> 11) & 0x1F) * 255 // 31
    g = ((p >>  5) & 0x3F) * 255 // 63
    b = (p & 0x1F) * 255 // 31
    return bytes([r, g, b, 255])

def _argb4444(p):
    a = ((p >> 12) & 0x0F) * 255 // 15
    r = ((p >>  8) & 0x0F) * 255 // 15
    g = ((p >>  4) & 0x0F) * 255 // 15
    b = (p & 0x0F) * 255 // 15
    return bytes([r, g, b, a])

def _rgb555(p):
    r = ((p >> 10) & 0x1F) * 255 // 31
    g = ((p >>  5) & 0x1F) * 255 // 31
    b = (p & 0x1F) * 255 // 31
    return bytes([r, g, b, 255])

PIXEL_FNS = {
    KM_TEXTURE_ARGB1555: _argb1555,
    KM_TEXTURE_RGB565:   _rgb565,
    KM_TEXTURE_ARGB4444: _argb4444,
    KM_TEXTURE_RGB555:   _rgb555,
}


def _read_pixel(data, off, swap):
    p = _r16(data, off)
    if swap:
        p = ((p >> 8) & 0xFF) | ((p & 0xFF) << 8)
    return p


def _detect_endian(codebook, pixfmt):
    """Auto-detect VQ codebook endianness by checking alpha bits on first 16 entries."""
    if pixfmt != KM_TEXTURE_ARGB1555:
        return False  # endian only matters for ARGB1555 alpha detection
    le_opaque = be_opaque = 0
    for e in range(min(16, 256)):
        le_v = struct.unpack_from('<H', codebook, e * 4)[0]
        be_v = ((le_v >> 8) & 0xFF) | ((le_v & 0xFF) << 8)
        if le_v & 0x8000: le_opaque += 1
        if be_v & 0x8000: be_opaque += 1
    return be_opaque > le_opaque and be_opaque > 8


def _find_pvrt(data):
    """Find the PVRT header, skipping optional GBIX prefix. Returns offset or -1."""
    if len(data) < 4:
        return -1
    if _r32(data, 0) == GBIX_MAGIC:
        # GBIX: magic(4) + size(4) + index(4) + optional_pad → PVRT follows
        gbix_sz = _r32(data, 4)
        pvrt_off = 8 + gbix_sz
        if pvrt_off + 4 <= len(data) and _r32(data, pvrt_off) == PVR_MAGIC:
            return pvrt_off
    if _r32(data, 0) == PVR_MAGIC:
        return 0
    return -1


def _parse_header(data, off):
    """Parse PVR header at data[off:]. Returns (w, h, tex_type) or None."""
    if off + PVR_HEADER_SZ > len(data):
        return None
    # magic(4) + alt_wh(4) + tex_type(4) + wh(4)
    u4       = _r32(data, off + 4)
    tex_type = _r32(data, off + 8)
    wh       = _r32(data, off + 12)
    w = wh & 0xFFFF
    h = (wh >> 16) & 0xFFFF
    if not (1 <= w <= 2048 and 1 <= h <= 2048):
        w2 = u4 & 0xFFFF
        h2 = (u4 >> 16) & 0xFFFF
        if 1 <= w2 <= 2048 and 1 <= h2 <= 2048:
            w, h = w2, h2
        else:
            return None
    return w, h, tex_type


def decode(data_or_path):
    """Decode a PVR texture.
    Accepts a file path (str) or raw bytes.
    Returns (width, height, rgba_bytes) or None.
    """
    if isinstance(data_or_path, (str, bytes, os.PathLike)):
        try:
            with open(data_or_path, 'rb') as f:
                data = f.read()
        except OSError:
            return None
    else:
        data = data_or_path

    pvrt_off = _find_pvrt(data)
    if pvrt_off < 0:
        return None

    hdr = _parse_header(data, pvrt_off)
    if hdr is None:
        return None
    w, h, tex_type = hdr

    category = tex_type & 0xFF00
    pixfmt   = tex_type & 0x00FF
    pixel_fn = PIXEL_FNS.get(pixfmt, _argb1555)
    body     = data[pvrt_off + PVR_HEADER_SZ:]

    if category in (KM_TEXTURE_VQ, KM_TEXTURE_VQ_MIP):
        return _decode_vq(body, w, h, pixel_fn, pixfmt)
    else:
        return _decode_twiddled(body, w, h, pixel_fn)


def _decode_vq(body, w, h, pixel_fn, pixfmt):
    bw, bh = w // 2, h // 2
    if bw < 1 or bh < 1:
        return None
    codebook_sz = 256 * 8
    index_sz    = bw * bh
    if len(body) < codebook_sz + index_sz:
        return None

    codebook = body[:codebook_sz]
    indices  = body[codebook_sz:codebook_sz + index_sz]
    swap     = _detect_endian(codebook, pixfmt)

    log2_bw = 0
    tmp = bw
    while tmp > 1:
        tmp >>= 1
        log2_bw += 1

    rgba = bytearray(w * h * 4)
    for i in range(bw * bh):
        bx, by = _decode_morton(i, log2_bw)
        idx    = indices[i]
        entry_off = idx * 8  # 4 pixels × 2 bytes

        x0, y0 = bx * 2, by * 2
        offsets = [
            (x0,   y0),
            (x0+1, y0),
            (x0,   y0+1),
            (x0+1, y0+1),
        ]
        for k, (px, py) in enumerate(offsets):
            p   = _read_pixel(codebook, entry_off + k * 2, swap)
            pix = pixel_fn(p)
            dst = _rot90_cw(px, py, w) * 4
            if dst + 4 <= len(rgba):
                rgba[dst:dst+4] = pix

    return w, h, bytes(rgba)


def _decode_twiddled(body, w, h, pixel_fn):
    """Decode a twiddled (non-VQ) PVR texture."""
    n_pixels = w * h
    if len(body) < n_pixels * 2:
        return None

    bits = 0
    tmp = max(w, h)
    while tmp > 1:
        tmp >>= 1
        bits += 1

    rgba = bytearray(n_pixels * 4)
    for i in range(n_pixels):
        x, y = _decode_morton(i, bits)
        if x >= w or y >= h:
            continue
        p   = _r16(body, i * 2)
        pix = pixel_fn(p)
        dst = (y * w + x) * 4
        rgba[dst:dst+4] = pix

    return w, h, bytes(rgba)


if __name__ == '__main__':
    import sys
    if len(sys.argv) < 2:
        print(f"Usage: {sys.argv[0]} <file.PVR> [output.ppm]")
        sys.exit(1)
    result = decode(sys.argv[1])
    if not result:
        print("Failed to decode PVR"); sys.exit(1)
    w, h, rgba = result
    print(f"Decoded: {w}×{h}")
    if len(sys.argv) >= 3:
        out = sys.argv[2]
        # Write PPM (convert RGBA→RGB)
        rgb = bytearray(w * h * 3)
        for i in range(w * h):
            rgb[i*3:i*3+3] = rgba[i*4:i*4+3]
        with open(out, 'wb') as f:
            f.write(f"P6\n{w} {h}\n255\n".encode())
            f.write(bytes(rgb))
        print(f"Saved PPM: {out}")
