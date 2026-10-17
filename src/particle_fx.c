/* particle_fx.c -- siehe particle_fx.h fuer die Kette und ihre Messung. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "particle_fx.h"
#include "object.h"
#include "asset_index.h"
#include "ahf_manager.h"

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

void particle_fx_reset(void)
{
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
    if (o->flags & OBJ_FLAG_USE_WORLD_MATRIX) { memcpy(m, o->world_matrix, sizeof(float) * 12); return; }
    const float sa = sinf(o->rot[0]), ca = cosf(o->rot[0]);
    const float sb = sinf(o->rot[1]), cb = cosf(o->rot[1]);
    const float sc = sinf(o->rot[2]), cc = cosf(o->rot[2]);
    const float s = o->scale;
    m[0] = (cb*cc) * s;            m[1] = (cb*sc) * s;            m[2]  = (-sb) * s;    m[3]  = o->pos[0];
    m[4] = (sa*sb*cc - ca*sc) * s; m[5] = (sa*sb*sc + ca*cc) * s; m[6]  = (sa*cb) * s;  m[7]  = o->pos[1];
    m[8] = (ca*sb*cc + sa*sc) * s; m[9] = (ca*sb*sc - sa*cc) * s; m[10] = (ca*cb) * s;  m[11] = o->pos[2];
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
    if (e->node > 0 && om && e->node < om->node_count) {
        /* Zwei Fehlversuche stehen in particle_fx.h: erst `world_matrix`
         * NOCHMALS mit der Objektmatrix multipliziert (doppelte Lage), dann
         * `world_matrix` allein (nie gefuellt -- reine Modellkoordinaten).
         * Richtig ist: die lokale Kette selbst bilden, dann das Objekt. */
        float nl[12];
        node_local_chain(om, e->node, nl);
        mul_3x4_local(world, nl, ow);
        woher = "Knoten";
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
                    (double)(om && e->node < om->node_count ? om->nodes[e->node].local_matrix[3] : 0),
                    (double)(om && e->node < om->node_count ? om->nodes[e->node].local_matrix[7] : 0),
                    (double)(om && e->node < om->node_count ? om->nodes[e->node].local_matrix[11] : 0),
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
    aob_render_with_matrix(pm, world);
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
