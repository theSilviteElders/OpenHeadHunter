/* fmv_player.c -- see fmv_player.h. The pipe/clock design is the one from
 * tools/asset_debug.c (todo.md 597/598), reduced to one movie at a time. */

#include "audio64.h"
#include "positional_audio.h"
#include "music.h"   /* (1163) hh_audio_mono */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <dirent.h>
#include <sys/wait.h>
#include <SDL2/SDL.h>
#include <GL/gl.h>

#include "fmv_player.h"
#include "paths.h"
#include "vfs.h"
#include "kamui2.h"
#include "ui_text.h"

typedef struct { pid_t pid; int fd; } proc_t;

static int proc_spawn(proc_t *p, char *const argv[])
{
    int fds[2];
    p->pid = -1; p->fd = -1;
    if (pipe(fds) != 0) return 0;
    pid_t pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); return 0; }
    if (pid == 0) {
        dup2(fds[1], STDOUT_FILENO);
        close(fds[0]); close(fds[1]);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) { dup2(devnull, STDERR_FILENO); close(devnull); }
        execvp(argv[0], argv);
        _exit(127);
    }
    close(fds[1]);
    fcntl(fds[0], F_SETFL, O_NONBLOCK);
    p->pid = pid; p->fd = fds[0];
    return 1;
}

static void proc_kill(proc_t *p)
{
    if (p->fd >= 0) { close(p->fd); p->fd = -1; }
    if (p->pid > 0) { kill(p->pid, SIGKILL); waitpid(p->pid, NULL, 0); p->pid = -1; }
}

/* 1 = frame complete, 0 = not yet, -1 = end of stream. */
static int pipe_fill(int fd, unsigned char *buf, size_t need, size_t *have, int budget_ms)
{
    Uint32 t0 = SDL_GetTicks();
    while (*have < need) {
        ssize_t r = read(fd, buf + *have, need - *have);
        if (r > 0) { *have += (size_t)r; continue; }
        if (r == 0) return -1;
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            if (SDL_GetTicks() - t0 >= (Uint32)budget_ms) return 0;
            SDL_Delay(1);
            continue;
        }
        if (errno == EINTR) continue;
        return -1;
    }
    return 1;
}

#define AUDIO_RATE 44100
#define AUDIO_CH   2

static proc_t g_vproc = { -1, -1 }, g_aproc = { -1, -1 };
static int    g_playing = 0;
static int    g_w, g_h;
static float  g_fps = 30.0f;
static unsigned char *g_frame;
static size_t g_have;
static unsigned int g_tex;
static int    g_frames_shown, g_have_picture, g_ended;
static Uint32 g_start_ticks;
static SDL_AudioDeviceID g_dev;
static Uint64 g_audio_queued;
static int    g_audio_done; static double g_audio_done_t; static Uint32 g_audio_done_ticks;
static char   g_name[64];
static int    g_ffmpeg_missing = 0;

static int probe(const char *path, int *w, int *h, float *fps, int *has_audio)
{
    char cmd[2048], line[256];
    snprintf(cmd, sizeof(cmd), "ffprobe -v error -select_streams v:0 -show_entries "
             "stream=width,height,r_frame_rate -of csv=p=0 \"%s\" 2>/dev/null", path);
    FILE *f = popen(cmd, "r");
    if (!f) return 0;
    int ok = fgets(line, sizeof(line), f) != NULL;
    pclose(f);
    if (!ok) return 0;
    int num = 0, den = 1;
    if (sscanf(line, "%d,%d,%d/%d", w, h, &num, &den) < 3) return 0;
    *fps = (den > 0 && num > 0) ? (float)num / (float)den : 30.0f;
    if (*w <= 0 || *h <= 0) return 0;
    snprintf(cmd, sizeof(cmd), "ffprobe -v error -select_streams a:0 -show_entries "
             "stream=codec_name -of csv=p=0 \"%s\" 2>/dev/null", path);
    *has_audio = 0;
    f = popen(cmd, "r");
    if (f) { if (fgets(line, sizeof(line), f) && line[0] && line[0] != '\n') *has_audio = 1; pclose(f); }
    return 1;
}

/* MOVIES/ sits next to AHFDATA/ (asset_debug's rule); the file name is the
 * DC's "Scene%s.4xm", matched case-insensitively against the directory. */
