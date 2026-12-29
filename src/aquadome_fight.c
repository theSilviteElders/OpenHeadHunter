/* aquadome_fight.c -- (1674) siehe aquadome_fight.h und todo.md (1673)/(1674).
 *
 * Die Felder heissen wie die DC-Globals ab 0x8c189d4c, damit man den Lift
 * (tools/sh4_lift.py ... 0x8c01c040 0x8c01c694 / 0x8c01c694 0x8c01cf84)
 * daneben lesen kann.
 *
 * Nicht nachgebaut, mit Grund:
 *   - (1691) die Klaenge sind gebaut, siehe aquadome_snd();
 *   - (1750) FUN_8c05606c/FUN_8c056080/FUN_8c056610, die Lichter mit
 *     LGAN-Spur, sind gebaut: light_anim.c;
 *   - aiobj+0x8c (Modus 0: 0, Modus 6: 1,0) und 0x8c189da4/da8 (Wurfzustand
 *     des Helden 0x4d/0x4e) -- Leser liegen in der Klasse-3-KI;
 *   - die Blitzausrichtung zur Kamera (FUN_8c011130): das Modell steht am
 *     Einschlagort. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <stdint.h>
#include "aquadome_fight.h"
#include "asb_level.h"
#include "asb_vm.h"
#include "object.h"
#include "aob_loader.h"
#include "asw_loader.h"
#include "hero_hit.h"
#include "player_hp.h"
#include "hud_gauge.h"
#include "hud_radar.h"
#include "projectile.h"
#include "video_mode.h"
#include "positional_audio.h"
#include "dc_rng.h"

/* (1691) Die Klanggruppe des Kampfes, Cache-Platz 48 (*0x8c240144), Lader
 * 0x8c0767b4 -- 13 Klaenge in dieser Reihenfolge (Strings 0x8c139d30..).
 * FUN_8c0d686c(G, n, 0, 1.0) spielt ohne Ort, FUN_8c0d6462(G, n, Lage,
 * 1.0, 10000, 10000) am Ort.  HH_AQ_SND_OLD=1 = stumm, HH_AQ_SND_TRACE=1. */
static const char *const k_aq_snd[13] = {
    "Enemies\\Gladiator\\AQCry1",   "Enemies\\Gladiator\\AQGLACRY", "Enemies\\Gladiator\\AQGLMOAN",
    "Enemies\\Gladiator\\AQIMPACT", "Enemies\\Gladiator\\AQGOAL",   "Enemies\\Gladiator\\AQBeem",
    "Enemies\\Gladiator\\AQBeem2",  "Enemies\\Gladiator\\AQSWIPE1", "Enemies\\Gladiator\\AQSWIPE2",
    "Enemies\\Gladiator\\AQFOOT1",  "Enemies\\Gladiator\\AQFOOT2",  "Enemies\\Gladiator\\AQFOOT3",
    "Enemies\\Gladiator\\AQCHEER2",
};
static int aq_snd_off(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_AQ_SND_OLD"); v = (e && e[0] == '1'); }
    return v;
}
static void aq_snd_log(int n, const char *how, int h)
{
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_AQ_SND_TRACE") ? 1 : 0;
    if (tr) fprintf(stderr, "[aq-klang] %d %s %s -> %s\n", n, k_aq_snd[n], how, h >= 0 ? "spielt" : "fehlt");
}
void aquadome_snd(int n)
{
    if (aq_snd_off() || n < 0 || n > 12) return;
    int h = pos_audio_emitter_start(k_aq_snd[n], 0, 0, 0, 0, 0, 1.0f, 0, 0);
    aq_snd_log(n, "ohne Ort", h);
}
void aquadome_snd_at(int n, const float p[3])
{
    if (aq_snd_off() || n < 0 || n > 12 || !p) return;
    int h = pos_audio_emitter_start(k_aq_snd[n], p[0], p[1], p[2], 10000.0f, 10000.0f, 1.0f, 0, 1);
    aq_snd_log(n, "am Ort", h);
}
/* FUN_8c01cfb4: Ring aus 10 Saetzen (0x8c189dc4, 0x14 Bytes), Startbild =
 * DAT_8c14a218 + Verzug; der Kampftakt spielt je Takt hoechstens einen
 * faelligen (0x8c01cf14..0x8c01cf7a). */
