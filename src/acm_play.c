/* (445) Siehe acm_play.h fuer die Herkunft jedes Schrittes. */
#include "hero_weapon.h"
#include "camera_script.h"
#include "acm_play.h"
#include "vfs.h"
#include "game_mode.h"
#include "enemy_freeze.h"
#include "acm_loader.h"
#include "object.h"
#include "cani_loader.h"
#include "camera.h"
#include "positional_audio.h"
#include "paths.h"
#include "kamui2.h"
#include "asb_level.h"
#include "asb_fire.h"
#include "screen_fade.h"
#include "video_mode.h"
#include "root_motion.h"
#include "ui_text.h"
#include "pause_menu.h"
#include "game_state.h"
#include <SDL2/SDL.h>

#include "sh4math.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Aus asb_api.c -- die dort gefuehrten Registrierungen. */
const AcmScene *asb_get_cutscene(int handle);
int acm_pose_clip(GameObject *o, const char *pose, int slot);   /* (1697) asb_api.c */
const CaniPath *asb_get_camera_path(int handle);
int             asb_camera_path_by_name(const char *name);
int             asb_cutscene_count(void);

#define ACM_PLAY_FPS 30.0f
#define ACM_MAX_TRACKS 64

static const AcmScene *g_scene;
static int   g_handle = -1;
static int   g_frame;
static float g_acc;
static int   g_cursor[ACM_MAX_TRACKS];   /* naechstes noch nicht angewandtes Bild je Spur */
static int   g_pos_set, g_cams, g_sound_skipped, g_fx_skipped;
static int   g_cue_playing;
/* (1697) je Spur: Hoehe der Huefte und Kurs des Gegner-Akteurs, siehe acm_actor_hip_base() */
static const GameObject *g_hip_obj[ACM_MAX_TRACKS];
static int   g_hip_clip[ACM_MAX_TRACKS];
static float g_hip_base[ACM_MAX_TRACKS];
static int   g_yaw_kept[ACM_MAX_TRACKS];
static float g_yaw_keep[ACM_MAX_TRACKS];
static int   g_cam_fov_deg;   /* (1697) CACK +0x20: waagrechter Oeffnungswinkel, 0 = nicht gesetzt */
static int   g_poses_started;

/* (793) Was die Szene an Figurenposen ueberschrieben hat, zum Zurueckgeben.
 * Auf der DC setzt nach dem Verlassen (`FUN_8c04ad62(.., 0)`) kein Schritt
 * die Pose zurueck -- das braucht es dort nicht, weil der Heldenregler
 * (`FUN_8c10c266`) und die Gegner-KI JEDES Bild ihre Pose selbst mischen.
 * Der Port waehlt Jacks Clip nur bei einem Wechsel stehen<->gehen; ohne
 * Rueckgabe lief nach `gas_cut01` (S22_GS) der Szenenclip 125 weiter, und
 * dessen Wurzel steht um ~180 Grad anders als STAND: Jack sah die Zielkamera
 * an. Modelle (3) und Weltobjekte (4) haben auch auf der DC keinen Regler
 * und behalten ihre Endpose. */
static int   g_prev_clip[ACM_MAX_TRACKS];   /* -1 = Szene hat hier keine Pose gestartet */
/* (1105) die Wurzelbewegung der Szenenposen: je Spur der Clip, den die Szene
 * gestartet hat, und was davon schon angewandt ist */
static RootMotionState g_rm[ACM_MAX_TRACKS];
static int   g_rm_clip[ACM_MAX_TRACKS];         /* -1 = keine Pose dieser Spur laeuft */
static int   g_rm_last[ACM_MAX_TRACKS];
static float g_rm_off[ACM_MAX_TRACKS][3];       /* angewandter Versatz x, z, y -- am Szenenende zurueck */
static int   g_prev_playing[ACM_MAX_TRACKS], g_prev_once[ACM_MAX_TRACKS];

/* (446) Die laufende Kamerafahrt -- aus der SZENENUHR gespeist, nicht aus
 * `cani_play_start()`s eigenem Zeitgeber. Begruendung in cani_loader.h. */
static const CaniPath *g_cam_path;
static int   g_cam_block, g_cam_start_frame, g_cam_len_frames;

static int g_mode_before;    /* (808) the mode FUN_8c04b1bc restores */
static int g_mode_handle;    /* (860) on the mode stack (game_mode.h) */
/* (861) FUN_8c04b1bc's pre-roll: while > 0 the scene is set up but not yet
 * running -- fade out 20 + FUN_8c073a3a(0x14) in mode 0x11. */
static int   g_pre;
static int   g_pre_handle;
static float g_pre_acc;
static void  acm_begin(void);
static int (*g_hook)(float);   /* (1740) *0x8c20ccd0 */
void acm_play_set_hook(int (*fn)(float sec)) { g_hook = fn; }
int acm_play_active(void) { return g_scene != NULL; }
/* (1106) is object `slot` an actor of the running scene (pose_root.c leaves
 * those to acm_root_motion) */
int acm_play_is_actor(int slot)
{
    if (!g_scene || slot < 0) return 0;
    for (int ti = 0; ti < g_scene->tracks_open; ti++)
        if (g_scene->tracks[ti].kind == ACM_CTCH && g_scene->tracks[ti].port_slot == slot) return 1;
    return 0;
}
int acm_play_frame(void)  { return g_frame; }

/* (449) Den Tonruf einer Szene aufloesen. Die Konsole ruft
 * `ADXT_StartFname` mit `<name>` + der Endung aus `DAT_8c133178` = ".ADP",
 * und die Dateien liegen LOSE unter `STREAMS/` -- nicht in einem `.AHF`.
 * Gemessen: 49 der 50 Rufnamen im Korpus haben dort eine Datei; der eine
 * Ausreisser ist `opengate`.
 *
 * `STREAMS/` wird aus den konfigurierten AHF-Wurzeln abgeleitet (dort steht
 * `.../AHFDATA/`), damit keine neue Konfigurationszeile noetig ist. */
int acm_find_stream_path(const char *cue, char *out, size_t out_sz)
{
    if (!cue || !*cue) return 0;
    for (int i = 0; i < paths_disc_dir_count(); i++) {
        const char *r = paths_disc_dir(i);     /* (1665) Disc-Ordner aus paths.c */
        if (!r) continue;
        char base[512];
        snprintf(base, sizeof(base), "%s", r);
        if (!strcmp(base, "./")) base[0] = '\0';   /* wie vorher: "STREAMS/..." */
        snprintf(out, out_sz, "%sSTREAMS/%s.ADP", base, cue);
        FILE *f = hh_fopen(out, "rb");
        if (f) { fclose(f); return 1; }
        /* Grossschreibung wie im Verzeichnis */
        char up[256];
        size_t k = 0;
        for (; cue[k] && k < sizeof(up) - 1; k++)
            up[k] = (cue[k] >= 'a' && cue[k] <= 'z') ? (char)(cue[k] - 32) : cue[k];
        up[k] = '\0';
        snprintf(out, out_sz, "%sSTREAMS/%s.ADP", base, up);
        f = hh_fopen(out, "rb");
        if (f) { fclose(f); return 1; }
    }
    return 0;
}


