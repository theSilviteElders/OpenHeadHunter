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

/* 3x4 zeilenweise, dieselbe Konvention wie ueberall in diesem Port
 * (AGENTS.md): Translation bei m[3]/m[7]/m[11], `v' = v x M`. */
static void mul_3x4_local(float out[12], const float a[12], const float b[12])
{
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++)
            out[r * 4 + c] = a[r * 4 + 0] * b[0 * 4 + c]
                           + a[r * 4 + 1] * b[1 * 4 + c]
                           + a[r * 4 + 2] * b[2 * 4 + c];
        /* Die Translation von `a` geht durch `b` hindurch, nicht umgekehrt --
         * dieselbe Reihenfolge wie `mul_3x4` in object.c und aob_loader.c. */
        out[r * 4 + 3] = a[r * 4 + 0] * b[3]
                       + a[r * 4 + 1] * b[7]
                       + a[r * 4 + 2] * b[11]
                       + a[r * 4 + 3];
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
    if (e->have_matrix) mul_3x4_local(world, e->matrix, ow);
    else                memcpy(world, ow, sizeof world);

    if (particle_fx_tracing()) {
        static int said = 0;
        if (++said <= 6)
            fprintf(stderr, "[pfx] '%s' an (%.0f, %.0f, %.0f)%s\n", e->sprite,
                    (double)world[3], (double)world[7], (double)world[11],
                    e->have_matrix ? "" : " (Emitter ohne 3DTM -- Objektursprung)");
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
