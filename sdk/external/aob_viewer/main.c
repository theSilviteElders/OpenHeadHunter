/*
 * main.c — AOB Viewer
 *
 * Usage:  aob_viewer <path/to/file.AOB>
 *
 * Controls:
 *   Left-drag          orbit camera
 *   Right-drag / wheel zoom
 *   W                  toggle wireframe overlay
 *   V                  cycle preset view (front/left/back/right/top/bottom),
 *                      re-frame on the model, and auto-save a screenshot
 *                      1s later to /tmp/aob_view_<name>.ppm
 *   R                  reset camera
 *   ESC / Q            quit
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* SDL2 + OpenGL */
#include <SDL2/SDL.h>

/* Use GLAD for GL function loading.
   If you don't have glad, replace with:
     #define GL_GLEXT_PROTOTYPES
     #include <GL/gl.h>
     #include <GL/glext.h>
   and link against libGL / opengl32.
*/
#ifdef USE_GLAD
#  include <glad/glad.h>
#else
#  define GL_GLEXT_PROTOTYPES 1
#  include <GL/gl.h>
#  include <GL/glext.h>
#endif

#include "aob_parser.h"
#include "renderer.h"
#include "shader.h"

/* ── Window ──────────────────────────────────────────────────────────────── */
#define WIN_W 1280
#define WIN_H  720
#define WIN_TITLE "AOB Viewer — Headhunter (Dreamcast)"

/* ── View presets (V key) ────────────────────────────────────────────────── *
 * Six-sided reference sweep for lining up against real screenshots/textures.
 * yaw=0/pitch=0 puts the eye on +model_X looking toward -model_X; yaw turns
 * the eye around the vertical (model_Y) axis. pitch is clamped to ±1.5 rad
 * (not a full ±π/2) to avoid the degenerate up-vector at exactly straight
 * up/down (mat4_lookat's cross(forward, up) goes to zero there). */
typedef struct { const char *name; float yaw; float pitch; } view_preset_t;
static const view_preset_t VIEW_PRESETS[] = {
    { "front",   0.0f,     0.0f },
    { "left",    1.5708f,  0.0f },
    { "back",    3.14159f, 0.0f },
    { "right",  -1.5708f,  0.0f },
    { "top",     0.0f,     1.5f },
    { "bottom",  0.0f,    -1.5f },
};
#define N_VIEW_PRESETS (int)(sizeof(VIEW_PRESETS) / sizeof(VIEW_PRESETS[0]))

/* ── State ───────────────────────────────────────────────────────────────── */
typedef struct {
    aob_model_t  model;
    aob_scene_t  scene;
    aob_camera_t camera;
    unsigned int shader_main;
    unsigned int shader_wire;
    unsigned int shader_bone;   /* flat-colour — for bone overlay and points */
    unsigned int shader_label;  /* 2-D screen-space — for vertex index labels */
    int          view_mode;     /* 1=POIN  2=POIN+SIND  3=POIN+SIND+SURF */
    int          show_bones;
    int          show_labels;      /* L key: draw vertex index numbers */
    int          show_test_strip;  /* T key: line strip 0→1→…→N through POIN */
    int          show_ring_loops;  /* G key: GL_LINE_LOOP per ring_size vertices */
    int          ring_size;        /* [ / ] to adjust */
    int          running;
    int          win_w, win_h;

    /* Mouse orbit state */
    int   mouse_left_down;
    int   mouse_right_down;
    float last_mx, last_my;

    /* V key: preset view sweep + delayed auto-screenshot */
    int    view_sweep_index;   /* index into VIEW_PRESETS of the last view V set */
    int    pending_view_shot;  /* 1 = a screenshot is scheduled */
    Uint32 view_shot_deadline; /* SDL_GetTicks() value to fire at */
} app_t;

/* ── Resize ──────────────────────────────────────────────────────────────── */
static void on_resize(app_t *app, int w, int h)
{
    app->win_w = w > 1 ? w : 1;
    app->win_h = h > 1 ? h : 1;
    glViewport(0, 0, w, h);
}

