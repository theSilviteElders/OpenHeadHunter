/* object_type.c -- siehe object_type.h. */
#include <stdlib.h>

#include <stdio.h>
#include <string.h>

#include "object_type.h"
#include "object.h"
#include "camera.h"
#include "kamui2.h"
#include <GL/gl.h>

static ObjTypeRecord g_types[OBJTYPE_MAX];

static ObjTypeRecord *slot(int type)
{
    if (type < 0 || type >= OBJTYPE_MAX) return NULL;
    return &g_types[type];
}

int objtype_init_lod_chain(int type, int space, int slots, float threshold)
{
    ObjTypeRecord *t = slot(type);
    if (!t) return 0;
    t->space = space;
    if (slots < 1) slots = 1;
    if (slots > OBJTYPE_LOD_MAX) slots = OBJTYPE_LOD_MAX;
    t->used = 1;
    t->lod_slots = slots;
    t->lod_count = 0;
    memset(t->lod_threshold, 0, sizeof(t->lod_threshold));
    memset(t->lod_name, 0, sizeof(t->lod_name));
    /* Die DC setzt Platz 0 aus dem Typdatensatz selbst und legt die
     * uebergebene Schwelle daneben -- der Typ ist immer seine eigene
     * feinste Stufe. */
    snprintf(t->lod_name[0], sizeof(t->lod_name[0]), "%s", "<Typ selbst>");
    t->lod_threshold[0] = threshold;
    t->lod_count = 1;
    fprintf(stderr, "[objtype] Typ %d: LOD-Kette mit %d Plaetzen, Schwelle "
                    "Stufe 0 = %g\n", type, slots, (double)threshold);
    return 1;
}

int objtype_add_lod_level(int type, int space, const char *name, float threshold)
{
    ObjTypeRecord *t = slot(type);
    if (!t) return -1;
    if (space) t->space = space;
    if (!t->lod_slots) {
        /* Die DC verlaesst sich darauf, dass API[54] vorher lief. Statt
         * ins Leere zu schreiben, wird die Kette hier angelegt und das
         * gemeldet -- ein Skript, das die Reihenfolge verletzt, soll
         * sichtbar sein. */
        fprintf(stderr, "[objtype] Typ %d: LOD-Stufe ohne vorherige Kette -- "
                        "lege %d Plaetze an\n", type, OBJTYPE_LOD_MAX);
        objtype_init_lod_chain(type, space, OBJTYPE_LOD_MAX, 0.0f);
    }
    if (t->lod_count >= t->lod_slots) {
        fprintf(stderr, "[objtype] Typ %d: LOD-Kette voll (%d) -- '%s' faellt "
                        "weg\n", type, t->lod_slots, name ? name : "?");
        return -1;
    }
    int i = t->lod_count++;
    snprintf(t->lod_name[i], sizeof(t->lod_name[0]), "%s", name ? name : "");
    t->lod_threshold[i] = threshold;
    fprintf(stderr, "[objtype] Typ %d: LOD-Stufe %d = '%s' ab %g\n",
            type, i, t->lod_name[i], (double)threshold);
    return i;
}

int objtype_set_ground_shadow(int type, int space,
                              const float bmin[2], const float bmax[2],
                              int nverts, float pad_x, float pad_z,
                              float y, int tint)
{
    ObjTypeRecord *t = slot(type);
    if (!t || !bmin || !bmax) return 0;
    t->used = 1;
    t->space = space;
    t->shadow = 1;
    /* FUN_8c03eefc: der X-Rand geht auf min/max x, der Z-Rand auf min/max z.
     * Die beiden sind NICHT dasselbe Argument -- fr5 gegen fr4. */
    t->shadow_min[0] = bmin[0] - pad_x;
    t->shadow_max[0] = bmax[0] + pad_x;
    t->shadow_min[1] = bmin[1] - pad_z;
    t->shadow_max[1] = bmax[1] + pad_z;
    t->shadow_y      = y;
    t->shadow_tint   = tint;
    t->shadow_verts  = nverts;
    fprintf(stderr, "[objtype] Typ %d: Schatten x[%.1f..%.1f] z[%.1f..%.1f] "
                    "auf y=%.1f, Wurflaenge %d (874), aus %d Vertices "
                    "(Rand x=%.1f z=%.1f)\n",
            type, (double)t->shadow_min[0], (double)t->shadow_max[0],
            (double)t->shadow_min[1], (double)t->shadow_max[1],
            (double)y, tint, nverts, (double)pad_x, (double)pad_z);
    return 1;
}

