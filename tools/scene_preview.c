/* scene_preview -- eine ganze LEVELSZENE durch den Spielrenderer zeigen,
 * mit frei setzbarer Kamera.
 *
 * Das Gegenstueck zu `aob_preview`, das dasselbe fuer ein einzelnes Modell
 * tut. Der Anlass steht in todo.md (344)-(358): fuenf Eintraege lang liessen
 * sich Bildschirmfotos der Levelszene nicht deuten, weil die Verfolgerkamera
 * des Spiels in der Decke stand und niemand sie versetzen konnte -- die
 * Levelszene liegt in `game_main.c`, und das ist Arbeitsstand des Nutzers.
 * Dieses Werkzeug umgeht das: es baut die Szene selbst auf, aus denselben
 * Bausteinen (`asw_load_to_global`, `render_bspg_geometry`, `kmRender`), und
 * setzt die Kamera dorthin, wo man etwas sehen will.
 *
 *   ./scene_preview <ARCHIV.AHF> <out.ppm> [Optionen]
 *   ./scene_preview S22_GS.AHF out.ppm   -- ohne Pfad: aus install/ (1670)
 *
 *     --eye X Y Z      Kameraposition       (Vorgabe: aus der Levelgroesse)
 *     --at  X Y Z      Blickziel            (Vorgabe: Levelmitte)
 *     --size W H       Bildgroesse          (Vorgabe 1280 720)
 *     --fov GRAD       vertikaler Bildwinkel(Vorgabe 60)
 *     --look TEIL      auf alle Objekte zielen, deren Name TEIL enthaelt
 *     --look-dist D    Abstand dafuer erzwingen (sonst aus ihrer Huelle)
 *     --top            Draufsicht von oben statt Schraegblick
 *     --entry PFAD     eine bestimmte .ASW statt der ersten
 *
 * Ohne `--eye`/`--at` wird die Huellbox der Kollisionsgeometrie berechnet und
 * die Kamera so gesetzt, dass das ganze Level ins Bild passt. Das ist der
 * Punkt der Uebung: ein Bild, das garantiert etwas zeigt.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "kamui2.h"
#include "camera.h"
#include "../src/asw_loader.h"
#include "../src/ahf_manager.h"
#include "../src/vfs.h"
#include "../src/object.h"
#include "../src/aob_loader.h"
#include "../src/seq_loader.h"
#include "positional_audio.h"
#include "memory.h"

static void level_world_hook(void)
{
    /* (410) Bei `HH_ONLY_SHARED=1` auch die Kollisionsgeometrie weglassen --
     * sonst fuellt sie das Bild und die Frage bleibt unbeantwortet. */
    if (getenv("HH_ONLY_SHARED")) return;
    /* Genau das, was `game_main.c`s Post-Render-Haken fuer die Welt tut. */
    render_bspg_geometry();
}

/* Huellbox ueber die Kollisionsgeometrie -- die einzige Weltgeometrie, die
 * nach `asw_load_to_global()` garantiert in Weltkoordinaten vorliegt. */
