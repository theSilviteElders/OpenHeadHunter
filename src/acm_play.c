/* (445) Siehe acm_play.h fuer die Herkunft jedes Schrittes. */
#include "acm_play.h"
#include "acm_loader.h"
#include "object.h"
#include "cani_loader.h"
#include "camera.h"
#include "positional_audio.h"
#include "paths.h"
#include "kamui2.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Aus asb_api.c -- die dort gefuehrten Registrierungen. */
const AcmScene *asb_get_cutscene(int handle);
const CaniPath *asb_get_camera_path(int handle);
int             asb_camera_path_by_name(const char *name);

#define ACM_PLAY_FPS 30.0f
#define ACM_MAX_TRACKS 64

static const AcmScene *g_scene;
static int   g_handle = -1;
static int   g_frame;
static float g_acc;
static int   g_cursor[ACM_MAX_TRACKS];   /* naechstes noch nicht angewandtes Bild je Spur */
static int   g_pos_set, g_cams, g_sound_skipped, g_fx_skipped;
static int   g_cue_playing;

/* (446) Die laufende Kamerafahrt -- aus der SZENENUHR gespeist, nicht aus
 * `cani_play_start()`s eigenem Zeitgeber. Begruendung in cani_loader.h. */
static const CaniPath *g_cam_path;
static int   g_cam_block, g_cam_start_frame, g_cam_len_frames;

int acm_play_active(void) { return g_scene != NULL; }
int acm_play_frame(void)  { return g_frame; }

/* (449) Den Tonruf einer Szene aufloesen. Die Konsole ruft
 * `ADXT_StartFname` mit `<name>` + der Endung aus `DAT_8c133178` = ".ADP",
 * und die Dateien liegen LOSE unter `STREAMS/` -- nicht in einem `.AHF`.
 * Gemessen: 49 der 50 Rufnamen im Korpus haben dort eine Datei; der eine
 * Ausreisser ist `opengate`.
 *
 * `STREAMS/` wird aus den konfigurierten AHF-Wurzeln abgeleitet (dort steht
 * `.../AHFDATA/`), damit keine neue Konfigurationszeile noetig ist. */
static int acm_find_stream(const char *cue, char *out, size_t out_sz)
{
    if (!cue || !*cue) return 0;
    for (int i = 0; i < paths_ahf_root_count(); i++) {
        const char *r = paths_ahf_root(i);
        if (!r) continue;
        char base[512];
        snprintf(base, sizeof(base), "%s", r);
        /* letzten Pfadbestandteil (AHFDATA/) durch STREAMS/ ersetzen */
        size_t n = strlen(base);
        while (n > 0 && (base[n-1] == '/' || base[n-1] == '\\')) n--;
        while (n > 0 && base[n-1] != '/' && base[n-1] != '\\') n--;
        base[n] = '\0';
        snprintf(out, out_sz, "%sSTREAMS/%s.ADP", base, cue);
        FILE *f = fopen(out, "rb");
        if (f) { fclose(f); return 1; }
        /* Grossschreibung wie im Verzeichnis */
        char up[256];
        size_t k = 0;
        for (; cue[k] && k < sizeof(up) - 1; k++)
            up[k] = (cue[k] >= 'a' && cue[k] <= 'z') ? (char)(cue[k] - 32) : cue[k];
        up[k] = '\0';
        snprintf(out, out_sz, "%sSTREAMS/%s.ADP", base, up);
        f = fopen(out, "rb");
        if (f) { fclose(f); return 1; }
    }
    return 0;
}

int acm_play_start(int handle)
{
    const AcmScene *sc = asb_get_cutscene(handle);
    if (!sc) return -1;
    if (sc->tracks_open > ACM_MAX_TRACKS) {
        fprintf(stderr, "[acm] '%s': %d Spuren, mehr als %d -- nicht gestartet\n",
                sc->path, sc->tracks_open, ACM_MAX_TRACKS);
        return -2;
    }
    g_scene = sc;
    g_handle = handle;
    /* `FUN_8c04b1bc` setzt vor der Schleife szene[0]=0, szene[1]=0, szene[3]=-1
     * -- die Uhr der Szene wird also zurueckgesetzt, nicht fortgesetzt. */
    g_frame = 0;
    g_acc = 0.0f;
    memset(g_cursor, 0, sizeof(g_cursor));
    g_pos_set = g_cams = g_sound_skipped = g_fx_skipped = 0;
    g_cam_path = NULL; g_cam_block = -1; g_cam_start_frame = 0; g_cam_len_frames = 0;
    kmySetOverlaySuppress(1);   /* (448) FUN_8c04ad62 beim Betreten */

    /* (449) Der Tonruf. Die Konsole bereitet ihn in `API[432]` auf Stromplatz 3
     * vor (`FUN_8c02e41c(3, name)`) und startet ihn beim Betreten
     * (`FUN_8c02e43c(3, 0)`) -- hier faellt beides zusammen. */
    g_cue_playing = 0;
    for (int t = 0; t < sc->tracks_open; t++) {
        if (sc->tracks[t].kind != ACM_CTST || !sc->tracks[t].cat) continue;
        char path[640];
        if (acm_find_stream(sc->tracks[t].cat, path, sizeof(path))) {
            if (pos_audio_play_2d(path) == 0) g_cue_playing = 1;
        } else {
            fprintf(stderr, "[acm] Tonruf '%s' nicht unter STREAMS/ gefunden\n",
                    sc->tracks[t].cat);
        }
        break;   /* eine Tonspur je Szene -- 50 von 50 im Korpus */
    }
    fprintf(stderr, "[acm] Start '%s%s': %u Bilder = %.1f s, %d Spuren\n",
            sc->room_dir ? sc->room_dir : "", sc->room_name ? sc->room_name : "",
            sc->length_frames, acm_duration_seconds(sc), sc->tracks_open);
    return 0;
}