void objtype_reset_clips(int type, int space)
{
    ObjTypeRecord *t = slot(type);
    if (!t) return;
    if (space) t->space = space;
    t->clip_count = 0;
    t->aad_dir[0] = 0;
}

int objtype_add_clip(int type, int space, const char *dir,
                     const char *name, const char *path)
{
    ObjTypeRecord *t = slot(type);
    if (!t || !name || !name[0]) return 0;
    t->used = 1;
    if (space) t->space = space;
    if (dir && dir[0] && !t->aad_dir[0])
        snprintf(t->aad_dir, sizeof(t->aad_dir), "%s", dir);
    if (t->clip_count >= OBJTYPE_CLIP_MAX) return 0;
    int i = t->clip_count++;
    snprintf(t->clip_name[i], sizeof(t->clip_name[0]), "%s", name);
    snprintf(t->clip_path[i], sizeof(t->clip_path[0]), "%s", path ? path : "");
    return 1;
}

const char *objtype_clip_path(int type, int space, const char *name)
{
    const ObjTypeRecord *t = objtype_get(type, space);
    if (!t) return NULL;
    for (int i = 0; i < t->clip_count; i++) {
        if (!t->clip_path[i][0]) continue;
        if (!name) return t->clip_path[i];
        if (strcasecmp(t->clip_name[i], name) == 0) return t->clip_path[i];
    }
    return NULL;
}

/* Der LETZTE Verzeichnisname eines Archivpfads, z.B. "ENEMIES" aus
 * `HEADHUNTER\\OBJECT\\ENEMIES\\NORMAL_STAND.AOA`.
 *
 * Absichtlich nur der letzte Bestandteil und nicht der ganze Praefix: die
 * Modellpfade kommen aus der Namensregistrierung als
 * `OBJECT\\Enemies\\BaldBiker.AOB`, die Klammerpfade aus dem Archiv als
 * `HEADHUNTER\\OBJECT\\ENEMIES\\...`. Ein Praefixvergleich scheitert daran
 * -- gemessen: er fand gar nichts mehr. */
static void path_leaf_dir(const char *p, char *out, size_t n)
{
    out[0] = 0;
    if (!p) return;
    const char *slash = strrchr(p, '\\');
    if (!slash || slash == p) return;
    const char *prev = slash - 1;
    while (prev > p && *prev != '\\') prev--;
    if (*prev == '\\') prev++;
    size_t len = (size_t)(slash - prev);
    if (len >= n) len = n - 1;
    memcpy(out, prev, len);
    out[len] = 0;
}

const char *objtype_clip_path_near(int type, int space, const char *name,
                                   const char *model_path)
{
    const ObjTypeRecord *t = objtype_get(type, space);
    if (!t) return NULL;
    char want[96], have[96];
    path_leaf_dir(model_path, want, sizeof(want));

    if (want[0]) {
        for (int i = 0; i < t->clip_count; i++) {
            if (!t->clip_path[i][0]) continue;
            if (name && strcasecmp(t->clip_name[i], name) != 0) continue;
            path_leaf_dir(t->clip_path[i], have, sizeof(have));
            if (have[0] && strcasecmp(have, want) == 0)
                return t->clip_path[i];
        }
    }
    /* Kein Treffer im eigenen Verzeichnis: lieber nichts als etwas Fremdes,
     * wenn ein Modellpfad vorlag. Ohne Modellpfad die alte Regel. */
    if (want[0]) return NULL;
    return objtype_clip_path(type, space, name);
}

