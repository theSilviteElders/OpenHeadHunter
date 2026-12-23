/* hero_stealth.c -- siehe hero_stealth.h. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hero_stealth.h"
#include "object.h"
#include "asb_level.h"
#include "hero_crouch.h"
#include "hud_radar.h"

/* (733) Der Weg ueber das Postfach braucht `asb_enemy_stealth_attack()`
 * aus `asb_api.c`. Diese Datei gehoert dem Nutzer und wird nicht
 * mitcommittet, der ausgelieferte Baum kann sie also noch nicht haben --
 * deshalb SCHWACH deklariert: fehlt sie, bleibt der Zeiger null und das
 * Modul nimmt den direkten Trefferpfad. */
int asb_enemy_stealth_attack(int idx) __attribute__((weak));
int asb_enemy_stumble(int idx) __attribute__((weak));    /* (1009) Postfach 0x400 */

static int g_last = -1;
static float g_clip_left = 0.0f;     /* Restzeit der Angriffsanimation */
static int   g_clip_prev = -1;
static int   g_push_target = -1;      /* (1009) Zustand 4: Gegner, der bei Bild 5 stolpert */
static float g_push_t = 0.0f;         /* Sekunden seit dem Stoss */

/* (1832) hero states 4/5, the shared body 0x8c1083c8..0x8c108630: no walking;
 * state 5 glides (ctx+0x300 == 0, clip frame < ctx+0x304 = 60) by 0.5 a tick
 * onto ctx+0x360/364/368 = the spot 62.205 behind and 14.735 beside the
 * enemy, facing as he does (0x8c10f1c2..0x8c10f2aa); over when the frame is
 * past clip - 4.  And the silent attack needs alert level 0 or 1
 * (G_8c235594, 0x8c10f116).  HH_STEALTH_STATE_OLD=1 = alt. */
static float g_glide_t = -1.0f, g_glide_to[3];
static int state_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_STEALTH_STATE_OLD"); v = e && e[0] == '1'; }
    return v;
}
int hero_stealth_owns(void) { return !state_old() && g_clip_left > 0.0f; }

/* (729) Jacks Zustand 75 spielt eine eigene Animation, und sie liegt als
 * Datei da: assets/HERO/OBJECT/JACK/STEALTH_ATTACK.AOA. Abgespielt wie in
 * player_fire.c -- Clip suchen, hineinblenden, nach seiner Laufzeit
 * zurueck. */
static float wrap_pi(float a);
static void attack_anim_start_clip(GameObject *pl, const char *name)
{
    if (!pl->anim) return;
    int idx = -1;
    for (int ci = 0; ci < pl->anim->clip_count; ci++)
        if (strcasecmp(pl->anim->clips[ci].name, name) == 0) { idx = ci; break; }
    if (idx < 0) { fprintf(stderr, "[stealth] Clip '%s' nicht geladen\n", name); return; }
    if (g_clip_left <= 0.0f) g_clip_prev = pl->anim_clip;
    obj_blend_to_clip(pl, idx);
    const AoaClip *c = &pl->anim->clips[idx];
    int fr = c->frame_count - (state_old() || c->frame_count < 4 ? 0 : 3);
    g_clip_left = (c->fps > 0) ? (float)fr / (float)c->fps : 0.7f;
    g_glide_t = -1.0f;
    fprintf(stderr, "[stealth] %s: Clip %d, %.2f s\n", name, idx, (double)g_clip_left);
}
static void attack_anim_start(GameObject *pl) { attack_anim_start_clip(pl, HERO_STEALTH_CLIP); }

void hero_stealth_anim_tick(GameObject *pl, float dt)
{
    if (g_push_target >= 0) {          /* (1009) 0x8c10855c: Bild 5 -> FUN_8c05cb10 */
        g_push_t += dt;
        if (g_push_t >= HERO_PUSH_FRAME / 30.0f) {
            int ok = asb_enemy_stumble && asb_enemy_stumble(g_push_target);
            fprintf(stderr, "[push] Gegner %d gestossen: Stumble (0x400)%s\n",
                    g_push_target, ok ? " ins Postfach" : " -- keine Direktive");
            g_push_target = -1;
        }
    }
    if (g_clip_left <= 0.0f) return;
    if (pl && g_glide_t >= 0.0f) {
        float k = 0.5f * dt * 30.0f;
        if (k > 1.0f) k = 1.0f;
        pl->pos[0] += (g_glide_to[0] - pl->pos[0]) * k;
        pl->pos[2] += (g_glide_to[1] - pl->pos[2]) * k;
        pl->rot[1] = wrap_pi(pl->rot[1] + wrap_pi(g_glide_to[2] - pl->rot[1]) * k);
        g_glide_t += dt * 30.0f;
        if (g_glide_t >= 60.0f) g_glide_t = -1.0f;
    }
    g_clip_left -= dt;
    if (g_clip_left > 0.0f) return;
    if (pl && getenv("HH_HERO_STEALTH_TRACE"))
        fprintf(stderr, "[stealth] Ende bei (%.1f, %.1f) Gier %.2f, Punkt (%.1f, %.1f) %.2f\n",
                pl->pos[0], pl->pos[2], pl->rot[1], g_glide_to[0], g_glide_to[1], g_glide_to[2]);
    if (pl && pl->anim && g_clip_prev >= 0 && g_clip_prev < pl->anim->clip_count)
        obj_blend_to_clip(pl, g_clip_prev);
    g_clip_prev = -1;
}