/* (1721) FUN_8c04ad62: entering copies enemy+0x5c (his place, 12 bytes,
 * 0x8c04af2e..3a) to track+0x7c; leaving hands it to FUN_8c058cfc
 * (0x8c04af5a..70) -- the enemy is put back where he stood BEFORE the scene
 * and looks for his nearest path node.  The port left him on his mark: the two
 * Sewers guards stayed 77 apart at a wall and walked on the spot.
 * HH_ACM_ENEMY_STAY=1 = old. */
static float g_enemy_home[ACM_MAX_TRACKS][3];
static int   g_enemy_home_set[ACM_MAX_TRACKS];

/* (810) Gegner-Akteure fuer die Dauer der Szene anhalten (enemy_freeze.h). */
static void acm_hold_enemies(const AcmScene *sc, int on)
{
    int n = 0;
    if (getenv("HH_ACM_NOHOLD")) return;   /* the control arm */
    for (int t = 0; t < sc->tracks_open; t++) {
        const AcmTrack *tr = &sc->tracks[t];
        if (tr->kind != ACM_CTCH || tr->f[0] != ACM_ACTOR_ENEMY || tr->port_slot < 0) continue;
        enemy_scene_hold(tr->port_slot, on);
        if (t < ACM_MAX_TRACKS) {                          /* (1721) */
            static int stay = -1;
            if (stay < 0) { const char *e = getenv("HH_ACM_ENEMY_STAY"); stay = (e && e[0] == '1'); }
            GameObject *o = objman_get_global() ? objman_get(objman_get_global(), tr->port_slot) : NULL;
            if (on) {
                g_enemy_home_set[t] = (o != NULL);
                if (o) memcpy(g_enemy_home[t], o->pos, sizeof(g_enemy_home[t]));
            } else if (o && g_enemy_home_set[t] && !stay) {
                asb_enemy_place(tr->port_slot, g_enemy_home[t]);
                fprintf(stderr, "[acm] Gegner-Akteur Spur %d zurueck an seinen Platz (%.0f, %.0f, %.0f)\n",
                        t, o->pos[0], o->pos[1], o->pos[2]);
            }
            if (!on) g_enemy_home_set[t] = 0;
        }
        n++;
    }
    if (n) fprintf(stderr, "[acm] %d Gegner-Akteur%s %s\n", n, n == 1 ? "" : "e",
                   on ? "ruhen waehrend der Szene (FUN_8c04ad62)" : "wieder aktiv");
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
    g_cam_fov_deg = 0;
    memset(g_hip_obj, 0, sizeof(g_hip_obj)); memset(g_yaw_kept, 0, sizeof(g_yaw_kept));
    g_cam_path = NULL; g_cam_block = -1; g_cam_start_frame = 0; g_cam_len_frames = 0;
    /* (861) FUN_8c04b1bc, before anything else: `if (szene[0xb] == 0)
     * { FUN_8c070114(0, 1, 0x14); FUN_8c073a3a(0x14); FUN_8c070114(0, 0,
     * 0xf); }` -- fade to black over 20, wait 20 frames in mode 0x11, then
     * start the fade back in and the scene with it. szene[0xb] is set to 0
     * by the loader FUN_8c049c4c and written by nothing else, so every
     * scene does it. HH_ACM_PREROLL_OFF=1 is the control arm. */
    static int pre_off = -1;
    if (pre_off < 0) { const char *e = getenv("HH_ACM_PREROLL_OFF"); pre_off = (e && e[0] == '1'); }
    if (!pre_off) {
        g_pre = 0x14;
        g_pre_acc = 0.0f;
        g_pre_handle = game_mode_push(0x11);
        screen_fade_start(0u, 0x14, 1);
        fprintf(stderr, "[acm] Vorblende: 20 Takte schwarz (Modus 0x11), dann Szene\n");
        return 0;
    }
    acm_begin();
    return 0;
}

/* (892) Sichtbarkeit der Akteure, wie FUN_8c04ad62 / FUN_8c04b51a sie
 * schalten (obj+3 = OBJ_FLAG_VISIBLE, derselbe Schalter wie API[21]/[22]).
 *   Betreten: der Held (Typ 1) wird sichtbar.
 *   CHCK-Schluessel: +0x34 (f[6]) versteckt, danach +0x14 (f[3]) zeigt --
 *     in dieser Reihenfolge; Jack wird in 29 Schluesselbildern versteckt.
 *   Verlassen: der Held wieder sichtbar, Modelle (Typ 3) versteckt.
 * HH_ACM_VIS_OFF=1 = Kontrollarm. */
static int acm_vis_off(void)
{
    static int off = -1;
    if (off < 0) { const char *e = getenv("HH_ACM_VIS_OFF"); off = (e && e[0] == '1'); }
    return off;
}

static uint8_t g_room_hidden[ACM_MAX_TRACKS];   /* (2073) out of play (render_mode 2) before the scene */
static void acm_actor_visibility(const AcmScene *sc, int entering)
{
    ObjectManager *mgr = objman_get_global();
    if (acm_vis_off() || !mgr || !sc) return;
    for (int ti = 0; ti < sc->tracks_open; ti++) {
        const AcmTrack *t = &sc->tracks[ti];
        if (t->kind != ACM_CTCH || t->port_slot < 0) continue;
        GameObject *o = objman_get(mgr, t->port_slot);
        if (!o) continue;
        if (t->f[0] == ACM_ACTOR_PLAYER) {
            o->flags |= OBJ_FLAG_VISIBLE;
            /* (2044) the CTCH word at +0x28 (f[5], sub-version 2 on, else 0):
             * 0 = Jack plays the scene without his weapon; leaving always
             * re-equips.  HH_ACM_WEAPON_OLD=1 = alt. */
            static int wold = -1;
            if (wold < 0) { const char *e = getenv("HH_ACM_WEAPON_OLD"); wold = (e && e[0] == '1'); }
            if (!wold && (!entering || t->f[5] == 0)) hero_weapon_scene(o, entering);
        }
        else if (!entering && t->f[0] == ACM_ACTOR_MODEL) o->flags &= ~OBJ_FLAG_VISIBLE;
    }
}

static int g_world_held;   /* (1349) */