static struct { int at, n; } g_aq_q[10];
static int g_aq_qh, g_aq_qt, g_aq_qc, g_aq_clock;
void aquadome_snd_queue(int delay, int n)
{
    if (aq_snd_off()) return;
    g_aq_q[g_aq_qt].at = g_aq_clock + delay; g_aq_q[g_aq_qt].n = n;
    g_aq_qt = (g_aq_qt + 1) % 10; g_aq_qc++;
    if (g_aq_qc > 10) { g_aq_qc = 10; g_aq_qh = g_aq_qt; }
}
static void aq_snd_queue_tick(void)
{
    g_aq_clock++;
    if (g_aq_qc > 0 && g_aq_clock >= g_aq_q[g_aq_qh].at) {
        aquadome_snd(g_aq_q[g_aq_qh].n);
        g_aq_qh = (g_aq_qh + 1) % 10; g_aq_qc--;
    }
}
/* 0x8c01ba04, der Rueckruf des Hiebs (Ziel 40), Treffer-Zweig: AQIMPACT
 * sofort, AQGLACRY und AQCHEER2 nach int(0,5 + 30 G) = 30 Takten. */
void aquadome_snd_glad_hits_hero(void)
{
    aquadome_snd(3);
    aquadome_snd_queue(video_ticks(30), 1);             /* (1987) 0x8c01baf6, 0x8c01bb18: 30 * G */
    aquadome_snd_queue(video_ticks(30), 12);
}

/* 0x8c147bf0: Feld der Zone 2..6 (x, y, z) */
static const float k_panel[5][3] = {
    { 14176.0f, -720.0f, -8130.0f },
    { 15512.0f, -720.0f, -8050.0f },
    { 15595.0f, -720.0f, -9384.0f },
    { 14176.0f, -720.0f, -9389.0f },
    { 14942.0f, -720.0f, -8746.0f },   /* Zone 6, die Mitte */
};
/* 0x8c147bd8 / 0x8c147be4: die zwei Tore der Motorradfahrer */
static const float k_gate_a[3] = { 11900.0f, -500.0f, -8735.0f };
static const float k_gate_b[3] = { 18000.0f, -500.0f, -8735.0f };

#define BOLT_AOB "HEADHUNTER\\OBJECT\\AQUADOME\\GLADIATOR_BOLT.AOB"   /* FUN_8c0a1914("Aquadome\\", "Gladiator_Bolt") */

static struct {
    int   active;          /* 0x8c147bd0 */
    int   over;            /* 0x8c147bd4 */
    int   glad;            /* 0x8c189d4c, das Gegner-Handle */
    int   gidx;            /* Index in g_enemy_spawns */
    int   d54;             /* Takte bis zum Einschlag */
    int   d58[2];          /* Wiederkehrtakte der Fahrer; 0x8c189d5c = d58[1] (1693) */
    int   d60, d64;        /* Wiederkehrtakt, Phase 1/2 */
    int   d68, d6c;        /* Feld des Blitzes (Zone - 2), Blitzdauer */
    int   d70, d74, d78;   /* Einschlagzone, Zone des Gladiators, ladende Zone */
    int   d7c, d80, d84;   /* Ladezaehler, Takte bis voll, Zone des Helden */
    int   d88, d8c, d90;   /* Einschlag gestellt, voll, halb */
    int   d9c, da0;        /* Blitz trifft den Gladiator, Naehe-Pruefung offen */
    float d94;             /* gesicherter Wp_Gun-Schaden */
    int   saved;
    int   bolt;            /* 0x8c189d98, Objekthandle des Blitzmodells */
    int   dying, die_ticks;
    int   zone_budget;     /* Logiktakte, die Modus 3 des Helden noch zaehlen darf */
} F = { .bolt = -1 };

static int trace(void)
{
    static int t = -1;
    if (t < 0) { const char *e = getenv("HH_AQ_TRACE"); t = (e && e[0] == '1'); }
    return t;
}

static int fight_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_AQ_FIGHT"); on = !(e && e[0] == '0'); }
    return on;
}

static int half_rate(void) { return video_tick_rate(); }   /* (DAT_8c149f5c ? 0x3c : 0x32) >> 1 */

static GameObject *obj_of(int handle)
{
    ObjectManager *m = objman_get_global();
    return (m && handle >= 0) ? objman_get(m, handle) : NULL;
}

static GameObject *glad_obj(void) { return obj_of(asb_enemy_object_handle(F.gidx)); }