const char *objtype_find_clip(const char *model_path, const char *name)
{
    char want[96], have[96];
    path_leaf_dir(model_path, want, sizeof(want));
    if (!want[0]) return NULL;

    for (int i = 0; i < OBJTYPE_MAX; i++) {
        const ObjTypeRecord *t = &g_types[i];
        if (!t->used) continue;
        for (int k = 0; k < t->clip_count; k++) {
            if (!t->clip_path[k][0]) continue;
            if (name && strcasecmp(t->clip_name[k], name) != 0) continue;
            path_leaf_dir(t->clip_path[k], have, sizeof(have));
            if (have[0] && strcasecmp(have, want) == 0)
                return t->clip_path[k];
        }
    }
    return NULL;
}

/* (642) Like objtype_find_clip(), but any clip whose NAME contains
 * `needle` (case-insensitive) -- the death animation is "<type>_FALL1" /
 * "_FALLBACK2A" and the type prefix differs per model. */
const char *objtype_find_clip_like(const char *model_path, const char *needle)
{
    char want[96], have[96];
    path_leaf_dir(model_path, want, sizeof(want));
    if (!want[0] || !needle || !*needle) return NULL;

    for (int i = 0; i < OBJTYPE_MAX; i++) {
        const ObjTypeRecord *t = &g_types[i];
        if (!t->used) continue;
        for (int k = 0; k < t->clip_count; k++) {
            if (!t->clip_path[k][0]) continue;
            if (!strcasestr(t->clip_name[k], needle)) continue;
            path_leaf_dir(t->clip_path[k], have, sizeof(have));
            if (have[0] && strcasecmp(have, want) == 0)
                return t->clip_path[k];
        }
    }
    return NULL;
}

/* (936) Play_Other_Anim (Unterziel 0x1e) nennt den Clip per NUMMER:
 * FUN_8c0fb460 legt sie in aiobj+0x11c, und FUN_8c0fc924 liest
 * Satz[obj+0x1e7]->clips[nummer] -- die Reihenfolge des .AAD, in der
 * objtype_add_clip() die Faecher fuellt (ENEMY_NORMAL: 49 SHAKE_SHOULDERS,
 * 51 LOOKAROUND, 41..46 die Ruhegesten). */
/* (937) Die DC haengt das .AAD an G_8c24dab8[typ] (FUN_8c0209a8 r4 = das
 * ZUERST geschobene Argument von API[82]), und das Objekt bekommt denselben
 * Typ (FUN_8c09934a: obj+4 = G_8c24dab8[r4]). Rueckgabe: der Clip im Fach
 * `index` des Typs `type`, NULL wenn der Typ keine Clips hat. */
const char *objtype_type_clip(int type, int index)
{
    const ObjTypeRecord *t = slot(type);
    if (!t || !t->used || index < 0 || index >= t->clip_count) return NULL;
    return t->clip_path[index][0] ? t->clip_path[index] : NULL;
}

const char *objtype_type_clip_name(int type, int index)
{
    const ObjTypeRecord *t = slot(type);
    if (!t || !t->used || index < 0 || index >= t->clip_count) return NULL;
    return t->clip_name[index];
}

int objtype_type_clip_count(int type)
{
    const ObjTypeRecord *t = slot(type);
    return (t && t->used) ? t->clip_count : 0;
}

/* (937) Erst der TYP, dann das Verzeichnis: auf der DC haengt API[82] das
 * .AAD an den Typ, den API[49]/[50] zurueckgab (S27_HQ_3:
 * t = API[49]('Enemies\\','AakeBiker'); API[82](t, ..., 'Enemy_Fat')),
 * und das Objekt traegt diesen Typ (FUN_8c09934a, obj+4). Die Suche ueber
 * das Verzeichnis gab in S27_HQ_3 allen Bikern FAT_* (das erste .AAD im
 * Verzeichnis) und den VR-Gegnern (Modell in OBJECT\Leila, Clips in
 * OBJECT\Enemies) gar nichts. HH_CLIP_BY_TYPE=0 = nur das Verzeichnis. */