/* asb_enemy_hit() will einen OBJEKTPLATZ, und GameObject traegt seine
 * eigene Nummer nicht -- also einmal durch die Verwaltung suchen. */
static int slot_of(const GameObject *o)
{
    const ObjectManager *m = objman_get_global();
    if (!m || !o) return -1;
    for (int i = 0; i < MAX_OBJECTS; i++) if (m->slots[i] == o) return i;
    return -1;
}

static int g_press;
void hero_stealth_reset(void) { g_last = -1; g_clip_left = 0.0f; g_clip_prev = -1; g_push_target = -1; g_press = -1; g_glide_t = -1.0f; }

/* (1009) Zustand 4: der Gegner vor ihm, der ihn ANSIEHT (0x8c10f06a: in
 * den Gierwerten des DC, aiobj+0x74 = Blickgier + pi, unter 60 Grad --
 * in Blickgieren also ueber 120 Grad).  Die Pruefung kommt im ROM VOR dem
 * lautlosen Angriff und braucht keine Alarmstufe. */
static float wrap_pi(float a);
static int g_press = -1;             /* (1831) hero_stealth_press() */
void hero_stealth_press(int i) { g_press = i; }
static int push_target(const GameObject *hero)
{
    float fx, fz;
    obj_forward_from_yaw(hero->rot[1], &fx, &fz);
    int best = -1; float best_d = HERO_STEALTH_REACH;
    int n = asb_enemy_spawn_count();
    for (int i = 0; i < n; i++) {
        if (asb_enemy_is_dead(i)) continue;
        GameObject *e = asb_enemy_spawn_object(i);
        if (!e || !(e->flags & OBJ_FLAG_ACTIVE) || e->render_mode == 2) continue;
        float dx = e->pos[0] - hero->pos[0], dz = e->pos[2] - hero->pos[2];
        float d = sqrtf(dx * dx + dz * dz);
        if (g_press >= 0 ? i != g_press : (d < 1.0f || d > HERO_STEALTH_REACH)) continue;   /* (1831) the hull probe chose him */
        if (dx * fx + dz * fz <= 0.0f) continue;
        if (fabsf(wrap_pi(e->rot[1] - hero->rot[1])) <= 3.14159265f - HERO_STEALTH_CONE) continue;
        if (d < best_d || i == g_press) { best = i; best_d = d; }
    }
    return best;
}

static float wrap_pi(float a)
{
    while (a >  3.14159265f) a -= 6.28318531f;
    while (a < -3.14159265f) a += 6.28318531f;
    return a;
}

int hero_stealth_target(const GameObject *hero)
{
    if (!hero) return -1;
    float fx, fz;
    obj_forward_from_yaw(hero->rot[1], &fx, &fz);

    int best = -1; float best_d = HERO_STEALTH_REACH;
    int n = asb_enemy_spawn_count();
    for (int i = 0; i < n; i++) {
        if (asb_enemy_is_dead(i)) continue;
        GameObject *e = asb_enemy_spawn_object(i);
        if (!e || !(e->flags & OBJ_FLAG_ACTIVE) || e->render_mode == 2) continue;
        float dx = e->pos[0] - hero->pos[0], dz = e->pos[2] - hero->pos[2];
        float d = sqrtf(dx * dx + dz * dz);
        if (g_press >= 0 ? i != g_press : (d < 1.0f || d > HERO_STEALTH_REACH)) continue;   /* (1831) the hull probe chose him */
        /* Die DC-Strecke laeuft nach VORN, also muss der Gegner vor ihm
         * stehen -- der Port prueft das als Vorzeichen statt als Treffer. */
        if (dx * fx + dz * fz <= 0.0f) continue;
        /* 0x8c10f0cc: beide blicken in dieselbe Richtung, Jack steht hinten. */
        if (fabsf(wrap_pi(e->rot[1] - hero->rot[1])) >= HERO_STEALTH_CONE) continue;
        /* (1019) 0x8c10f14c..0x8c10f15a: |Heldenboden ctx+0x6c - Boden unter
         * dem Gegner (FUN_8c077d9c(aiobj+0x34))| < 10 -- dieselbe Ebene.  Im
         * Port stehen beide mit pos[1] auf dem Boden.  HH_STEALTH_LEVEL=0 = ohne. */
        {
            static int lv = -1;
            if (lv < 0) { const char *le = getenv("HH_STEALTH_LEVEL"); lv = !(le && le[0] == '0'); }
            if (lv && fabsf(e->pos[1] - hero->pos[1]) >= 10.0f) continue;
        }
        if (d < best_d || i == g_press) { best = i; best_d = d; }
    }
    return best;
}

