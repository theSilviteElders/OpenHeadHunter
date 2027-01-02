/* particle_fx.c -- siehe particle_fx.h fuer die Kette und ihre Messung. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "particle_fx.h"
#include "asw_loader.h"
#include "object.h"
#include "asset_index.h"
#include "ahf_manager.h"
#include "video_mode.h"
#include "kamui2.h"
#include <math.h>
#include <GL/gl.h>

/* Ein `AOBModel` ist 0,7 MB. Ein statisches Feld mit 24 davon waeren 17 MB,
 * die ein Level ohne Partikel genauso bezahlt -- also je Name eines anlegen,
 * wenn er zum ersten Mal gebraucht wird. */
typedef struct {
    char      name[32];
    int       ok;
    AOBModel *model;
} PfxSlot;

static PfxSlot g_slot[PARTICLE_FX_MAX_MODELS];
static int     g_slot_count;
static int     g_missing;
static long    g_draws;      /* wie oft gezeichnet -- der A/B-Messwert */

int particle_fx_enabled(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_PARTICLE_FX"); on = (e && e[0] == '0') ? 0 : 1; }
    return on;
}

int particle_fx_tracing(void)
{
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_PARTICLE_FX_TRACE") ? 1 : 0;
    return tr;
}

/* PPAR-Versaetze, die (765)/(766) aus ihren Verbrauchern benannt haben. */
#define PPAR_EMIT_FRAMES  (0x7c / 4)   /* Ausstossdauer, FUN_8c0cb41c */
#define PPAR_LIFE_FRAMES  (0x80 / 4)   /* Lebensdauer je Partikel, FUN_8c0cbc2e */

int particle_fx_expired(const AobEmitter *e, int age_frames)
{
    if (!e) return 0;
    if (!e->params_set[PPAR_EMIT_FRAMES] || !e->params_set[PPAR_LIFE_FRAMES])
        return 0;                       /* ohne Bauplanwerte nie abschalten */
    long emit = (long)(int32_t)e->params[PPAR_EMIT_FRAMES];
    long life = (long)(int32_t)e->params[PPAR_LIFE_FRAMES];
    if (emit <= 0 || life < 0) return 0;
    return (long)age_frames >= emit + life;
}

int particle_fx_loaded(void)  { int n = 0; for (int i = 0; i < g_slot_count; i++) if (g_slot[i].ok) n++; return n; }
int particle_fx_missing(void) { return g_missing; }
long particle_fx_draws(void)  { return g_draws; }

static void pfx_sys_reset(void);

static void pfx_texa_selftest(void);   /* (904), am Dateiende */

void particle_fx_reset(void)
{
    pfx_sys_reset();
    /* Die Modelle gehoeren diesem Cache, also gibt er sie frei -- sonst
     * bliebe je Levelwechsel ein AOBModel liegen. */
    for (int i = 0; i < g_slot_count; i++)
        free(g_slot[i].model);
    memset(g_slot, 0, sizeof g_slot);
    g_slot_count = 0;
    g_missing = 0;
    g_draws = 0;
}

/* Dasselbe Muster wie `hud_sprite.c`: erst im offenen Archiv nach dem
 * Endstueck des Pfades suchen, dann ueber den archivuebergreifenden Index
 * auf die Platte ausweichen. Partikelmodelle liegen im Levelarchiv, aber
 * nicht jedes Level traegt jedes. */
static const char *entry_by_suffix(const char *want)
{
    int wlen = (int)strlen(want);
    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int plen = (int)strlen(p);
        if (plen < wlen) continue;
        if (strcasecmp(p + plen - wlen, want) == 0) return p;
    }
    return NULL;
}

const AOBModel *particle_fx_model(const char *pobj)
{
    pfx_texa_selftest();
    if (!pobj || !*pobj) return NULL;
    for (int i = 0; i < g_slot_count; i++)
        if (strcasecmp(g_slot[i].name, pobj) == 0)
            return g_slot[i].ok ? g_slot[i].model : NULL;

    if (g_slot_count >= PARTICLE_FX_MAX_MODELS) {
        static int said = 0;
        if (!said++)
            fprintf(stderr, "[pfx] mehr als %d verschiedene Partikelmodelle\n",
                    PARTICLE_FX_MAX_MODELS);
        return NULL;
    }
    PfxSlot *sl = &g_slot[g_slot_count++];
    snprintf(sl->name, sizeof sl->name, "%s", pobj);
    sl->model = calloc(1, sizeof *sl->model);
    if (!sl->model) { g_missing++; return NULL; }

    char want[96];
    snprintf(want, sizeof want, "%s.AOB", pobj);
    const char *found = entry_by_suffix(want);
    if (found) sl->ok = aob_load(found, sl->model) && sl->model->vertex_count > 0;
    if (!sl->ok) {
        char disk[1024];
        if (asset_index_find(want, disk, sizeof disk))
            sl->ok = aob_load_disk(disk, sl->model) && sl->model->vertex_count > 0;
    }
    if (!sl->ok) {
        free(sl->model); sl->model = NULL;
        g_missing++;
        fprintf(stderr, "[pfx] Partikelmodell '%s' nicht gefunden\n", pobj);
        return NULL;
    }
    /* (897) Ohne das war jedes Partikel weiss: das Modell kam ohne seine
     * Textur an (objman_create_from_aob ruft es, dieser Lader nicht). */
    aob_bind_textures(sl->model);
    if (particle_fx_tracing())
        fprintf(stderr, "[pfx] '%s' geladen: %d Vertices, %d Oberflaechen\n",
                pobj, sl->model->vertex_count, sl->model->surface_count);
    return sl->model;
}

/* (764) WOERTLICH die Fassung aus `object.c` (und `aob_loader.c`). CLAUDE.md
 * haelt fest, dass `mul_3x4` doppelt existiert und synchron bleiben muss --
 * ich habe eine DRITTE Kopie geschrieben und bin sofort abgewichen: meine
 * Translationszeile mischte A's Rotationszeilen mit B's Translation
 * (`a[r*4+0]*b[3] + ...`), statt A's Translation durch B's Rotation zu
 * drehen. Im Trace sah das so aus, dass ein Knoten mit lokalem y = 0 in der
 * Welt bei y = -5249 landete. Richtig ist: `out.t = a.t x b.R + b.t`. */
static void mul_3x4_local(float out[12], const float a[12], const float b[12])
{
    out[0]  = a[0]*b[0] + a[1]*b[4] + a[2]*b[8];
    out[1]  = a[0]*b[1] + a[1]*b[5] + a[2]*b[9];
    out[2]  = a[0]*b[2] + a[1]*b[6] + a[2]*b[10];
    out[4]  = a[4]*b[0] + a[5]*b[4] + a[6]*b[8];
    out[5]  = a[4]*b[1] + a[5]*b[5] + a[6]*b[9];
    out[6]  = a[4]*b[2] + a[5]*b[6] + a[6]*b[10];
    out[8]  = a[8]*b[0] + a[9]*b[4] + a[10]*b[8];
    out[9]  = a[8]*b[1] + a[9]*b[5] + a[10]*b[9];
    out[10] = a[8]*b[2] + a[9]*b[6] + a[10]*b[10];
    out[3]  = a[3]*b[0] + a[7]*b[4] + a[11]*b[8]  + b[3];
    out[7]  = a[3]*b[1] + a[7]*b[5] + a[11]*b[9]  + b[7];
    out[11] = a[3]*b[2] + a[7]*b[6] + a[11]*b[10] + b[11];
}