void acm_play_stop(void)
{
    if (!g_scene) return;
    kmySetOverlaySuppress(0);   /* (448) FUN_8c04ad62 beim Verlassen */
    fprintf(stderr, "[acm] Ende nach %d Bildern (%.1f s): %d Positionen gesetzt, "
                    "%d Kamerapfade gestartet, Tonruf %s, %d Effektschaltungen "
                    "uebersprungen\n",
            g_frame, g_frame / ACM_PLAY_FPS, g_pos_set, g_cams,
            g_cue_playing ? "laeuft" : "keiner", g_fx_skipped);
    if (g_cue_playing) { pos_audio_stop_2d(0); g_cue_playing = 0; }  /* FUN_8c02e400(3) */
    g_scene = NULL;
    g_handle = -1;
    g_cam_path = NULL;
}

/* Ein Bild weiter -- das Gegenstueck zu `FUN_8c04b51a`. */
static void acm_play_step(void)
{
    ObjectManager *mgr = objman_get_global();
    for (int ti = 0; ti < g_scene->tracks_open; ti++) {
        const AcmTrack *t = &g_scene->tracks[ti];
        while (g_cursor[ti] < t->key_count) {
            const AcmKey *k = &t->keys[g_cursor[ti]];
            if ((int)k->f[0] > g_frame) break;      /* cmp/ge gegen den Bildzaehler */
            g_cursor[ti]++;
            switch (k->kind) {
            case ACM_CHCK:
                if (k->has_pos && mgr && t->port_slot >= 0) {
                    GameObject *o = objman_get(mgr, t->port_slot);
                    if (o) {
                        memcpy(o->pos, k->pos, sizeof(float) * 3);
                        g_pos_set++;
                    }
                }
                break;
            case ACM_CACK: {
                int h = k->s[0] ? asb_camera_path_by_name(k->s[0]) : -1;
                const CaniPath *p = (h >= 0) ? asb_get_camera_path(h) : NULL;
                if (p) {
                    /* 60 = Videostandard fuer die BLOCKWAHL, nicht die
                     * Abspielrate -- siehe cani_pick_block() und (440). */
                    g_cam_block = cani_pick_block(p, 60);
                    if (g_cam_block >= 0) {
                        g_cam_path = p;
                        g_cam_start_frame = g_frame;
                        g_cam_len_frames = p->blocks[g_cam_block].key_count;
                        g_cams++;
                        fprintf(stderr, "[acm] Bild %d: Kamerafahrt '%s', Block %d, "
                                        "%d Datensaetze = %.1f s\n",
                                g_frame, k->s[0], g_cam_block, g_cam_len_frames,
                                g_cam_len_frames / ACM_PLAY_FPS);
                    }
                }
                break;
            }
            case ACM_STCK: g_sound_skipped++; break;
            case ACM_FXFK: g_fx_skipped++;    break;
            default: break;
            }
        }
    }
}

/* (446) Nur zum Hinsehen: `HH_ACM_SHOTS=<n>` legt alle n Bilder einer
 * laufenden Szene ein Bild ab (Verzeichnis aus `headhunter.cfg`s
 * `screenshot_dir`). Ohne die Variable passiert nichts. Ein Abspieler, der
 * nur Zaehler vergleicht, ist nicht geprueft -- er ist nur widerspruchsfrei. */
static int acm_shot_every(void)
{
    static int n = -1;
    if (n < 0) {
        const char *e = getenv("HH_ACM_SHOTS");
        n = (e && *e) ? atoi(e) : 0;
        if (n < 0) n = 0;
    }
    return n;
}

void acm_play_tick(float dt)
{
    if (!g_scene) return;
    if (dt < 0.0f || dt > 1.0f) dt = 1.0f / ACM_PLAY_FPS;   /* Sprung nach einem Ladevorgang */
    g_acc += dt;
    const float step = 1.0f / ACM_PLAY_FPS;
    int guard = 0;
    while (g_acc >= step && guard++ < 64) {
        g_acc -= step;
        g_frame++;
        acm_play_step();
        /* Die Kamera NACH dem Spurschritt stellen -- und damit auch nach
         * `level_frame_camera()`, das in derselben `scene_update()`-Runde
         * jedes Bild `CAMERA_FOLLOW` setzt. */
        if (g_cam_path && g_cam_len_frames > 1) {
            Camera *cam = camera_get_active();
            if (cam) {
                float t = (float)(g_frame - g_cam_start_frame) /
                          (float)(g_cam_len_frames - 1);
                if (t >= 1.0f) { t = 1.0f; }
                cani_apply_to_camera(g_cam_path, g_cam_block, t, cam);
            }
        }
        {
            int every = acm_shot_every();
            if (every > 0 && (g_frame % every) == 0) {
                Camera *c = camera_get_active();
                if (c) fprintf(stderr, "[acm] Bild %d -- Aufnahme  Kamera (%.0f %.0f %.0f) "
                                       "-> Ziel (%.0f %.0f %.0f)\n", g_frame,
                               c->pos[0], c->pos[1], c->pos[2],
                               c->target[0], c->target[1], c->target[2]);
                else fprintf(stderr, "[acm] Bild %d -- Aufnahme\n", g_frame);
                kmySaveScreenshotNumbered();
            }
        }
        if (g_scene->length_frames && g_frame >= (int)g_scene->length_frames) {
            acm_play_stop();
            return;
        }
    }
}
