#include "pvr_texture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>

#define GBIX_MAGIC 0x58494247u  /* 'GBIX' little-endian */

/* Strip optional GBIX global-index prefix; returns pointer to the PVRT data. */
static const uint8_t *pvr_skip_gbix(const uint8_t *data, int data_len, int *out_len)
{
    *out_len = data_len;
    if (data_len < 8) return data;
    uint32_t magic; memcpy(&magic, data, 4);
    if (magic != GBIX_MAGIC) return data;
    uint32_t sz; memcpy(&sz, data + 4, 4);
    int skip = 8 + (int)sz;
    if (skip >= data_len) return data;
    *out_len = data_len - skip;
    return data + skip;
}

/* Splits a twiddled (Morton) address back into its two interleaved halves.
 *
 * NOTE THE NAMES: PowerVR2 puts **Y on the even bit positions and X on the
 * odd ones** -- `twiddle_index = (twiddletab[x] << 1) | twiddletab[y]`, where
 * twiddletab[] spreads a coordinate's bits onto even positions. Ground truth:
 * Sega's own TA sample (dreamcast-docs/POWERVR/SRCS/tatest/main.c) writes
 * `tex[twiddletab[i] | (twiddletab[j] >> 1)]` and its comment identifies `j`
 * -- the shifted, odd-position half -- as the **horizontally** adjacent axis,
 * i.e. X. So the value this returns in `*even` is the destination ROW (Y) and
 * the one in `*odd` is the destination COLUMN (X). */
static void decode_morton(uint32_t code, int bits, uint32_t *even, uint32_t *odd)
{
    *even = 0; *odd = 0;
    for (int i = 0; i < bits; i++) {
        *even |= ((code >> (2*i)) & 1) << i;
        *odd  |= ((code >> (2*i + 1)) & 1) << i;
    }
}

/* Destination offset for a detwiddled pixel: `even` is the row, `odd` the
 * column. Straight transpose relative to decode_morton's argument order --
 * no rotation and no mirroring.
 *
 * This used to be `rot90_cw_index()`, returning `even*stride + (stride-1-odd)`
 * -- one horizontal mirror too many, applied to EVERY texture in every decode
 * path. It was visible all along and read as a 2D-only quirk: font2d.c flipped
 * the decoded pixels back and hud_radar.c ran its U coordinates backwards,
 * both with comments claiming the 3D path wanted the mirrored form. It did
 * not. Proof needs no disassembly: decoding assets/5060HZ/TEXTURE/MENU/
 * GAME_OVER.PVR produced "3MAG R3VO". Textured models were mirror-mapped the
 * same way, which is what made Jack's texture land in plausible-but-wrong
 * places. */
static int twiddle_dst_index(int even, int odd, int stride)
{
    return even * stride + odd;
}

/* Codebook entries are plain little-endian u16, like every other PVR field.
 *
 * There used to be a byte-swap here, enabled by a heuristic that counted how
 * often bit 15 was set across the first 16 codebook entries and swapped if the
 * swapped reading "won". REMOVED 2026-08-06, todo.md (101) -- it was wrong,
 * and it fired on 722 of the 3825 VQ textures with an alpha format.
 *
 * Bit 15 is ARGB1555's alpha bit, but for ARGB4444 it is only the top bit of
 * the alpha *nibble*, i.e. "alpha >= 8". So the test read as "assume textures
 * are mostly opaque" -- false for exactly the HUD sprites, menu icons and text
 * overlays that are mostly transparent. RADAR_JACK is 86% alpha 0; its grey
 * 0x0BBB texels swapped to 0xBB0B and decoded as opaque MAGENTA (187,0,187),
 * which is where the radar blip's magenta square and the "magenta halo" seen
 * around font glyphs both came from. Not asset content: a decode bug.
 *
 * Two independent reasons it could never have been right, both visible in this
 * file: PVR is a little-endian format on a little-endian console, and the
 * twiddled (non-VQ) path a hundred lines up decodes the very same pixel formats
 * with no swap at all.
 *
 * And measured over the corpus, with a control group -- fraction of codebook
 * pixels at a fully-transparent or fully-opaque alpha, which is what a sprite
 * palette should look like:
 *
 *     2985 files the heuristic never touched          0.502
 *      709 files it swapped, WITH the swap            0.158
 *      the same 709,          WITHOUT the swap        0.566
 *
 * Removing it moves precisely the affected files from far below the untouched
 * population to slightly above it. */