static int type_has_clips(int type)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_CLIP_BY_TYPE"); on = !(e && e[0] == '0'); }
    const ObjTypeRecord *t = on ? slot(type) : NULL;
    if (!t || !t->used || type <= 0) return 0;
    for (int k = 0; k < t->clip_count; k++) if (t->clip_path[k][0]) return 1;
    return 0;
}

const char *objtype_find_clip_t(int type, const char *model_path, const char *name)
{
    if (type_has_clips(type)) {
        const ObjTypeRecord *t = slot(type);
        for (int k = 0; k < t->clip_count; k++)
            if (t->clip_path[k][0] && (!name || strcasecmp(t->clip_name[k], name) == 0))
                return t->clip_path[k];
        return NULL;
    }
    return objtype_find_clip(model_path, name);
}

const char *objtype_find_clip_like_t(int type, const char *model_path, const char *needle)
{
    if (type_has_clips(type)) {
        const ObjTypeRecord *t = slot(type);
        if (!needle || !*needle) return NULL;
        for (int k = 0; k < t->clip_count; k++)
            if (t->clip_path[k][0] && strcasestr(t->clip_name[k], needle))
                return t->clip_path[k];
        return NULL;
    }
    return objtype_find_clip_like(model_path, needle);
}

const char *objtype_find_clip_index_t(int type, const char *model_path, int index)
{
    if (type_has_clips(type)) return objtype_type_clip(type, index);
    return objtype_find_clip_index(model_path, index);
}

const char *objtype_find_clip_index(const char *model_path, int index)
{
    char want[96], have[96];
    path_leaf_dir(model_path, want, sizeof(want));
    if (!want[0] || index < 0) return NULL;
    for (int i = 0; i < OBJTYPE_MAX; i++) {
        const ObjTypeRecord *t = &g_types[i];
        if (!t->used || index >= t->clip_count || !t->clip_path[index][0]) continue;
        path_leaf_dir(t->clip_path[index], have, sizeof(have));
        if (have[0] && strcasecmp(have, want) == 0) return t->clip_path[index];
    }
    return NULL;
}

/* (869) API[51] -- FUN_8c0a16b0 ODERt 0x1020 in das Wort jeder Oberflaeche
 * jedes Unterobjekts aller geladenen Varianten des Typs. Der Port fuehrt das
 * Bit am Typ statt an jeder Flaeche: alle Flaechen bekommen es ohnehin. */
int objtype_set_no_shadow(int type, int space)
{
    ObjTypeRecord *t = slot(type);
    if (!t || type <= 0) return 0;
    t->used = 1;
    if (space) t->space = space;
    t->no_modvol = 1;
    return 1;
}

const ObjTypeRecord *objtype_get(int type, int space)
{
    const ObjTypeRecord *t = slot(type);
    if (!t || !t->used) return NULL;
    /* Der Indexraum MUSS stimmen -- siehe object_type.h. */
    if (space && t->space && t->space != space) return NULL;
    return t;
}

int objtype_count(void)
{
    int n = 0;
    for (int i = 0; i < OBJTYPE_MAX; i++) if (g_types[i].used) n++;
    return n;
}

void objtype_reset_all(void) { memset(g_types, 0, sizeof(g_types)); }

void objtype_truncate(int first_type)
{
    if (first_type < 0) first_type = 0;
    for (int i = first_type; i < OBJTYPE_MAX; i++)
        if (g_types[i].used) memset(&g_types[i], 0, sizeof(g_types[i]));
}