static void node_local_chain(const AOBModel *m, int node, float out[12])
{
    static const float ident[12] = { 1,0,0,0, 0,1,0,0, 0,0,1,0 };
    memcpy(out, ident, sizeof ident);
    /* Hoechstens so viele Schritte, wie es Knoten gibt -- ein kaputter
     * Elternzeiger soll nicht in eine Endlosschleife fuehren. */
    for (int i = node, guard = 0; i >= 0 && i < m->node_count && guard <= m->node_count;
         i = m->nodes[i].parent, guard++) {
        float tmp[12];
        mul_3x4_local(tmp, out, m->nodes[i].local_matrix);
        memcpy(out, tmp, sizeof tmp);
    }
}

static void owner_matrix(const GameObject *o, float m[12])
{
    if (o->flags & OBJ_FLAG_USE_WORLD_MATRIX) { asw_wm_rowvec(o->world_matrix, m); return; }   /* (1630) */
    const float sa = sinf(o->rot[0]), ca = cosf(o->rot[0]);
    const float sb = sinf(o->rot[1]), cb = cosf(o->rot[1]);
    const float sc = sinf(o->rot[2]), cc = cosf(o->rot[2]);
    const float s = o->scale;
    m[0] = (cb*cc) * s;            m[1] = (cb*sc) * s;            m[2]  = (-sb) * s;    m[3]  = o->pos[0];
    m[4] = (sa*sb*cc - ca*sc) * s; m[5] = (sa*sb*sc + ca*cc) * s; m[6]  = (sa*cb) * s;  m[7]  = o->pos[1];
    m[8] = (ca*sb*cc + sa*sc) * s; m[9] = (ca*sb*sc - sa*cc) * s; m[10] = (ca*cb) * s;  m[11] = o->pos[2];
}


/* =====================================================================
 * (897) Die PARTIKEL selbst -- Ausstoss, Takt, Einsammeln, Zeichnen.
 *
 * Bis hier zeichnete der Port je Emitter EIN Quad am Emitterpunkt (763).
 * Die DC fuehrt je Emitter einen Ring von Partikeln; jedes Stueck ist im
 * ROM gelesen (todo (896)/(897)):
 *
 *   FUN_8c0e3068  bereitet den Bauplan EINMAL auf (Einheiten!):
 *                 +0x94 *= pi/360, +0x9c/a0/a4 *= 0.01, +0xa8 = 1-a8*0.002,
 *                 +0xcc..d8 und +0xe4..ec *= 0.01, +0x88 *= +0x84,
 *                 Rate +0x54, Kurvenschritte +0x58..64, Art P+1 =
 *                 (c4!=0) | (c8!=0)<<1.
 *   FUN_8c0cace2  Start: Ring leer, Fuellung 1 - Rate*0.5.
 *   FUN_8c0cb41c  Takt (30/s): Bild++, Einsammeln (FUN_8c0cbc2e), Ausstoss
 *                 (FUN_8c0cae12) bis +0x7c, Bewegung (FUN_8c0cbd1c).
 *   FUN_8c0cb494  Zeichnen, Art 0: je Partikel das POBJ-Modell zur Kamera
 *                 gedreht, Groesse p+0x28, Alpha p+0x2c * Ausblende * 255
 *                 (FUN_8c0c3fa4 param4 = model_alpha hier).
 *
 * Nicht nachgebaut: Drehung (+0x3c..0x40), Farbe (+0x44..), Texturrahmen
 * (p+0x44), Emitterversatz (+0x124 == 0), Zeichenart 1..3 -- sie zeichnen
 * hier wie Art 0. HH_PFX_SIM=0 = Kontrollarm (ein Quad wie vorher).
 * ===================================================================== */

#define PFX_MAXP   256
#define PFX_MAXSYS 64

static float pf(const AobEmitter *e, int off) { float f; memcpy(&f, &e->params[off / 4], 4); return f; }
static int   pi_(const AobEmitter *e, int off) { return (int)(int32_t)e->params[off / 4]; }

typedef struct {               /* FUN_8c0e3068 */
    int   emit, life, delay, count, art, dc, e0p, f0, f4p, fade;
    float rate, rad, cone, speed, svar, grav, gvar, drag, jit, amp, ampv;
    float s0, s1, s58, s5c, a0, a60, a64;
    /* (898) Rollen um die Blickachse -- Zeichenart Bit 1 (e+0x50 & 2). */
    int   rot_any, rot_rand, align, spin_on, spin_rand, sign_rand;
    float spin_min[3], spin_max[3];
    int   inherit; /* (901) P+0x124 == 0: Partikel erben die Emitterbewegung */
    int   is3d;   /* (899) P+4: POBJ ohne 2DOB -> echtes 3D-Partikel (Zeichenart 1) */
    /* (904) Texturrahmenplan, FUN_8c0e3068 0x8c0e3372..0x8c0e3500: P+0x38 an,
     * Grenzen in Takten (P+0x104, +0x74, +0x10c), Rahmengrenzen (f8, fc'),
     * Schritte je Takt (+0x68/+0x6c/+0x70), Durchlaeufe +0x108, Pingpong +0x110. */
    int   t_on, t_end1, t_end2, t_f8, t_fc, t_loops, t_pp;
    float t_r1, t_r2, t_r3;
} PfxPrep;

typedef struct { float pos[3], vel[3]; int age, delay, phase; float amp, size, alpha, gs, rot[3], spin[3];
                 float tframe; int tdir, tloops; /* (904) p+0x44 / +0x48 / +0x4c */ } PfxP;

typedef struct {
    const GameObject *owner; const AobEmitter *e;
    PfxPrep q;
    uint32_t last; int seen_tick;
    int active, emitting, spawned, frame, alive, head, tail, wave;
    /* (900) abgeschaltet (FUN_8c0cada8), laeuft aus, ohne dass die Laufliste
     * es noch zeichnet; W = letzte Emitter-Weltmatrix fuer den Ausstoss im
     * Ausblendfenster. */
    int orphan; float W[12]; const AOBModel *pm;
    float prev_t[3]; int have_prev;   /* (901) e+0x74, FUN_8c0cced4 */
    float acc;
    PfxP p[PFX_MAXP];
} PfxSys;

static PfxSys g_sys[PFX_MAXSYS];
static void pfx_sys_reset(void) { memset(g_sys, 0, sizeof g_sys); }