/* ── Input ───────────────────────────────────────────────────────────────── */
static void handle_events(app_t *app)
{
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {

        case SDL_QUIT:
            app->running = 0;
            break;

        case SDL_WINDOWEVENT:
            if (e.window.event == SDL_WINDOWEVENT_RESIZED)
                on_resize(app, e.window.data1, e.window.data2);
            break;

        case SDL_KEYDOWN:
            switch (e.key.keysym.sym) {
            case SDLK_ESCAPE:
            case SDLK_q:
                app->running = 0; break;
            case SDLK_1: app->view_mode = 1; break;
            case SDLK_2: app->view_mode = 2; break;
            case SDLK_3: app->view_mode = 3; break;
            case SDLK_4: app->view_mode = 4; break;
            case SDLK_5: app->view_mode = 5; break;
            case SDLK_w:
                app->view_mode = (app->view_mode % 5) + 1; break;
            case SDLK_b:
                app->show_bones = !app->show_bones; break;
            case SDLK_l:
                app->show_labels = !app->show_labels; break;
            case SDLK_t:
                app->show_test_strip = !app->show_test_strip; break;
            case SDLK_g:
                app->show_ring_loops = !app->show_ring_loops; break;
            case SDLK_LEFTBRACKET:
                if (app->ring_size > 2) app->ring_size--;
                break;
            case SDLK_RIGHTBRACKET:
                if (app->ring_size < 64) app->ring_size++;
                break;
            case SDLK_v: {
                app->view_sweep_index = (app->view_sweep_index + 1) % N_VIEW_PRESETS;
                const view_preset_t *vp = &VIEW_PRESETS[app->view_sweep_index];
                /* Re-frame from scratch (bbox-centred, default distance) so
                 * every preset shot is consistent regardless of any manual
                 * orbit/zoom/pan the user did before pressing V. */
                camera_init(&app->camera, &app->model);
                app->camera.yaw   = vp->yaw;
                app->camera.pitch = vp->pitch;
                app->pending_view_shot  = 1;
                app->view_shot_deadline = SDL_GetTicks() + 1000;
                printf("[view] %s (%d/%d) -- screenshot in 1s\n",
                       vp->name, app->view_sweep_index + 1, N_VIEW_PRESETS);
                break;
            }
            case SDLK_r:
                camera_init(&app->camera, &app->model); break;
            }
            break;

        case SDL_MOUSEBUTTONDOWN:
            if (e.button.button == SDL_BUTTON_LEFT) {
                app->mouse_left_down  = 1;
                app->last_mx = (float)e.button.x;
                app->last_my = (float)e.button.y;
            }
            if (e.button.button == SDL_BUTTON_RIGHT) {
                app->mouse_right_down = 1;
                app->last_mx = (float)e.button.x;
                app->last_my = (float)e.button.y;
            }
            break;

        case SDL_MOUSEBUTTONUP:
            if (e.button.button == SDL_BUTTON_LEFT)  app->mouse_left_down  = 0;
            if (e.button.button == SDL_BUTTON_RIGHT) app->mouse_right_down = 0;
            break;

        case SDL_MOUSEMOTION: {
            float dx = (float)e.motion.x - app->last_mx;
            float dy = (float)e.motion.y - app->last_my;
            app->last_mx = (float)e.motion.x;
            app->last_my = (float)e.motion.y;

            if (app->mouse_left_down) {
                /* Orbit */
                app->camera.yaw   -= dx * 0.005f;
                app->camera.pitch += dy * 0.005f;
                /* Clamp pitch */
                if (app->camera.pitch >  1.5f) app->camera.pitch =  1.5f;
                if (app->camera.pitch < -1.5f) app->camera.pitch = -1.5f;
            }
            if (app->mouse_right_down) {
                /* Pan target point up/down along world Y */
                app->camera.pos[1] += dy * app->camera.dist * 0.001f;
            }
            break;
        }

        case SDL_MOUSEWHEEL: {
            float factor = (e.wheel.y > 0) ? 0.85f : 1.18f;
            app->camera.dist *= factor;
            if (app->camera.dist < 0.1f) app->camera.dist = 0.1f;
            break;
        }

        } /* switch event type */
    }
}