static int find_movie(const char *scene, char *out, size_t outsz)
{
    char want[96];
    snprintf(want, sizeof(want), "Scene%s.4xm", scene);
    for (int i = 0; i < paths_disc_dir_count(); i++) {
        /* (1665) Disc-Ordner aus paths.c; ohne Installation wie vorher nur
         * Wurzeln, die auf AHFDATA/ enden */
        if (!vfs_active()) {
            const char *root = paths_ahf_root(i);
            size_t n = root ? strlen(root) : 0;
            if (n < 9 || strcasecmp(root + n - 8, "AHFDATA/") != 0) continue;
        }
        char dir[1024];
        snprintf(dir, sizeof(dir), "%sMOVIES", paths_disc_dir(i));
        HhDir *d = hh_opendir(dir);
        if (!d) continue;
        struct dirent *e;
        while ((e = hh_readdir(d)) != NULL) {
            if (strcasecmp(e->d_name, want) == 0) {
                char vp[1100];
                snprintf(vp, sizeof(vp), "%s/%s", dir, e->d_name);
                vfs_real_path(vp, out, outsz);      /* (1665) Mod vor data/, fuer ffmpeg */
                hh_closedir(d);
                return 1;
            }
        }
        hh_closedir(d);
    }
    return 0;
}

/* (1382) HH_FMV_MUSIC_OLD=1: the music plays on under a movie (old port) */
static int fmv_music_rom(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_FMV_MUSIC_OLD"); on = !(e && e[0] == '1'); }
    return on;
}

static int g_fresh;   /* (2026) the film has just started: a key already down is no new press */
static int world_runs(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_FMV_WORLD_RUNS"); v = e && e[0] == '1'; }
    return v;
}

void fmv_player_stop(void)
{
    proc_kill(&g_vproc);
    proc_kill(&g_aproc);
    if (g_dev) { SDL_CloseAudioDevice(g_dev); g_dev = 0; }
    if (g_tex) { glDeleteTextures(1, &g_tex); g_tex = 0; }
    free(g_frame); g_frame = NULL;
    g_have = 0; g_w = g_h = 0;
    g_frames_shown = 0; g_have_picture = 0; g_ended = 0;
    g_audio_queued = 0; g_audio_done = 0; g_audio_done_t = 0.0;
    /* (1695) The film draws its own subtitles: FUN_8c09e904 starts the clock
     * (FUN_8c0e3dd8) and only its frame loop FUN_8c11eca4 walks the track
     * (FUN_8c0e4006; the other callers are the cutscene and the radio link).
     * The title never does, so a skipped intro must not leave its lines over
     * the menu.  HH_FMV_SUB_KEEP=1 = the track runs on as before. */
    if (g_playing) {
        static int keep = -1;
        if (keep < 0) { const char *e = getenv("HH_FMV_SUB_KEEP"); keep = (e && e[0] == '1'); }
        if (!keep && ui_text_subtitle_track_playing()) {
            ui_text_stop_subtitle_track();
            fprintf(stderr, "[fmv] subtitle track stopped with the film\n");
        }
    }
    if (g_playing) { fprintf(stderr, "[fmv] '%s' ended\n", g_name); kmySetOverlaySuppress(0); if (fmv_music_rom()) music_pause(0); if (!world_runs()) pos_audio_film(0); }
    g_playing = 0;
}

int fmv_player_playing(void) { return g_playing; }
int fmv_player_freezes(void) { return g_playing && !world_runs(); }
int fmv_player_frames_shown(void) { return g_frames_shown; }