static void acm_begin(void)
{
    const AcmScene *sc = g_scene;
    kmySetOverlaySuppress(1);   /* (448) FUN_8c04ad62 beim Betreten */
    /* (808) FUN_8c04b1bc: FUN_8c073870(0x17) vor der Schleife, danach der
     * alte Modus zurueck. Im Modus 0x17 ueberspringt der Objekttakt den
     * HELDENtick FUN_8c103168 (0x8c0f1e16, ebenso 0/18/29). */
    g_mode_before = game_mode_get();
    g_mode_handle = game_mode_push(0x17);   /* (860) */
    /* (810) FUN_8c04ad62(szene, 1): jeder Gegner-Akteur ruht (Satzwort +0
     * = 0), bis die Szene endet -- enemy_freeze.h. */
    acm_hold_enemies(sc, 1);
    acm_actor_visibility(sc, 1);                /* (892) */
    /* (2074) 0x8c04b020, FUN_8c09a69c(obj+8, 0, 0, 0): entering a scene sets
     * EVERY actor's own turn to 0, and leaving does not bring it back; the
     * clip's root carries the whole turn.  The port did so for the hero and
     * the enemies only, so the crane arm of DOCKS_CUT07 (placed at 167.5
     * degrees, clip from 167.5 degrees) swung on the wrong side.
     * HH_ACM_WORLD_ROT_OLD=1 = alt. */
    {
        ObjectManager *mgr = objman_get_global();
        const char *e = getenv("HH_ACM_WORLD_ROT_OLD");
        for (int t = 0; mgr && !(e && e[0] == '1') && t < sc->tracks_open; t++) {
            if (sc->tracks[t].kind != ACM_CTCH || sc->tracks[t].f[0] != ACM_ACTOR_WORLD || sc->tracks[t].port_slot < 0) continue;
            GameObject *o = objman_get(mgr, sc->tracks[t].port_slot);
            if (!o || (o->rot[0] == 0.0f && o->rot[1] == 0.0f && o->rot[2] == 0.0f)) continue;
            fprintf(stderr, "[acm] Weltobjekt '%s': Drehung (%.3f, %.3f, %.3f) -> 0 fuer die Szene\n", o->name, o->rot[0], o->rot[1], o->rot[2]);
            obj_set_rot(o, 0.0f, 0.0f, 0.0f);
        }
    }

    /* (449) Der Tonruf. Die Konsole bereitet ihn in `API[432]` auf Stromplatz 3
     * vor (`FUN_8c02e41c(3, name)`) und startet ihn beim Betreten
     * (`FUN_8c02e43c(3, 0)`) -- hier faellt beides zusammen. */
    g_cue_playing = 0;
    g_poses_started = 0;
    for (int t = 0; t < ACM_MAX_TRACKS; t++) {
        g_prev_clip[t] = -1; g_rm_clip[t] = -1; g_rm_off[t][0] = g_rm_off[t][1] = g_rm_off[t][2] = 0.0f;   /* (1105) */
    }
    for (int t = 0; t < sc->tracks_open; t++) {
        if (sc->tracks[t].kind != ACM_CTST || !sc->tracks[t].cat) continue;
        ui_text_start_armed_subtitle_track();   /* (2076) 0x8c04ae2c */
        char path[640];
        if (acm_find_stream_path(sc->tracks[t].cat, path, sizeof(path))) {
            if (pos_audio_play_2d(path) == 0) g_cue_playing = 1;
        } else {
            fprintf(stderr, "[acm] Tonruf '%s' nicht unter STREAMS/ gefunden\n",
                    sc->tracks[t].cat);
        }
        /* (1349) FUN_8c04ad62(szene, 1), Spurart 4: FUN_8c0d7918(4) --
         * die Weltemitter ruhen, solange die Tonspur laeuft; beim
         * Verlassen FUN_8c0d7918(0).  HH_SND_MODE_OLD=1 = nicht. */
        if (!pos_audio_snd_mode_old()) { pos_audio_menu_pause(1, -1); g_world_held = 1; }
        break;   /* eine Tonspur je Szene -- 50 von 50 im Korpus */
    }
    fprintf(stderr, "[acm] Start '%s%s': %u Bilder = %.1f s, %d Spuren\n",
            sc->room_dir ? sc->room_dir : "", sc->room_name ? sc->room_name : "",
            sc->length_frames, acm_duration_seconds(sc), sc->tracks_open);
}

static int g_hero_yaw_saved; static GameObject *g_hero_yaw_obj; static float g_hero_yaw;   /* (1432) */
void acm_play_stop(void)
{
    if (!g_scene) return;
    if (g_pre > 0) {   /* (861) stopped during the pre-roll: nothing began yet */
        if (g_pre_handle) { game_mode_pop(g_pre_handle); g_pre_handle = 0; }
        g_pre = 0; g_scene = NULL; g_handle = -1;
        screen_fade_start(0u, 0xf, 0);
        return;
    }
    if (g_cam_fov_deg > 0) {   /* (1944) acm_apply_fov wrote cam->proj only; the game loop compares
                                * cam->fov_y, saw no change and kept the scene's angle.
                                * HH_ACM_FOV_KEEP=1 = alt. */
        Camera *cam = camera_get_active();
        const char *e = getenv("HH_ACM_FOV_KEEP");
        if (cam && !(e && e[0] == '1')) mat4_perspective(cam->proj, cam->fov_y, cam->aspect, cam->near_clip, cam->far_clip);
        g_cam_fov_deg = 0;
    }
    if (g_hero_yaw_saved) {   /* (1432) Kurs des Helden zurueck */
        if (g_hero_yaw_obj) g_hero_yaw_obj->rot[1] = g_hero_yaw;
        g_hero_yaw_saved = 0; g_hero_yaw_obj = NULL;
    }
    {   /* (1105) der Zeichenversatz der Posen endet mit der Szene */
        ObjectManager *mgr = objman_get_global();
        for (int ti = 0; ti < g_scene->tracks_open && ti < ACM_MAX_TRACKS; ti++) {   /* (1697) */
            int ps = g_scene->tracks[ti].port_slot;
            GameObject *yo = (mgr && ps >= 0) ? objman_get(mgr, ps) : NULL;
            if (yo && g_yaw_kept[ti]) yo->rot[1] = g_yaw_keep[ti];
            g_yaw_kept[ti] = 0; g_hip_obj[ti] = NULL;
        }
        for (int ti = 0; ti < g_scene->tracks_open && ti < ACM_MAX_TRACKS; ti++) {
            const AcmTrack *t = &g_scene->tracks[ti];
            GameObject *o = (mgr && t->port_slot >= 0) ? objman_get(mgr, t->port_slot) : NULL;
            /* (1106) nur Figuren: der Held baut seine Matrix jedes Bild aus der
             * Lage neu, ein Objekt behaelt die Verschiebung in seiner Matrix
             * (obj+8) -- das Garagentor aus GAS_CUTX bleibt offen, die
             * Kabine aus E3_HQ_CUT03 unten */
            int figure = t->f[0] == 1 || t->f[0] == 2;
            if (o && figure && (g_rm_off[ti][0] != 0.0f || g_rm_off[ti][1] != 0.0f || g_rm_off[ti][2] != 0.0f)) {
                o->pos[0] -= g_rm_off[ti][0]; o->pos[2] -= g_rm_off[ti][1]; o->pos[1] -= g_rm_off[ti][2];
                if (getenv("HH_ACM_ROOT_TRACE"))
                    fprintf(stderr, "[acm] Wurzel Spur %d: Versatz (%.0f, %.0f) zurueck -> (%.0f, %.0f, %.0f)\n",
                            ti, g_rm_off[ti][0], g_rm_off[ti][1], o->pos[0], o->pos[1], o->pos[2]);
            }
            g_rm_off[ti][0] = g_rm_off[ti][1] = g_rm_off[ti][2] = 0.0f;
        }
    }
    /* (861) FUN_8c04b1bc after the loop: `if (szene[0xb] == 0)
     * FUN_8c070114(0, 0, 0xf)` */
    screen_fade_start(0u, 0xf, 0);
    kmySetOverlaySuppress(0);   /* (448) FUN_8c04ad62 beim Verlassen */
    if (g_mode_handle) { game_mode_pop(g_mode_handle); g_mode_handle = 0; }   /* (808)/(860) */
    acm_hold_enemies(g_scene, 0);                                 /* (810) */
    acm_actor_visibility(g_scene, 0);                             /* (892) */
    for (int ti = 0; ti < ACM_MAX_TRACKS; ti++) {                 /* (2073) 0x8c04af58: record +0 as it was */
        if (!g_room_hidden[ti]) continue;
        g_room_hidden[ti] = 0;
        ObjectManager *mgr = objman_get_global();
        GameObject *o = (mgr && ti < g_scene->tracks_open && g_scene->tracks[ti].port_slot >= 0) ? objman_get(mgr, g_scene->tracks[ti].port_slot) : NULL;
        if (o) o->render_mode = 2;
    }
    fprintf(stderr, "[acm] Ende nach %d Bildern (%.1f s): %d Positionen gesetzt, "
                    "%d Posen gestartet, %d Kamerapfade, Tonruf %s, %d Effektschaltungen "
                    "uebersprungen\n",
            g_frame, g_frame / ACM_PLAY_FPS, g_pos_set, g_poses_started, g_cams,
            g_cue_playing ? "laeuft" : "keiner", g_fx_skipped);
    if (g_cue_playing) { pos_audio_stop_2d(0); g_cue_playing = 0; }  /* FUN_8c02e400(3) */
    for (int t = 0; t < g_scene->tracks_open; t++)        /* (2076) 0x8c04ae74, FUN_8c0e3fb8: the lines end with the sound track */
        if (g_scene->tracks[t].kind == ACM_CTST && !getenv("HH_SUB_ARM_OLD")) { ui_text_stop_subtitle_track(); break; }
    if (g_world_held) { pos_audio_menu_pause(0, -1); g_world_held = 0; }   /* (1349) FUN_8c0d7918(0) */
    {
        ObjectManager *mgr = objman_get_global();
        for (int ti = 0; ti < g_scene->tracks_open && ti < ACM_MAX_TRACKS; ti++) {
            const AcmTrack *t = &g_scene->tracks[ti];
            if (g_prev_clip[ti] < 0 || t->kind != ACM_CTCH) continue;
            if (t->f[0] != ACM_ACTOR_PLAYER && t->f[0] != ACM_ACTOR_ENEMY) continue;
            GameObject *o = (mgr && t->port_slot >= 0) ? objman_get(mgr, t->port_slot) : NULL;
            if (!o || !o->anim || g_prev_clip[ti] >= o->anim->clip_count) continue;
            obj_blend_to_clip(o, g_prev_clip[ti]);
            /* (1860) a cut, no blend: his own tick poses him again from the
             * next frame on.  The scene clips turn the figure in the root bone,
             * so the blend swung him round by 180 degrees after the scene.
             * HH_ACM_END_BLEND=1 = alt. */
            { static int bl = -1; if (bl < 0) { const char *e = getenv("HH_ACM_END_BLEND"); bl = e && e[0] == '1'; }
              if (!bl) o->blend_alpha = 1.0f; }
            o->anim_playing = g_prev_playing[ti];
            o->anim_once = g_prev_once[ti];
        }
    }
    g_scene = NULL;
    g_handle = -1;
    g_cam_path = NULL;
}