void objtype_dump(const char *why)
{
    fprintf(stderr, "[objtype] %s -- %d belegte Typen\n", why ? why : "",
            objtype_count());
    for (int i = 0; i < OBJTYPE_MAX; i++) {
        const ObjTypeRecord *t = &g_types[i];
        if (!t->used) continue;
        if (t->shadow)
            fprintf(stderr, "[objtype]   [%d] Schatten %.1f x %.1f auf y=%.1f, "
                            "Wurflaenge %d (%d Vertices)\n", i,
                    (double)(t->shadow_max[0] - t->shadow_min[0]),
                    (double)(t->shadow_max[1] - t->shadow_min[1]),
                    (double)t->shadow_y, t->shadow_tint, t->shadow_verts);
        if (t->clip_count) {
            int have = 0;
            for (int k = 0; k < t->clip_count; k++) if (t->clip_path[k][0]) have++;
            fprintf(stderr, "[objtype]   [%d] %d Klammern aus '%s', davon %d "
                            "vorhanden (erste: '%s')\n", i, t->clip_count,
                    t->aad_dir, have,
                    objtype_clip_path(i, t->space, NULL) ? "ok" : "-");
        }
        for (int k = 0; k < t->lod_count; k++)
            fprintf(stderr, "[objtype]   [%d] LOD %d '%s' ab %g\n", i, k,
                    t->lod_name[k], (double)t->lod_threshold[k]);
    }
}

/* ------------------------------------------------------------------ */
/* Zeichnen                                                            */
/* ------------------------------------------------------------------ */

static int g_installed = 0;
static int g_drawn = 0;

int ground_shadow_drawn(void) { return g_drawn; }

static void ground_shadow_draw(void)
{
    g_drawn = 0;
    /* (871) Der Quader wird seit (871) als Schattenvolumen geworfen
     * (`shadow_volume_emit`, Netztyp 1). Das flache Viereck hier bleibt nur
     * fuer einen GL-Kontext ohne Stencilpuffer. */
    if (kmyShadowVolumesAvailable()) return;

    float proj[16], view[16];
    if (!camera_get_world_matrices(proj, view)) return;

    ObjectManager *mgr = objman_get_global();
    if (!mgr) return;

    /* Erst zaehlen: ohne einen einzigen Schatten faellt der ganze
     * GL-Zustandswechsel weg. */
    int any = 0;
    for (int i = 0; i < mgr->count && !any; i++) {
        const GameObject *o = objman_get(mgr, i);
        if (!o || !(o->flags & OBJ_FLAG_ACTIVE) || o->type_handle <= 0) continue;
        const ObjTypeRecord *t = objtype_get(o->type_handle, o->type_space);
        if (t && t->shadow) any = 1;
    }
    if (!any) return;

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadMatrixf(proj);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadMatrixf(view);

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_LIGHTING);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);          /* der Schatten schreibt keine Tiefe */
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    /* Ein flaches Viereck auf Bodenhoehe liegt regelmaessig genau IM Boden.
     * Der Versatz haelt es davor, ohne die Hoehe zu faelschen. */
    glEnable(GL_POLYGON_OFFSET_FILL);
    kmyPolygonOffset(-2.0f, -2.0f);

    glBegin(GL_QUADS);
    for (int i = 0; i < mgr->count; i++) {
        const GameObject *o = objman_get(mgr, i);
        if (!o || !(o->flags & OBJ_FLAG_ACTIVE) || o->type_handle <= 0) continue;
        const ObjTypeRecord *t = objtype_get(o->type_handle, o->type_space);
        if (!t || !t->shadow) continue;

        /* Die Huellbox ist MODELLlokal; die Instanz steuert nur ihre
         * Weltposition bei. Eine Drehung wird bewusst NICHT angewandt --
         * FUN_8c03eefc baut das Viereck achsenparallel aus der XZ-Box, und
         * eine Drehung hier waere eine Zutat. */
        /* Berichtigung: `world_matrix` ist nur befuellt, wenn
         * OBJ_FLAG_USE_WORLD_MATRIX gesetzt ist -- so steht es in
         * object.h und so haelt es object.c's Zeichenpfad. Objekte aus
         * `objman_create_from_aob` tragen `pos`/`rot`/`scale` und eine
         * NULL-Matrix; die erste Fassung hier las trotzdem
         * unbedingt aus `world_matrix` und haette jeden solchen Schatten
         * auf (0,0,0) gelegt. Unentdeckt geblieben ist das nur, weil es
         * bis zum Verkehr keine einzige Instanz mit Schatten gab. */
        float ox, oy, oz;
        if (o->flags & OBJ_FLAG_USE_WORLD_MATRIX) {
            ox = o->world_matrix[3];
            oy = o->world_matrix[7];
            oz = o->world_matrix[11];
        } else {
            ox = o->pos[0]; oy = o->pos[1]; oz = o->pos[2];
        }
        float y  = oy + t->shadow_y;

        int a = t->shadow_tint;
        if (a < 0) a = 0; if (a > 255) a = 255;
        glColor4f(0.0f, 0.0f, 0.0f, (float)a / 255.0f);

        glVertex3f(ox + t->shadow_min[0], y, oz + t->shadow_min[1]);
        glVertex3f(ox + t->shadow_max[0], y, oz + t->shadow_min[1]);
        glVertex3f(ox + t->shadow_max[0], y, oz + t->shadow_max[1]);
        glVertex3f(ox + t->shadow_min[0], y, oz + t->shadow_max[1]);
        g_drawn++;
    }
    glEnd();

    glDisable(GL_POLYGON_OFFSET_FILL);
    glDepthMask(GL_TRUE);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
}

