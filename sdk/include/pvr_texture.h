#ifndef HH_PVR_TEXTURE_H
#define HH_PVR_TEXTURE_H

#include <stdint.h>

#define PVR_MAGIC     0x54525650
#define PVR_HEADER_SZ 16

#define KM_TEXTURE_VQ         0x0300
#define KM_TEXTURE_VQ_MIP     0x0400  /* VQ with full mipmap chain */
#define KM_TEXTURE_ARGB1555   0x00
#define KM_TEXTURE_RGB565     0x01
#define KM_TEXTURE_ARGB4444   0x02
#define KM_TEXTURE_RGB555     0x05

int  pvr_header_info(const uint8_t *data, int data_len,
                     int *out_w, int *out_h, uint32_t *out_tex_type);
int  pvr_decode_to_rgba(const uint8_t *data, int data_len,
                        int *out_w, int *out_h, uint8_t **out_rgba);
unsigned int pvr_upload_texture(const uint8_t *data, int data_len);
/* Returns 1 if the PVR pixel format has an alpha channel (ARGB1555 or ARGB4444) */
int  pvr_has_alpha(const uint8_t *data, int data_len);

#endif