static uint16_t pvr_read_pixel(const uint16_t *p)
{
    uint16_t v;
    memcpy(&v, p, 2);
    return v;
}

static uint32_t argb1555_to_rgba(uint16_t p)
{
    uint8_t a = (p >> 15) ? 255 : 0;
    uint8_t r = ((p >> 10) & 0x1F) * 255 / 31;
    uint8_t g = ((p >> 5) & 0x1F) * 255 / 31;
    uint8_t b = (p & 0x1F) * 255 / 31;
    return (uint32_t)r << 0 | (uint32_t)g << 8 | (uint32_t)b << 16 | (uint32_t)a << 24;
}

static uint32_t rgb555_to_rgba(uint16_t p)
{
    uint8_t r = ((p >> 10) & 0x1F) * 255 / 31;
    uint8_t g = ((p >> 5) & 0x1F) * 255 / 31;
    uint8_t b = (p & 0x1F) * 255 / 31;
    return (uint32_t)r << 0 | (uint32_t)g << 8 | (uint32_t)b << 16 | 0xFF000000u;
}

static uint32_t rgb565_to_rgba(uint16_t p)
{
    uint8_t r = ((p >> 11) & 0x1F) * 255 / 31;
    uint8_t g = ((p >> 5) & 0x3F) * 255 / 63;
    uint8_t b = (p & 0x1F) * 255 / 31;
    return (uint32_t)r << 0 | (uint32_t)g << 8 | (uint32_t)b << 16 | 0xFF000000u;
}

static uint32_t argb4444_to_rgba(uint16_t p)
{
    uint8_t a = ((p >> 12) & 0x0F) * 255 / 15;
    uint8_t r = ((p >> 8) & 0x0F) * 255 / 15;
    uint8_t g = ((p >> 4) & 0x0F) * 255 / 15;
    uint8_t b = (p & 0x0F) * 255 / 15;
    return (uint32_t)r << 0 | (uint32_t)g << 8 | (uint32_t)b << 16 | (uint32_t)a << 24;
}

/* YCbCr → RGBA (BT.601). cb/cr are unsigned [0,255], bias-centred at 128. */
static uint32_t yuv_to_rgba(uint8_t y, uint8_t cb, uint8_t cr)
{
    int Y = (int)y;
    int Cb = (int)cb - 128;
    int Cr = (int)cr - 128;
    int r = Y + (int)(1.402f * Cr + 0.5f);
    int g = Y - (int)(0.344f * Cb + 0.714f * Cr + 0.5f);
    int b = Y + (int)(1.772f * Cb + 0.5f);
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | 0xFF000000u;
}

int pvr_header_info(const uint8_t *data, int data_len,
                    int *out_w, int *out_h, uint32_t *out_tex_type)
{
    if (!data || data_len < 4) return -1;
    int eff_len; const uint8_t *d = pvr_skip_gbix(data, data_len, &eff_len);
    if (eff_len < PVR_HEADER_SZ) return -1;

    uint32_t magic;
    memcpy(&magic, d, 4);
    if (magic != PVR_MAGIC) return -1;
    data = d; data_len = eff_len;

    // PVR header: offset 0=magic, 4=??? (width?), 8=tex_type, 12=wh/size
    uint32_t u4, tex_type, wh;
    memcpy(&u4, data + 4, 4);
    memcpy(&tex_type, data + 8, 4);
    memcpy(&wh, data + 12, 4);

    int w = wh & 0xFFFF;
    int h = (wh >> 16) & 0xFFFF;

    // If w/h are unreasonable, try reading from offset 4
    if (w < 1 || h < 1 || w > 2048 || h > 2048) {
        int w2 = u4 & 0xFFFF;
        int h2 = (u4 >> 16) & 0xFFFF;
        if (w2 >= 1 && w2 <= 2048 && h2 >= 1 && h2 <= 2048) {
            w = w2; h = h2;
            fprintf(stderr, "[pvr] Using alt header layout (wh@+4) w=%d h=%d\n", w, h);
        }
    }

    if (w < 1 || h < 1 || w > 2048 || h > 2048) return -1;

    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    if (out_tex_type) *out_tex_type = tex_type;
    return 0;
}