static float dist2d(const float a[3], const float b[3])
{
    float dx = a[0] - b[0], dz = a[2] - b[2];
    return sqrtf(dx * dx + dz * dz);
}

static void glad_bolt_fx(int on)
{
    GameObject *g = glad_obj();
    if (g && g->aob_model) aob_set_surface_visible_by_name(g->aob_model, "Bolt_FX", on);
    if (on) {
        asb_emitter_start_named(asb_enemy_object_handle(F.gidx), "Ps_Bolt_01");
        asb_emitter_start_named(asb_enemy_object_handle(F.gidx), "Ps_Bolt_02");
    }
}

static void bolt_show(int on, const float at[3])
{
    GameObject *b = obj_of(F.bolt);
    if (!b) return;
    if (on) { b->flags |= OBJ_FLAG_VISIBLE; if (at) { b->pos[0] = at[0]; b->pos[1] = at[1]; b->pos[2] = at[2]; } }
    else    b->flags &= ~OBJ_FLAG_VISIBLE;
}

static void gauge(void)
{
    hud_gauge_set_value(asb_enemy_hp_get(F.gidx), asb_enemy_hp_max(F.gidx), 0);   /* FUN_8c07e598(hp, max, 0) */
}

static void restore_damage(void)
{
    if (F.saved) { projectile_descriptor_set_damage(0, F.d94); F.saved = 0; }
}

void aquadome_fight_reset(void)
{
    g_aq_qh = g_aq_qt = g_aq_qc = 0;
    restore_damage();
    int bolt = F.bolt;
    memset(&F, 0, sizeof F);
    F.bolt = -1; F.gidx = -1;
    (void)bolt;                 /* das Objekt geht mit dem Level */
}

int aquadome_fight_active(void) { return F.active; }