static void pfx_prep(const AobEmitter *e, PfxPrep *q, int is3d)
{
    memset(q, 0, sizeof *q);
    q->is3d = is3d;
    q->inherit = e->params[0x124 / 4] == 0;
    int per = pi_(e, 0x84);
    q->emit = pi_(e, 0x7c); q->life = pi_(e, 0x80); q->delay = pi_(e, 0x8c);
    q->count = pi_(e, 0x88) * per;
    if (q->count > PFX_MAXP) q->count = PFX_MAXP;
    if (q->count < 1) q->count = 1;
    /* 0x8c0e3518..: Rate je Bild */
    if (q->life > q->emit) q->rate = q->emit ? (float)per / (float)q->emit : 0.0f;
    else q->rate = (q->life + q->delay) ? (float)per / (float)(q->life + q->delay) : 0.0f;
    q->rad   = pf(e, 0x90);
    q->cone  = pf(e, 0x94) * 0.0087266462f;          /* pi/360 */
    q->speed = pf(e, 0x98);
    q->svar  = pf(e, 0x9c) * 0.01f;
    q->grav  = pf(e, 0xa0) * 0.01f;
    q->gvar  = pf(e, 0xa4) * 0.01f;
    q->drag  = 1.0f - pf(e, 0xa8) * 0.002f;
    q->jit   = pf(e, 0xc4);
    q->amp   = pf(e, 0xc8);
    q->ampv  = pf(e, 0xcc) * 0.01f;
    q->art   = (q->jit != 0.0f) | ((q->amp != 0.0f) << 1);
    float d0 = pf(e, 0xd0) * 0.01f, d4 = pf(e, 0xd4) * 0.01f, d8 = pf(e, 0xd8) * 0.01f;
    float e4 = pf(e, 0xe4) * 0.01f, e8 = pf(e, 0xe8) * 0.01f, ec = pf(e, 0xec) * 0.01f;
    q->dc = pi_(e, 0xdc); int e0 = pi_(e, 0xe0); q->e0p = q->life - e0;
    q->f0 = pi_(e, 0xf0); int f4 = pi_(e, 0xf4); q->f4p = q->life - f4;
    q->s0 = d0; q->s1 = d4; q->a0 = e4;
    q->s58 = q->dc ? (d4 - d0) / (float)q->dc : 0.0f;
    q->s5c = (q->life != q->e0p && e0) ? (d8 - d4) / (float)e0 : 0.0f;
    q->a60 = q->f0 ? (e8 - e4) / (float)q->f0 : 0.0f;
    q->a64 = (q->life != q->f4p && f4) ? (ec - e8) / (float)f4 : 0.0f;
    q->fade = pi_(e, 0x120);
    /* (898) FUN_8c0e3068 0x8c0e31fe..0x8c0e32a6: Drehbereiche (min,max) je
     * Achse = (ac,b8) (b0,bc) (b4,c0) in Grad je Bild, * pi/180. P+0x44 =
     * "dreht", nur wenn ein Maximum != 0 ist UND P+0x40 (an der Bewegung
     * ausrichten) aus ist; P+0x48 = Bereich statt fester Wert. Fuer
     * Billboards bleibt nur die z-Achse (die DC nullt ac/b0 bei Modell-Byte
     * 1 == 1). */
    q->rot_rand  = e->params[0x3c / 4] != 0;
    q->align     = e->params[0x40 / 4] != 0;
    q->sign_rand = e->params[0x4c / 4] != 0;
    static const int lo[3] = { 0xac, 0xb0, 0xb4 }, hi[3] = { 0xb8, 0xbc, 0xc0 };
    int any_max = 0;
    for (int k = 0; k < 3; k++) {
        q->spin_min[k] = pf(e, lo[k]) * 0.017453292f;
        q->spin_max[k] = pf(e, hi[k]) * 0.017453292f;
        if (q->spin_max[k] != 0.0f) any_max = 1;
    }
    if (!is3d) q->spin_min[0] = q->spin_min[1] = 0.0f;   /* 0x8c0e31e2..31fc, Modell-Byte 1 == 1 */
    q->spin_on = any_max && !q->align;
    for (int k = 0; k < 3; k++) if (q->spin_min[k] != q->spin_max[k]) q->spin_rand = 1;
    q->rot_any = q->rot_rand || q->align || q->spin_on;

    /* (904) Rahmenplan. Ohne Einlauf, mit genau einem Durchlauf und ohne
     * Auslauf bleibt P+0x38 = 0 (0x8c0e3390). */
    int f8 = pi_(e, 0xf8), fc = pi_(e, 0xfc), f100 = pi_(e, 0x100);
    int t104 = pi_(e, 0x104), t108 = pi_(e, 0x108), t10c = pi_(e, 0x10c);
    q->t_pp = pi_(e, 0x110) == 1;
    if (t104 || t108 != 1 || t10c) {
        int mid = q->life - t104 - t10c;                          /* P+0x74 */
        q->t_r1 = t104 ? (float)f8 / (float)t104 : 0.0f;          /* P+0x68 */
        if (mid) {
            if (q->t_pp) { t108 = t108 * 2 + 1; q->t_r2 = (float)(t108 * fc - t108 + 1) / (float)mid; }
            else         q->t_r2 = (float)(t108 * fc) / (float)mid;
        }
        q->t_r3 = t10c ? (float)f100 / (float)t10c : 0.0f;        /* P+0x70 */
        q->t_end1 = t104; q->t_end2 = mid + t104;
        q->t_f8 = f8; q->t_fc = fc + f8;                          /* fc += f8 (0x8c0e34e8) */
        q->t_loops = t108; q->t_on = 1;
    }
}

/* FUN_8c0b6dec: drei Tabellen (A in [-1,1], B in [0,1], C in [-pi,pi)) und D
 * = Differenzen von sin(2*pi*i/64). Hier unmittelbar gezogen statt aus der
 * 1024er-Tabelle -- dieselben Verteilungen. */
static uint32_t g_pfx_rng = 0x12345678u;
static float pfx_b(void) { g_pfx_rng = g_pfx_rng * 1664525u + 1013904223u; return (float)(g_pfx_rng >> 8) / 16777216.0f; }
static float pfx_a(void) { return 2.0f * pfx_b() - 1.0f; }
static float pfx_c(void) { return pfx_b() * 6.2831853f - 3.1415927f; }
static float pfx_d(int i) { i &= 63; return sinf(6.2831853f * i / 64.0f) - sinf(6.2831853f * (i - 1) / 64.0f); }