int fmv_player_start(const char *scene)
{
    static int disabled = -1;
    if (disabled < 0) { const char *e = getenv("HH_FMV"); disabled = (e && e[0] == '0'); }
    if (disabled || g_ffmpeg_missing || !scene || !*scene) return -1;
    fmv_player_init();
    fmv_player_stop();

    char path[1200];
    if (!find_movie(scene, path, sizeof(path))) {
        fprintf(stderr, "[fmv] Scene%s.4xm: not found under any MOVIES/ directory\n", scene);
        return -1;
    }
    int w = 0, h = 0, has_audio = 0; float fps = 30.0f;
    if (!probe(path, &w, &h, &fps, &has_audio)) {
        fprintf(stderr, "[fmv] ffprobe gives nothing for '%s' -- is ffmpeg installed? "
                        "(movies stay off for this run)\n", path);
        g_ffmpeg_missing = 1;
        return -1;
    }
    char *vargv[] = { (char *)"ffmpeg", (char *)"-v", (char *)"error", (char *)"-i", path,
                      (char *)"-f", (char *)"rawvideo", (char *)"-pix_fmt", (char *)"rgb24",
                      (char *)"-", NULL };
    if (!proc_spawn(&g_vproc, vargv)) { g_ffmpeg_missing = 1; return -1; }
    if (has_audio) {
        char *aargv[] = { (char *)"ffmpeg", (char *)"-v", (char *)"error", (char *)"-i", path,
                          (char *)"-vn", (char *)"-f", (char *)"s16le", (char *)"-ar", (char *)"44100",
                          (char *)"-ac", (char *)"2", (char *)"-", NULL };
        if (proc_spawn(&g_aproc, aargv)) {
            SDL_AudioSpec want, have;
            SDL_zero(want);
            want.freq = AUDIO_RATE; want.format = AUDIO_S16SYS; want.channels = AUDIO_CH;
            want.samples = 2048;
            g_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
            if (g_dev) SDL_PauseAudioDevice(g_dev, 0);
        }
    }
    g_w = w; g_h = h; g_fps = fps;
    g_frame = (unsigned char *)malloc((size_t)w * h * 3);
    g_have = 0;
    g_start_ticks = SDL_GetTicks();
    glGenTextures(1, &g_tex);
    glBindTexture(GL_TEXTURE_2D, g_tex);
    {   /* (1467) The DC's movie strip context (FUN_8c11e490, filled for
         * _kmGenerateStripHead03): ImageControl from word 0x14, nFilterMode =
         * word 0x1e = 0 = KM_POINT_SAMPLE, nFogMode = word 0x18 = 2 = KM_NOFOG
         * (km2stcxt.h, KMBOOLEAN = BOOL = 4 bytes).  HH_FMV_FILTER_OLD=1 = old
         * (bilinear). */
        const char *e = getenv("HH_FMV_FILTER_OLD");
        GLint f = (e && e[0] == '1') ? GL_LINEAR : GL_NEAREST;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, NULL);
    glBindTexture(GL_TEXTURE_2D, 0);
    snprintf(g_name, sizeof(g_name), "Scene%s.4xm", scene);
    g_playing = 1; g_fresh = 1;
    ui_text_start_armed_subtitle_track();                 /* (2076) 0x8c09e980 */
    if (!world_runs()) pos_audio_film(1);                 /* (2029) FUN_8c02e084 */
    if (fmv_music_rom()) music_pause(1);                  /* (1382) FUN_8c09ffd4 */
    /* The DC shows nothing but the movie (game mode 4 skips the HUD tick):
     * the same suppression the .ACM scenes use, honoured by every HUD hook. */
    kmySetOverlaySuppress(1);
    fprintf(stderr, "[fmv] playing %s  %dx%d @ %.2f fps%s\n", path, w, h, fps,
            has_audio ? ", with sound" : ", silent");
    if (getenv("HH_SUB_TRACE")) fprintf(stderr, "[untertitel] Filmbeginn bei Programmzeit %.2f s\n", SDL_GetTicks() / 1000.0);
    return 0;
}

/* The clock the picture hangs on: seconds of audio the device has really
 * played; once the (shorter) audio stream is done, wall time carries on from
 * there -- todo.md (598). */
static double audio_clock(void)
{
    if (!g_dev) return -1.0;
    Uint64 left = SDL_GetQueuedAudioSize(g_dev);
    Uint64 played = (left > g_audio_queued) ? 0 : g_audio_queued - left;
    double t = (double)played / (double)(AUDIO_RATE * AUDIO_CH * 2);
    if (g_aproc.fd < 0 && left == 0) {
        if (!g_audio_done) { g_audio_done = 1; g_audio_done_t = t; g_audio_done_ticks = SDL_GetTicks(); }
        return g_audio_done_t + (double)(SDL_GetTicks() - g_audio_done_ticks) / 1000.0;
    }
    return t;
}

static void pump_audio(void)
{
    if (g_aproc.fd < 0 || !g_dev) return;
    static unsigned char chunk[32768];
    Uint32 t0 = SDL_GetTicks();
    const Uint32 want_bytes = AUDIO_RATE * AUDIO_CH * 2 / 2;
    while (SDL_GetQueuedAudioSize(g_dev) < want_bytes) {
        ssize_t r = read(g_aproc.fd, chunk, sizeof(chunk));
        if (r > 0) {
            if (AUDIO_CH == 2 && hh_audio_mono()) {   /* (1163) */
                int16_t *pc = (int16_t *)chunk;
                for (ssize_t k = 0; k + 1 < r / 2; k += 2)
                    pc[k] = pc[k + 1] = (int16_t)(((int32_t)pc[k] + pc[k + 1]) / 2);
            }
            SDL_QueueAudio(g_dev, chunk, (Uint32)r);
            g_audio_queued += (Uint64)r;
            if (SDL_GetTicks() - t0 >= 4) break;
            continue;
        }
        if (r == 0) { proc_kill(&g_aproc); break; }
        break;
    }
}

/* (2026) FUN_8c09e896, the abort hook: FUN_8c08d890(pad, 6) = START and only
 * START (input 100), from the `press` register, i.e. newly pressed.  The port
 * took A and B as well and asked only while a film ran: whoever still held or
 * mashed A at the end of a fight skipped the film with its first frame (HQ_4:
 * Greywolf beaten, no film 26, straight to the roof edge).  Called every
 * frame, also without a film, like acm_abort_pressed().
 * HH_FMV_ABORT_OLD=1 = alt. */