static int level_bounds(float lo[3], float hi[3])
{
    int any = 0;
    for (int p = 0; p < g_bspg.coll_poly_count; p++) {
        const BspgCollPoly *cp = &g_bspg.coll_polys[p];
        for (int s = 0; s < cp->n_sub_polys; s++) {
            const BspgSubPoly *sp = &cp->sub_polys[s];
            for (int v = 0; v < sp->vert_count; v++) {
                const float *q = &sp->verts[v * 3];
                if (!any) { for (int k=0;k<3;k++) lo[k]=hi[k]=q[k]; any = 1; }
                else for (int k=0;k<3;k++) {
                    if (q[k] < lo[k]) lo[k] = q[k];
                    if (q[k] > hi[k]) hi[k] = q[k];
                }
            }
        }
    }
    return any;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr,
            "Aufruf: %s <ARCHIV.AHF> <out.ppm> [--eye X Y Z] [--at X Y Z]\n"
            "        [--size W H] [--fov GRAD] [--top] [--entry PFAD]\n", argv[0]);
        return 1;
    }
    const char *ahf   = argv[1];
    const char *out   = argv[2];
    const char *entry = NULL;
    int   W = 1280, H = 720, top = 0, only_alpha = 0;
    const char *seq_probe = NULL;
    float fov = 60.0f;
    float eye[3], at[3];
    int   have_eye = 0, have_at = 0;
    const char *look = NULL;      /* --look <Namensteil> */
    float look_dist = 0.0f;       /* --look-dist <Einheiten> */

    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--eye") && i + 3 < argc) {
            for (int k=0;k<3;k++) eye[k] = strtof(argv[i+1+k], NULL);
            have_eye = 1; i += 3;
        } else if (!strcmp(argv[i], "--at") && i + 3 < argc) {
            for (int k=0;k<3;k++) at[k] = strtof(argv[i+1+k], NULL);
            have_at = 1; i += 3;
        } else if (!strcmp(argv[i], "--size") && i + 2 < argc) {
            W = atoi(argv[i+1]); H = atoi(argv[i+2]); i += 2;
        } else if (!strcmp(argv[i], "--fov") && i + 1 < argc) {
            fov = strtof(argv[++i], NULL);
        } else if (!strcmp(argv[i], "--entry") && i + 1 < argc) {
            entry = argv[++i];
        } else if (!strcmp(argv[i], "--seq") && i + 1 < argc) {
            seq_probe = argv[++i];
        } else if (!strcmp(argv[i], "--only-alpha")) {
            only_alpha = 1;
        } else if (!strcmp(argv[i], "--look") && i + 1 < argc) {
            look = argv[++i];
        } else if (!strcmp(argv[i], "--look-dist") && i + 1 < argc) {
            look_dist = strtof(argv[++i], NULL);
        } else if (!strcmp(argv[i], "--top")) {
            top = 1;
        } else {
            fprintf(stderr, "unbekannte Option: %s\n", argv[i]);
            return 1;
        }
    }

    /* Der Blockallokator zuerst -- `asw_load()` legt je Objekt einen Satz
     * darueber an, und ohne Pool stuerzt `mem_alloc()` ab. `game_init.c`
     * gibt ihm 4 MB; dasselbe hier, sonst passt ein grosses Level nicht. */
    static uint8_t sys_work[16 * 1024 * 1024];
    mem_init(sys_work, (int)sizeof(sys_work));

    /* (1670) Ein blosser Archivname ("S22_GS.AHF") kommt aus der Installation
     * (install/archives/cdN/*.lst); ein Pfad mit '/' wie bisher direkt. */
    if (!strchr(ahf, '/')) vfs_want();

    kmySetInitialWindowSize(W, H);
    if (kmyInitializeDriver() != 0) {
        fprintf(stderr, "kmyInitializeDriver fehlgeschlagen\n"); return 1;
    }

    if (!game_ahf_load(ahf)) {
        fprintf(stderr, "Archiv nicht ladbar: %s\n", ahf); return 1;
    }

    /* `--seq <Archiveintrag>`: die Kette aus todo (380) ohne Spiel pruefen --
     * laden, Schritte drucken, abspielen, takten. Das Spiel selbst erreicht
     * `API[514]` nicht, weil die aufrufenden Skripte in Archiven liegen, die
     * keine `.ASW` haben und deshalb nie zur Levelszene werden. */
    if (seq_probe) {
        pos_audio_init();     /* sonst meldet pos_audio_enabled() 0 und der
                               * Emitterpfad waere ungeprueft */
        SeqSound sq;
        if (!seq_load(seq_probe, &sq)) {
            fprintf(stderr, "[seq] NICHT gefunden: %s\n", seq_probe);
            return 1;
        }
        fprintf(stderr, "[seq] %s: %d Schritte, %.1f s, loop_restart=%u\n",
                seq_probe, sq.entry_count, seq_total_seconds(&sq), sq.loop_restart);
        for (int k = 0; k < sq.entry_count; k++)
            fprintf(stderr, "[seq]   %d '%s' %.1fs vol=%.2f loop=%u pitch=%u\n",
                    k, sq.entries[k].sample, sq.entries[k].duration / 10.0f,
                    sq.entries[k].volume, sq.entries[k].sample_loop,
                    sq.entries[k].pitch);
        int ok = seq_play_at(&sq, 0.0f, 0.0f, 0.0f, 500.0f, 1500.0f, 0.5f);
        fprintf(stderr, "[seq] Griff=%#x (Basis %#x)  aktiv=%d  pos_audio=%s\n",
                ok, SEQ_HANDLE_BASE, seq_active_count(),
                pos_audio_enabled() ? "an" : "AUS (kein Ton pruefbar)");

        /* Rundlauf des Griffs: anhalten und nachsehen, ob es wirkt. Dazu die
         * Gegenprobe mit einem FREMDEN Griff -- wenn der auch etwas anhaelt,
         * unterscheidet die Weiche nicht, was sie unterscheiden soll. */
        seq_stop(3);
        fprintf(stderr, "[seq] nach seq_stop(3) (fremder Griff): aktiv=%d\n",
                seq_active_count());
        seq_stop(ok);
        fprintf(stderr, "[seq] nach seq_stop(Griff): aktiv=%d\n",
                seq_active_count());
        /* und noch einmal starten, damit der Takt unten etwas zu tun hat */
        ok = seq_play_at(&sq, 0.0f, 0.0f, 0.0f, 500.0f, 1500.0f, 0.5f);
        fprintf(stderr, "[seq] neu gestartet, Griff=%#x aktiv=%d\n",
                ok, seq_active_count());
        /* In Zehntelschritten durchtakten und die Schrittwechsel zeigen. */
        float t = 0.0f;
        int last = -1;
        while (seq_active_count() > 0 && t < 30.0f) {
            seq_tick(0.1f); t += 0.1f;
            if (seq_active_count() != last) {
                fprintf(stderr, "[seq]   t=%.1fs aktiv=%d\n", t, seq_active_count());
                last = seq_active_count();
            }
        }
        fprintf(stderr, "[seq] Ende nach %.1fs, gestartet insgesamt %d\n",
                t, seq_started_count());
        return 0;
    }


    /* Erste .ASW im Archiv, oder die genannte. `game_main.c` sucht dabei
     * vorwaerts durch die ARCHIVLISTE, wenn keine drin ist -- hier nicht:
     * ein Werkzeug soll tun, was auf der Kommandozeile steht (todo (355)). */
    const char *path = entry;
    if (!path) {
        int ec = game_ahf_entry_count();
        for (int i = 0; i < ec && !path; i++) {
            const char *p = game_ahf_entry_path(i);
            if (!p) continue;
            size_t len = strlen(p);
            if (len > 4 && !strcasecmp(p + len - 4, ".ASW")) path = p;
        }
    }
    if (!path) { fprintf(stderr, "keine .ASW in %s\n", ahf); return 1; }

    int n = asw_load_to_global(path);
    fprintf(stderr, "[scene] %s -> %d Objekte\n", path, n);

    float lo[3], hi[3];
    if (!level_bounds(lo, hi)) {
        fprintf(stderr, "[scene] keine Kollisionsgeometrie -- "
                        "ohne --eye/--at kein sinnvoller Blick\n");
        for (int k=0;k<3;k++) { lo[k] = -1000.0f; hi[k] = 1000.0f; }
    }
    fprintf(stderr, "[scene] Huellbox x[%.0f..%.0f] y[%.0f..%.0f] z[%.0f..%.0f]\n",
            lo[0], hi[0], lo[1], hi[1], lo[2], hi[2]);

    /* Nicht die rohe Huellbox rahmen. Sie wird von wenigen weit entfernten
     * Polygonen bestimmt -- in BEACHAREA reicht x bis 132948, waehrend das
     * Level selbst um den Ursprung liegt --, und das Ergebnis war ein
     * fingernagelgrosses Level in der Bildmitte. Stattdessen der Schwerpunkt
     * aller Kollisionsvertices und der doppelte MITTLERE Abstand davon: das
     * ignoriert Ausreisser, ohne sie wegzudefinieren. */
    float mid[3] = {0,0,0}, ext = 0.0f;
    {
        double sum[3] = {0,0,0}; long n2 = 0;
        for (int p2 = 0; p2 < g_bspg.coll_poly_count; p2++)
            for (int s2 = 0; s2 < g_bspg.coll_polys[p2].n_sub_polys; s2++) {
                const BspgSubPoly *sp = &g_bspg.coll_polys[p2].sub_polys[s2];
                for (int v = 0; v < sp->vert_count; v++, n2++)
                    for (int k=0;k<3;k++) sum[k] += sp->verts[v*3+k];
            }
        if (n2 > 0) {
            for (int k=0;k<3;k++) mid[k] = (float)(sum[k] / (double)n2);
            double dsum = 0;
            for (int p2 = 0; p2 < g_bspg.coll_poly_count; p2++)
                for (int s2 = 0; s2 < g_bspg.coll_polys[p2].n_sub_polys; s2++) {
                    const BspgSubPoly *sp = &g_bspg.coll_polys[p2].sub_polys[s2];
                    for (int v = 0; v < sp->vert_count; v++) {
                        double d2 = 0;
                        for (int k=0;k<3;k++) {
                            double d = sp->verts[v*3+k] - mid[k];
                            d2 += d * d;
                        }
                        dsum += sqrt(d2);
                    }
                }
            ext = 2.0f * (float)(dsum / (double)n2);
        } else {
            for (int k=0;k<3;k++) mid[k] = 0.5f * (lo[k] + hi[k]);
            for (int k=0;k<3;k++) { float e = hi[k]-lo[k]; if (e > ext) ext = e; }
        }
    }
    if (ext < 1.0f) ext = 1.0f;
    fprintf(stderr, "[scene] Schwerpunkt (%.0f, %.0f, %.0f), Radius %.0f\n",
            mid[0], mid[1], mid[2], ext);
    /* `--look <Namensteil>`: auf die benannten Objekte zielen statt auf das
     * ganze Level. Anlass steht in todo.md (401) -- dreimal hintereinander
     * wurden Kamerapositionen von Hand aus Diagnoseausgaben zusammengesucht,
     * und einmal davon daneben (der Schwerpunkt ALLER Traeger einer
     * Eigenschaft ist nicht dort, wo die interessanten stehen).
     *
     * Treffen mehrere Objekte, wird auf ihren gemeinsamen Schwerpunkt gezielt
     * und der Abstand aus ihrer gemeinsamen Huelle bestimmt -- bei
     * `--look Flash_shelfs` sind das alle fuenf, nicht das erstbeste. Die
     * Trefferzahl wird immer gedruckt, damit ein zu weiter Namensteil
     * auffaellt statt still das Bild zu verschieben. */
    if (look) {
        ObjectManager *m = objman_get_global();
        float llo[3] = {0,0,0}, lhi[3] = {0,0,0}, lsum[3] = {0,0,0};
        int hits = 0;
        const char *first = NULL;
        for (int i = 0; m && i < m->count; i++) {
            GameObject *o = objman_get(m, i);
            if (!o || !o->name[0] || !strcasestr(o->name, look)) continue;
            if (!hits) { first = o->name; for (int k=0;k<3;k++) llo[k]=lhi[k]=o->pos[k]; }
            for (int k = 0; k < 3; k++) {
                if (o->pos[k] < llo[k]) llo[k] = o->pos[k];
                if (o->pos[k] > lhi[k]) lhi[k] = o->pos[k];
                lsum[k] += o->pos[k];
            }
            hits++;
        }
        if (!hits) {
            fprintf(stderr, "[scene] --look '%s': kein Objekt passt\n", look);
            return 1;
        }
        float lext = 1.0f;
        for (int k = 0; k < 3; k++) {
            float e = lhi[k] - llo[k];
            if (e > lext) lext = e;
        }
        for (int k = 0; k < 3; k++) at[k] = lsum[k] / (float)hits;
        have_at = 1;
        fprintf(stderr, "[scene] --look '%s': %d Treffer (erster '%s'), "
                        "Ziel (%.0f, %.0f, %.0f), Huelle %.0f\n",
                look, hits, first, at[0], at[1], at[2], lext);
        if (!have_eye) {
            float d = look_dist > 0.0f
                    ? look_dist
                    : 1.6f * lext / tanf(fov * 0.5f * (float)M_PI / 180.0f);
            if (d < 300.0f) d = 300.0f;
            if (top) { eye[0] = at[0]; eye[1] = at[1] + d; eye[2] = at[2] + 1.0f; }
            else     { eye[0] = at[0] + 0.35f * d; eye[1] = at[1] + 0.35f * d;
                       eye[2] = at[2] + 0.87f * d; }
            have_eye = 1;
        }
    }
    if (!have_at)  { for (int k=0;k<3;k++) at[k] = mid[k]; }
    if (!have_eye) {
        /* So weit weg, dass die groesste Ausdehnung in den Bildwinkel passt,
         * mit etwas Luft. */
        float d = 0.75f * ext / tanf(fov * 0.5f * (float)M_PI / 180.0f);
        if (top) { eye[0] = at[0]; eye[1] = at[1] + d; eye[2] = at[2] + 1.0f; }
        else     { eye[0] = at[0]; eye[1] = at[1] + 0.55f * d; eye[2] = at[2] + d; }
    }
    fprintf(stderr, "[scene] Kamera (%.0f, %.0f, %.0f) -> (%.0f, %.0f, %.0f)\n",
            eye[0], eye[1], eye[2], at[0], at[1], at[2]);

    /* (433) `HH_ASW_LODFILE=tiefe`: die Stufenwahl nach Kameratiefe, mit
     * genau der Kamera, die dieses Bild benutzt. Erst hier moeglich, weil
     * `eye`/`at` vorher nicht feststehen. */
    if (getenv("HH_ASW_LODFILE") && !strcmp(getenv("HH_ASW_LODFILE"), "tiefe")) {
        float fwd[3] = { at[0]-eye[0], at[1]-eye[1], at[2]-eye[2] };
        float L = sqrtf(fwd[0]*fwd[0] + fwd[1]*fwd[1] + fwd[2]*fwd[2]);
        if (L > 0.0f) { fwd[0]/=L; fwd[1]/=L; fwd[2]/=L; }
        int n = asw_lod_select_by_depth(eye, fwd, 0.0f);
        fprintf(stderr, "[scene] LOD nach Tiefe: %d Objekte ausgeblendet "
                        "(Kamera %.0f %.0f %.0f, Blick %.2f %.2f %.2f)\n",
                n, eye[0], eye[1], eye[2], fwd[0], fwd[1], fwd[2]);
    }

    {   /* Was `asw_load()` wirklich hinterlassen hat. In `game_main.c` folgt
         * nach dem Laden noch Arbeit, die hier fehlen koennte -- also erst
         * nachsehen, statt zu vermuten. */
        ObjectManager *m = objman_get_global();
        int act = 0, geo = 0, empty = 0, empty_lit = 0, empty_scr = 0;
        for (int i = 0; m && i < m->count; i++) {
            const GameObject *o = objman_get(m, i);
            if (!o) continue;
            if (o->flags & OBJ_FLAG_ACTIVE) act++;
            if (o->aob_model) geo++;
            /* (405) Modelle ohne Geometrie waren bis dahin gar nicht
             * angehaengt -- `aob_load()` meldete dafuer 0. Was an ihnen
             * haengt, wird hier mitgezaehlt, damit die Aenderung eine Zahl
             * hat und nicht nur eine Absicht. */
            if (o->aob_model && o->aob_model->vertex_count == 0) {
                empty++;
                if (o->aob_model->light_count  > 0) empty_lit++;
                if (o->aob_model->script_count > 0) empty_scr++;
            }
        }
        fprintf(stderr, "[scene] objman: %d Plaetze, %d aktiv, %d mit Modell "
                        "(davon %d ohne Geometrie: %d mit Lichtern, %d mit Skripten)\n",
                m ? m->count : 0, act, geo, empty, empty_lit, empty_scr);
        /* (410) Warum wird ein geteiltes Modell nicht gezeichnet? Die
         * Torbedingungen von `objman_render_all()`/`obj_render()` je Objekt
         * mit `model_shared` durchzaehlen -- und zum Vergleich dieselben
         * Zahlen fuer deren ZIELE. Wenn das Ziel durchkommt und der
         * Verweiser nicht, liegt es an den Flaggen, nicht am Modell. */
        {
            int sh = 0, no_vis = 0, no_act = 0, rm2 = 0, bad_draw = 0, bones = 0, pass = 0;
            for (int i = 0; m && i < m->count; i++) {
                const GameObject *o = objman_get(m, i);
                if (!o || !o->aob_model || !o->model_shared) continue;
                sh++;
                if (!(o->flags & OBJ_FLAG_VISIBLE)) { no_vis++; continue; }
                if (!(o->flags & OBJ_FLAG_ACTIVE))  { no_act++; continue; }
                if (o->render_mode == 2)            { rm2++;    continue; }
                if (o->draw_type != OBJ_DRAW_OPAQUE && o->draw_type != OBJ_DRAW_PUNCHTHROUGH &&
                    o->draw_type != OBJ_DRAW_TRANSPARENT && o->draw_type != OBJ_DRAW_ADDITIVE) {
                    bad_draw++; continue;
                }
                if (o->aob_model->node_count > 0) bones++;
                pass++;
            }
            /* (410) `HH_ONLY_SHARED=1`: alles ausser den geteilten Modellen
             * unsichtbar schalten. Wenn das Bild dann leer ist, wird nichts
             * gezeichnet; wenn etwas erscheint, lag es an der Ueberdeckung. */
            if (getenv("HH_ONLY_SHARED")) {
                int hidden = 0;
                for (int i = 0; m && i < m->count; i++) {
                    GameObject *o = objman_get(m, i);
                    if (!o || o->model_shared) continue;
                    if (o->flags & OBJ_FLAG_VISIBLE) { o->flags &= ~OBJ_FLAG_VISIBLE; hidden++; }
                }
                fprintf(stderr, "[scene] nur geteilte: %d andere Objekte ausgeblendet\n", hidden);
            }
            /* (410) Wo landen die Dreiecke wirklich? Schwerpunkt des Modells
             * durch dieselbe Rechnung schicken, die der Zeichenpfad benutzt:
             * Weltmatrix wenn gesetzt, sonst Position addieren. */
            {
                int shown = 0;
                for (int i = 0; m && i < m->count && shown < 5; i++) {
                    const GameObject *o = objman_get(m, i);
                    if (!o || !o->aob_model || !o->model_shared) continue;
                    const AOBModel *mm = o->aob_model;
                    double c[3] = {0,0,0};
                    for (int q = 0; q < mm->vertex_count; q++) {
                        c[0] += mm->vertices[q].x; c[1] += mm->vertices[q].y; c[2] += mm->vertices[q].z;
                    }
                    if (mm->vertex_count) { c[0]/=mm->vertex_count; c[1]/=mm->vertex_count; c[2]/=mm->vertex_count; }
                    double w[3];
                    int usew = (o->flags & OBJ_FLAG_USE_WORLD_MATRIX) ? 1 : 0;
                    if (usew) {
                        /* (414) WOERTLICH aus `obj_render()` uebernommen statt
                         * aus der Doku abgeleitet. Dort steht fuer den
                         * Weltmatrixfall ausdruecklich
                         *   tx = r[0]*x + r[1]*y + r[2]*z + r[3]
                         * Genau das war mein erster Versuch in (410); der
                         * zweite "korrigierte" ihn anhand von AGENTS.md'
                         * Zeilenvektorregel und machte ihn damit falsch.
                         * Die Regel gilt fuer `mul_3x4`, nicht fuer diesen
                         * Aufruf -- Doku lesen ersetzt nicht, den Aufrufer
                         * zu lesen. */
                        const float *r = o->world_matrix;
                        w[0] = r[0]*c[0] + r[1]*c[1] + r[2]*c[2]  + r[3];
                        w[1] = r[4]*c[0] + r[5]*c[1] + r[6]*c[2]  + r[7];
                        w[2] = r[8]*c[0] + r[9]*c[1] + r[10]*c[2] + r[11];
                    } else {
                        w[0] = c[0] + o->pos[0]; w[1] = c[1] + o->pos[1]; w[2] = c[2] + o->pos[2];
                    }
                    /* Auch die eigene Huellbox -- ein Schwerpunkt sagt nichts
                     * ueber die Groesse, und genau daran sind in (410) drei
                     * Nahaufnahmen gescheitert. */
                    double blo[3]={0,0,0}, bhi[3]={0,0,0};
                    for (int q = 0; q < mm->vertex_count; q++) {
                        double v3[3];
                        float x=mm->vertices[q].x, y=mm->vertices[q].y, z=mm->vertices[q].z;
                        if (usew) {
                            const float *r2 = o->world_matrix;
                            v3[0]=r2[0]*x+r2[1]*y+r2[2]*z+r2[3];
                            v3[1]=r2[4]*x+r2[5]*y+r2[6]*z+r2[7];
                            v3[2]=r2[8]*x+r2[9]*y+r2[10]*z+r2[11];
                        } else { v3[0]=x+o->pos[0]; v3[1]=y+o->pos[1]; v3[2]=z+o->pos[2]; }
                        for (int k=0;k<3;k++) {
                            if (!q) { blo[k]=bhi[k]=v3[k]; }
                            else { if (v3[k]<blo[k]) blo[k]=v3[k]; if (v3[k]>bhi[k]) bhi[k]=v3[k]; }
                        }
                    }
                    fprintf(stderr, "[scene] geteilt '%s': pos %.0f %.0f %.0f, %s -> "
                                    "Mitte %.0f %.0f %.0f, Groesse %.0f x %.0f x %.0f\n",
                            o->name, o->pos[0], o->pos[1], o->pos[2],
                            usew ? "Weltmatrix" : "Position", w[0], w[1], w[2],
                            bhi[0]-blo[0], bhi[1]-blo[1], bhi[2]-blo[2]);
                    shown++;
                }
            }
            /* (414) `obj_render()` zeichnet bei gesetztem
             * OBJ_FLAG_USE_WORLD_MATRIX **nur** OPAQUE und PUNCHTHROUGH --
             * TRANSPARENT und ADDITIVE fallen dort in ein leeres `default:`.
             * Die Torzaehlung oben liess alle vier durch und uebersah das. */
            {
                int wm = 0, wm_drawn = 0, dt[8] = {0};
                for (int i = 0; m && i < m->count; i++) {
                    const GameObject *o = objman_get(m, i);
                    if (!o || !o->aob_model || !o->model_shared) continue;
                    if (!(o->flags & OBJ_FLAG_VISIBLE) || !(o->flags & OBJ_FLAG_ACTIVE)) continue;
                    if (o->render_mode == 2) continue;
                    int t = o->draw_type; if (t >= 0 && t < 8) dt[t]++;
                    if (o->flags & OBJ_FLAG_USE_WORLD_MATRIX) {
                        wm++;
                        if (t == OBJ_DRAW_OPAQUE || t == OBJ_DRAW_PUNCHTHROUGH) wm_drawn++;
                    }
                }
                fprintf(stderr, "[scene] geteilt+zeichenbereit: draw_type");
                for (int t = 0; t < 8; t++) if (dt[t]) fprintf(stderr, " %d=%d", t, dt[t]);
                fprintf(stderr, "; mit Weltmatrix %d, davon von obj_render "
                                "wirklich gezeichnet %d\n", wm, wm_drawn);
            }
            /* Und die Huellbox ueber ALLE Vertices ALLER geteilten Objekte --
             * ein Schwerpunkt kann danebenliegen, eine Huellbox nicht. */
            {
                double lo[3]={0,0,0}, hi[3]={0,0,0}; int any=0;
                for (int i = 0; m && i < m->count; i++) {
                    const GameObject *o = objman_get(m, i);
                    if (!o || !o->aob_model || !o->model_shared) continue;
                    if (!(o->flags & OBJ_FLAG_VISIBLE)) continue;
                    const AOBModel *mm = o->aob_model;
                    const float *r = o->world_matrix;
                    for (int q = 0; q < mm->vertex_count; q++) {
                        float x=mm->vertices[q].x, y=mm->vertices[q].y, z=mm->vertices[q].z;
                        double w2[3];
                        if (o->flags & OBJ_FLAG_USE_WORLD_MATRIX) {
                            w2[0]=r[0]*x+r[1]*y+r[2]*z+r[3];
                            w2[1]=r[4]*x+r[5]*y+r[6]*z+r[7];
                            w2[2]=r[8]*x+r[9]*y+r[10]*z+r[11];
                        } else {
                            w2[0]=x+o->pos[0]; w2[1]=y+o->pos[1]; w2[2]=z+o->pos[2];
                        }
                        for (int k=0;k<3;k++) {
                            if (!any) { lo[k]=hi[k]=w2[k]; }
                            else { if (w2[k]<lo[k]) lo[k]=w2[k]; if (w2[k]>hi[k]) hi[k]=w2[k]; }
                        }
                        any=1;
                    }
                }
                if (any)
                    fprintf(stderr, "[scene] geteilte Geometrie, Huellbox: "
                                    "x[%.0f..%.0f] y[%.0f..%.0f] z[%.0f..%.0f]\n",
                            lo[0],hi[0],lo[1],hi[1],lo[2],hi[2]);
            }
            if (sh)
                fprintf(stderr, "[scene] geteilte Modelle: %d; davon ohne VISIBLE %d, "
                                "ohne ACTIVE %d, render_mode==2 %d, draw_type unbekannt %d, "
                                "mit Knochen %d -- durch alle Tore: %d\n",
                        sh, no_vis, no_act, rm2, bad_draw, bones, pass);
        }
        {
            int parsed = 0, e = 0, el = 0, es = 0;
            aob_load_stats(&parsed, &e, &el, &es);
            fprintf(stderr, "[scene] aob_load: %d geparst, %d ohne Geometrie "
                            "(%d mit Lichtern, %d mit Skripten)\n", parsed, e, el, es);
        }
        /* Hier stand ein Zwangsschalter, der bei JEDEM Objekt
         * OBJ_FLAG_VISIBLE setzte -- ein Ueberbleibsel der Fehlersuche aus
         * (359), als noch nicht klar war, warum nichts gezeichnet wird. Der
         * echte Grund lag in `parse_inline_mesh()` und ist behoben. Die
         * Zeile muss weg: `asw_loader.c` loescht VISIBLE an einer Stelle
         * ABSICHTLICH, und sie wieder zu setzen faelscht das Bild. In
         * BEACHAREA betraf das 99 Objekte, in FACTORYAREA 108. */
        int vis = 0, rm2 = 0, dt[8] = {0}, bones = 0, verts0 = 0;
        for (int i = 0; m && i < m->count; i++) {
            const GameObject *o = objman_get(m, i);
            if (!o || !o->aob_model) continue;
            if (o->flags & OBJ_FLAG_VISIBLE) vis++;
            if (o->render_mode == 2) rm2++;
            if (o->draw_type >= 0 && o->draw_type < 8) dt[o->draw_type]++;
            if (o->aob_model->node_count > 0) bones++;
            if (o->aob_model->vertex_count == 0) verts0++;
        }
        fprintf(stderr, "[scene] mit Modell: %d sichtbar, %d render_mode==2, "
                        "%d mit Knochen, %d ohne Vertices\n",
                vis, rm2, bones, verts0);
        int surf_tot = 0, surf_vis = 0, no_surf = 0;
        for (int i = 0; m && i < m->count; i++) {
            const GameObject *o = objman_get(m, i);
            if (!o || !o->aob_model) continue;
            const AOBModel *am = o->aob_model;
            if (am->surface_count == 0) { no_surf++; continue; }
            surf_tot += am->surface_count;
            for (int k = 0; k < am->surface_count; k++)
                if (am->surf_visible[k]) surf_vis++;
        }
        fprintf(stderr, "[scene] Flaechen: %d gesamt, %d sichtbar, "
                        "%d Modelle ganz ohne Flaeche\n",
                surf_tot, surf_vis, no_surf);

        /* Warum sind so viele Flaechen weiss? Zwei Ursachen sind zu
         * unterscheiden, und `surf_texture`/`surf_vram` trennen sie:
         *   Name leer          -> die Flaeche NENNT gar keine Textur
         *   Name da, vram 0    -> genannt, aber nicht geladen/gebunden
         *   vram != 0          -> gebunden, muesste texturiert sein
         * Zaehlen statt ansehen. */
        int tex_none = 0, tex_unbound = 0, tex_ok = 0;
        char missing[8][64]; int n_missing = 0;
        for (int i = 0; m && i < m->count; i++) {
            const GameObject *o = objman_get(m, i);
            if (!o || !o->aob_model) continue;
            const AOBModel *am = o->aob_model;
            for (int k = 0; k < am->surface_count; k++) {
                const char *nm = am->surf_texture[k];
                if (!nm || !nm[0]) { tex_none++; continue; }
                if (aob_surf_vram_now(am, k) == 0) {
                    tex_unbound++;
                    if (n_missing < 8) {
                        int dup = 0;
                        for (int q = 0; q < n_missing; q++)
                            if (!strcmp(missing[q], nm)) { dup = 1; break; }
                        if (!dup) snprintf(missing[n_missing++], 64, "%s", nm);
                    }
                } else tex_ok++;
            }
        }
        fprintf(stderr, "[scene] Texturen: %d Flaechen ohne Namen, "
                        "%d benannt aber ungebunden, %d gebunden\n",
                tex_none, tex_unbound, tex_ok);
        for (int q = 0; q < n_missing; q++)
            fprintf(stderr, "[scene]   ungebunden z.B. '%s'\n", missing[q]);

        /* Die Sonde meldet gezeichnete Vertices bis y=45597, waehrend die
         * Kollisionsgeometrie nur bis y=4090 reicht -- Faktor 10. Also je
         * Objekt nachsehen, ob die AUSDEHNUNG des Modells oder seine
         * PLATZIERUNG aus dem Rahmen faellt. Das trennt einen Parserfehler
         * von einem Transformationsfehler. */
        float span = hi[1] - lo[1];
        if (span < 1.0f) span = 1.0f;
        int big_model = 0, far_obj = 0;
        float worst_span = 0.0f; const char *worst_name = "";
        for (int i = 0; m && i < m->count; i++) {
            const GameObject *o = objman_get(m, i);
            if (!o || !o->aob_model) continue;
            const AOBModel *am = o->aob_model;
            if (am->vertex_count <= 0) continue;
            float vlo = am->vertices[0].y, vhi = vlo;
            for (int v = 1; v < am->vertex_count; v++) {
                float y = am->vertices[v].y;
                if (y < vlo) vlo = y;
                if (y > vhi) vhi = y;
            }
            float msp = vhi - vlo;
            if (msp > worst_span) { worst_span = msp; worst_name = o->name; }
            if (msp > span) big_model++;
            if (o->pos[1] < lo[1] - span || o->pos[1] > hi[1] + span) far_obj++;
        }
        fprintf(stderr, "[scene] Y-Spanne des Levels %.0f; %d Modelle groesser "
                        "als das ganze Level, %d Objekte weit ausserhalb\n",
                span, big_model, far_obj);
        fprintf(stderr, "[scene] groesste Modell-Y-Spanne %.0f bei '%s'\n",
                worst_span, worst_name);

        /* Weder die Modelle noch die Platzierungen fallen aus dem Rahmen --
         * also die TRANSFORMATION. Je Objekt das transformierte Y berechnen,
         * wie `obj_render()` es tut, und die Ausreisser benennen. */
        int outl = 0;
        for (int i = 0; m && i < m->count; i++) {
            const GameObject *o = objman_get(m, i);
            if (!o || !o->aob_model || o->aob_model->vertex_count <= 0) continue;
            const AOBModel *am = o->aob_model;
            float ylo = 1e30f, yhi = -1e30f;
            for (int v = 0; v < am->vertex_count; v++) {
                float x = am->vertices[v].x, y = am->vertices[v].y, z = am->vertices[v].z;
                float wy;
                if (o->flags & OBJ_FLAG_USE_WORLD_MATRIX)
                    wy = o->world_matrix[4]*x + o->world_matrix[5]*y
                       + o->world_matrix[6]*z + o->world_matrix[7];
                else
                    wy = y * o->scale + o->pos[1];
                if (wy < ylo) ylo = wy;
                if (wy > yhi) yhi = wy;
            }
            if (yhi > hi[1] + span || ylo < lo[1] - span) {
                if (outl < 6)
                    fprintf(stderr, "[scene]   Ausreisser '%s' y[%.0f..%.0f] "
                            "scale=%.3f wm=%d pos.y=%.0f\n",
                            o->name, ylo, yhi, o->scale,
                            (o->flags & OBJ_FLAG_USE_WORLD_MATRIX) ? 1 : 0,
                            o->pos[1]);
                outl++;
            }
        }
        fprintf(stderr, "[scene] %d Objekte ragen nach der Transformation aus "
                        "dem Level heraus\n", outl);

        /* Der Test darueber ist FEHLGEFORMT: er nimmt die lokale Y-Ausdehnung
         * und die Verschiebung, ignoriert aber die DREHUNG. Ein Modell, das in
         * X weit ausladet, wird gedreht hoch. Also der drehungsunabhaengige
         * Wert: der groesste Abstand eines Vertex vom Modellursprung. Er ist
         * eine obere Schranke fuer jede Drehung. */
        float rad_max = 0.0f; const char *rad_name = "";
        double rad_sum = 0; long rad_n = 0;
        for (int i = 0; m && i < m->count; i++) {
            const GameObject *o = objman_get(m, i);
            if (!o || !o->aob_model) continue;
            const AOBModel *am = o->aob_model;
            for (int v = 0; v < am->vertex_count; v++) {
                float x = am->vertices[v].x, y = am->vertices[v].y, z = am->vertices[v].z;
                float r = sqrtf(x*x + y*y + z*z);
                rad_sum += r; rad_n++;
                if (r > rad_max) { rad_max = r; rad_name = o->name; }
            }
        }
        /* Die Rasterplatten aus (360)/(368) benennen. Eine Platte hat eine
         * Signatur: gross in zwei Achsen, fast null in der dritten. Gesucht
         * werden Objekte, deren kleinste Ausdehnung unter 1 % der groessten
         * liegt UND deren groesste ueber 2000 Einheiten misst. Dazu ihre
         * Texturnamen -- die sagen meist mehr als die Geometrie. */
        int plates = 0;
        for (int i = 0; m && i < m->count; i++) {
            const GameObject *o = objman_get(m, i);
            if (!o || !o->aob_model || o->aob_model->vertex_count < 3) continue;
            const AOBModel *am = o->aob_model;
            float bl[3], bh[3];
            for (int k = 0; k < 3; k++) { bl[k] = 1e30f; bh[k] = -1e30f; }
            for (int v = 0; v < am->vertex_count; v++) {
                const float q[3] = { am->vertices[v].x, am->vertices[v].y,
                                     am->vertices[v].z };
                for (int k = 0; k < 3; k++) {
                    if (q[k] < bl[k]) bl[k] = q[k];
                    if (q[k] > bh[k]) bh[k] = q[k];
                }
            }
            float e[3], big = 0.0f, small = 1e30f;
            for (int k = 0; k < 3; k++) {
                e[k] = bh[k] - bl[k];
                if (e[k] > big)   big = e[k];
                if (e[k] < small) small = e[k];
            }
            if (big < 2000.0f) continue;
            if (small > big * 0.01f) continue;
            if (small > 40.0f) continue;   /* Bodenplatten sind ~18 dick, Zaeune ~2 */
            if (plates < 40)
                fprintf(stderr, "[scene]   PLATTE '%s' %.0f x %.0f x %.0f  "
                        "Flaechen=%d Textur='%s' has_alpha=%d vram=%#x\n",
                        o->name, e[0], e[1], e[2], am->surface_count,
                        am->surface_count ? am->surf_texture[0] : "-",
                        am->surface_count ? am->surf_has_alpha[0] : -1,
                        am->surface_count ? am->surf_vram[0] : 0);
            plates++;
        }
        /* Die ALPA-Verteilung, bevor irgendetwas am Zeichnen geaendert wird
         * (todo (369)/(370)). Die Frage ist nicht "gibt es das Feld", sondern
         * "trifft es wenige Objekte und die richtigen". */
        int a_full = 0, a_part = 0, a_unset = 0;
        int shown_a = 0;
        for (int i = 0; m && i < m->count; i++) {
            const GameObject *o = objman_get(m, i);
            if (!o) continue;
            int a = o->asw_alpha;
            if (a == 0)        a_unset++;      /* nie gesetzt -- kein ASW-Objekt */
            else if (a == 255) a_full++;
            else {
                a_part++;
                if (shown_a < 12) {
                    fprintf(stderr, "[scene]   ALPA '%s' = %d  pos(%.0f, %.0f, %.0f)\n",
                            o->name, a, o->pos[0], o->pos[1], o->pos[2]);
                    shown_a++;
                }
            }
        }
        fprintf(stderr, "[scene] ALPA: %d Objekte mit 255 (opak), %d mit einem "
                        "Wert dazwischen, %d nie gesetzt\n",
                a_full, a_part, a_unset);

        /* Traegt die J_spot-Familie ueberhaupt das Billboardflag? (369) hat
         * "2DOB ist nicht die Ursache" damit begruendet, dass der PORT
         * Billboards rechnet -- ohne zu pruefen, ob DIESE Objekte als solche
         * markiert sind. Das ist ein Unterschied. */
        int bb_yes = 0, bb_no = 0, spot_yes = 0, spot_no = 0;
        for (int i = 0; m && i < m->count; i++) {
            const GameObject *o = objman_get(m, i);
            if (!o || !o->aob_model) continue;
            int bb = (o->flags & OBJ_FLAG_BILLBOARD) ? 1 : 0;
            if (bb) bb_yes++; else bb_no++;
            if (strstr(o->name, "J_spot") || strstr(o->name, "j_spot")) {
                if (bb) spot_yes++; else spot_no++;
            }
        }
        fprintf(stderr, "[scene] Billboards: %d markiert, %d nicht.  "
                        "davon J_spot: %d markiert, %d NICHT\n",
                bb_yes, bb_no, spot_yes, spot_no);
        /* Sind die PLATTEN die markierten oder die unmarkierten? Das
         * entscheidet, ob 49 Objekte ihr Flag verloren haben oder ob die
         * Familie aus zwei verschiedenen Dingen besteht. */
        int shown_s = 0;
        for (int i = 0; m && i < m->count && shown_s < 8; i++) {
            const GameObject *o = objman_get(m, i);
            if (!o || !o->aob_model || o->aob_model->vertex_count < 3) continue;
            if (!strstr(o->name, "J_spot")) continue;
            const AOBModel *am = o->aob_model;
            float bl[3], bh[3];
            for (int k = 0; k < 3; k++) { bl[k] = 1e30f; bh[k] = -1e30f; }
            for (int v = 0; v < am->vertex_count; v++) {
                const float q[3] = { am->vertices[v].x, am->vertices[v].y, am->vertices[v].z };
                for (int k = 0; k < 3; k++) {
                    if (q[k] < bl[k]) bl[k] = q[k];
                    if (q[k] > bh[k]) bh[k] = q[k];
                }
            }
            fprintf(stderr, "[scene]   J_spot '%s' %.0f x %.0f x %.0f  vc=%d  bb=%s\n",
                    o->name, bh[0]-bl[0], bh[1]-bl[1], bh[2]-bl[2],
                    am->vertex_count,
                    (o->flags & OBJ_FLAG_BILLBOARD) ? "JA" : "nein");
            shown_s++;
        }

        fprintf(stderr, "[scene] %d plattenfoermige Objekte "
                        "(>2000 lang, <1%% dick)\n", plates);

        fprintf(stderr, "[scene] Vertexradius: groesster %.0f bei '%s', "
                        "mittlerer %.0f ueber %ld Vertices\n",
                rad_max, rad_name, rad_n ? rad_sum / (double)rad_n : 0.0, rad_n);

        /* Ein Modell mit Vertexradius 123336 in einem Level von +-115000
         * liegt in WELTkoordinaten, nicht in Modellkoordinaten. Ob das ein
         * Fehler ist, entscheidet die Objektposition: ist sie 0, wird das
         * Modell richtig gezeichnet; ist sie es nicht, wird es ZWEIMAL
         * verschoben. Also die groessten Faelle mit ihrer Position drucken. */
        int shown2 = 0;
        for (int i = 0; m && i < m->count && shown2 < 6; i++) {
            const GameObject *o = objman_get(m, i);
            if (!o || !o->aob_model) continue;
            const AOBModel *am = o->aob_model;
            float r2 = 0.0f;
            for (int v = 0; v < am->vertex_count; v++) {
                float x = am->vertices[v].x, y = am->vertices[v].y, z = am->vertices[v].z;
                float r = sqrtf(x*x + y*y + z*z);
                if (r > r2) r2 = r;
            }
            if (r2 < 40000.0f) continue;
            /* Entscheidende Probe: liegt der SCHWERPUNKT der Vertices schon
             * bei der Objektposition, dann steckt die Position bereits in den
             * Vertices und wird ein zweites Mal addiert. Liegt er bei 0, sind
             * die Vertices modell-lokal und die Position gehoert dazu. */
            double cx=0, cy=0, cz=0;
            for (int v = 0; v < am->vertex_count; v++) {
                cx += am->vertices[v].x; cy += am->vertices[v].y;
                cz += am->vertices[v].z;
            }
            cx /= am->vertex_count; cy /= am->vertex_count; cz /= am->vertex_count;
            double dx = cx - o->pos[0], dy = cy - o->pos[1], dz = cz - o->pos[2];
            double dpos = sqrt(dx*dx + dy*dy + dz*dz);
            double dorig = sqrt(cx*cx + cy*cy + cz*cz);
            fprintf(stderr, "[scene]   '%s' Radius %.0f  pos(%.0f, %.0f, %.0f)  "
                    "Schwerpunkt(%.0f, %.0f, %.0f)  |S-pos|=%.0f |S-0|=%.0f  %s\n",
                    o->name, r2, o->pos[0], o->pos[1], o->pos[2],
                    cx, cy, cz, dpos, dorig,
                    dpos < dorig ? "STECKT SCHON DRIN" : "lokal");
            shown2++;
        }
        fprintf(stderr, "[scene] draw_type:");
        for (int d = 0; d < 8; d++) if (dt[d]) fprintf(stderr, " %d=%d", d, dt[d]);
        fprintf(stderr, "\n");
    }

    /* `--only-alpha`: alles ausblenden, was volle Deckkraft hat, und die
     * Kamera auf den Rest rahmen. Zwei Bilder mit und ohne `HH_ASW_ALPA`
     * zeigen dann unmissverstaendlich, ob die Deckkraft wirkt -- ohne dass
     * man eine Kamera suchen muss, die die Objekte zufaellig sieht. */
    if (only_alpha) {
        ObjectManager *m2b = objman_get_global();
        int kept = 0;
        float alo[3] = {1e30f,1e30f,1e30f}, ahi[3] = {-1e30f,-1e30f,-1e30f};
        for (int i = 0; m2b && i < m2b->count; i++) {
            GameObject *o = objman_get(m2b, i);
            if (!o) continue;
            if (o->asw_alpha == 255 || o->asw_alpha == 0) {
                o->flags &= ~OBJ_FLAG_ACTIVE;
                continue;
            }
            kept++;
            for (int k = 0; k < 3; k++) {
                if (o->pos[k] < alo[k]) alo[k] = o->pos[k];
                if (o->pos[k] > ahi[k]) ahi[k] = o->pos[k];
            }
        }
        fprintf(stderr, "[scene] --only-alpha: %d Objekte behalten\n", kept);
        if (kept > 0 && !have_at) {
            for (int k = 0; k < 3; k++) at[k] = 0.5f * (alo[k] + ahi[k]);
            have_at = 1;
            if (!have_eye) {
                eye[0] = at[0]; eye[1] = at[1] + 200.0f; eye[2] = at[2] + 900.0f;
                have_eye = 1;
            }
        }
    }

    Camera cam;
    camera_init(&cam);
    camera_set_active(&cam);
    /* Nah- und Fernebene aus der Szenengroesse, nicht fest. Die erste
     * Fassung nahm 200000 -- und die selbstgerechnete Kamera steht bei
     * BEACHAREA 250000 Einheiten weg, also lag das ganze Level HINTER der
     * Fernebene. Das Bild hatte genau EINE Farbe, und die Ursache sah aus
     * wie ein Renderfehler. */
    float dist = 0.0f;
    for (int k = 0; k < 3; k++) { float d = eye[k] - at[k]; dist += d * d; }
    dist = sqrtf(dist);
    float far_clip = (dist + ext) * 2.0f;
    if (far_clip < 10000.0f) far_clip = 10000.0f;
    float near_clip = far_clip / 20000.0f;
    if (near_clip < 1.0f) near_clip = 1.0f;
    fprintf(stderr, "[scene] Abstand %.0f, Ebenen %.1f .. %.0f\n",
            dist, near_clip, far_clip);
    camera_set_perspective(&cam, fov * (float)M_PI / 180.0f,
                           (float)W / (float)H, near_clip, far_clip);
    const float up[3] = { 0.0f, 1.0f, 0.0f };
    camera_look_at(&cam, eye, at, up);
    camera_apply(&cam);

    /* Ohne diesen Aufruf schickt der objman-Durchlauf NULL Vertices ab:
     * `obj_render()` geht bei Modellen mit Knochen in den Skinning-Pfad, und
     * der braucht die Matrizen, die `objman_update_all()` berechnet. Gemessen
     * mit der Sonde aus (358) -- vorher stand hier nichts und das Bild zeigte
     * nur den Hintergrund. */
    objman_update_all(objman_get_global(), 0.0f);

    kmySetPostRenderHook(level_world_hook);

    /* Zwei Bilder: `kmySaveScreenshot()` setzt nur die Anforderung, aufgenommen
     * wird sie in `kmRender()` an der Stelle, wo der Rueckpuffer alles haelt. */
    objman_render_all(objman_get_global());
    kmRender(0);
    kmySaveScreenshot(out);
    camera_apply(&cam);
    objman_render_all(objman_get_global());
    kmRender(0);

    /* NACHSEHEN statt melden. Diese Zeile hat mich einmal drei Aufrufe lang
     * in die Irre gefuehrt: das Zielverzeichnis war weg, `kmySaveScreenshot()`
     * schrieb nichts, und hier stand trotzdem "geschrieben". Eine
     * Erfolgsmeldung, die den Erfolg nicht prueft, ist eine Behauptung. */
    FILE *chk = fopen(out, "rb");
    if (!chk) {
        fprintf(stderr, "[scene] FEHLER: %s wurde NICHT geschrieben "
                        "(Verzeichnis vorhanden?)\n", out);
        return 1;
    }
    fseek(chk, 0, SEEK_END);
    long sz = ftell(chk);
    fclose(chk);
    /* (454) Dieselben Zahlen, die das Debug-Overlay des Spiels oben links
     * zeigt. Damit lassen sich beide Renderwege von DERSELBEN Kameraposition
     * vergleichen: weichen sie stark ab, fehlt einem von beiden Geometrie --
     * eine andere Frage als eine fehlende Textur. */
    fprintf(stderr, "[scene] DRAWCALLS %d  TRIS %d\n",
            kmyGetDrawCallCount(), kmyGetTriCount());
    fprintf(stderr, "[scene] geschrieben: %s (%ld Byte)\n", out, sz);
    return 0;
}