/* FUN_8c01c040 */
void aquadome_fight_api(int mode, int obj, int value)
{
    if (!fight_on()) return;
    if (trace()) fprintf(stderr, "[aq] API[589] Modus %d, Objekt %d, Wert %d\n", mode, obj, value);
    int r = half_rate();
    switch (mode) {
    case 0: {                                   /* Kampfbeginn */
        F.gidx = asb_enemy_index_of_handle(obj);
        if (F.gidx < 0) { fprintf(stderr, "[aq] Modus 0: Objekt %d ist kein Gegner\n", obj); return; }
        F.active = 1; F.over = 0; F.glad = obj;
        asb_enemy_hp_set(F.gidx, asb_enemy_hp_max(F.gidx));   /* +0x10 = Profil +0x18 */
        {   /* Pruefschalter HH_AQ_HP=<n>: Start-HP herabsetzen (Todesablauf testen) */
            const char *e = getenv("HH_AQ_HP");
            if (e && atof(e) > 0.0) asb_enemy_hp_set(F.gidx, (float)atof(e));
        }
        gauge();
        F.d58[0] = F.d58[1] = F.d6c = F.d80 = F.d78 = F.d88 = 0;
        F.d54 = 0;
        for (int g = 2; g < 7; g++) asw_apply_color_state(g, 0);   /* FUN_8c11483e(g, 10) */
        light_anim_set_key(10);                   /* (1750) FUN_8c056080(g, 10) */
        F.d90 = F.d8c = F.d9c = F.da0 = 0;
        F.d60 = r * 15;
        F.d64 = 1;
        if (!F.saved) { F.d94 = projectile_descriptor_set_damage(0, 2.0f); F.saved = 1; }   /* 0x8c14b290 = 2.0 */
        glad_bolt_fx(0);
        bolt_show(0, NULL);
        hud_radar_set_jam_suppressed(1);       /* FUN_8c0b37c4(1) */
        F.dying = F.die_ticks = 0;
        fprintf(stderr, "[aq] Kampf beginnt: Gladiator = Gegner %d, HP %.0f, Wp_Gun-Schaden %.0f -> 2\n",
                F.gidx, asb_enemy_hp_get(F.gidx), F.d94);
        break;
    }
    case 1: {                                   /* das Blitzmodell */
        ObjectManager *m = objman_get_global();
        GameObject *b = m ? objman_create_from_aob(m, BOLT_AOB, 0.0f, 0.0f, 0.0f, 1.0f) : NULL;
        if (b) {
            b->flags &= ~OBJ_FLAG_VISIBLE;
            for (int i = 0; i < m->count; i++) if (objman_get(m, i) == b) { F.bolt = i; break; }
        }
        fprintf(stderr, "[aq] Blitzmodell %s (Objekt %d)\n", b ? "angelegt" : "fehlt", F.bolt);
        break;
    }
    case 2:                                     /* ein Fahrer ist gefallen */
        if (obj >= 0 && obj < 2) F.d58[obj] = F.d60;
        F.d60--;
        if (F.d60 < r * 5) F.d60 = r * 5;
        if (trace()) fprintf(stderr, "[aq] Fahrer %d faellt: Wiederkehr in %d Takten\n", obj, F.d58[obj & 1]);
        break;
    case 3:                                     /* in Zone `value` */
        if (obj == asb_get_player_slot()) {
            if (F.d88 || F.d6c || F.over) break;
            F.d84 = value;
            /* Der DC ruft diesen Zweig aus dem Zonendurchlauf FUN_8c04efe0, einmal
             * je Logiktakt (30/25 Hz); dieser Port schickt Ereignis 9 jedes
             * gezeichnete Bild.  Ohne die Sperre laedt ein Feld bei 60 Bildern
             * doppelt so schnell.  HH_AQ_ZONE_RATE_OLD=1 = je Bild. */
            {
                static int old = -1;
                if (old < 0) { const char *e = getenv("HH_AQ_ZONE_RATE_OLD"); old = (e && e[0] == '1'); }
                if (!old && F.d78 == value) {
                    if (F.zone_budget <= 0) break;
                    F.zone_budget--;
                }
            }
            if (value == 6) player_hp_heal(player_hp_max() / (float)(r * 60));   /* FUN_8c1125b0(+max/1800) */
            if (F.d78 == value) {
                if (F.d7c < 0x48) {
                    F.d7c++;
                    if (F.d7c == 0x48) {
                        F.d8c = 1;
                        F.d80 = r * 3;
                        asb_trigger_enable(F.d78, 0);   /* FUN_8c114af4 */
                        light_anim_channel_off(F.d78);  /* (1750) FUN_8c05606c */
                        if (trace()) fprintf(stderr, "[aq] Feld %d voll geladen\n", value);
                    } else if (F.d7c == 0x24) {
                        F.d90 = 1;
                        if (trace()) fprintf(stderr, "[aq] Feld %d halb geladen\n", value);
                    }
                }
            } else {
                F.d7c = 0; F.d90 = 0; F.d8c = 0;
                F.d78 = value;
                asb_trigger_activate(value);    /* FUN_8c114abc */
                if (trace()) fprintf(stderr, "[aq] Feld %d laedt\n", value);
            }
        } else if (obj == F.glad) {
            F.d74 = value;
        }
        break;
    case 4:                                     /* Zone `value` verlassen */
        if (obj == asb_get_player_slot()) {
            if (!((F.d70 == 0 || F.d88) && !F.over)) break;
            if (!F.d90) {
                asw_cola_reverse(F.d78);           /* (1750) FUN_8c114c7c: Rueckblende, der */
                light_anim_reverse(F.d78);         /* Ausloeser geht erst an ihrem Ende aus */
                F.d78 = 0;
            } else {
                if (!F.d8c) { F.d70 = value; asb_trigger_enable(F.d78, 0); light_anim_channel_off(F.d78); }
                if (!F.d88) {
                    F.d54 = (int)((float)r * 0.5f);
                    F.d80 = 0;
                    F.d70 = value;
                    if (trace()) fprintf(stderr, "[aq] Feld %d verlassen: Einschlag in %d Takten (%s)\n",
                                         value, F.d54, F.d8c ? "voll" : "halb");
                } else F.d88 = 0;
            }
        } else if (obj == F.glad) {
            F.d74 = 0;
        }
        break;
    case 5:                                     /* Abbau */
        restore_damage();
        F.active = 0;
        break;
    case 6:
        F.over = 1;
        break;
    }
}