static int abort_pressed(void)
{
    static int prev = 0, old = -1;
    if (old < 0) { const char *e = getenv("HH_FMV_ABORT_OLD"); old = e && e[0] == '1'; }
    if (old && !g_playing) return 0;
    int now = g_input.keys[SDL_SCANCODE_RETURN] || g_input.keys[SDL_SCANCODE_ESCAPE]
           || g_input.keys[SDL_SCANCODE_KP_ENTER]
           || (g_input.gp_buttons & ((1u << SDL_CONTROLLER_BUTTON_START) |
                                     (old ? (1u << SDL_CONTROLLER_BUTTON_A) | (1u << SDL_CONTROLLER_BUTTON_B)
                                          : (1u << SDL_CONTROLLER_BUTTON_BACK))));
    /* A key that is down when the film starts is not a new press, whoever
     * looked last (after Continue the reload had skipped the frames between). */
    if (!old && g_playing && g_fresh) { g_fresh = 0; prev = now; return 0; }
    int edge = now && !prev;
    prev = now;
    return edge;
}

void fmv_player_tick(void)
{
    /* HH_FMV_TEST=<name> starts Scene<name>.4xm on the first tick, without a
     * script: every shipped call sits in an event branch (S05_LAB's '07_08'
     * behind event 3 of a sequence), so this is the only passive route to
     * the decoder and the draw path. Frames are counted in the log. */
    static int probe_done = 0;
    if (!probe_done) {
        probe_done = 1;
        const char *t = getenv("HH_FMV_TEST");
        if (t && *t) { fmv_player_init(); fmv_player_start(t); }
    }
    int aborted = abort_pressed();                        /* (2026) every frame */
    if (!g_playing) return;
    {
        static int last_report = 0;
        if (g_frames_shown / 60 != last_report) {
            last_report = g_frames_shown / 60;
            fprintf(stderr, "[fmv] %d frames shown, clock %.2f s\n", g_frames_shown, audio_clock());
        }
    }
    if (aborted) { fprintf(stderr, "[fmv] skipped after %d frames\n", g_frames_shown); fmv_player_stop(); return; }
    pump_audio();
    if (g_ended) {
        /* Let the audio queue drain before returning to the game. */
        if (!g_dev || SDL_GetQueuedAudioSize(g_dev) == 0) fmv_player_stop();
        return;
    }
    double clock = audio_clock();
    if (clock < 0.0) clock = (SDL_GetTicks() - g_start_ticks) / 1000.0;

    /* Catch up to the clock: when the game runs slower than the film's
     * frame rate (a headless run manages ~15 fps), one frame per tick would
     * fall further behind the audio every second. Read every frame that is
     * due, upload only the last one -- capped so a stall cannot eat the
     * whole tick. Measured before this: 1440 frames at clock 95.9 s on a
     * 30 fps film. */
    size_t need = (size_t)g_w * g_h * 3;
    int got = 0;
    for (int n = 0; n < 6; n++) {
        double due = (double)g_frames_shown / (double)g_fps;
        if (g_have_picture && clock < due) break;
        int r = pipe_fill(g_vproc.fd, g_frame, need, &g_have, 8);
        if (r < 0) { proc_kill(&g_vproc); g_ended = 1; break; }
        if (r == 0) break;
        g_have = 0;
        g_frames_shown++;
        got = 1;
    }
    if (!got) return;
    glBindTexture(GL_TEXTURE_2D, g_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, g_w, g_h, GL_RGB, GL_UNSIGNED_BYTE, g_frame);
    glBindTexture(GL_TEXTURE_2D, 0);
    g_have_picture = 1;
}

static void fmv_overlay(void)
{
    if (!g_playing) return;
    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDisable(GL_BLEND);

    /* Black over everything -- the DC shows nothing but the movie. */
    glDisable(GL_TEXTURE_2D);
    glColor4f(0, 0, 0, 1);
    glBegin(GL_QUADS);
        glVertex2f(0, 0); glVertex2f((float)vw, 0); glVertex2f((float)vw, (float)vh); glVertex2f(0, (float)vh);
    glEnd();

    if (g_have_picture && g_tex) {
        float wa = (float)vw / (float)vh, va = (float)g_w / (float)g_h;
        float w = (float)vw, h = (float)vh;
        if (va > wa) h = w / va; else w = h * va;
        float x = ((float)vw - w) * 0.5f, y = ((float)vh - h) * 0.5f;
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, g_tex);
        glColor4f(1, 1, 1, 1);
        glBegin(GL_QUADS);
            glTexCoord2f(0, 0); glVertex2f(x, y);
            glTexCoord2f(1, 0); glVertex2f(x + w, y);
            glTexCoord2f(1, 1); glVertex2f(x + w, y + h);
            glTexCoord2f(0, 1); glVertex2f(x, y + h);
        glEnd();
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

void fmv_player_init(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    kmyAddOverlayHook(fmv_overlay);
}