/* (450) Was ein `FXFK`-Schluesselbild schalten WUERDE -- gemeldet, nicht getan.
 *
 * Ground truth, aus `FUN_8c04b51a`s Zweig fuer Bildart 7 und dem
 * Listenanwender `FUN_8c04b382(ein, objekt, liste)`:
 *
 *   (893) KORRIGIERT: das Tor ist umgekehrt -- 0x8c04b81c `tst; bf` bindet
 *   ueber die CTCH-Beschriftung nur bei schluessel[0xc] == 0. Bei != 0 hat
 *   FUN_8c04ad62 beim Betreten +0x1c schon aus der Weltobjekttabelle gesetzt
 *   (asb_world_object_by_name). Korpus: Burning_car f1=1, brandslackare f1=0.
 *   if (schluessel[0xc] == 0) {                  // zweites u32 als Tor
 *       name = schluessel[0x10];                 // s[0]
 *       fuer jede Spur mit Art 0 (CTCH):
 *           if (namensgleich(spur[8] == Beschriftung, name))
 *               schluessel[0x1c] = spur[0x30];   // das aufgeloeste Objekt
 *   }
 *   FUN_8c04b382(1, schluessel[0x1c], schluessel[0x14]);   // s[1] EINschalten
 *   FUN_8c04b382(0, schluessel[0x1c], schluessel[0x18]);   // s[2] AUSschalten
 *
 * und `FUN_8c04b382` zerlegt die Liste **nur an Kommas**, sucht jeden Namen
 * per `FUN_8c0ca314(objekt, name)` und schaltet den Satz bei
 * `objekt[0x188] + index * 0xa4` ueber `FUN_8c0cace2` (ein) bzw.
 * `FUN_8c0cada8` (aus).
 *
 * Genau diese Tabelle -- `obj+0x188`, Schrittweite 0xa4 -- ist der
 * Arbeitsgegenstand von `api_408`/`api_409` (start/stop_named_subobject) im
 * Arbeitsstand des Nutzers. Hier wird deshalb bewusst NICHT geschaltet,
 * sondern nur berichtet: zwei Implementierungen desselben Mechanismus
 * nebeneinander waeren die schlechtere Lage. */
/* (893) FUN_8c04b382(ein, objekt, liste): die Liste NUR an Kommas zerlegen,
 * jeden Namen am Objekt schalten. */
static int acm_fx_apply(int slot, const char *list, int on)
{
    int n = 0;
    if (slot < 0 || !list || !*list) return 0;
    char buf[256];
    snprintf(buf, sizeof buf, "%s", list);
    for (char *p = buf; p && *p; ) {
        char *c = strchr(p, ',');
        if (c) *c = 0;
        if (*p) n += asb_emitter_named(slot, p, on);
        p = c ? c + 1 : NULL;
    }
    return n;
}

/* (2071) 0x8c04b6aa / 0x8c04b6ba: FUN_8c0ca810(obj, key+0x3c, 0), then (obj,
 * key+0x38, 255) -- the two names behind a CHCK's clip are lists of the actor's
 * sub-objects to hide (s[3]) and to show (s[2]).  Split at ',' only, each name
 * compared as it stands (FUN_8c0ca38c -> FUN_8c0dd3a4: case ignored, blanks
 * not).  Jack holds his pistol in E2_HQ_CUT02 / 09, Greywolf's gun "TRON" is
 * gone in 06 / 07 / 09.  HH_ACM_SURF_OLD=1 = ignored, as before. */
static void acm_key_surfaces(GameObject *o, const AcmKey *k)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_ACM_SURF_OLD"); old = e && e[0] == '1'; }
    if (old || !o || !o->aob_model || k->n_s < 4) return;
    for (int pass = 0; pass < 2; pass++) {
        const char *list = k->s[pass ? 2 : 3];
        char buf[256];
        snprintf(buf, sizeof buf, "%s", list ? list : "");
        for (char *p = buf; p && *p; ) {
            char *c = strchr(p, ',');
            if (c) *c = 0;
            int n = *p ? aob_set_surface_visible_by_name(o->aob_model, p, pass) : 0;
            if (*p) fprintf(stderr, "[acm] Bild %d: '%s' Flaeche '%s' %s (%d)\n", g_frame, o->name, p, pass ? "ein" : "aus", n);
            p = c ? c + 1 : NULL;
        }
    }
}