/* --- '.AVQ': the same VQ pixel data under a different, smaller container ---
 *
 * Ground truth: FUN_8c0eb174, the DC's own AVQ header reader. It reads three
 * fields and nothing else -- u16 size, u16 flags, u8 mipmap-count -- which is
 * why the header is 9 bytes after the 4-byte magic is consumed. The VMU-icon
 * loader at 0x8c117064 confirms the size independently: it fopen()s the file
 * and reads a literal 9 bytes before the body.
 *
 * A single `size` field serves as BOTH width and height (`t+8 = *(u16*)(t+6)`
 * in the ROM) -- AVQ textures are always square.
 *
 * The flags word picks the pixel format, via the same internal mode enum the
 * PVR loader (FUN_8c0eb36c) fills in, whose values decode as
 * (category, pixfmt) pairs:
 *
 *     flags & 0xf000 == 0x8000  ->  mode 8  (12 with mipmaps)  = VQ/ARGB4444
 *     flags & 0xf000 == 0x0000  ->  mode 9  (13 with mipmaps)  = VQ/ARGB1555
 *     anything else             ->  "ERROR: Texture format in 'AVQ' not
 *                                    supported!" (0x8c13fc18)
 *
 * `flags & 2` is the alpha-enable bit; without it the ARGB1555 branch leaves
 * the "has 1-bit alpha" byte clear, i.e. the texture reads as opaque RGB555.
 *
 * All three .AVQ files that ship on cd1 decode correctly through this:
 * FROGGERGAME.AVQ (128x128, flags 0x0000 -> ARGB1555) and the two VMU icon
 * sources ICONJACK.AVQ (64x64) / ICONAMUZE.AVQ (256x256), both flags 0x8002
 * -> ARGB4444 with alpha. So both format branches are exercised by real data,
 * not just by reading the ROM. See todo.md (240). */
int avq_decode_to_rgba(const uint8_t *data, int data_len,
                       int *out_w, int *out_h, uint8_t **out_rgba)
{
    if (!data || data_len < AVQ_HEADER_SZ || !out_w || !out_h || !out_rgba)
        return -1;
    uint32_t magic; memcpy(&magic, data, 4);
    if (magic != AVQ_MAGIC) return -1;

    uint16_t size, flags;
    memcpy(&size,  data + 4, 2);
    memcpy(&flags, data + 6, 2);
    uint8_t mips = data[8];
    if (size < 2 || size > 2048 || (size & (size - 1)) != 0) return -1;

    uint32_t nibble = flags & 0xf000u;
    uint32_t pixfmt;
    if      (nibble == 0x8000u) pixfmt = KM_TEXTURE_ARGB4444;
    else if (nibble == 0x0000u) pixfmt = KM_TEXTURE_ARGB1555;
    else {
        fprintf(stderr, "[avq] unsupported texture format (flags 0x%04x)\n", flags);
        return -1;
    }
    uint32_t tex_type = pixfmt |
        (uint32_t)(mips > 0 ? KM_TEXTURE_VQ_MIP : KM_TEXTURE_VQ);

    /* Re-wrap as PVR and let the already-validated VQ path do the work: same
     * codebook layout, same Morton-ordered index block, same pixel readers. */
    int body_len = data_len - AVQ_HEADER_SZ;
    uint8_t *buf = malloc((size_t)PVR_HEADER_SZ + (size_t)body_len);
    if (!buf) return -1;
    uint32_t magic_pvr = PVR_MAGIC, dsize = (uint32_t)body_len + 8;
    uint32_t wh = (uint32_t)size | ((uint32_t)size << 16);
    memcpy(buf + 0,  &magic_pvr, 4);
    memcpy(buf + 4,  &dsize,     4);
    memcpy(buf + 8,  &tex_type,  4);
    memcpy(buf + 12, &wh,        4);
    memcpy(buf + PVR_HEADER_SZ, data + AVQ_HEADER_SZ, (size_t)body_len);

    int rc = pvr_decode_to_rgba(buf, PVR_HEADER_SZ + body_len,
                                out_w, out_h, out_rgba);
    free(buf);
    return rc;
}

