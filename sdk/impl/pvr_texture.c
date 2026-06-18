#include "pvr_texture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GL/gl.h>

static void decode_morton(uint32_t code, int bits, uint32_t *x, uint32_t *y)
{
    *x = 0; *y = 0;
    for (int i = 0; i < bits; i++) {
        *x |= ((code >> (2*i)) & 1) << i;
        *y |= ((code >> (2*i + 1)) & 1) << i;
    }
}

static int rot90_cw_index(int x, int y, int stride)
{
    return x * stride + (stride - 1 - y);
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

int pvr_header_info(const uint8_t *data, int data_len,
                    int *out_w, int *out_h, uint32_t *out_tex_type)
{
    if (!data || data_len < PVR_HEADER_SZ) return -1;

    uint32_t magic;
    memcpy(&magic, data, 4);
    if (magic != PVR_MAGIC) return -1;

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

    int w, h;
    uint32_t tex_type;
    if (pvr_header_info(data, data_len, &w, &h, &tex_type) < 0)
        return -1;

    uint32_t category = tex_type & 0xFF00;
    uint32_t pixfmt   = tex_type & 0x00FF;

    // Accept VQ (0x0300) and VQ with mipmaps (0x0400)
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

    uint32_t (*pixel_fn)(uint16_t);
    if (pixfmt == KM_TEXTURE_RGB555)
        pixel_fn = rgb555_to_rgba;
    else if (pixfmt == KM_TEXTURE_RGB565)
        pixel_fn = rgb565_to_rgba;
    else if (pixfmt == KM_TEXTURE_ARGB4444)
        pixel_fn = argb4444_to_rgba;
    else
        pixel_fn = argb1555_to_rgba;

    int log2_bw = 0, tmp = bw;
    while (tmp > 1) { tmp >>= 1; log2_bw++; }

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

        rgba[rot90_cw_index(x0, y0, w)]         = pixel_fn(pvr_read_pixel(&entry[0]));
        rgba[rot90_cw_index(x0 + 1, y0, w)]     = pixel_fn(pvr_read_pixel(&entry[1]));
        rgba[rot90_cw_index(x0, y0 + 1, w)]     = pixel_fn(pvr_read_pixel(&entry[2]));
        rgba[rot90_cw_index(x0 + 1, y0 + 1, w)] = pixel_fn(pvr_read_pixel(&entry[3]));
    }

    *out_w = w;
    *out_h = h;
    *out_rgba = (uint8_t *)rgba;
    return 0;
}

int pvr_has_alpha(const uint8_t *data, int data_len)
{
    if (!data || data_len < PVR_HEADER_SZ) return 0;
    uint32_t magic; memcpy(&magic, data, 4);
    if (magic != PVR_MAGIC) return 0;
    uint32_t tex_type; memcpy(&tex_type, data + 8, 4);
    uint32_t pixfmt = tex_type & 0xFF;
    return (pixfmt == KM_TEXTURE_ARGB1555 || pixfmt == KM_TEXTURE_ARGB4444);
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
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    free(rgba);
    return (unsigned int)tex;
}