static void pfx_spawn(PfxSys *S, const float W[12])          /* FUN_8c0cae12 */
{
    const PfxPrep *q = &S->q;
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_PFX_TURN_OLD"); old = e && e[0] == '1'; }
    S->acc += q->rate;
    if (S->acc < 1.0f || S->alive >= q->count) return;
    /* (901) 0x8c0caebe..: e+0x74 = W.t - e+0x74 (Weg des Emitters seit dem
     * letzten Takt); bei P+0x124 == 0 kommt er auf die GESCHWINDIGKEIT jedes
     * neuen Partikels (0x8c0cb0f8, Ziel p+0x0c). */
    float dlt[3] = { 0.0f, 0.0f, 0.0f };
    if (S->have_prev) { dlt[0] = W[3] - S->prev_t[0]; dlt[1] = W[7] - S->prev_t[1]; dlt[2] = W[11] - S->prev_t[2]; }
    do {
        S->alive++;
        S->acc -= 1.0f;
        S->head++; if (S->head == q->count) S->head = 0;
        PfxP *p = &S->p[S->head];
        float th = pfx_c(), st = sinf(th), ct = cosf(th);
        float r = q->rad * pfx_b();
        float l[3] = { r * st, -(q->speed * pfx_b()), r * ct };
        float v = q->speed * (1.0f + q->svar * pfx_a());
        float phi = q->rad != 0.0f ? r * q->cone / q->rad : 0.0f;
        float h = v * sinf(phi);
        float lv[3] = { h * st, v * cosf(phi), h * ct };
        for (int i = 0; i < 3; i++) {
            /* (2084) FUN_8c0cd164 (place) and FUN_8c0cd028 (velocity): v x M,
             * x' = x*m0 + y*m4 + z*m8, like every matrix here -- this read the
             * rows, so each turned emitter shot along the transposed axis
             * (S05_LAB's gas into the wall).  HH_PFX_TURN_OLD=1 = alt. */
            if (old) {
                p->pos[i] = W[i*4+0]*l[0] + W[i*4+1]*l[1] + W[i*4+2]*l[2] + W[i*4+3];
                p->vel[i] = W[i*4+0]*lv[0] + W[i*4+1]*lv[1] + W[i*4+2]*lv[2];
            } else {
                p->pos[i] = W[i]*l[0] + W[4+i]*l[1] + W[8+i]*l[2] + W[i*4+3];
                p->vel[i] = W[i]*lv[0] + W[4+i]*lv[1] + W[8+i]*lv[2];
            }
            if (q->inherit) p->vel[i] += dlt[i];
        }
        p->age = 0; p->delay = q->delay;
        /* (904) 0x8c0cb1f0..: p+0x44 = -0,5 * P+0x68, Richtung vor, Durchlaeufe P+0x108 - 1 */
        p->tframe = q->t_on ? -0.5f * q->t_r1 : 0.0f; p->tdir = 1; p->tloops = q->t_loops - 1;
        p->phase = (int)(pfx_b() * 64.0f) & 0xffff;
        p->amp = q->amp + pfx_a() * q->ampv;
        p->size = q->s0; p->alpha = q->a0;
        p->gs = q->grav + pfx_a() * q->gvar;
        /* (898) 0x8c0cb228..0x8c0cb3d4 */
        if (q->rot_rand) {
            if (q->is3d) { p->rot[0] = pfx_c(); p->rot[1] = pfx_c(); p->rot[2] = pfx_c(); }
            else { p->rot[0] = p->rot[1] = 0.0f; p->rot[2] = pfx_c(); }
        } else p->rot[0] = p->rot[1] = p->rot[2] = 0.0f;   /* FUN_8c06f732 */
        for (int k = 0; k < 3; k++) {
            p->spin[k] = 0.0f;
            if (!q->spin_on) continue;
            p->spin[k] = q->spin_rand ? q->spin_min[k] + pfx_b() * (q->spin_max[k] - q->spin_min[k])
                                      : q->spin_min[k];
        }
        if (q->spin_on && q->sign_rand)                       /* 0x8c0cb380.., je Achse */
            for (int k = 0; k < 3; k++) {
                g_pfx_rng = g_pfx_rng * 1664525u + 1013904223u;
                if ((g_pfx_rng >> 16) & 1) p->spin[k] = -p->spin[k];
            }
    } while (S->acc >= 1.0f && S->alive < q->count);
    S->spawned = 1;
}

/* (902) Ausrichtung an der Bewegung fuer 3D-Partikel (P+0x40 bei P+4 == 1),
 * 0x8c0cc0c4..0x8c0cc45a: Maske aus (vx,vy,vz) != 0 in 0x8c270e48, dann je
 * Maske p+0x38 (rot[0]) und p+0x3c (rot[1]); rot[2] bleibt. atan2 =
 * FUN_8c1242b0(fr4, fr5), cos = FUN_8c1243b8. Die Sonderfaelle sind
 * woertlich, auch die schiefen (Maske 4: nur vz<0 kippt, und um pi/2;
 * Maske 3 nimmt immer +pi/2 als Gier). */
static float pfx_at2(float y, float x)
{
    if (x == 0.0f) return y > 0.0f ? (float)M_PI_2 : -(float)M_PI_2;
    return atan2f(y, x);
}

static int pfx_align3d_on(void)                 /* Kontrollarm HH_PFX_ALIGN3D=0 */
{
    static int on = -1;
    if (on < 0) { const char *v = getenv("HH_PFX_ALIGN3D"); on = !(v && v[0] == '0'); }
    return on;
}

static void pfx_align3d(PfxP *p)
{
    const float h = (float)M_PI_2, vx = p->vel[0], vy = p->vel[1], vz = p->vel[2];
    int m = (vx != 0.0f) | (vy != 0.0f) << 1 | (vz != 0.0f) << 2;
    switch (m) {
    case 0: p->rot[0] = p->rot[1] = 0.0f; break;
    case 1: p->rot[0] = 0.0f; p->rot[1] = vx < 0.0f ? h : -h; break;
    case 2: p->rot[1] = 0.0f; p->rot[0] = vy < 0.0f ? h : -h; break;
    case 4: p->rot[1] = 0.0f; p->rot[0] = vz < 0.0f ? h : 0.0f; break;
    case 3: p->rot[0] = -pfx_at2(vy, vx); p->rot[1] = h; break;
    case 5: p->rot[0] = 0.0f; p->rot[1] = pfx_at2(vx, vz); break;
    case 6: p->rot[1] = 0.0f; p->rot[0] = -pfx_at2(vy, vz); break;
    default:
        p->rot[1] = pfx_at2(vx, vz);
        p->rot[0] = -pfx_at2(vy, vz / cosf(p->rot[1]));
        break;
    }
}

/* (904) Zeichner 0x8c0cb790.. (alle vier Zeichenwege): je TEXA-Satz des
 * Modells p+0x44 auf Laenge-1 kappen (zurueckgeschrieben) und als Position
 * +0x16 setzen -- auch ohne Rahmenplan, dann steht das Bild auf 0. */
static void pfx_texa_frame(const AOBModel *pm, PfxP *p)
{
    int n = aob_texa_first_len(pm);
    if (n <= 0) { aob_texa_force_pos(-1); return; }
    if (p->tframe >= (float)n) p->tframe = (float)(n - 1);
    int f = (int)p->tframe;
    aob_texa_force_pos(f < 0 ? 0 : f);
}

/* (904) 0x8c0cc68c..0x8c0cc806: der Rahmen des Partikels je Takt. */
static void pfx_tframe(const PfxPrep *q, PfxP *p)
{
    if (p->age < q->t_end1) { p->tframe += q->t_r1; return; }
    if (p->age > q->t_end2) { p->tframe += q->t_r3; return; }
    if (!q->t_pp) {
        p->tframe += q->t_r2;
        if ((int)p->tframe >= q->t_fc && p->tloops) { p->tframe -= (float)(q->t_fc - q->t_f8); p->tloops--; }
    } else if (p->tdir == 1) {
        p->tframe += q->t_r2;
        if ((int)p->tframe >= q->t_fc && p->tloops) { p->tframe -= 1.0f + q->t_r2; p->tdir = 0; p->tloops--; }
    } else {
        p->tframe -= q->t_r2;
        /* ohne Pruefung der Durchlaeufe -- der ROM-Ast 0x8c0cc7de hat keine */
        if ((int)p->tframe < q->t_f8) { p->tframe += 1.0f + q->t_r2; p->tdir = 1; p->tloops--; }
    }
}