int pvr_decode_to_rgba(const uint8_t *data, int data_len,
                       int *out_w, int *out_h, uint8_t **out_rgba)
{
    if (!data || !out_w || !out_h || !out_rgba) return -1;

    int eff_len; data = pvr_skip_gbix(data, data_len, &eff_len); data_len = eff_len;

    int w, h;
    uint32_t tex_type;
    if (pvr_header_info(data, data_len, &w, &h, &tex_type) < 0)
        return -1;

    uint32_t category = tex_type & 0xFF00;
    uint32_t pixfmt   = tex_type & 0x00FF;

    /* --- TWIDDLED (direct pixel, Morton-order, square textures) --- */
    if (category == KM_TEXTURE_TWIDDLED || category == KM_TEXTURE_TWIDDLED_MIP) {
        if (w != h || w < 1) return -1;

        int log2_dim = 0; { int t = w; while (t > 1) { t >>= 1; log2_dim++; } }

        /* For TWIDDLED_MIP the mip chain (1×1 … (w/2)×(w/2)) precedes the base level.
           Prefix pixel count = (w² − 1) / 3  (geometric series: 1+4+16+…+(w/2)²). */
        int mip_prefix_px = 0;
        if (category == KM_TEXTURE_TWIDDLED_MIP)
            mip_prefix_px = (w * h - 1) / 3;

        int body_needed = (mip_prefix_px + w * h) * 2;
        if (data_len < PVR_HEADER_SZ + body_needed) return -1;

        const uint8_t *body = data + PVR_HEADER_SZ + mip_prefix_px * 2;

        uint32_t (*pixel_fn)(uint16_t);
        if      (pixfmt == KM_TEXTURE_RGB565)  pixel_fn = rgb565_to_rgba;
        else if (pixfmt == KM_TEXTURE_ARGB4444) pixel_fn = argb4444_to_rgba;
        else if (pixfmt == KM_TEXTURE_RGB555)  pixel_fn = rgb555_to_rgba;
        else                                    pixel_fn = argb1555_to_rgba;

        uint32_t *rgba = malloc((size_t)w * h * 4);
        if (!rgba) return -1;

        for (int i = 0; i < w * h; i++) {
            uint32_t px, py;
            decode_morton((uint32_t)i, log2_dim, &px, &py);
            uint16_t v; memcpy(&v, body + i * 2, 2);
            rgba[twiddle_dst_index((int)px, (int)py, w)] = pixel_fn(v);
        }

        *out_w = w; *out_h = h; *out_rgba = (uint8_t *)rgba;
        return 0;
    }

    /* --- Paletted 4bpp / 8bpp ---
       Palette data is NOT embedded in the PVR file (it lives in DC VRAM palette banks).
       Decode indices as grayscale (each index mapped linearly to 0..255). */
    if (category == KM_TEXTURE_PAL4BPP || category == KM_TEXTURE_PAL4BPP_MIP ||
        category == KM_TEXTURE_PAL8BPP || category == KM_TEXTURE_PAL8BPP_MIP) {
        if (w < 1 || h < 1) return -1;
        int bpp   = (category == KM_TEXTURE_PAL4BPP || category == KM_TEXTURE_PAL4BPP_MIP) ? 4 : 8;
        int npix  = w * h;
        int nbytes = (npix * bpp + 7) / 8;
        if (data_len < PVR_HEADER_SZ + nbytes) return -1;
        const uint8_t *body = data + PVR_HEADER_SZ;

        uint32_t *rgba = malloc((size_t)npix * 4);
        if (!rgba) return -1;

        int log2_dim = 0; { int t = (w > h ? w : h); while (t > 1) { t >>= 1; log2_dim++; } }
        int max_idx = (1 << bpp) - 1;

        for (int i = 0; i < npix; i++) {
            uint32_t px, py;
            decode_morton((uint32_t)i, log2_dim, &px, &py);
            int idx;
            if (bpp == 4)
                idx = (body[i / 2] >> ((i & 1) * 4)) & 0x0F;
            else
                idx = body[i];
            uint8_t v = (uint8_t)((idx * 255) / max_idx);
            int dst = twiddle_dst_index((int)px, (int)py, w);
            rgba[dst] = (uint32_t)v | ((uint32_t)v << 8) | ((uint32_t)v << 16) | 0xFF000000u;
        }

        *out_w = w; *out_h = h; *out_rgba = (uint8_t *)rgba;
        return 0;
    }

    /* --- VQ (0x0300) and VQ with mipmaps (0x0400) --- */
    if (category != KM_TEXTURE_VQ && category != KM_TEXTURE_VQ_MIP)
        return -1;

    // VQ: codebook (256 * 8 bytes) + indices ((w/2)*(h/2) bytes)
    int bw = w / 2, bh = h / 2;
    if (bw < 1 || bh < 1) return -1;

    int codebook_size = 256 * 8; // 256 entries, each 2x2 pixels * 16bit
    int index_size = bw * bh;
    int expected_body = codebook_size + index_size;

    if (data_len < PVR_HEADER_SZ + expected_body) {
        fprintf(stderr, "[pvr] VQ SIZE CHECK: w=%d h=%d data_len=%d need=%d\n",
                w, h, data_len, PVR_HEADER_SZ + expected_body);
        return -1;
    }

    const uint8_t *body = data + PVR_HEADER_SZ;
    const uint16_t *codebook = (const uint16_t *)body;

    // VQ+mip: mip chain precedes base indices (smallest first).
    // Prefix = 2 entries for sub-1x1/1x1, then sum of (s/2)^2 for s in [2, bw).
    int mip_prefix = 0;
    if (category == KM_TEXTURE_VQ_MIP) {
        mip_prefix = 2; // "1x1" and "2x2" image special entries (both 1 index each)
        for (int s = 2; s < bw; s *= 2)
            mip_prefix += s * s;
    }
    const uint8_t *indices = body + codebook_size + mip_prefix;

    uint32_t *rgba = malloc((size_t)w * h * 4);
    if (!rgba) return -1;

    int log2_bw = 0, tmp = bw;
    while (tmp > 1) { tmp >>= 1; log2_bw++; }

    if (pixfmt == KM_TEXTURE_YUV422) {
        /* YUV422 VQ. A codebook entry is 8 bytes covering the 2x2 block, and
         * the CHROMA is stored planar across it while the luma is not:
         *
         *     e[0]=Cb(top)  e[1]=Y(0,0)  e[2]=Cb(bot)  e[3]=Y(1,0)
         *     e[4]=Cr(top)  e[5]=Y(0,1)  e[6]=Cr(bot)  e[7]=Y(1,1)
         *
         * So a row's Cb and Cr sit FOUR bytes apart (e0/e4 and e2/e6), not
         * adjacent. The luma assignment is the straightforward row-major one
         * and was never wrong.
         *
         * That distance is why the earlier hunt (todo.md (56)) failed: it
         * tried all 24 permutations of the four byte roles *within a
         * contiguous 4-byte pair*, and the correct pairing spans the entry's
         * two halves. It is not reachable by permuting a pair.
         *
         * Established without a reference texture (todo.md (85)) on two
         * independent criteria, measured over the 239 YUV422/VQ files:
         *   - chroma saturation (mean |Cb-128| + |Cr-128|): 21.02 for this
         *     pairing vs 3.77 for the old adjacent one, which averaged the
         *     chroma almost to neutral -- precisely what produced the green
         *     and magenta striping.
         *   - horizontal luma smoothness, as a control on the OTHER axis:
         *     3.60 for row-major vs 3.91 for the Morton alternative, i.e. the
         *     luma really was already right. */
        const uint8_t *cb_bytes = (const uint8_t *)body;
        for (int i = 0; i < bw * bh; i++) {
            uint32_t bx, by;
            decode_morton((uint32_t)i, log2_bw, &bx, &by);
            int idx = indices[i]; if (idx > 255) idx = 0;
            const uint8_t *e = cb_bytes + idx * 8;
            int x0 = (int)(bx * 2), y0 = (int)(by * 2);
            rgba[twiddle_dst_index(x0,   y0,   w)] = yuv_to_rgba(e[1], e[0], e[4]);
            rgba[twiddle_dst_index(x0+1, y0,   w)] = yuv_to_rgba(e[3], e[0], e[4]);
            rgba[twiddle_dst_index(x0,   y0+1, w)] = yuv_to_rgba(e[5], e[2], e[6]);
            rgba[twiddle_dst_index(x0+1, y0+1, w)] = yuv_to_rgba(e[7], e[2], e[6]);
        }
    } else {
        uint32_t (*pixel_fn)(uint16_t);
        if (pixfmt == KM_TEXTURE_RGB555)
            pixel_fn = rgb555_to_rgba;
        else if (pixfmt == KM_TEXTURE_RGB565)
            pixel_fn = rgb565_to_rgba;
        else if (pixfmt == KM_TEXTURE_ARGB4444)
            pixel_fn = argb4444_to_rgba;
        else
            pixel_fn = argb1555_to_rgba;

        for (int i = 0; i < bw * bh; i++) {
            uint32_t bx, by;
            decode_morton((uint32_t)i, log2_bw, &bx, &by);

            int idx = indices[i];
            if (idx > 255) idx = 0;

            const uint16_t *entry = codebook + idx * 4;

            int x0 = (int)(bx * 2);
            int y0 = (int)(by * 2);

            rgba[twiddle_dst_index(x0, y0, w)]         = pixel_fn(pvr_read_pixel(&entry[0]));
            rgba[twiddle_dst_index(x0 + 1, y0, w)]     = pixel_fn(pvr_read_pixel(&entry[1]));
            rgba[twiddle_dst_index(x0, y0 + 1, w)]     = pixel_fn(pvr_read_pixel(&entry[2]));
            rgba[twiddle_dst_index(x0 + 1, y0 + 1, w)] = pixel_fn(pvr_read_pixel(&entry[3]));
        }
    }

    *out_w = w;
    *out_h = h;
    *out_rgba = (uint8_t *)rgba;
    return 0;
}