void ground_shadow_init(void)
{
    if (g_installed) return;
    kmyAddOverlayHook(ground_shadow_draw);
    g_installed = 1;
}

/* ── API[89]: Klammerplaetze je Art anmelden (todo.md 560) ───────────── */

int objtype_reserve_clip_slots(int type, int space, int kind, int count)
{
    ObjTypeRecord *t = slot(type);
    if (!t || kind < 0 || kind > 2) return 0;
    if (space) t->space = space;
    /* Der DC alloziert `count` Zeiger; eine negative oder absurde Zahl
     * waere dort ein Absturz, hier ein stiller Unsinn. Beides melden. */
    if (count < 0 || count > OBJTYPE_CLIP_MAX * 8) {
        fprintf(stderr, "[objtype] API[89]: Typ %d Art %d -- %d Plaetze "
                "ist keine brauchbare Zahl\n", type, kind, count);
        return 0;
    }
    /* Wie `objtype_init_lod_chain()` und `objtype_add_clip()`: eine
     * Anmeldung MACHT den Satz benutzt. Der DC dereferenziert den
     * Typeintrag ungeprueft -- das Skript behauptet damit, dass es den Typ
     * gibt --, und `objtype_get()` gaebe sonst NULL zurueck, sodass die
     * eben vermerkte Zahl sich nicht wieder lesen liesse. */
    t->used = 1;
    t->clip_slots[kind] = count;
    return 1;
}

void objtype_set_aoa_slot_frames(int type, int s, int frames)
{
    ObjTypeRecord *t = slot(type);
    if (!t || s < 0 || s >= OBJTYPE_CLIP_MAX) return;
    t->used = 1;
    t->aoa_slot_frames[s] = (unsigned short)(frames < 0 ? 0 : frames > 0xffff ? 0xffff : frames);
}

void objtype_set_aoa_slot_path(int type, int s, const char *path)
{
    ObjTypeRecord *t = slot(type);
    if (!t || !path || s < 0 || s >= OBJTYPE_AOA_PATH_SLOTS) return;
    t->used = 1;
    snprintf(t->aoa_slot_path[s], sizeof(t->aoa_slot_path[s]), "%s", path);
}

const char *objtype_aoa_slot_path(int type, int s)
{
    ObjTypeRecord *t = slot(type);
    if (!t || !t->used || s < 0 || s >= OBJTYPE_AOA_PATH_SLOTS || !t->aoa_slot_path[s][0]) return NULL;
    return t->aoa_slot_path[s];
}

