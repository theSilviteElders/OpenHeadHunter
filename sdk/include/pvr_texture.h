#ifndef HH_PVR_TEXTURE_H
#define HH_PVR_TEXTURE_H

#include <stdint.h>

#define PVR_MAGIC     0x54525650
#define PVR_HEADER_SZ 16

#define KM_TEXTURE_TWIDDLED     0x0100
#define KM_TEXTURE_TWIDDLED_MIP 0x0200
#define KM_TEXTURE_VQ           0x0300
#define KM_TEXTURE_VQ_MIP       0x0400  /* VQ with full mipmap chain */
#define KM_TEXTURE_PAL4BPP      0x0500  /* 4bpp palette indices — palette not in file */
#define KM_TEXTURE_PAL4BPP_MIP  0x0600
#define KM_TEXTURE_PAL8BPP      0x0700  /* 8bpp palette indices — palette not in file */
#define KM_TEXTURE_PAL8BPP_MIP  0x0800
#define KM_TEXTURE_ARGB1555   0x00
#define KM_TEXTURE_RGB565     0x01
#define KM_TEXTURE_ARGB4444   0x02
#define KM_TEXTURE_YUV422     0x03
#define KM_TEXTURE_RGB555     0x05

#define AVQ_MAGIC     0x42515641  /* 'AVQB', little-endian */
#define AVQ_HEADER_SZ 9

int  pvr_header_info(const uint8_t *data, int data_len,
                     int *out_w, int *out_h, uint32_t *out_tex_type);
/* Decodes the sibling '.AVQ' container (magic AVQB) by rewriting its 9-byte
 * header into the equivalent PVR one and reusing the VQ path. Returns 0 on
 * success and fills the same outputs as pvr_decode_to_rgba(). See
 * docs/formats.md's "AVQ" section and todo.md (240). */
int  avq_decode_to_rgba(const uint8_t *data, int data_len,
                        int *out_w, int *out_h, uint8_t **out_rgba);
int  pvr_decode_to_rgba(const uint8_t *data, int data_len,
                        int *out_w, int *out_h, uint8_t **out_rgba);
unsigned int pvr_upload_texture(const uint8_t *data, int data_len);
/* Returns 1 if the PVR pixel format has an alpha channel (ARGB1555 or ARGB4444) */
int  pvr_has_alpha(const uint8_t *data, int data_len);
/* Returns 1 if the texture uses 1-bit punch-through alpha (ARGB1555 only) */
int  pvr_is_punch_through(const uint8_t *data, int data_len);

#endif
