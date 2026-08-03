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

// PVR codebook pixel data may be stored in big-endian byte order.
// Use this flag to toggle byte swapping on codebook 16-bit entries.
static int g_pvr_swap_endian = 0; // 0 = little-endian (native), 1 = big-endian (byteswap)

static uint16_t pvr_read_pixel(const uint16_t *p)
{
    uint16_t v;
    memcpy(&v, p, 2);
    if (g_pvr_swap_endian)
        v = ((v >> 8) & 0xFF) | ((v & 0xFF) << 8);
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
        /* YUV422 VQ: codebook entries are 8 bytes each ([Cb Y0 Cr Y1] × 2 rows).
           Cannot use the uint16_t pixel_fn path — decode byte-by-byte.
         *
         * KNOWN BROKEN, precisely localised (2026-08-03, todo.md (56)).
         * Validated against a headless Flycast texture dump of the real game:
         * for BACKDROP_FACTORYAREA_1234.PVR our **luma is exact** (per-pixel
         * correlation +0.9997, identical mean and standard deviation) but the
         * **chroma is entirely uncorrelated** (Cb -0.086, Cr +0.096, and no
         * better cross-correlation either). So the Y bytes below are right and
         * the geometry/twiddling is right; the two bytes we take as Cb/Cr
         * simply do not hold this block's chroma.
         *
         * Already ruled out, do not re-try: wrong candidate file (luma would
         * not match), the twiddle/Morton mapping (ditto), all 24 permutations
         * of the four byte roles within a pair (best 24.40 vs 24.43 for the
         * current one — no permutation helps), and swapping the 2x2 block's
         * row/column pairing (24.99, slightly worse).
         *
         * Visible effect: the sky and horizon render as green/magenta vertical
         * stripes instead of blue. 239 corpus files are YUV422/VQ, including
         * every Backdrop. Next step is Flycast's own rend/TexCache.cpp YUV
         * path, since the dump proves it has this right. */
        const uint8_t *cb_bytes = (const uint8_t *)body;
        for (int i = 0; i < bw * bh; i++) {
            uint32_t bx, by;
            decode_morton((uint32_t)i, log2_bw, &bx, &by);
            int idx = indices[i]; if (idx > 255) idx = 0;
            const uint8_t *e = cb_bytes + idx * 8;
            /* row0: e[0]=Cb, e[1]=Y0, e[2]=Cr, e[3]=Y1
               row1: e[4]=Cb, e[5]=Y2, e[6]=Cr, e[7]=Y3 */
            int x0 = (int)(bx * 2), y0 = (int)(by * 2);
            rgba[twiddle_dst_index(x0,   y0,   w)] = yuv_to_rgba(e[1], e[0], e[2]);
            rgba[twiddle_dst_index(x0+1, y0,   w)] = yuv_to_rgba(e[3], e[0], e[2]);
            rgba[twiddle_dst_index(x0,   y0+1, w)] = yuv_to_rgba(e[5], e[4], e[6]);
            rgba[twiddle_dst_index(x0+1, y0+1, w)] = yuv_to_rgba(e[7], e[4], e[6]);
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

        // Auto-detect codebook endianness: check first 16 entries' alpha bit
        g_pvr_swap_endian = 0;
        {
            int le_opaque = 0, be_opaque = 0;
            for (int e = 0; e < 16 && e < 256; e++) {
                uint16_t le_v = codebook[e * 4];
                uint16_t be_v = ((le_v >> 8) & 0xFF) | ((le_v & 0xFF) << 8);
                if (le_v & 0x8000) le_opaque++;
                if (be_v & 0x8000) be_opaque++;
            }
            if (be_opaque > le_opaque && be_opaque > 8)
                g_pvr_swap_endian = 1;
        }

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

int pvr_has_alpha(const uint8_t *data, int data_len)
{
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

    if (pvr_decode_to_rgba(data, data_len, &w, &h, &rgba) < 0)
        return 0;

    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    free(rgba);
    return (unsigned int)tex;
}