static int acm_report_fx(const AcmKey *k)
{
    static int shown = 0;
    const char *obj = k->s[0] ? k->s[0] : "";
    const char *on  = k->s[1] ? k->s[1] : "";
    const char *off = k->s[2] ? k->s[2] : "";
    /* Bindung wie im ROM: die Beschriftung einer CTCH-Spur derselben Szene. */
    int found = 0, bound = -1;
    if (k->f[1]) {                                   /* (893) Weltobjekt */
        bound = asb_world_object_by_name(obj);
        found = 1;
    }
    for (int i = 0; !k->f[1] && g_scene && i < g_scene->tracks_open; i++) {
        const AcmTrack *t = &g_scene->tracks[i];
        if (t->kind == ACM_CTCH && t->label && strcasecmp(t->label, obj) == 0) {
            found = 1;
            bound = t->port_slot;
            break;
        }
    }
    /* (893) und schalten: s[1] EIN, s[2] AUS (FUN_8c04b382(1/0, ...)).
     * HH_ACM_FX_OFF=1 = Kontrollarm (nur melden, wie vor (893)). */
    static int fx_off = -1;
    if (fx_off < 0) { const char *e = getenv("HH_ACM_FX_OFF"); fx_off = (e && e[0] == '1'); }
    int n_on = 0, n_off = 0;
    if (!fx_off && bound >= 0) {
        n_on  = acm_fx_apply(bound, on, 1);
        n_off = acm_fx_apply(bound, off, 0);
    }
    if (shown < 8) {
        shown++;
        const char *why = k->f[1] ? (bound >= 0 ? "Weltobjekt aufgeloest" : "Weltobjekt fehlt")
                        : !found ? "keine CTCH-Spur dieses Namens"
                        : (bound < 0 ? "CTCH-Spur da, Akteur nicht aufgeloest"
                                     : "Akteur aufgeloest");
        fprintf(stderr, "[acm] Bild %d: FX an '%s' (%s) -- ein: [%s]  aus: [%s]  geschaltet %d/%d\n",
                g_frame, obj, why, on[0] ? on : "-", off[0] ? off : "-", n_on, n_off);
    }
    return n_on + n_off;
}

/* (1697) Nur die Projektion dieses Bildes: level_frame_camera() baut sie
 * nur bei GEAENDERTEM cam->fov_y neu; am Szenenende stellt acm_play_stop()
 * sie deshalb selbst zurueck ((1944), vorher blieb der Szenenwinkel stehen). */