static void strike(GameObject *pl)
{
    int r = half_rate();
    F.d6c = r * 2;
    F.d68 = F.d70 - 2;
    if (F.d68 < 0 || F.d68 > 4) { F.d6c = 0; return; }
    const float *panel = k_panel[F.d68];
    if (F.d74 && F.d74 == F.d70) {
        F.d9c = 1;
        float dmg = F.d68 == 4 ? 3000.0f : 2000.0f;   /* 0x8c01ca80 / 0x8c01ca84 */
        if (!F.d8c) dmg *= 0.5f;
        float hp = asb_enemy_hp_get(F.gidx) - dmg;
        asb_enemy_hp_set(F.gidx, hp);
        gauge();
        if (!(hp > 0.0f)) {
            asb_enemy_post(F.gidx, 0x8u);           /* Died */
            F.over = 1;
            F.dying = 1; F.die_ticks = 0;        /* (1678) DIE spielt der Profilblock "Die" */
        } else {
            asb_enemy_post(F.gidx, 0x10000000u);    /* Profilblock "Hit": Clip 8 */
            { GameObject *g0 = glad_obj();          /* (1691) 0x8c01caba: AQCry1 am Gladiator */
              if (g0) aquadome_snd_at(0, g0->pos); }
        }
        fprintf(stderr, "[aq] Blitz trifft den Gladiator auf Feld %d: -%.0f -> %.0f HP\n", F.d70, dmg, hp);
    } else if (trace()) fprintf(stderr, "[aq] Blitz auf Feld %d (Gladiator in Zone %d)\n", F.d70, F.d74);
    GameObject *g = glad_obj();
    if (g && dist2d(g->pos, panel) < 200.0f) { F.da0 = 0; asb_enemy_post(F.gidx, 0x400u); }
    else F.da0 = 1;
    aquadome_snd_at(5, panel);                       /* (1691) 0x8c01cb7a/0x8c01cba0 */
    aquadome_snd_at(6, panel);
    (void)pl;
}

int aquadome_fight_stumble(const float gp[3], float fwd_x, float fwd_z)
{
    if (!fight_on() || F.gidx < 0 || F.d68 < 0 || F.d68 > 4) return 0;
    const float *panel = k_panel[F.d68];
    /* FUN_8c0a792c(Lage, Feld) + FUN_8c0114ac(., Vorwaerts) < 0 -> 9 */
    float dx = gp[0] - panel[0], dz = gp[2] - panel[2];
    int side = (dx * fwd_x + dz * fwd_z < 0.0f) ? 9 : 10;
    float dmg = F.da0 ? 500.0f : 1000.0f;             /* 0x8c01bf88 / 0x8c01c024 */
    if (!F.d8c) dmg *= 0.5f;
    float hp = asb_enemy_hp_get(F.gidx) - dmg;
    asb_enemy_hp_set(F.gidx, hp);
    gauge();
    if (!(hp > 0.0f)) {
        asb_enemy_post(F.gidx, 0x8u);
        F.over = 1; F.dying = 1; F.die_ticks = 0;
    }
    aquadome_snd_queue(video_ticks(10), 2);                       /* (1691) 0x8c01bf38: AQGLMOAN, int(0,5 + 10 G) */
    fprintf(stderr, "[aq] Gladiator taumelt am Feld %d: -%.0f -> %.0f HP\n", F.d68 + 2, dmg, hp);
    return side;
}