static void pfx_move(PfxSys *S)                                  /* FUN_8c0cbd1c */
{
    const PfxPrep *q = &S->q;
    int hz = video_60hz() ? 60 : 50;                             /* DAT_8c149f5c */
    float g = 982.0f / (float)((hz / 2) * (hz / 2));
    if (S->alive > 0) {
        int i = S->tail;
        for (;;) {
            PfxP *p = &S->p[i];
            p->vel[0] *= q->drag;
            p->vel[1] = (p->vel[1] - p->gs * g) * q->drag;
            p->vel[2] *= q->drag;
            float w = 0.0f, jx = 0.0f, jz = 0.0f;
            if (q->art & 2) w = p->amp * pfx_d(p->phase + S->wave);
            if (q->art & 1) { jx = pfx_a() * q->jit; jz = pfx_a() * q->jit; }
            p->pos[0] += p->vel[0] + jx + w;
            p->pos[1] += p->vel[1];
            p->pos[2] += p->vel[2] + jz + w;
            if (q->spin_on) for (int k = 0; k < 3; k++) p->rot[k] += p->spin[k];   /* FUN_8c06f7b6 */
            if (q->align && q->is3d && pfx_align3d_on()) pfx_align3d(p);
            if (q->t_on) pfx_tframe(q, p);
            if (p->delay) p->delay--;
            else {
                if (p->age < q->dc) p->size += q->s58;
                else if (p->age > q->e0p) p->size += q->s5c;
                else p->size = q->s1;
                if (p->age < q->f0) p->alpha += q->a60;
                else if (p->age > q->f4p) p->alpha += q->a64;
                p->age++;
            }
            if (i == S->head) break;
            if (++i == q->count) i = 0;
        }
    }
    S->wave++;
}

static void pfx_tick(PfxSys *S, const float W[12])              /* FUN_8c0cb41c */
{
    const PfxPrep *q = &S->q;
    if (!S->active) return;
    S->frame++;
    while (S->alive > 0) {                                        /* FUN_8c0cbc2e */
        if (S->p[S->tail].age < q->life) break;
        if (++S->tail == q->count) S->tail = 0;
        if (--S->alive == 0 && S->frame >= q->emit) { S->active = 0; S->spawned = 0; return; }
    }
    if (S->emitting) {
        if (S->frame < q->emit) pfx_spawn(S, W);
        else S->emitting = 0;
    }
    if (S->spawned) pfx_move(S);
    /* (901) FUN_8c0cced4 am Ende des Takts: e+0x74 = Weltort des Emitters */
    S->prev_t[0] = W[3]; S->prev_t[1] = W[7]; S->prev_t[2] = W[11]; S->have_prev = 1;
}

static uint32_t pfx_now(void)
{
    if (video_frames_driven()) return (uint32_t)video_frames();
    return kmyGetFrameCount();
}

static PfxSys *pfx_sys(const GameObject *owner, const AobEmitter *e, uint32_t now, int pfx_is3d)
{
    PfxSys *free_s = NULL, *oldest = &g_sys[0];
    for (int i = 0; i < PFX_MAXSYS; i++) {
        PfxSys *S = &g_sys[i];
        if (S->owner == owner && S->e == e) {
            if ((int)(now - S->last) > 8) goto restart;       /* lange nicht gezeichnet: neu gestartet */
            return S;
        restart:
            free_s = S; break;
        }
        if (!S->owner && !free_s) free_s = S;
        if (S->last < oldest->last) oldest = S;
    }
    PfxSys *S = free_s ? free_s : oldest;
    memset(S, 0, sizeof *S);
    S->owner = owner; S->e = e;
    pfx_prep(e, &S->q, pfx_is3d);
    S->active = 1; S->emitting = 1;                               /* FUN_8c0cace2 */
    S->head = S->q.count - 1; S->tail = 0;
    S->acc = 1.0f - S->q.rate * 0.5f;
    S->last = now;
    if (particle_fx_tracing())
        fprintf(stderr, "[pfx] Simulation '%s'%s: %d Partikel, Rate %.3f/Bild, Leben %d, Art %d, "
                        "Groesse %.2f->%.2f, Daempfung %.3f, Schwere %.3f\n",
                e->sprite, S->q.is3d ? (S->q.align ? " (3D, ausgerichtet)" : " (3D)") : "", S->q.count, (double)S->q.rate, S->q.life, S->q.art,
                (double)S->q.s0, (double)S->q.s1, (double)S->q.drag, (double)S->q.grav);
    if (particle_fx_tracing() && S->q.t_on)
        fprintf(stderr, "[pfx]   Rahmenplan: Einlauf bis %d (%.3f/Takt), Schleife bis %d (%.3f/Takt, Rahmen %d..%d, %d Durchlaeufe%s), Auslauf %.3f/Takt\n",
                S->q.t_end1, (double)S->q.t_r1, S->q.t_end2, (double)S->q.t_r2, S->q.t_f8, S->q.t_fc,
                S->q.t_loops, S->q.t_pp ? ", Pingpong" : "", (double)S->q.t_r3);
    return S;
}

/* 3x4 zeilenweise (Translation m[3]/m[7]/m[11]) -> die spaltenweise 4x4,
 * die aob_render_with_matrix() liest (m[12..14] = Translation). */
static void pfx_to4x4(const float a[12], float m[16])
{
    m[0] = a[0]; m[4] = a[1]; m[8]  = a[2];  m[12] = a[3];
    m[1] = a[4]; m[5] = a[5]; m[9]  = a[6];  m[13] = a[7];
    m[2] = a[8]; m[6] = a[9]; m[10] = a[10]; m[14] = a[11];
    m[3] = 0.0f; m[7] = 0.0f; m[11] = 0.0f;  m[15] = 1.0f;
}

static int pfx_sim_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_PFX_SIM"); on = (e && e[0] == '0') ? 0 : 1; }
    return on;
}

static long g_pfx_drawn;

