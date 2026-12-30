/* aob_preview -- render ONE .AOB through the game's own loader and renderer,
 * large and headless, and write PPM frames.
 *
 * This exists because the port had no way to look at a single model. Two
 * features landed without a visual check for exactly that reason: TEXA texture
 * animation (`todo.md` (89)) and the ENVM reflection pass (`todo.md` (91)).
 * Both were confirmed by arithmetic and by counters, but in a real level the
 * surfaces that carry them are a few pixels tall, so an on/off screenshot diff
 * changed nothing measurable. A model filling the frame settles it.
 *
 * It deliberately uses `src/aob_loader.c` and `sdk/impl/kamui2.c` -- the same
 * code the game runs -- rather than `aob_viewer`, which has its own
 * independent parser and renderer. `aob_viewer` answers "what is in the file";
 * this answers "what does the game draw".
 *
 *   ./aob_preview <ARCHIVE.AHF> <ENTRY.AOB> <out-prefix> [options]
 *
 *     --frames N     render N frames, writing <prefix>NNN.ppm  (default 1)
 *     --every N      only write every Nth frame                (default 1)
 *     --spin DEG     rotate the model DEG degrees per frame    (default 0)
 *     --yaw DEG      start the camera at this yaw              (default 0)
 *     --pitch DEG    camera pitch                              (default 10)
 *     --dist F       camera distance as a multiple of the model radius (2.4)
 *     --size W H     framebuffer size                          (default 640 640)
 *     --only NAME    draw ONLY surfaces whose owning node name contains NAME
 *     --show-fx      keep the "Wp_"/"WP_" weapon and muzzle-flash submeshes
 *                    (hidden by default -- on JACK.AOB the muzzle flash is
 *                    bigger than the model and covers everything behind it)
 *     --no-env       skip the ENVM reflection pass
 *     --skinned      draw through aob_render_skinned() instead of aob_render()
 *
 * Example -- Jack's accessories, whose sunglasses carry an ENVM reflection:
 *   ./aob_preview HERO.AHF "OBJECT\\JACK\\JACK.AOB" /tmp/jack --frames 2
 */
#include "aob_loader.h"
#include "ahf_manager.h"
#include "kamui2.h"
#include "camera.h"
#include "config.h"
#include "paths.h"
#include <SDL2/SDL.h>
#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void save_ppm(const char *path, int w, int h)
{
    unsigned char *px = (unsigned char *)malloc((size_t)w * h * 3);
    if (!px) return;
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px);
    FILE *o = fopen(path, "wb");
    if (o) {
        fprintf(o, "P6\n%d %d\n255\n", w, h);
        for (int y = h - 1; y >= 0; y--) fwrite(px + (size_t)y * w * 3, 1, (size_t)w * 3, o);
        fclose(o);
    }
    free(px);
}

/* Build the 4x4 column-major matrix aob_render_with_matrix() expects: a
 * rotation about Y, then a translation that puts the model's own centre at
 * the origin so the camera can frame it without knowing anything about it. */