int hero_stealth_tick(const GameObject *hero, int pressed)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_HERO_STEALTH"); on = (e && e[0] == '0') ? 0 : 1; }
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_HERO_STEALTH_TRACE") ? 1 : 0;
    if (!on || !hero) { g_press = -1; return -1; }
    if (g_press >= 0) pressed = 1;

    /* HH_HERO_STEALTH_TEST=<Bild>: einmal alle Gegner mit Entfernung und
     * Gierdifferenz ausdrucken und in diesem Bild die Taste druecken --
     * kopflos gibt es sonst weder Eingabe noch Messwerte. */
    static int calls = 0, tested = 0;
    const char *te = getenv("HH_HERO_STEALTH_TEST");
    calls++;
    if (te && !tested && calls >= atoi(te)) {
        tested = 1; pressed = !getenv("HH_STEALTH_NOPRESS");   /* (1831) =1: only put him there, the fire button does the rest */
        /* (1019) HH_STEALTH_BEHIND=<gegner>[:<abstand>[:v]]: Jack in diesem
         * Bild hinter (v = vor) den Gegner stellen, gleiche Hoehe, Blick auf
         * ihn -- ohne Koerperstoss (813) und ohne dass er wegpatrouilliert */
        const char *bh = getenv("HH_STEALTH_BEHIND");
        if (bh) {
            int gi = atoi(bh); float dist = 85.0f; char side = 'h';
            const char *c1 = strchr(bh, ':');
            if (c1) { dist = (float)atof(c1 + 1); const char *c2 = strchr(c1 + 1, ':'); if (c2) side = c2[1]; }
            GameObject *eo = asb_enemy_spawn_object(gi);
            if (eo) {
                float ex, ez; obj_forward_from_yaw(eo->rot[1], &ex, &ez);
                float sg = (side == 'v') ? 1.0f : -1.0f;
                GameObject *h = (GameObject *)hero;
                obj_set_pos(h, eo->pos[0] + sg * ex * dist, eo->pos[1], eo->pos[2] + sg * ez * dist);
                {   /* (1831) HH_STEALTH_SIDE=<units>: beside his axis -- dead centre the hip
                     * ray slips between the leg boxes, 3 units under the torso box */
                    const char *so = getenv("HH_STEALTH_SIDE");
                    if (so) obj_set_pos(h, h->pos[0] - ez * (float)atof(so), h->pos[1], h->pos[2] + ex * (float)atof(so));
                }
                h->rot[1] = (side == 'v') ? eo->rot[1] + 3.14159265f : eo->rot[1];
                fprintf(stderr, "[stealth] Held %s Gegner %d gestellt (%.0f)\n", side == 'v' ? "vor" : "hinter", gi, dist);
            }
        }
        float fx0, fz0; obj_forward_from_yaw(hero->rot[1], &fx0, &fz0);
        fprintf(stderr, "[stealth] Held (%.0f, %.0f, %.0f) Gier %.2f, Reichweite %.0f, Kegel %.0f Grad:\n",
                hero->pos[0], hero->pos[1], hero->pos[2], hero->rot[1],
                HERO_STEALTH_REACH, HERO_STEALTH_CONE * 57.2957795f);
        int n0 = asb_enemy_spawn_count();
        for (int i = 0; i < n0; i++) {
            GameObject *o = asb_enemy_spawn_object(i);
            if (!o) continue;
            float dx = o->pos[0] - hero->pos[0], dz = o->pos[2] - hero->pos[2];
            float d = sqrtf(dx * dx + dz * dz);
            fprintf(stderr, "  Gegner %2d %s (%.0f, %.0f, %.0f) Gier %.2f: %.0f Einheiten, "
                            "vorn %s, Gierdiff %.1f Grad\n",
                    i, asb_enemy_is_dead(i) ? "tot " : "lebt", o->pos[0], o->pos[1], o->pos[2],
                    o->rot[1], d, (dx * fx0 + dz * fz0 > 0.0f) ? "ja" : "nein",
                    wrap_pi(o->rot[1] - hero->rot[1]) * 57.2957795f);
        }
    }

    int t = hero_stealth_target(hero);
    if (tr && t != g_last) {
        if (t >= 0) {
            GameObject *e = asb_enemy_spawn_object(t);
            float dx = e->pos[0] - hero->pos[0], dz = e->pos[2] - hero->pos[2];
            fprintf(stderr, "[stealth] Gegner %d in Reichweite: %.0f Einheiten, "
                            "Gierdifferenz %.1f Grad (Grenze %.1f)\n",
                    t, sqrtf(dx * dx + dz * dz),
                    wrap_pi(e->rot[1] - hero->rot[1]) * 57.2957795f,
                    HERO_STEALTH_CONE * 57.2957795f);
        } else {
            fprintf(stderr, "[stealth] kein Ziel mehr\n");
        }
    }
    g_last = t;
    if (!pressed || hero_crouch_active() || g_clip_left > 0.0f) { g_press = -1; return -1; }   /* 0x8c10f00c: ctx+0x1fc; Zustand 4/5 laeuft */
    {   /* (1009) 0x8c10f06a kommt zuerst: PUSH_ENEMY */
        static int pon = -1;
        if (pon < 0) { const char *e = getenv("HH_HERO_PUSH"); pon = !(e && e[0] == '0'); }
        int p = pon ? push_target(hero) : -1;
        g_press = -1;
        if (p >= 0) {
            attack_anim_start_clip((GameObject *)hero, HERO_PUSH_CLIP);
            g_push_target = p; g_push_t = 0.0f;
            fprintf(stderr, "[push] Stoss gegen Gegner %d\n", p);
            return -1;
        }
    }
    if (t < 0) return -1;
    if (!state_old() && hud_radar_get_alert() > 1) {     /* 0x8c10f116 */
        fprintf(stderr, "[stealth] Alarmstufe %d: kein lautloser Angriff\n", hud_radar_get_alert());
        return -1;
    }

    GameObject *e = asb_enemy_spawn_object(t);
    if (!e) return -1;
    float from[3] = { hero->pos[0], hero->pos[1], hero->pos[2] };
    attack_anim_start((GameObject *)hero);
    if (!state_old() && g_clip_left > 0.0f) {
        float th = e->rot[1], s = sinf(th), c = cosf(th);
        g_glide_to[0] = e->pos[0] + 62.205f * s + 14.735f * c;
        g_glide_to[1] = e->pos[2] + 62.205f * c - 14.735f * s;
        g_glide_to[2] = th;
        g_glide_t = 0.0f;
        if (getenv("HH_HERO_STEALTH_TRACE"))
            fprintf(stderr, "[stealth] Beginn bei (%.1f, %.1f) Gier %.2f, Gegner (%.1f, %.1f), Alarm %d\n",
                    hero->pos[0], hero->pos[2], hero->rot[1], e->pos[0], e->pos[2], hud_radar_get_alert());
    }
    /* (733) Erst der Weg des DC: `FUN_8c05cb50` setzt das Postfachbit
     * 0x1000, und die `.PPF` des Gegners antwortet mit `Stealth_Attacked`
     * -> Subgoal 41 -> Tod (`case 0x29` im Subgoalverteiler des Ports).
     * (728) hatte diesen Weg fuer wirkungslos gehalten -- ein Irrtum:
     * der Verteiler kennt 0x29 laengst. Nur wer gar keine Direktive hat,
     * bekommt den direkten Trefferpfad aus (642). */
    if (asb_enemy_stealth_attack && asb_enemy_stealth_attack(t)) {
        fprintf(stderr, "[stealth] lautloser Angriff auf Gegner %d (ueber das Postfach)\n", t);
        return t;
    }
    /* FUN_8c01beac: Play Other Anim (Clip 9/10) + enemy+0x114 |= 8 (Died). */
    int slot = slot_of(e);
    if (slot < 0) return -1;
    int killed = asb_enemy_hit(slot, HERO_STEALTH_DAMAGE, 1, from);
    fprintf(stderr, "[stealth] lautloser Angriff auf Gegner %d (direkt%s)\n",
            t, killed ? "" : ", nicht angekommen");
    return killed ? t : -1;
}

/* (1130) for the weapon layer's full-body mask (hero_aim_pose.c) */
int hero_stealth_busy(void) { return g_clip_left > 0.0f; }