static void pfx_draw_particles(const AOBModel *pm, PfxSys *S)   /* FUN_8c0cb494, Art 0 */
{
    const PfxPrep *q = &S->q;
    if (!S->active || !S->spawned || S->alive <= 0) return;
    float fade = 1.0f;
    if (q->fade) {
        int x = S->frame - q->emit - q->life + q->fade;
        if (x > 0) fade = 1.0f - (float)x / (float)q->fade;
    }
    float mv[16];
    glGetFloatv(GL_MODELVIEW_MATRIX, mv);
    AOBModel *m = (AOBModel *)pm;
    uint8_t keep = m->model_alpha;
    if (particle_fx_tracing()) {
        static int said = 0;
        const PfxP *h = &S->p[S->head];
        if (++said % 400 == 1)
            fprintf(stderr, "[pfx]   '%s' Bild %d: %d leben, juengstes bei (%.0f, %.0f, %.0f) "
                            "Alter %d Groesse %.2f Alpha %.2f Ausblende %.2f\n",
                    S->e->sprite, S->frame, S->alive, (double)h->pos[0], (double)h->pos[1],
                    (double)h->pos[2], h->age, (double)h->size, (double)h->alpha, (double)fade);
    }
    int i = S->tail;
    for (;;) {
        const PfxP *p = &S->p[i];
        int a = (int)(p->alpha * fade * 255.0f);
        if (a > 255) a = 255;
        if (a > 0 && p->size > 0.0f && q->is3d) {
            /* (899) Zeichenart 1 (0x8c0cb6ea..): FUN_8c0ccc72 baut aus
             * (p+0x38, +0x3c, +0x40) und der Groesse die Matrix
             * (Ry(a1) Rx(a0) Rz(a2))^T * s -- per FPU-Emulation gegen alle
             * sechs Reihenfolgen bestimmt --, FUN_8c011130 setzt den WELTort,
             * FUN_8c0112c0 verrechnet mit der Kamera. Keine Billboarddrehung. */
            float s = p->size, a0 = p->rot[0], a1 = p->rot[1], a2 = p->rot[2];
            float cx = cosf(a0), sx = sinf(a0), cy = cosf(a1), sy = sinf(a1), cz = cosf(a2), sz = sinf(a2);
            float Ry[3][3] = {{cy,0,sy},{0,1,0},{-sy,0,cy}}, Rx[3][3] = {{1,0,0},{0,cx,-sx},{0,sx,cx}};
            float Rz[3][3] = {{cz,-sz,0},{sz,cz,0},{0,0,1}}, T1[3][3], T2[3][3];
            for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) {
                T1[r][c] = 0.0f; for (int k = 0; k < 3; k++) T1[r][c] += Ry[r][k] * Rx[k][c]; }
            for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) {
                T2[r][c] = 0.0f; for (int k = 0; k < 3; k++) T2[r][c] += T1[r][k] * Rz[k][c]; }
            float m3[12], m4[16];
            for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) m3[r*4 + c] = T2[c][r] * s;
            m3[3] = p->pos[0]; m3[7] = p->pos[1]; m3[11] = p->pos[2];
            pfx_to4x4(m3, m4);
            m->model_alpha = (uint8_t)a;
            pfx_texa_frame(pm, (PfxP *)p);
            aob_render_with_matrix(pm, m4);
            g_pfx_drawn++;
        } else if (a > 0 && p->size > 0.0f) {
            float s = p->size, mat[16];
            /* z gespiegelt (das Quad liegt in xy, z ist geometrisch egal):
             * das kehrt NUR das Vorzeichen der Determinante, nach dem
             * aob_cull_for_matrix() die Streifenkeulung waehlt. Mit der
             * Kameradrehung allein warf die Keulung jedes Partikel weg
             * (gemessen: unsichtbar, mit HH_STRIPCULL=0 da); eine x-Spiegelung
             * aenderte nichts, weil sie Wicklung UND Keulungsmodus kehrt. */
            /* (898) Zeichenart Bit 1 (0x8c0cb8f0..): die Ecken in ihrer
             * Ebene um p+0x40 rollen, x' = x*c - y*s, y' = x*s + y*c. Bei
             * P+0x40 ist der Winkel die Bewegungsrichtung in Kamerasicht,
             * atan2(-vx, vy) (0x8c0cc470.., Sonderfaelle +-pi/2, pi, 0). */
            float roll = p->rot[2];
            if (q->align) {
                float vx = mv[0]*p->vel[0] + mv[4]*p->vel[1] + mv[8]*p->vel[2];
                float vy = mv[1]*p->vel[0] + mv[5]*p->vel[1] + mv[9]*p->vel[2];
                roll = (vx != 0.0f || vy != 0.0f) ? atan2f(-vx, vy) : 0.0f;
            }
            float c = q->rot_any ? cosf(roll) : 1.0f, sn = q->rot_any ? sinf(roll) : 0.0f;
            float rx[3] = { mv[0], mv[4], mv[8] }, uy[3] = { mv[1], mv[5], mv[9] };
            mat[0] = (c*rx[0] + sn*uy[0])*s; mat[1] = (c*rx[1] + sn*uy[1])*s; mat[2] = (c*rx[2] + sn*uy[2])*s;
            mat[4] = (c*uy[0] - sn*rx[0])*s; mat[5] = (c*uy[1] - sn*rx[1])*s; mat[6] = (c*uy[2] - sn*rx[2])*s;
            mat[8] = -mv[2]*s; mat[9] = -mv[6]*s; mat[10] = -mv[10]*s;
            mat[3] = mat[7] = mat[11] = 0.0f;
            mat[12] = p->pos[0]; mat[13] = p->pos[1]; mat[14] = p->pos[2]; mat[15] = 1.0f;
            m->model_alpha = (uint8_t)a;
            pfx_texa_frame(pm, (PfxP *)p);
            aob_render_with_matrix(pm, mat);
            g_pfx_drawn++;
        }
        if (i == S->head) break;
        if (++i == q->count) i = 0;
    }
    m->model_alpha = keep;
    aob_texa_force_pos(-1);
}