int objtype_aoa_slot_frames(int type, int s)
{
    ObjTypeRecord *t = slot(type);
    if (!t || !t->used || s < 0 || s >= OBJTYPE_CLIP_MAX) return 0;
    return t->aoa_slot_frames[s];
}

int objtype_reserved_clip_slots(int type, int space, int kind)
{
    const ObjTypeRecord *t = objtype_get(type, space);
    if (!t || kind < 0 || kind > 2) return 0;
    return t->clip_slots[kind];
}

/* HH_CLIPSLOT_TEST=1 -- die Anmeldung und ihre Grenzen.
 *
 * Der Test prueft ausdruecklich, dass die drei Arten sich NICHT
 * gegenseitig ueberschreiben: sie liegen auf der DC in drei getrennten
 * Feldern (`+0x18`/`+0x40`/`+0x20`), und ein Port, der sie in einen Wert
 * zusammenzoege, saehe bei jedem einzelnen Test noch richtig aus. */
void objtype_clip_slot_selftest(void)
{
    int fail = 0;
    if (!getenv("HH_CLIPSLOT_TEST")) return;

    objtype_reserve_clip_slots(7, OBJTYPE_SPACE_NONE, 0, 12);
    objtype_reserve_clip_slots(7, OBJTYPE_SPACE_NONE, 1, 3);
    objtype_reserve_clip_slots(7, OBJTYPE_SPACE_NONE, 2, 5);
    fprintf(stderr, "[clipslot-test] Typ 7: .AOA %d, .AIA %d, .AMA %d\n",
            objtype_reserved_clip_slots(7, OBJTYPE_SPACE_NONE, 0),
            objtype_reserved_clip_slots(7, OBJTYPE_SPACE_NONE, 1),
            objtype_reserved_clip_slots(7, OBJTYPE_SPACE_NONE, 2));
    if (objtype_reserved_clip_slots(7, OBJTYPE_SPACE_NONE, 0) != 12 ||
        objtype_reserved_clip_slots(7, OBJTYPE_SPACE_NONE, 1) != 3  ||
        objtype_reserved_clip_slots(7, OBJTYPE_SPACE_NONE, 2) != 5) {
        fail++; fprintf(stderr, "[clipslot-test] ABWEICHUNG: die drei Arten "
                "ueberschreiben sich\n");
    }

    /* Grenzen: ungueltige Art und unsinnige Zahl duerfen nichts vermerken. */
    if (objtype_reserve_clip_slots(7, OBJTYPE_SPACE_NONE, 3, 4)) {
        fail++; fprintf(stderr, "[clipslot-test] ABWEICHUNG: Art 3 angenommen\n");
    }
    if (objtype_reserve_clip_slots(7, OBJTYPE_SPACE_NONE, 0, -1)) {
        fail++; fprintf(stderr, "[clipslot-test] ABWEICHUNG: -1 Plaetze angenommen\n");
    }
    fprintf(stderr, "[clipslot-test] nach den Grenzfaellen unveraendert: .AOA %d\n",
            objtype_reserved_clip_slots(7, OBJTYPE_SPACE_NONE, 0));
    if (objtype_reserved_clip_slots(7, OBJTYPE_SPACE_NONE, 0) != 12) {
        fail++; fprintf(stderr, "[clipslot-test] ABWEICHUNG: ein abgelehnter "
                "Aufruf hat den Wert doch veraendert\n");
    }

    /* Ein nie angemeldeter Typ meldet 0, nicht Muell. */
    fprintf(stderr, "[clipslot-test] unangemeldeter Typ 9: %d\n",
            objtype_reserved_clip_slots(9, OBJTYPE_SPACE_NONE, 0));
    if (objtype_reserved_clip_slots(9, OBJTYPE_SPACE_NONE, 0) != 0) {
        fail++; fprintf(stderr, "[clipslot-test] ABWEICHUNG: unangemeldeter Typ\n");
    }

    fprintf(stderr, "[clipslot-test] %s (%d Abweichungen)\n",
            fail ? "FEHLER" : "in Ordnung", fail);
}