static void acm_apply_fov(Camera *cam)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_ACM_FOV_OLD"); old = (e && e[0] == '1'); }
    if (old || !cam || g_cam_fov_deg <= 0) return;
    float a = cam->aspect > 0.0f ? cam->aspect : 4.0f / 3.0f;
    /* (1699) im Breitbild gilt der Winkel fuer die mittige 4:3-Flaeche, sonst
     * schnitte der Streifen zwischen den Balken die Koepfe an */
    float ac = a > 4.0f / 3.0f ? 4.0f / 3.0f : a;
    float fy = 2.0f * atanf(tanf((float)g_cam_fov_deg * 3.14159265f / 360.0f) / ac);
    mat4_perspective(cam->proj, fy, a, cam->near_clip, cam->far_clip);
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
            case ACM_STCK: {
                /* (1117) FUN_8c04b51c Schluesseltyp 5 (0x8c04b7c2..): Wert
                 * -1 pausiert Platz 3 (FUN_8c02e4a8) und merkt es sich
                 * (Spur+0x18); sonst hebt er eine Pause auf (FUN_8c02e4be) und
                 * setzt den Pegel Wert/100 (FUN_8c02e488, 0x8c04b7fa).  Im
                 * Korpus: 46x (0, 100); E2_HQ_CUT10 und E3_SHIP_CUT05 starten
                 * den Ruf erst bei Bild 40/20, LAB_CUT19 bei 30 mit 50 %,
                 * E3_MALL_CUT08 laeuft 90 Bilder stumm.  HH_ACM_STCK=0 = alt. */
                static int on = -1;
                if (on < 0) { const char *e = getenv("HH_ACM_STCK"); on = !(e && e[0] == '0'); }
                if (!on || k->n_f < 2) { g_sound_skipped++; break; }
                int v = (int)k->f[1];
                if (v == -1) pos_audio_2d_pause(1);
                else { pos_audio_2d_pause(0); pos_audio_2d_set_gain((float)v * 0.01f); }
                fprintf(stderr, "[acm] Bild %d Tonpegel %d%s\n", g_frame, v, v == -1 ? " (Pause)" : " %");
                break;
            }
            case ACM_CHCK: {
                GameObject *o = (mgr && t->port_slot >= 0)
                              ? objman_get(mgr, t->port_slot) : NULL;
                if (!o) break;
                /* (451) Die Position haengt am selben Tor, das sie in der
                 * Datei ueberhaupt erst erscheinen laesst: `FUN_8c04b51a`
                 * prueft `schluessel[0x10]`, und genau dieses Feld entscheidet
                 * im Lader ueber das Einlesen der drei Floats. Je Akteurstyp
                 * ruft die DC eine andere Setzfunktion (Spieler FUN_8c0ff994,
                 * Gegner FUN_8c058cfc, Modell/Weltobjekt FUN_8c011130) -- hier
                 * ist es dasselbe Feld, also eine Zuweisung. */
                if (k->has_pos) {
                    memcpy(o->pos, k->pos, sizeof(float) * 3);
                    /* (1432) Held (Spurart 1): FUN_8c0ff994 setzt nur die Lage; die
                     * Blickrichtung traegt die Wurzeldrehung der Szenenpose, die vom
                     * Kurs 0 aus gilt (wie bei den mit Drehung 0 angelegten Akteuren).
                     * Der Port liess Jacks alten Kurs stehen -- in CutY schaute er zum
                     * Kamin statt zu Angela.  Kurs fuer die Szene 0, am Ende zurueck.
                     * HH_ACM_HERO_YAW_OLD=1 = alt. */
                    static int hy_old = -1;
                    if (hy_old < 0) { const char *e = getenv("HH_ACM_HERO_YAW_OLD"); hy_old = (e && e[0] == '1'); }
                    if (!hy_old && t->f[0] == 1 && !g_hero_yaw_saved) {
                        g_hero_yaw_saved = 1; g_hero_yaw_obj = o; g_hero_yaw = o->rot[1];
                        o->rot[1] = 0.0f;
                    }
                    /* (1697) Gegner (Spurart 2) ebenso: FUN_8c04ad62 setzt beim
                     * Betreten die Matrix JEDES Akteurs zurueck (FUN_8c09a69c,
                     * obj+8); der Port behielt den Kurs der letzten Streife. */
                    if (!hy_old && t->f[0] == ACM_ACTOR_ENEMY && ti < ACM_MAX_TRACKS && !g_yaw_kept[ti]) {
                        g_yaw_kept[ti] = 1; g_yaw_keep[ti] = o->rot[1];
                        o->rot[1] = 0.0f;
                    }
                    /* (1944) FUN_8c0ff994 puts the chase camera behind the hero at his
                     * new place too: FUN_8c0339e4(0, *0x8c2051f0), with the course
                     * ctx+0x88 he had before the scene.  The port left the anchor at
                     * the old place, so after S22_GS' opening the camera stood beside
                     * him.  HH_ACM_CHASE_OLD=1 = alt. */
                    if (t->f[0] == 1) {
                        static int cc_old = -1;
                        if (cc_old < 0) { const char *e = getenv("HH_ACM_CHASE_OLD"); cc_old = (e && e[0] == '1'); }
                        if (!cc_old) camera_script_init_behind(0.0f, o->pos, g_hero_yaw_saved ? g_hero_yaw : o->rot[1]);
                    }
                    g_pos_set++;
                    if (getenv("HH_ACM_ROOT_TRACE"))
                        fprintf(stderr, "[acm] Bild %d Spur %d '%s' Lage <- (%.0f, %.0f, %.0f)\n",
                                g_frame, ti, o->name, k->pos[0], k->pos[1], k->pos[2]);
                    if (ti < ACM_MAX_TRACKS) g_rm_off[ti][0] = g_rm_off[ti][1] = g_rm_off[ti][2] = 0.0f;   /* (1105) neue Grundlage */
                }
                acm_key_surfaces(o, k);
                if (!acm_vis_off()) {                   /* (892) 0x8c04b6be.. */
                    if (k->n_f > 6 && k->f[6]) o->flags &= ~OBJ_FLAG_VISIBLE;
                    if (k->f[3])               o->flags |=  OBJ_FLAG_VISIBLE;
                    /* (2073) obj+3 is also what the room system clears (0x8c06edbc),
                     * so this key (0x8c04b6dc) brings back an enemy whose room was
                     * not entered yet; he stays out of play.  The port keeps that
                     * in render_mode: DOCKS_CUT01 played to an empty yard.
                     * HH_ACM_ROOM_HIDDEN_OLD=1 = alt. */
                    if (k->f[3] && t->f[0] == ACM_ACTOR_ENEMY && o->render_mode == 2 && ti < ACM_MAX_TRACKS) {
                        static int rh_old = -1;
                        if (rh_old < 0) { const char *e = getenv("HH_ACM_ROOM_HIDDEN_OLD"); rh_old = (e && e[0] == '1'); }
                        if (!rh_old) {
                            o->render_mode = 0; g_room_hidden[ti] = 1;
                            fprintf(stderr, "[acm] Bild %d: '%s' (Raum noch nicht betreten) fuer die Szene gezeigt\n", g_frame, o->name);
                        }
                    }
                }
                /* (451) Und die Pose starten -- `FUN_8c04ab9c(objekt,
                 * schluessel[0x40])`, wobei `[0x40]` der beim Vorladen
                 * gemerkte Clipplatz ist. */
                int clip = k->port_clip >= 0 ? acm_pose_clip(o, k->s[1], k->port_clip) : -1;   /* (1697) */
                if (clip >= 0 && o->anim && clip < o->anim->clip_count) {
                    if (ti < ACM_MAX_TRACKS && g_prev_clip[ti] < 0) {   /* (793) */
                        g_prev_clip[ti]    = o->anim_clip;
                        g_prev_playing[ti] = o->anim_playing;
                        g_prev_once[ti]    = o->anim_once;
                    }
                    o->anim_clip    = clip;
                    o->anim_time    = 0.0f;
                    o->anim_playing = 1;
                    /* (1742) FUN_8c04ab9c clears the clip's loop byte (+1): at the end
                     * the object tick holds the last frame (0x8c0f25d4..0x8c0f2608).
                     * The port started over -- shot Jack stood up again.
                     * HH_ACM_POSE_LOOP=1 = old. */
                    { static int lp = -1; if (lp < 0) { const char *e = getenv("HH_ACM_POSE_LOOP"); lp = (e && e[0] == '1'); }
                      if (!lp) o->anim_once = 1; }
                    g_poses_started++;
                    if (ti < ACM_MAX_TRACKS) {             /* (1105) */
                        root_motion_reset(&g_rm[ti]);
                        g_rm_clip[ti] = clip;
                        g_rm_last[ti] = -1;
                        g_hip_obj[ti] = NULL;              /* (1697) */
                        const AoaClip *hc = &o->anim->clips[clip];
                        if (k->has_pos && (t->f[0] == 1 || t->f[0] == 2) && hc->height_track && hc->frame_count > 0) {
                            g_hip_obj[ti] = o; g_hip_clip[ti] = clip;
                            g_hip_base[ti] = k->pos[1] - hc->height_track[0];
                        }
                    }
                }
                break;
            }
            case ACM_CACK: {
                /* (1697) 0x8c04b766..0x8c04b794: Schluessel +0x20 (f[5], das Wort
                 * hinter dem Pfadnamen, nur Unterversion 2) ungleich 0 ->
                 * Brennweite 0x8c23fcb0 = 0.5 * Breite / tan(f * pi/360),
                 * also ein WAAGRECHTER Winkel in Grad; 0 laesst ihn stehen.
                 * HH_ACM_FOV_OLD=1 = alt (ignoriert). */
                if (k->n_f > 5 && k->f[5] > 0 && k->f[5] < 180) {
                    g_cam_fov_deg = (int)k->f[5];
                    fprintf(stderr, "[acm] Bild %d: Oeffnungswinkel %d Grad waagrecht\n", g_frame, g_cam_fov_deg);
                }
                int h = k->s[0] ? asb_camera_path_by_name(k->s[0]) : -1;
                const CaniPath *p = (h >= 0) ? asb_get_camera_path(h) : NULL;
                /* (894) FUN_8c04b51a, Bildart 3 (0x8c04b742..): erst +0x14 =
                 * f[3] -> FUN_8c037c60 (Fahrt AUS, Uhr 0, kein aktiver Pfad),
                 * dann +0x10 = f[2] -> FUN_8c037d0a (Fahrt AN). Der Start
                 * UEBERNIMMT die Uhr des laufenden Pfads (0x8c205624 +
                 * griff*16 = Uhr des alten), nur ohne aktiven Pfad beginnt er
                 * bei 0. Die Pfade einer Szene laufen also auf EINER Uhr --
                 * gas_cut09a: beide Pfade 231 Saetze = Szenenlaenge, der
                 * zweite setzt bei Bild 70 an Satz 70 an, nicht an Satz 0.
                 * HH_ACM_CAMCLOCK_OFF=1 = Kontrollarm (jeder Start bei 0). */
                static int clock_off = -1;
                if (clock_off < 0) { const char *e = getenv("HH_ACM_CAMCLOCK_OFF"); clock_off = (e && e[0] == '1'); }
                int inherit = 0;
                if (!clock_off) {
                    if (k->f[3]) { g_cam_path = NULL; g_cam_len_frames = 0; }
                    if (!k->f[2]) p = NULL;
                    inherit = (g_cam_path != NULL);
                }
                int prev_start = g_cam_start_frame;
                if (p) {
                    /* 60 = Videostandard fuer die BLOCKWAHL, nicht die
                     * Abspielrate -- siehe cani_pick_block() und (440). */
                    g_cam_block = cani_pick_block(p, 60);
                    if (g_cam_block >= 0) {
                        g_cam_path = p;
                        g_cam_start_frame = inherit ? prev_start : g_frame;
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
            case ACM_FXFK: if (!acm_report_fx(k)) g_fx_skipped++; break;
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

/* (450) `HH_ACM_FORCE=<name>` startet einmalig die so benannte, bereits
 * geladene Szene. Nur zum Hinsehen: welche Cutscene ein Level tatsaechlich
 * ausloest, haengt am Skriptverlauf, und die FX-Spuren stecken in Szenen, die
 * ein kurzer Testlauf nie erreicht. Ohne die Variable passiert nichts. */
static void acm_force_once(void)
{
    static int done = 0;
    if (done) return;
    const char *want = getenv("HH_ACM_FORCE");
    if (!want || !*want) { done = 1; return; }
    {   /* HH_ACM_FORCE_AT=<bild>: erst ab diesem Bild (1716) */
        const char *at = getenv("HH_ACM_FORCE_AT");
        if (at && (int)kmyGetFrameCount() < atoi(at)) return;
    }
    int n = asb_cutscene_count();
    for (int i = 0; i < n; i++) {
        const AcmScene *sc = asb_get_cutscene(i);
        if (!sc) continue;
        /* Der Pfad ist ein Archiveintrag und traegt Rueckwaertsschraegstriche;
         * deshalb Teilzeichenkette statt Basisname. */
        int hit = 0;
        size_t wl = strlen(want);
        for (const char *q = sc->path; *q && !hit; q++)
            if (strncasecmp(q, want, wl) == 0) hit = 1;
        if (hit) {
            const char *b = sc->path;
            done = 1;
            fprintf(stderr, "[acm] HH_ACM_FORCE: starte '%s'\n", b);
            acm_play_start(i);
            return;
        }
    }
}

/* (1699) 0x8c04bb68, der Bildrumpf der Szene: szene[+0x28] (AMCT, erstes
 * Zusatzwort ab Unterversion 2) ungleich 0 -> FUN_8c04b9f8, die Balken.
 * 58 von 60 Szenen tragen 1, LAB_REDFIGHT und LAB_REDFIGHTDIE 0.  Nicht in
 * der Vorblende: die laeuft im Modus 0x11, ohne diesen Rumpf.
 * HH_ACM_BARS_OLD=1 = alt (keine). */
int acm_play_letterbox(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_ACM_BARS_OLD"); old = (e && e[0] == '1'); }
    return !old && g_scene && g_pre <= 0 && g_scene->extra1 != 0;
}

/* (1697) Die Huefte einer Szenenfigur haengt an der Lage ihres CHCK-
 * Schluessels (FUN_8c058cfc / FUN_8c0ff994 -> FUN_8c011130 auf obj+8), dazu
 * kommt nur die Bewegung des Clips.  Im Korpus ist CHCK-y in 24 von 24
 * Gegnerschluesseln die HUEFThoehe in der Welt und gleich HGT_ Bild 0
 * (LAB_CUT03: HGT_ zaehlt ab Boden, CHCK-y traegt die Welt).  Der Port nahm
 * sie als Fusshoehe, liess die Figur auf den Boden fallen und setzte HGT_
 * obenauf; nur > 250 oder < 0 fing (1200) ab -- E3_MALL_CUT02 (70.5) stand
 * 32 zu tief.  Liefert b mit Huefte = HGT_(Bild) + b.  HH_ACM_HIP_OLD=1 = alt. */
int acm_actor_hip_base(const GameObject *o, float *b)
{
    static int old = -1;
    if (!g_scene) return 0;
    if (old < 0) { const char *e = getenv("HH_ACM_HIP_OLD"); old = (e && e[0] == '1'); }
    if (old) return 0;
    for (int ti = 0; ti < g_scene->tracks_open && ti < ACM_MAX_TRACKS; ti++)
        if (g_hip_obj[ti] == o && o->anim_clip == g_hip_clip[ti]) { *b = g_hip_base[ti]; return 1; }
    return 0;
}

/* (1105) Szenenposen tragen ihren Akteur mit -- als ZEICHENversatz.
 * ROM: der Objekttakt FUN_8c0f2380.. nimmt fuer ein Objekt im Posenweg
 * (+0x1e5 == 2, vom Szenenstart FUN_8c04ab9c gesetzt) den Clip +0x1d8 bei
 * Bild +0x1da, FUN_8c020296 liest daraus die POS2-Spur (clip+0x10), und
 * FUN_8c011130/FUN_8c01139a/FUN_8c0110ca verschieben die ZEICHENMATRIX
 * damit.  Die Lage selbst (0x8c2e1a64) aendert nur Zustand 6 (0x8c0f2446);
 * der Szenenstart setzt 5.  CUT03_JACK_ELEVATORKICK (S48_HQ_2) summiert
 * (+90,8; -412,4; 0): Jack rueckt sichtbar in die Kabinenmitte und steht
 * nach der Szene wieder an seiner Lage.  Port: x/z nach root_motion.h auf
 * die Lage (y macht die Schwerkraft), am Szenenende zurueck.  Kein zweiter
 * Durchgang, wenn der Clip umlaeuft.  HH_ACM_ROOT=0 = alt. */
static void acm_root_motion(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_ACM_ROOT"); on = !(e && e[0] == '0'); }
    if (!on || !g_scene) return;
    ObjectManager *mgr = objman_get_global();
    for (int ti = 0; ti < g_scene->tracks_open && ti < ACM_MAX_TRACKS; ti++) {
        if (g_rm_clip[ti] < 0) continue;
        const AcmTrack *t = &g_scene->tracks[ti];
        GameObject *o = (mgr && t->port_slot >= 0) ? objman_get(mgr, t->port_slot) : NULL;
        if (!o || !o->anim || o->anim_clip != g_rm_clip[ti]) { g_rm_clip[ti] = -1; continue; }
        const AoaClip *c = &o->anim->clips[o->anim_clip];
        int f = (int)(o->anim_time * (float)c->fps);
        if (f < g_rm_last[ti]) { g_rm_clip[ti] = -1; continue; }   /* umgelaufen: fertig */
        g_rm_last[ti] = f;
        /* Figuren (Typ 1 Spieler, 2 Gegner) fallen mit der Schwerkraft des
         * Ports; Modelle und Weltobjekte (3, 4) haben keine -- dort traegt
         * die Spur auch y: E3_HQ_2_FREIGHT_ELEVATOR_FALLING sinkt um 975 */
        int figure = t->f[0] == 1 || t->f[0] == 2;
        float bx = o->pos[0], by = o->pos[1], bz = o->pos[2];
        int n = root_motion_step(o, &g_rm[ti], 0, figure ? (RM_X | RM_Z) : (RM_X | RM_Y | RM_Z));
        g_rm_off[ti][0] += o->pos[0] - bx; g_rm_off[ti][1] += o->pos[2] - bz;
        g_rm_off[ti][2] += o->pos[1] - by;
        if (n && getenv("HH_ACM_ROOT_TRACE")) {
            float wy = -1.0f, hg = -1.0f;
            if (o->aob_model && o->aob_model->node_count > 0) wy = o->aob_model->nodes[0].world_matrix[7];
            if (c->height_track && f >= 0 && f < c->frame_count) hg = c->height_track[f];
            fprintf(stderr, "[acm] Wurzel Spur %d '%s' Bild %d: (%.0f, %.0f, %.0f) Knoten0-y %.0f HGT_ %.1f\n",
                    ti, c->name, f, o->pos[0], o->pos[1], o->pos[2], wy, hg);
        }
    }
}

/* One 30 Hz frame of the scene, FUN_8c04b51a: beat, counter, tracks.
 * 0 = a handler ended the scene. */
static int acm_one_frame(void)
{
    /* (860) Der Cutscene-Takt, 0x8c04b940..0x8c04b964: je Bild
     * FUN_8c0dc278(slot, 0x14, P, *P) an -2 (DAT_8c151de8) und -1
     * (DAT_8c151dec), P = der Szenensatz, *P = sein Bildzaehler, den
     * FUN_8c04b1bc auf 0 setzt. Die Skripte vergleichen arg0 mit dem
     * Griff aus API[430] und arg1 mit einer Bildnummer -- LEILA_OFFICE
     * blendet bei Bild 0 die Objekte 8 und 7 aus. Darum vor dem
     * Hochzaehlen: das erste Ereignis traegt Bild 0. */
    static int beat_off = -1;   /* HH_CUTSCENE_BEAT_OFF=1: der Kontrollarm */
    if (beat_off < 0) beat_off = (getenv("HH_CUTSCENE_BEAT_OFF") && getenv("HH_CUTSCENE_BEAT_OFF")[0] == '1');
    if (!beat_off) {
        asb_event_to_level_script(0x14, (uint32_t)g_handle, (uint32_t)g_frame);
        asb_script_t *lg = asb_cue_target_script();
        if (lg) asb_script_fire(lg, 0x14, (uint32_t)g_handle, (uint32_t)g_frame);
        if (!g_scene) return 0;   /* ein Handler kann die Szene beenden */
    }
    g_frame++;
    acm_play_step();
    /* (1720) 0x8c04b968..0x8c04b988: counter + 15 == length and szene[0xb] == 0
     * (always, see (861)) -> FUN_8c070114(0, 1, 0xf), the fade to black.
     * HH_ACM_ENDFADE_OLD=1 = old (none). */
    static int ef_old = -1;
    if (ef_old < 0) { const char *e = getenv("HH_ACM_ENDFADE_OLD"); ef_old = (e && e[0] == '1'); }
    if (!ef_old && g_frame + 15 == (int)g_scene->length_frames) screen_fade_start(0u, 0xf, 1);
    return 1;
}

/* (1720) virtual key 6 = START. Called every frame, also without a scene, so
 * a key still held from a skipped film does not skip the scene after it. */
static int acm_abort_pressed(void)
{
    static int prev = 0;
    int now = g_input.keys[SDL_SCANCODE_RETURN] || g_input.keys[SDL_SCANCODE_KP_ENTER]
           || g_input.keys[SDL_SCANCODE_ESCAPE]
           || (g_input.gp_buttons & ((1u << SDL_CONTROLLER_BUTTON_START) | (1u << SDL_CONTROLLER_BUTTON_BACK)));
    int edge = now && !prev;
    prev = now;
    /* HH_ACM_SKIP_AT=<scene frame>: the key from the outside */
    static int at = -2;
    if (at == -2) { const char *e = getenv("HH_ACM_SKIP_AT"); at = e ? atoi(e) : -1; }
    if (at >= 0 && g_scene && g_pre <= 0 && g_frame >= at) edge = 1;
    return edge;
}

/* (1720) FUN_8c04bb68 after the key: subtitles off (FUN_8c0e3fb8), then every
 * remaining frame at once -- each actor's object tick (FUN_8c0f1d84) and the
 * track step, so all beats (event 0x14) still reach the scripts and actors end
 * up where the scene leaves them. */
static void acm_skip_to_end(void)
{
    int from = g_frame;
    ui_text_stop_subtitle_track();
    while (g_frame < (int)g_scene->length_frames) {
        ObjectManager *mgr = objman_get_global();
        for (int ti = 0; mgr && ti < g_scene->tracks_open; ti++) {
            const AcmTrack *t = &g_scene->tracks[ti];
            GameObject *o = (t->kind == ACM_CTCH && t->port_slot >= 0) ? objman_get(mgr, t->port_slot) : NULL;
            if (o) obj_update_anim(o, 1.0f / ACM_PLAY_FPS);
        }
        acm_root_motion();
        if (!acm_one_frame()) return;
    }
    acm_root_motion();
    fprintf(stderr, "[acm] abgebrochen bei Bild %d, Rest bis %d durchgelaufen (FUN_8c04bb68)\n", from, g_frame);
    pause_menu_swallow_start();
    acm_play_stop();
}

void acm_play_tick(float dt)
{
    int abort_key = acm_abort_pressed();
    if (!g_scene) { acm_force_once(); return; }
    acm_root_motion();                                     /* (1105) */
    if (dt < 0.0f || dt > 1.0f) dt = 1.0f / ACM_PLAY_FPS;   /* Sprung nach einem Ladevorgang */
    if (g_pre > 0) {   /* (861) the pre-roll, in DC frames */
        /* (1960) FUN_8c073a3a(0x14) waits game frames, like the fade it waits for */
        g_pre_acc += dt * (getenv("HH_FADE_TICKS30") ? 30.0f : (float)video_tick_rate());
        while (g_pre_acc >= 1.0f && g_pre > 0) { g_pre_acc -= 1.0f; g_pre--; }
        if (g_pre > 0) return;
        if (g_pre_handle) { game_mode_pop(g_pre_handle); g_pre_handle = 0; }
        screen_fade_start(0u, 0xf, 0);
        acm_begin();
        return;
    }
    if (abort_key && !g_hook) { acm_skip_to_end(); return; }   /* (1740) 0x8c04bbda */
    g_acc += dt;
    const float step = 1.0f / ACM_PLAY_FPS;
    int guard = 0;
    while (g_acc >= step && guard++ < 64) {
        g_acc -= step;
        if (!acm_one_frame()) return;
        if (g_hook && !g_hook((float)g_frame / ACM_PLAY_FPS)) {      /* (1740) 0x8c04bb8a..0x8c04bbe0 */
            ui_text_stop_subtitle_track();
            acm_play_stop();
            return;
        }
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
    /* (786) Und JEDES Bild, nicht nur in denen mit einem Spurschritt: bei
     * 60 Bildern je Sekunde faellt nur jedes zweite auf einen 30-Hz-Schritt,
     * und dazwischen hatte die Spielkamera (Verfolger, Skriptkamera) `g_cam`
     * schon neu gestellt -- in S22_GS sprang das Bild waehrend gas_cut03
     * 23 s lang Bild fuer Bild zwischen beiden Kameras.  Der Bruchteil des
     * Takts (g_acc) setzt die Fahrt dabei fort, statt sie 2 Bilder lang
     * stehen zu lassen. */
    if (g_cam_path && g_cam_len_frames > 1) {
        Camera *cam = camera_get_active();
        if (cam) {
            float t = ((float)(g_frame - g_cam_start_frame) + g_acc / step) /
                      (float)(g_cam_len_frames - 1);
            if (t > 1.0f) t = 1.0f;
            if (t < 0.0f) t = 0.0f;
            cani_apply_to_camera(g_cam_path, g_cam_block, t, cam);
        }
    }
    acm_apply_fov(camera_get_active());                    /* (1697) */
}