int particle_fx_draw(const GameObject *owner, const AobEmitter *e)
{
    if (!particle_fx_enabled() || !owner || !e) return 0;
    const AOBModel *pm = particle_fx_model(e->sprite);
    if (!pm) return 0;

    float ow[12], world[12];
    owner_matrix(owner, ow);

    /* (764) KORREKTUR zu (763). Dort stand der 3DTM-Zweig zuerst und der
     * Objektursprung als Rueckfall -- gemessen ueber alle 1993 Emitter des
     * Korpus traegt aber **kein einziger** ein 3DTM; 1990 tragen ein NODE.
     * Der 3DTM-Zweig war toter Code, und der Rueckfall hat jeden Emitter
     * eines Objekts auf denselben Punkt gelegt. Siehe particle_fx.h. */
    const char *woher;
    const AOBModel *om = owner->aob_model;
    /* (1225) NODE ist ein KNOCHENPLATZ: FUN_8c0cd668/FUN_8c0cd9de fuellen
     * besitzer+0x184 in TREE-Reihenfolge (Eintrag k = TREE-Kind k, Matrix
     * model[0x14] + k*48, Kinderzahl model[0x10] + k*2) -- dieselbe Reihe,
     * die die Kollisionshuellen lesen (1111, hull_world.c). Hier stand der
     * Knotenindex; korpusweit loesen 1734 von 1993 Emittern verschieden auf,
     * Platz 0 (der Wurzelknochen) war ganz ausgeschlossen.
     * HH_PFX_NODE_SLOT=0 = alte Lesart. */
    static int slot_rd = -1;
    if (slot_rd < 0) { const char *se = getenv("HH_PFX_NODE_SLOT"); slot_rd = !(se && se[0] == '0'); }
    int enode = -1;
    if (om && slot_rd) {
        if (e->node >= 0 && e->node < AOB_MAX_BONE_SLOTS) enode = om->slot_to_node[e->node];
    } else if (om && e->node > 0) enode = e->node;
    if (enode >= 0 && om && enode < om->node_count) {
        /* Zwei Fehlversuche stehen in particle_fx.h: erst `world_matrix`
         * NOCHMALS mit der Objektmatrix multipliziert (doppelte Lage), dann
         * `world_matrix` allein (nie gefuellt -- reine Modellkoordinaten).
         * Richtig ist: die lokale Kette selbst bilden, dann das Objekt. */
        float nl[12];
        node_local_chain(om, enode, nl);
        if (e->have_matrix) {   /* (1223) ROM: emitter 3DTM (x) node (FUN_8c0cae12 0x8c0caeba) */
            float en[12];
            mul_3x4_local(en, e->matrix, nl);
            mul_3x4_local(world, en, ow);
            woher = "3DTM x Knoten";
        } else {
            mul_3x4_local(world, nl, ow);
            woher = "Knoten";
        }
    } else if (e->have_matrix) {
        mul_3x4_local(world, e->matrix, ow);
        woher = "3DTM";
    } else {
        memcpy(world, ow, sizeof world);
        woher = "Objektursprung";
    }

    if (particle_fx_tracing()) {
        static int said = 0;
        if (++said <= 6)
            fprintf(stderr, "[pfx] '%s' NODE %d: Objekt bei (%.0f, %.0f, %.0f), "
                            "Knoten lokal (%.0f, %.0f, %.0f) -> Welt (%.0f, %.0f, %.0f) [%s]\n",
                    e->sprite, e->node,
                    (double)ow[3], (double)ow[7], (double)ow[11],
                    (double)(enode >= 0 ? om->nodes[enode].local_matrix[3] : 0),
                    (double)(enode >= 0 ? om->nodes[enode].local_matrix[7] : 0),
                    (double)(enode >= 0 ? om->nodes[enode].local_matrix[11] : 0),
                    (double)world[3], (double)world[7], (double)world[11], woher);
        if (said <= 6)
            fprintf(stderr, "[pfx]   Ausstossdauer %ld Bilder, Lebensdauer %ld, "
                            "Anzahl %ld\n",
                    (long)(int32_t)e->params[PPAR_EMIT_FRAMES],
                    (long)(int32_t)e->params[PPAR_LIFE_FRAMES],
                    (long)(int32_t)e->params[0x88 / 4]);
    }
    if (particle_fx_tracing()) {   /* (896) Bauplanwoerter, die Ausstoss/Takt lesen */
        static const char *seen[16]; static int nseen = 0;
        int known = 0;
        for (int i = 0; i < nseen; i++) if (seen[i] == e->sprite) known = 1;
        if (!known && nseen < 16) {
            seen[nseen++] = e->sprite;
            static const int off[] = { 0x7c, 0x80, 0x88, 0x8c, 0x90, 0x94, 0x98, 0x9c, 0xa0,
                                       0xa4, 0xa8, 0xac, 0xb8, 0xc8, 0xcc, 0xd0, 0xe4, 0x124 };
            fprintf(stderr, "[pfx] PPAR '%s' art=%u:", e->sprite, (e->params[0] >> 8) & 0xff);
            for (unsigned i = 0; i < sizeof off / sizeof off[0]; i++) {
                uint32_t u = e->params[off[i] / 4];
                float f; memcpy(&f, &u, 4);
                int ex = (int)((u >> 23) & 0xff);
                if (u && ex > 100 && ex < 160) fprintf(stderr, " %x=%g", off[i], f);
                else fprintf(stderr, " %x=#%d", off[i], (int)u);
            }
            fprintf(stderr, "\n");
        }
    }
    if (pfx_sim_on()) {                                   /* (897) */
        uint32_t now = pfx_now();
        /* (899) P+4 = 1, wenn das erste Teilobjekt des POBJ KEIN 2DOB traegt
         * (FUN_8c0bade4 Fall 10 setzt Byte 1; FUN_8c0e3068 0x8c0e32ac..). */
        int is3d = !(pm->vertex_count > 0 && pm->vert_2d[0]);
        PfxSys *S = pfx_sys(owner, e, now, is3d);
        /* (900) FUN_8c0cace2: ist der Emitter noch aktiv (auslaufend nach
         * FUN_8c0cada8), wird nur der Ausstoss fortgesetzt (+0x54 = 0,
         * +0x1c = 1); ist er aus (alle Partikel eingesammelt), ganz neu. */
        if (S->orphan) {
            S->orphan = 0;
            if (S->active) { S->frame = 0; S->emitting = 1; }
        }
        if (!S->active) {
            const GameObject *o2 = S->owner; const AobEmitter *e2 = S->e;
            memset(S, 0, sizeof *S);
            S->owner = o2; S->e = e2;
            pfx_prep(e, &S->q, is3d);
            S->active = 1; S->emitting = 1;
            S->head = S->q.count - 1;
            S->acc = 1.0f - S->q.rate * 0.5f;
            S->last = now;
        }
        memcpy(S->W, world, sizeof S->W);
        S->pm = pm;
        int n = (int)(now - S->last);
        if (n > 4) n = 4;                     /* Sprung (Pause, Ladezeit) nicht nachholen */
        for (int t = 0; t < n; t++) pfx_tick(S, world);
        S->last = now;
        pfx_draw_particles(pm, S);
        static int said = 0;
        if (particle_fx_tracing() && ++said % 600 == 0)
            fprintf(stderr, "[pfx] %ld Partikel gezeichnet\n", g_pfx_drawn);
    } else {
        /* (897) Der alte Weg -- mit der Matrix in der Form, die
         * aob_render_with_matrix() wirklich liest (vorher: 3x4 uebergeben,
         * Translation aus m[12..14] HINTER dem Feld gelesen). */
        float m4[16];
        pfx_to4x4(world, m4);
        aob_render_with_matrix(pm, m4);
    }
    /* Ohne diesen Zaehler waere "die Emitter werden gezeichnet" nur die
     * Behauptung des Aufrufers; mit ihm hat der Kontrollarm HH_PARTICLE_FX=0
     * eine Zahl, gegen die er sich messen laesst. */
    if (++g_draws % 600 == 0)
        fprintf(stderr, "[pfx] %ld Zeichnungen, %d Modelle geladen, %d fehlend\n",
                g_draws, particle_fx_loaded(), g_missing);
    return 1;
}

/* HH_PARTICLE_FX_TEST=1: die Abschaltregel mit Werten AUS DEM KORPUS
 * nachrechnen. Noetig, weil die vier in S05_LAB gestarteten Emitter alle die
 * getippte Unendlichkeit 99999 tragen -- der lebende Pfad loest dort also nie
 * aus, und "es faellt nichts aus" waere kein Beleg fuer "die Regel stimmt". */