int aquadome_fight_dying(void) { return F.active && F.dying; }   /* (1943) */
/* FUN_8c01c694, je Logiktakt */
void aquadome_fight_tick(int ticks)
{
    if (!fight_on()) return;
    if (F.active) { F.zone_budget += ticks; if (F.zone_budget > 4) F.zone_budget = 4; }
    for (int t = 0; t < ticks; t++) {
        if (!F.active) return;
        aq_snd_queue_tick();                         /* (1691) 0x8c01cf14 */
        if (F.dying) {                              /* aiobj+0x11c == 15, Bild 135 */
            /* (1678) erst zaehlen, wenn der DIE-Clip (Nr. 15) laeuft: der
             * Profilblock "Die" geht vorher zur Feldmitte (Get_To 14942/-8746) */
            GameObject *g = glad_obj();
            int die_clip = g && g->anim && g->anim_clip >= 0 && g->anim_clip < g->anim->clip_count &&
                           strcasecmp(g->anim->clips[g->anim_clip].name, "DIE") == 0;
            static int old = -1;
            if (old < 0) { const char *e = getenv("HH_AQ_DIE_OLD"); old = (e && e[0] == '1'); }
            if (!die_clip && !old) { F.die_ticks = 0; }
            else if (++F.die_ticks == video_ticks(10)) aquadome_snd(2);   /* (1691) 0x8c01c6c0: aiobj+0x114 == 10 */
            else if (F.die_ticks == 135) {
                F.active = 0;
                fprintf(stderr, "[aq] Gladiator besiegt: Ereignis 0x1e\n");
                asb_dispatch_all(0x1e, (uint32_t)F.glad, 0);   /* FUN_8c0dc7e4(-2, 0x1e, glad, 0) */
                restore_damage();
                return;
            }
        }
        {   /* Pruefschalter HH_AQ_GLAD_GOTO="<takt>:x:z": den Gladiator einmal
             * versetzen (er hat noch kein Verhalten, das ihn auf ein Feld fuehrt) */
            static int done = 0, n = 0;
            const char *e = getenv("HH_AQ_GLAD_GOTO");
            int at; float gx, gz;
            if (e && !done && sscanf(e, "%d:%f:%f", &at, &gx, &gz) == 3 && ++n >= at) {
                GameObject *g = glad_obj();
                if (g) { obj_set_pos(g, gx, g->pos[1], gz); done = 1;
                         fprintf(stderr, "[aq] Pruefung: Gladiator nach (%.0f, %.0f): Zone %d, Flaggen %#x\n", gx, gz,
                                 asb_ambience_zone_classify(g->pos), g->flags); }
            }
        }
        if (!(player_hp_get() > 0.0f)) return;
        GameObject *pl = obj_of(asb_get_player_slot());
        int r = half_rate();
        if (F.d64 == 1 && !(asb_enemy_hp_get(F.gidx) > asb_enemy_hp_max(F.gidx) * 0.5f)) {
            /* (1693) 0x8c01c7b4: 0x8c189d5c = d58[1] -- der zweite Fahrer kommt
             * d60 Takte nach Beginn der Phase 2.  HH_AQ_RIDER2_OLD=1 = nie. */
            F.d64 = 2;
            if (!getenv("HH_AQ_RIDER2_OLD")) F.d58[1] = F.d60;
            fprintf(stderr, "[aq] Phase 2: zwei Fahrer\n");
        }
        if (F.d8c && F.d80 > 0 && --F.d80 == 0) {   /* voller Einschlag gestellt */
            F.d88 = 1; F.d54 = 1; F.d70 = F.d84;
            if (pl && F.d70 >= 2 && F.d70 <= 6)
                hero_hit_damage(pl, k_panel[F.d70 - 2], 16.67f, 3);   /* FUN_8c10e8b6(ctx, 0, 3, 16.67) */
            asb_enemy_post(F.gidx, 0x800u);
        }
        if (F.d54 > 0 && --F.d54 == 0) strike(pl);
        if (F.d6c > 0) {
            const float *panel = k_panel[F.d68];
            if (F.d9c) {
                GameObject *g = glad_obj();
                bolt_show(1, g ? g->pos : panel);
                glad_bolt_fx(1);
            } else bolt_show(1, panel);
            if (--F.d6c == 0) {
                if (F.d9c) glad_bolt_fx(0);
                bolt_show(0, NULL);
                F.d9c = 0;
                asw_apply_color_state(F.d78, 0);        /* FUN_8c11483e(d78, 10) */
                light_anim_set_key(10);                 /* (1750) FUN_8c056080 */
                F.d78 = 0;
            }
            if (pl && dist2d(pl->pos, panel) < 200.0f && F.d70 >= 2 && F.d70 <= 6)
                hero_hit_damage(pl, k_panel[F.d70 - 2], 1.0f, 2);   /* FUN_8c10e8b6(ctx, 0, 2, 1.0) */
            GameObject *g = glad_obj();
            if (F.da0 && g && dist2d(g->pos, panel) < 200.0f) asb_enemy_post(F.gidx, 0x400u);
        }
        for (int i = 0; i < F.d64 && i < 2; i++) {      /* die Fahrer kommen zurueck */
            if (F.d58[i] > 0 && --F.d58[i] == 0) {
                int far_b = pl ? (dist2d(pl->pos, k_gate_b) > dist2d(pl->pos, k_gate_a)) : 0;
                if (trace()) fprintf(stderr, "[aq] Fahrer %d kommt zurueck (Ereignis 0x18, Tor %s)\n",
                                     i + 1, far_b ? "18000" : "11900");
                asb_dispatch_all(0x18, (uint32_t)(i + 1), (uint32_t)far_b);
            }
        }
        (void)r;
    }
}