static void model_matrix(float out[16], float yaw, const float centre[3])
{
    float c = cosf(yaw), s = sinf(yaw);
    out[0] =  c; out[4] = 0; out[8]  =  s; out[12] = -(c * centre[0] + s * centre[2]);
    out[1] =  0; out[5] = 1; out[9]  =  0; out[13] = -centre[1];
    out[2] = -s; out[6] = 0; out[10] =  c; out[14] = -(-s * centre[0] + c * centre[2]);
    out[3] =  0; out[7] = 0; out[11] =  0; out[15] = 1;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr,
            "usage: %s <ARCHIVE.AHF> <ENTRY.AOB> <out-prefix> [options]\n"
            "  --frames N  --every N  --spin DEG  --yaw DEG  --pitch DEG\n"
            "  --dist F    --size W H --no-env    --skinned\n", argv[0]);
        return 1;
    }
    const char *archive = argv[1];
    const char *entry   = argv[2];

    /* A prefix carrying any path component ("./shot", "/tmp/x") is taken
     * verbatim; a bare one ("shot") lands in the configured export_dir
     * instead of wherever the tool happened to be invoked from. */
    config_load("headhunter.cfg");
    paths_init();
    char prefix_buf[512];
    const char *prefix = argv[3];
    if (!strchr(prefix, '/')) {
        snprintf(prefix_buf, sizeof(prefix_buf), "%s/%s",
                 paths_export_dir(), prefix);
        prefix = prefix_buf;
    }

    int   frames = 1, every = 1, w = 640, h = 640, no_env = 0, skinned = 0, show_fx = 0;
    const char *dump_idx = NULL;
    int   one_surf = -1;
    const char *only = NULL;
    float spin = 0.0f, yaw0 = 0.0f, pitch = 10.0f, dist_mul = 2.4f;
    for (int i = 4; i < argc; i++) {
        if      (!strcmp(argv[i], "--frames") && i + 1 < argc) frames   = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--every")  && i + 1 < argc) every    = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--spin")   && i + 1 < argc) spin     = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--yaw")    && i + 1 < argc) yaw0     = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--pitch")  && i + 1 < argc) pitch    = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--dist")   && i + 1 < argc) dist_mul = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--size")   && i + 2 < argc) { w = atoi(argv[++i]); h = atoi(argv[++i]); }
        else if (!strcmp(argv[i], "--only") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "--surf") && i + 1 < argc) one_surf = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--show-fx")) show_fx = 1;
        else if (!strcmp(argv[i], "--no-env")) no_env  = 1;
        else if (!strcmp(argv[i], "--dump-indices") && i + 1 < argc) dump_idx = argv[++i];
        else if (!strcmp(argv[i], "--skinned")) skinned = 1;
        else { fprintf(stderr, "unknown option: %s\n", argv[i]); return 1; }
    }
    if (frames < 1) frames = 1;
    if (every  < 1) every  = 1;

    kmySetInitialWindowSize(w, h);
    if (kmyInitializeDriver() != 0) { fprintf(stderr, "kmyInitializeDriver failed\n"); return 1; }

    if (!game_ahf_load(archive)) { fprintf(stderr, "cannot load archive %s\n", archive); return 1; }

    static AOBModel model;
    if (aob_load(entry, &model) <= 0 || model.vertex_count == 0) {
        fprintf(stderr, "aob_load failed or empty: %s\n", entry);
        return 1;
    }
    int bound = aob_bind_textures(&model);

    printf("%s: %d verts, %d surfaces, %d textures bound, radius %.1f\n",
           entry, model.vertex_count, model.surface_count, bound, model.radius);
    for (int si = 0; si < model.surface_count; si++) {
        int node = model.surf_obj_node[si];
        const char *nm = (node >= 0 && node < model.node_count) ? model.nodes[node].name : "";
        /* Strip lengths must partition the surface's index range exactly --
         * sum != idx_count means the draw path will either drop corners or
         * run past the end, so print the sum next to the count. */
        int slsum = 0;
        for (int k = 0; k < model.surf_strip_count[si]; k++)
            slsum += model.surf_strip_lens[si][k];
        printf("  surf%-2d node '%-16s' tex '%-16s' idx %4d strips %2d sum %4d%s "
               "alpha=%d add=%d filt=%d\n",
               si, nm, model.surf_texture[si], model.surf_idx_count[si],
               model.surf_strip_count[si], slsum,
               (slsum == model.surf_idx_count[si]) ? "" : " MISMATCH",
               model.surf_has_alpha[si],
               model.surf_additive[si], model.surf_filter[si]);
        if (model.surf_texa[si] >= 0) {
            const AOBTexAnim *a = &model.texa_anims[model.surf_texa[si]];
            printf("  surf%-2d TEXA '%s': %d frames, %d-step sequence, flag %d\n",
                   si, a->name, a->frame_count, a->seq_len, a->flag);
        }
        if (model.surf_env_mode[si])
            printf("  surf%-2d %s '%s' strength %d over base '%s'\n", si,
                   model.surf_env_mode[si] == 2 ? "ENVS" : "ENVM",
                   model.surf_env_texture[si], model.surf_env_strength[si],
                   model.surf_texture[si]);
    }
    /* Dump the SIND triple stream in aob_viewer --export-split's exact layout
     * (3 x u16 per corner: vertex, uv, argb) so the two independently written
     * parsers can be diffed byte-for-byte. That diff is what found the SLEN
     * bug in todo.md (105); this makes the index side of it repeatable. */
    if (dump_idx) {
        FILE *f = fopen(dump_idx, "wb");
        if (!f) { fprintf(stderr, "cannot write %s\n", dump_idx); return 1; }
        for (int si = 0; si < model.surface_count; si++) {
            int st = model.surf_idx_start[si], n = model.surf_idx_count[si];
            for (int k = 0; k < n; k++) {
                uint16_t t[3] = { model.indices[st + k],
                                  model.uv_indices[st + k],
                                  model.argb_indices[st + k] };
                fwrite(t, 2, 3, f);
            }
        }
        fclose(f);
        printf("  wrote %s\n", dump_idx);
    }

    if (no_env) {
        /* The env pass is driven PER SURFACE (surf_env_mode[]), not by the
         * model-level env_mode alone -- clearing only the latter left every
         * ENVS/ENVM layer still drawing, which made this switch useless as a
         * diagnostic and briefly "falsified" a hypothesis it had never
         * actually tested. See todo.md (105b). */
        model.env_mode = 0;
        for (int i = 0; i < model.surface_count; i++) model.surf_env_mode[i] = 0;
        printf("  (ENVM/ENVS passes disabled, model + all %d surfaces)\n",
               model.surface_count);
    }
    if (!show_fx) {
        /* One call: the matcher is case-insensitive (like the engine's own
         * FUN_8c0dd3a4), so the second "WP_" pass only re-hid the same
         * surfaces and doubled this number. todo.md (186). */
        int n = aob_set_surfaces_visible_by_prefix(&model, "Wp_", 0);
        if (n) printf("  hid %d weapon/muzzle-flash surface(s) (--show-fx keeps them)\n", n);
    }
    if (only) {
        int kept = 0;
        for (int si = 0; si < model.surface_count; si++) {
            int node = model.surf_obj_node[si];
            const char *nm = (node >= 0 && node < model.node_count)
                           ? model.nodes[node].name : "";
            if (strstr(nm, only)) { model.surf_visible[si] = 1; kept++; }
            else                   model.surf_visible[si] = 0;
        }
        printf("  --only '%s': %d surface(s) visible\n", only, kept);
    }
    if (one_surf >= 0) {
        /* A single surface, by index. `--only` filters by NODE name, and a
         * node routinely owns several surfaces (BIKEJACK's `bike_body` owns
         * seven), so it cannot isolate one material on its own. */
        for (int si = 0; si < model.surface_count; si++)
            model.surf_visible[si] = (si == one_surf);
        printf("  --surf %d: one surface visible\n", one_surf);
    }

    /* Frame from the actual vertex bounds, not from the file's RADI/centre --
     * those are whatever the exporter wrote and on JACK.AOB they put the
     * camera inside the model. */
    float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
    int   n_seen = 0;
    for (int si = 0; si < model.surface_count; si++) {
        if (!model.surf_visible[si]) continue;          /* hidden geometry must not frame the shot */
        int a = model.surf_idx_start[si];
        int b = a + model.surf_idx_count[si];
        if (b > model.index_count) b = model.index_count;
        for (int i = a; i < b; i++) {
            int vi = model.indices[i];
            if (vi < 0 || vi >= model.vertex_count) continue;
            const float v[3] = { model.vertices[vi].x, model.vertices[vi].y, model.vertices[vi].z };
            for (int k = 0; k < 3; k++) {
                if (v[k] < lo[k]) lo[k] = v[k];
                if (v[k] > hi[k]) hi[k] = v[k];
            }
            n_seen++;
        }
    }
    if (n_seen == 0) {          /* nothing visible -- fall back to everything */
        for (int i = 0; i < model.vertex_count; i++) {
            const float v[3] = { model.vertices[i].x, model.vertices[i].y, model.vertices[i].z };
            for (int k = 0; k < 3; k++) {
                if (v[k] < lo[k]) lo[k] = v[k];
                if (v[k] > hi[k]) hi[k] = v[k];
            }
        }
    }
    float centre[3], radius = 0.0f;
    for (int k = 0; k < 3; k++) {
        centre[k] = 0.5f * (lo[k] + hi[k]);
        float half = 0.5f * (hi[k] - lo[k]);
        radius += half * half;
    }
    radius = sqrtf(radius);
    if (radius < 0.1f) radius = 100.0f;
    printf("  bounds (%.1f %.1f %.1f) .. (%.1f %.1f %.1f), framing radius %.1f\n",
           lo[0], lo[1], lo[2], hi[0], hi[1], hi[2], radius);
    float dist = radius * dist_mul;

    Camera cam;
    camera_init(&cam);
    camera_set_active(&cam);
    cam.type = CAMERA_FIXED;
    /* camera_apply() uploads cam.proj and cam.view -- the *built* matrices.
     * Setting fov_y/near/far by hand leaves them at whatever camera_init()
     * produced, which is how the first run came out as a full-frame close-up. */
    camera_set_perspective(&cam, 45.0f * (float)M_PI / 180.0f,
                           (float)w / (float)h, radius * 0.05f, radius * 50.0f);

    float cy = cosf(pitch * (float)M_PI / 180.0f);
    float sy = sinf(pitch * (float)M_PI / 180.0f);

    char path[512];
    int written = 0;
    for (int f = 0; f < frames; f++) {
        float yaw = (yaw0 + spin * f) * (float)M_PI / 180.0f;

        /* The model spins, not the camera: a moving camera would also move
         * the ENVM yaw scroll, which is exactly the thing under test. */
        float eye[3]    = { 0.0f, dist * sy, dist * cy };
        float target[3] = { 0.0f, 0.0f, 0.0f };
        float upv[3]    = { 0.0f, 1.0f, 0.0f };
        camera_look_at(&cam, eye, target, upv);
        camera_apply(&cam);

        float m[16];
        model_matrix(m, yaw, centre);

        /* The renderers take whatever context is active as their opaque list
         * (`base_ctx = kmyGetRenderContext()`), so it has to be set here just
         * as game_main.c does before drawing the scene -- otherwise every
         * opaque surface lands in the driver's start-up context and is never
         * flushed. */
        kmySetRenderContext(HH_CTX_OPAQUE0);

        if (skinned) {
            aob_bone_table_sync(&model);
            aob_render_skinned(&model);
        } else {
            aob_render_with_matrix(&model, m);
        }

        kmRender(0);

        if ((f % every) == 0 || f == frames - 1) {
            snprintf(path, sizeof(path), "%s%03d.ppm", prefix, written++);
            save_ppm(path, w, h);
            printf("wrote %s (frame %d)\n", path, f);
        }
    }
    return 0;
}
