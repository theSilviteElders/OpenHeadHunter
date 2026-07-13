/* pvr_to_ppm.c — standalone PVR texture decoder/inspector.
 *
 * Decodes a Dreamcast .PVR texture file to a viewable .ppm image, reusing
 * the game's own decoder (sdk/impl/pvr_texture.c) so the output always
 * matches exactly what the game/aob_viewer actually sample at runtime.
 * Built for diagnosing texture-mapping bugs (e.g. comparing a suspect 3D
 * render against the raw texture atlas to tell UV-mapping bugs apart from
 * actual texture corruption) without needing a GL context.
 *
 * Usage: pvr_to_ppm <input.pvr> <output.ppm>
 */
#include <stdio.h>
#include <stdlib.h>
#include "pvr_texture.h"

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <input.pvr> <output.ppm>\n", argv[0]);
        return 1;
    }

    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 1; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fprintf(stderr, "empty or unreadable file: %s\n", argv[1]); fclose(f); return 1; }
    unsigned char *buf = malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        fprintf(stderr, "short read: %s\n", argv[1]);
        fclose(f);
        return 1;
    }
    fclose(f);

    int w, h;
    unsigned char *rgba = NULL;
    if (pvr_decode_to_rgba(buf, (int)sz, &w, &h, &rgba) != 0) {
        fprintf(stderr, "decode failed (unrecognized/unsupported PVR format): %s\n", argv[1]);
        free(buf);
        return 1;
    }
    free(buf);

    FILE *out = fopen(argv[2], "wb");
    if (!out) { perror(argv[2]); free(rgba); return 1; }
    fprintf(out, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        fputc(rgba[i * 4 + 0], out);
        fputc(rgba[i * 4 + 1], out);
        fputc(rgba[i * 4 + 2], out);
    }
    fclose(out);
    free(rgba);

    printf("Decoded %dx%d -> %s\n", w, h, argv[2]);
    return 0;
}