/* .AVQ carries its pixel format in the header's `flags` nibble, not in a PVR
 * tex_type byte: 0x8000 -> ARGB4444, 0x0000 -> ARGB1555, and bit 1 of `flags`
 * is the alpha-enable. Same source as avq_decode_to_rgba above. */
static int avq_alpha_kind(const uint8_t *data, int data_len)
{
    if (!data || data_len < AVQ_HEADER_SZ) return 0;
    uint32_t m; memcpy(&m, data, 4);
    if (m != AVQ_MAGIC) return 0;
    uint16_t flags; memcpy(&flags, data + 6, 2);
    if ((flags & 0xf000u) == 0x8000u) return 1;          /* ARGB4444: blended */
    return (flags & 2) ? 2 : 0;                          /* ARGB1555: punch-through */
}

int pvr_has_alpha(const uint8_t *data, int data_len)
{
    int avq = avq_alpha_kind(data, data_len);
    if (avq) return 1;
    if (!data || data_len < 4) return 0;
    int eff; const uint8_t *d = pvr_skip_gbix(data, data_len, &eff);
    if (eff < PVR_HEADER_SZ) return 0;
    uint32_t magic; memcpy(&magic, d, 4);
    if (magic != PVR_MAGIC) return 0;
    uint32_t tex_type; memcpy(&tex_type, d + 8, 4);
    uint32_t pixfmt = tex_type & 0xFF;
    return (pixfmt == KM_TEXTURE_ARGB1555 || pixfmt == KM_TEXTURE_ARGB4444);
}

