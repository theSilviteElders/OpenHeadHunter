/* pvr_to_ppm.c — standalone PVR texture decoder/inspector.
 *
 * Decodes a Dreamcast .PVR texture file to a viewable .ppm image, reusing
 * the game's own decoder (sdk/impl/pvr_texture.c) so the output always
 * matches exactly what the game/aob_viewer actually sample at runtime.
 * Built for diagnosing texture-mapping bugs (e.g. comparing a suspect 3D
 * render against the raw texture atlas to tell UV-mapping bugs apart from
 * actual texture corruption) without needing a GL context.
 *
 * Usage: pvr_to_ppm <input.pvr|input.avq> <output.ppm> [--alpha]
 *
 * Always prints an alpha summary. That is not decoration: LightMaps\ShadowMap01
 * (the cheap-shadow projector's blob, todo.md (130)) has RGB 0 in every texel
 * and carries its entire content in the alpha channel, so the RGB .ppm is a
 * plain black square and looks exactly like a decode failure. --alpha writes
 * the alpha channel as a greyscale .ppm instead, which is the only way to see
 * such a texture at all.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pvr_texture.h"

int main(int argc, char **argv)
{
    int want_alpha = 0;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1] == '-') {
            if (strcmp(argv[i], "--alpha") == 0) want_alpha = 1;
            else { fprintf(stderr, "unknown option: %s\n", argv[i]); return 1; }
            for (int j = i; j < argc - 1; j++) argv[j] = argv[j + 1];
            argc--; i--;
        }
    }
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <input.pvr|input.avq> <output.ppm> [--alpha]\n", argv[0]);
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
    /* '.AVQ' is the sibling container the DC's texture loader tries BEFORE
     * '.PVR' (FUN_8c091ff6 walks .AVQ -> .PVR -> .ATB). Same VQ pixel data,
     * a 9-byte header instead of 16 -- see docs/formats.md and todo.md (240). */
    int rc = (sz >= 4 && memcmp(buf, "AVQB", 4) == 0)
             ? avq_decode_to_rgba(buf, (int)sz, &w, &h, &rgba)
             : pvr_decode_to_rgba(buf, (int)sz, &w, &h, &rgba);
    if (rc != 0) {
        fprintf(stderr, "decode failed (unrecognized/unsupported PVR/AVQ format): %s\n", argv[1]);
        free(buf);
        return 1;
    }
    free(buf);

    /* Measure both channels before writing, so the summary can warn about the
     * two cases where the RGB image alone is misleading: all-black RGB (content
     * lives in alpha) and all-zero alpha (nothing would ever be drawn). */
    int n = w * h;
    long rgb_sum = 0, a_sum = 0;
    int a_min = 255, a_max = 0;
    for (int i = 0; i < n; i++) {
        rgb_sum += rgba[i * 4 + 0] + rgba[i * 4 + 1] + rgba[i * 4 + 2];
        int a = rgba[i * 4 + 3];
        a_sum += a;
        if (a < a_min) a_min = a;
        if (a > a_max) a_max = a;
    }

    FILE *out = fopen(argv[2], "wb");
    if (!out) { perror(argv[2]); free(rgba); return 1; }
    fprintf(out, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < n; i++) {
        if (want_alpha) {
            int a = rgba[i * 4 + 3];
            fputc(a, out); fputc(a, out); fputc(a, out);
        } else {
            fputc(rgba[i * 4 + 0], out);
            fputc(rgba[i * 4 + 1], out);
            fputc(rgba[i * 4 + 2], out);
        }
    }
    fclose(out);
    free(rgba);

    printf("Decoded %dx%d -> %s (%s)\n", w, h, argv[2], want_alpha ? "alpha" : "rgb");
    printf("  alpha: min=%d max=%d mean=%.1f\n", a_min, a_max, (double)a_sum / n);
    if (rgb_sum == 0 && a_max > 0)
        printf("  NOTE: RGB is 0 everywhere -- all content is in the alpha channel."
               " Re-run with --alpha to see it.\n");
    if (a_max == 0)
        printf("  NOTE: alpha is 0 everywhere -- this texture is fully transparent.\n");
    return 0;
}
