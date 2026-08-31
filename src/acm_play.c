/* (445) Siehe acm_play.h fuer die Herkunft jedes Schrittes. */
#include "acm_play.h"
#include "acm_loader.h"
#include "object.h"
#include "cani_loader.h"

#include <stdio.h>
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

int acm_play_active(void) { return g_scene != NULL; }
int acm_play_frame(void)  { return g_frame; }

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
    fprintf(stderr, "[acm] Start '%s%s': %u Bilder = %.1f s, %d Spuren\n",
            sc->room_dir ? sc->room_dir : "", sc->room_name ? sc->room_name : "",
            sc->length_frames, acm_duration_seconds(sc), sc->tracks_open);
    return 0;
}

void acm_play_stop(void)
{
    if (!g_scene) return;
    fprintf(stderr, "[acm] Ende nach %d Bildern (%.1f s): %d Positionen gesetzt, "
                    "%d Kamerapfade gestartet, %d Tonrufe und %d Effektschaltungen "
                    "uebersprungen\n",
            g_frame, g_frame / ACM_PLAY_FPS, g_pos_set, g_cams,
            g_sound_skipped, g_fx_skipped);
    g_scene = NULL;
    g_handle = -1;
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
                /* 60 = Videostandard fuer die Blockwahl, nicht die Abspielrate
                 * -- siehe cani_pick_block() und todo (440). */
                if (p && cani_play_start(p, 60, 0) == 0) g_cams++;
                break;
            }
            case ACM_STCK: g_sound_skipped++; break;
            case ACM_FXFK: g_fx_skipped++;    break;
            default: break;
            }
        }
    }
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
        if (g_scene->length_frames && g_frame >= (int)g_scene->length_frames) {
            acm_play_stop();
            return;
        }
    }
}