int pvr_is_punch_through(const uint8_t *data, int data_len)
{
    int avq = avq_alpha_kind(data, data_len);
    if (avq) return avq == 2;
    if (!data || data_len < 4) return 0;
    int eff; const uint8_t *d = pvr_skip_gbix(data, data_len, &eff);
    if (eff < PVR_HEADER_SZ) return 0;
    uint32_t magic; memcpy(&magic, d, 4);
    if (magic != PVR_MAGIC) return 0;
    uint32_t tex_type; memcpy(&tex_type, d + 8, 4);
    return (tex_type & 0xFF) == KM_TEXTURE_ARGB1555;
}

unsigned int pvr_upload_texture(const uint8_t *data, int data_len)
{
    int w, h;
    uint8_t *rgba = NULL;

    /* .AVQ is the same VQ pixel data under a smaller container. It was already
     * decoded here (todo.md (240)) but only tools/pvr_to_ppm.c ever called the
     * decoder, so the game itself could not display one. Dispatching on the
     * magic makes every existing texture path -- aob_loader, asw_loader,
     * font2d, the HUD -- handle .AVQ without further changes. */
    int is_avq = 0;
    if (data && data_len >= 4) {
        uint32_t m; memcpy(&m, data, 4);
        is_avq = (m == AVQ_MAGIC);
    }

    if (is_avq) {
        if (avq_decode_to_rgba(data, data_len, &w, &h, &rgba) < 0)
            return 0;
    } else if (pvr_decode_to_rgba(data, data_len, &w, &h, &rgba) < 0) {
        return 0;
    }

    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glGenerateMipmap(GL_TEXTURE_2D);
    {   /* (1193) The PowerVR only mip-maps a texture whose PVR carries the mip
         * chain (texture type 2/4/6/8/0x11/0x12 -- header byte 9 after
         * 'PVRT'). Corpus: 4066 of 4151 PVRs are type 3 (VQ, no mips), 85 are
         * type 4 -- every Jack texture is type 3. The DC therefore samples
         * almost everything from the full-size image; the port averaged it
         * through generated mips into a blur (Villa: Jack's jeans lost their
         * seams and pockets). Clamping to level 0 keeps whatever MIPMAP min
         * filter kamui2 sets per surface on the base image.
         * HH_TEX_MIP_ALL=1 = mips for every texture again. */
        static int mip_all = -1;
        if (mip_all < 0) { const char *e = getenv("HH_TEX_MIP_ALL"); mip_all = (e && e[0] == '1'); }
        int has_mips = 1;
        if (!is_avq && data) {
            for (int k = 0; k + 10 <= (int)data_len && k < 64; k++)
                if (memcmp(data + k, "PVRT", 4) == 0) {
                    unsigned t = data[k + 9];
                    has_mips = (t == 2 || t == 4 || t == 6 || t == 8 || t == 0x11 || t == 0x12);
                    break;
                }
        }
        if (!has_mips && !mip_all) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    free(rgba);
    return (unsigned int)tex;
}