/* ── Render ──────────────────────────────────────────────────────────────── */
static void render(app_t *app)
{
    glClearColor(0.12f, 0.13f, 0.15f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    float mvp[16];
    camera_matrix(&app->camera, app->win_w, app->win_h, mvp);

    /* Mode 3: solid surfaces (SURF) */
    if (app->view_mode == 3) {
        glUseProgram(app->shader_main);
        glUniform1i(glGetUniformLocation(app->shader_main, "uHasTexture"), 0);
        renderer_draw(&app->scene, app->shader_main, mvp);
    }

    /* Mode 2: wireframe edges (SIND topology) */
    if (app->view_mode == 2) {
        glUseProgram(app->shader_wire);
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
        glLineWidth(1.2f);
        renderer_draw(&app->scene, app->shader_wire, mvp);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    }

    /* Mode 4: ring loops (GL_LINE_LOOP per ring_size vertices) */
    if (app->view_mode == 4) {
        glUseProgram(app->shader_bone);
        renderer_draw_ring_loops(&app->scene, app->shader_bone, mvp,
                                 app->ring_size);
    }

    /* Mode 5: brute-force proximity solid + edge overlay */
    if (app->view_mode == 5) {
        renderer_draw_proximity(&app->scene, app->shader_main, app->shader_bone, mvp);
    }

    /* Modes 1,2,4: vertex points — not in solid (3) or proximity solid (5) */
    if (app->view_mode != 3 && app->view_mode != 5) {
        glUseProgram(app->shader_bone);
        renderer_draw_points(&app->scene, app->shader_bone, mvp);
    }

    /* Bone joint overlay */
    if (app->show_bones)
        renderer_draw_bones(&app->scene, app->shader_bone, mvp);

    /* Test strip: orange line 0→1→…→N */
    if (app->show_test_strip) {
        glUseProgram(app->shader_bone);
        renderer_draw_test_strip(&app->scene, app->shader_bone, mvp);
    }

    /* Ring loops: cyan GL_LINE_LOOP per ring_size vertices */
    if (app->show_ring_loops) {
        glUseProgram(app->shader_bone);
        renderer_draw_ring_loops(&app->scene, app->shader_bone, mvp,
                                 app->ring_size);
    }

    /* Vertex index labels */
    if (app->show_labels)
        renderer_draw_labels(&app->model, app->shader_label, mvp,
                             app->win_w, app->win_h);
}

/* ── PPM screenshot via glReadPixels ──────────────────────────────────────── */
static void save_ppm(const char *path, int w, int h)
{
    size_t n = (size_t)w * (size_t)h * 3;
    unsigned char *buf = (unsigned char *)malloc(n);
    if (!buf) { fprintf(stderr, "save_ppm: OOM\n"); return; }
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, buf);
    /* Flip vertically (GL origin is bottom-left) */
    unsigned char *row = (unsigned char *)malloc((size_t)w * 3);
    if (row) {
        for (int y = 0; y < h / 2; y++) {
            unsigned char *top = buf + (size_t)y * w * 3;
            unsigned char *bot = buf + (size_t)(h - 1 - y) * w * 3;
            memcpy(row, top, (size_t)w * 3);
            memcpy(top, bot, (size_t)w * 3);
            memcpy(bot, row, (size_t)w * 3);
        }
        free(row);
    }
    FILE *f = fopen(path, "wb");
    if (f) {
        fprintf(f, "P6\n%d %d\n255\n", w, h);
        fwrite(buf, 1, n, f);
        fclose(f);
        printf("Screenshot saved: %s (%dx%d)\n", path, w, h);
    } else {
        fprintf(stderr, "save_ppm: cannot write '%s'\n", path);
    }
    free(buf);
}