void particle_fx_selftest(void)
{
    static int done = 0;
    const char *env = getenv("HH_PARTICLE_FX_TEST");
    if (done || !env || env[0] == '0') return;
    done = 1;

    AobEmitter e;
    memset(&e, 0, sizeof e);
    e.params_set[PPAR_EMIT_FRAMES] = 1;
    e.params_set[PPAR_LIFE_FRAMES] = 1;

    /* S05_LABs eigene Werte: Ausstoss 3, Leben 18 -> aus ab Bild 21. */
    e.params[PPAR_EMIT_FRAMES] = 3;
    e.params[PPAR_LIFE_FRAMES] = 18;
    int a20 = particle_fx_expired(&e, 20), a21 = particle_fx_expired(&e, 21);
    fprintf(stderr, "[pfx-test] Ausstoss 3 + Leben 18: Bild 20 -> %d (erwartet 0), "
                    "Bild 21 -> %d (erwartet 1) -- %s\n",
            a20, a21, (!a20 && a21) ? "ok" : "FALSCH");

    /* Die getippte "Unendlichkeit" ist KEINE. Der erste Anlauf dieses Tests
     * hat 99999 gegen Bild 1000000 geprueft und "erwartet 0" behauptet -- der
     * Test war falsch, nicht die Regel: 99999 Bilder sind bei 30 Hz 55
     * Minuten, und danach geht der Emitter aus, auf der DC genauso. Geprueft
     * wird deshalb, was die Zahl WIRKLICH sagt: innerhalb einer halben Stunde
     * Spielzeit passiert nichts. */
    e.params[PPAR_EMIT_FRAMES] = 99999;
    int halfhour = particle_fx_expired(&e, 54000);      /* 30 min bei 30 Hz */
    int later    = particle_fx_expired(&e, 100020);     /* 99999 + 18 + 3 */
    fprintf(stderr, "[pfx-test] Ausstoss 99999 (= 55 min): Bild 54000 -> %d "
                    "(erwartet 0), Bild 100020 -> %d (erwartet 1) -- %s\n",
            halfhour, later, (!halfhour && later) ? "ok" : "FALSCH");

    /* Ohne Bauplanwerte niemals abschalten -- sonst verschwaende ein Emitter,
     * dessen PPAR der Parser nicht gefuellt hat, sofort. */
    memset(&e, 0, sizeof e);
    int none = particle_fx_expired(&e, 1000000);
    fprintf(stderr, "[pfx-test] ohne PPAR: %d (erwartet 0) -- %s\n",
            none, none ? "FALSCH" : "ok");
}


/* (900) FUN_8c0cada8 -- den Emitter abschalten, nicht loeschen:
 *   P+0x120 == 0:  +0x54 = P+0x7c          (kein Ausstoss mehr)
 *   sonst:         +0x54 = max(+0x54, P+0x7c + P+0x80 - P+0x120)
 *                  (hinein in das Ausblendfenster)
 * Die Partikel leben danach aus; particle_fx_draw_orphans() zeichnet sie,
 * bis FUN_8c0cbc2e den Emitter abschaltet. */
void particle_fx_stop(const GameObject *owner, const AobEmitter *e)
{
    if (!pfx_sim_on()) return;
    for (int i = 0; i < PFX_MAXSYS; i++) {
        PfxSys *S = &g_sys[i];
        if (S->owner != owner || S->e != e || !S->active) continue;
        const PfxPrep *q = &S->q;
        if (!q->fade) S->frame = q->emit;
        else {
            int f = q->emit + q->life - q->fade;
            if (S->frame < f) S->frame = f;
        }
        S->orphan = 1;
        return;
    }
}

/* (2007) FUN_8c0cace2, on every start: idle (+0x14 == 0) = all anew (the draw
 * sets it up); still alive but done emitting (+0x1c == 0) = emit again from
 * frame 0; emitting = nothing.  The port ignored a start while the emitter
 * ran and let a finished one fall to its old end state at once, so a
 * burnout gave one puff and no smoke.  HH_PFX_RESTART_OLD=1 = alt. */
void particle_fx_start(const GameObject *owner, const AobEmitter *e)
{
    static int old = -1;
    if (old < 0) { const char *v = getenv("HH_PFX_RESTART_OLD"); old = v && v[0] == '1'; }
    if (old || !pfx_sim_on()) return;
    for (int i = 0; i < PFX_MAXSYS; i++) {
        PfxSys *S = &g_sys[i];
        if (S->owner != owner || S->e != e) continue;
        if (!S->active) memset(S, 0, sizeof *S);
        else if (!S->emitting) { S->frame = 0; S->emitting = 1; S->orphan = 0; }
        return;
    }
}

int particle_fx_finished(const GameObject *owner, const AobEmitter *e)
{
    for (int i = 0; i < PFX_MAXSYS; i++)
        if (g_sys[i].owner == owner && g_sys[i].e == e) return !g_sys[i].active;
    return 0;
}

int particle_fx_emitting(const GameObject *owner, const AobEmitter *e)   /* (1726) satz+0x1c */
{
    for (int i = 0; i < PFX_MAXSYS; i++)
        if (g_sys[i].owner == owner && g_sys[i].e == e) return g_sys[i].active && g_sys[i].emitting;
    return 1;                                                    /* started, not drawn yet */
}

int particle_fx_sim_active(void) { return particle_fx_enabled() && pfx_sim_on(); }

void particle_fx_draw_orphans(void)
{
    if (!particle_fx_sim_active()) return;
    uint32_t now = pfx_now();
    for (int i = 0; i < PFX_MAXSYS; i++) {
        PfxSys *S = &g_sys[i];
        if (!S->orphan || !S->active || !S->pm) continue;
        int n = (int)(now - S->last);
        if (n > 4) n = 4;
        for (int t = 0; t < n; t++) pfx_tick(S, S->W);
        S->last = now;
        if (S->active) pfx_draw_particles(S->pm, S);
        else S->orphan = 0;
    }
}

/* (904) HH_PFX_TEXA_TEST=1: Rahmenplan an zwei kuenstlichen Bauplaenen
 * (Schleife und Pingpong), Rahmen je Takt ausgedruckt. */
static void pfx_texa_selftest(void)
{
    static int done = 0;
    if (done || !getenv("HH_PFX_TEXA_TEST")) return;
    done = 1;
    for (int pp = 0; pp < 2; pp++) {
        AobEmitter e; memset(&e, 0, sizeof e);
        e.params[0x7c/4] = 10; e.params[0x80/4] = 40; e.params[0x84/4] = 1; e.params[0x88/4] = 1;
        e.params[0xf8/4] = 2; e.params[0xfc/4] = 4; e.params[0x100/4] = 2;
        e.params[0x104/4] = 4; e.params[0x108/4] = 2; e.params[0x10c/4] = 4; e.params[0x110/4] = pp;
        PfxPrep q; pfx_prep(&e, &q, 0);
        PfxP p; memset(&p, 0, sizeof p);
        p.tframe = -0.5f * q.t_r1; p.tdir = 1; p.tloops = q.t_loops - 1;
        fprintf(stderr, "[pfx-texa] %s: r1 %.3f r2 %.3f r3 %.3f Grenzen %d/%d Rahmen %d..%d Durchlaeufe %d\n[pfx-texa]  ",
                pp ? "Pingpong" : "Schleife", (double)q.t_r1, (double)q.t_r2, (double)q.t_r3,
                q.t_end1, q.t_end2, q.t_f8, q.t_fc, q.t_loops);
        for (p.age = 0; p.age < 40; p.age++) { pfx_tframe(&q, &p); fprintf(stderr, "%d ", (int)p.tframe); }
        fprintf(stderr, "\n");
    }
}