/* ── Main ────────────────────────────────────────────────────────────────── */
int main(int argc, char *argv[])
{
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <model.AOB> [--save output.ppm]\n", argv[0]);
        return 1;
    }

    /* Optional flags */
    const char *save_path  = NULL;
    int         force_labels = 0;
    int force_mode = 0;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--save") == 0 && i + 1 < argc)
            save_path = argv[++i];
        else if (strcmp(argv[i], "--labels") == 0)
            force_labels = 1;
        else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc)
            force_mode = atoi(argv[++i]);
    }

    /* ── SDL2 init ── */
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
                        SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,    1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,     24);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 4);

    SDL_Window *win = SDL_CreateWindow(
        WIN_TITLE,
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        WIN_W, WIN_H,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    if (!win) {
        fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        return 1;
    }

    SDL_GLContext ctx = SDL_GL_CreateContext(win);
    if (!ctx) {
        fprintf(stderr, "SDL_GL_CreateContext: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GL_MakeCurrent(win, ctx);
    SDL_GL_SetSwapInterval(1); /* vsync */

#ifdef USE_GLAD
    if (!gladLoadGLLoader((GLADloadproc)SDL_GL_GetProcAddress)) {
        fprintf(stderr, "GLAD init failed\n");
        return 1;
    }
#endif

    printf("OpenGL: %s\n", glGetString(GL_VERSION));

    /* ── App init ── */
    static app_t app;
    memset(&app, 0, sizeof(app));
    app.running   = 1;
    app.win_w     = WIN_W;
    app.win_h     = WIN_H;
    app.view_mode = (force_mode >= 1 && force_mode <= 5) ? force_mode : 3;
    app.ring_size = 8;
    app.view_sweep_index = -1; /* first V press lands on VIEW_PRESETS[0] ("front") */

    /* Load model */
    if (!aob_load(&app.model, argv[1])) {
        fprintf(stderr, "Failed to load '%s'\n", argv[1]);
        return 1;
    }
    aob_print_info(&app.model);

    if (getenv("DUMP_VERTS")) {
        for (int i = 0; i < app.model.total_vertices; i++) {
            const aob_vertex_t *v = &app.model.all_vertices[i];
            printf("V %d %.3f %.3f %.3f\n", i, v->x, v->y, v->z);
        }
    }

    /* Update window title with filename */
    {
        char title[512];
        snprintf(title, sizeof(title), "AOB Viewer — %s", argv[1]);
        SDL_SetWindowTitle(win, title);
    }

    /* Upload to GPU */
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_MULTISAMPLE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_CULL_FACE);          /* DC winding may be CW; show both faces */
    glEnable(GL_PRIMITIVE_RESTART);
    glPrimitiveRestartIndex(0xFFFFFFFFu);

    renderer_upload(&app.scene, &app.model);

    /* Compile shaders */
    app.shader_main  = shader_compile(VERT_SRC,       FRAG_SRC);
    app.shader_wire  = shader_compile(VERT_SRC,       FRAG_WIRE_SRC);
    app.shader_bone  = shader_compile(VERT_SRC,       FRAG_FLAT_SRC);
    app.shader_label = shader_compile(VERT_LABEL_SRC, FRAG_FLAT_SRC);
    if (!app.shader_main || !app.shader_wire || !app.shader_bone || !app.shader_label) {
        fprintf(stderr, "Shader compilation failed\n");
        return 1;
    }

    /* Init camera */
    camera_init(&app.camera, &app.model);
    glViewport(0, 0, WIN_W, WIN_H);

    printf("\nControls:\n");
    printf("  Left-drag   : orbit\n");
    printf("  Right-drag  : pan up/down\n");
    printf("  Scroll      : zoom\n");
    printf("  1           : Mode 1 — POIN only (vertex points)\n");
    printf("  2           : Mode 2 — POIN + SIND (wireframe)\n");
    printf("  3           : Mode 3 — POIN + SIND + SURF (solid, default)\n");
    printf("  4           : Mode 4 — ring loops (GL_LINE_LOOP per N verts)\n");
    printf("  5           : Mode 5 — brute-force proximity edges (k=2 nearest neighbours)\n");
    printf("  W           : cycle modes 1→2→3→4→5→1\n");
    printf("  B           : toggle bone joint overlay (%d joints)\n",
           app.scene.bone_count);
    printf("  L           : toggle vertex index labels (%d vertices)\n",
           app.model.total_vertices);
    printf("  T           : toggle test strip (line 0→1→…→%d)\n",
           app.model.total_vertices - 1);
    printf("  G           : toggle extra ring loops overlay ([ / ] adjust N)\n");
    printf("  [ / ]       : decrease/increase ring size (currently %d)\n",
           app.ring_size);
    printf("  P           : save screenshot to /tmp/aob_shot.ppm\n");
    printf("  V           : cycle preset view (front/left/back/right/top/bottom),\n");
    printf("                re-frame, and auto-save to /tmp/aob_view_<name>.ppm 1s later\n");
    printf("  R           : reset camera\n");
    printf("  ESC / Q     : quit\n\n");

    if (force_labels) app.show_labels = 1;

    /* ── --save mode: render one frame, write PPM, quit ── */
    if (save_path) {
        if (force_mode >= 1 && force_mode <= 4) app.view_mode = force_mode;
        app.camera.yaw   =  0.5f; /* 3/4 front view */
        app.camera.pitch = -0.3f;
        render(&app);
        glFinish();
        save_ppm(save_path, app.win_w, app.win_h);
        goto cleanup;
    }

    /* ── Main loop ── */
    while (app.running) {
        handle_events(&app);
        render(&app);
        /* P key: save before swap (reads back buffer) */
        {
            const Uint8 *ks = SDL_GetKeyboardState(NULL);
            if (ks[SDL_SCANCODE_P]) {
                glFinish();
                save_ppm("/tmp/aob_shot.ppm", app.win_w, app.win_h);
                SDL_Delay(200); /* debounce */
            }
        }
        /* V key: fire the scheduled preset-view screenshot once the 1s
         * delay elapses (gives the just-set camera angle a moment to read
         * as intentional in a screen recording, and settles any transient
         * state) -- also reads back before swap, like the P key above. */
        if (app.pending_view_shot && SDL_GetTicks() >= app.view_shot_deadline) {
            app.pending_view_shot = 0;
            char path[256];
            snprintf(path, sizeof(path), "/tmp/aob_view_%s.ppm",
                     VIEW_PRESETS[app.view_sweep_index].name);
            glFinish();
            save_ppm(path, app.win_w, app.win_h);
        }
        SDL_GL_SwapWindow(win);
    }

    cleanup:

    /* ── Cleanup ── */
    renderer_free(&app.scene);
    glDeleteProgram(app.shader_main);
    glDeleteProgram(app.shader_wire);
    glDeleteProgram(app.shader_bone);
    glDeleteProgram(app.shader_label);
    aob_free(&app.model);
    SDL_GL_DeleteContext(ctx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
