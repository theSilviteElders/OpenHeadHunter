/* anim_slot_check.c -- WIRKT (600) im Spiel, und wenn ja, an wie vielen
 * Objekten?
 *
 * (600) hat belegt, dass der Knochenindex eines `.AOA`-Clips ein SLOT ist
 * (`FUN_8c0bfa3c` liest die `TREE`-Kinder in zwei flache, beim TREE bei 0
 * beginnende Felder), und `object.c` von `nodes[bi]` auf
 * `aob_anim_node_for_slot()` umgestellt. Ueber den ganzen Modellkorpus sind
 * 10386 von 10443 Modellen betroffen (`aob_walk --slots`).
 *
 * Das ist aber die Zahl ueber ALLE Dateien. Die Frage, die zaehlt, ist eine
 * andere: wie viele Objekte, die in einem laufenden Level WIRKLICH
 * ANIMIERT WERDEN, haben eine verschobene Abbildung?
 *
 * > Eine Korrektur, deren Wirkung man nur ueber den Dateibestand begruendet,
 * > hat noch keine gemessene Wirkung. 10386 von 10443 Dateien sagt nichts
 * > darueber, ob auch nur EINES davon je einen Clip abbekommt.
 *
 * Faellt die Zahl auf 0, ist das ein Befund und keine Enttaeuschung: dann
 * ist (600) eine Richtigstellung ohne heutige Wirkung, und das gehoert
 * genauso dokumentiert wie das Gegenteil.
 *
 * HH_ANIMSLOT_TEST=1
 */

#include "anim_slot_check.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aob_loader.h"
#include "object.h"
#include "aoa_loader.h"

/* Aufgerufen wird das JE BILD, nicht einmal beim Levelstart -- beim ersten
 * Anlauf stand die Zaehlung in `level_scene_init()` und meldete
 * "2265 Objekte mit Modell, 0 davon mit Clip". Die Clips haengt der Port
 * erst spaeter an, also mass die Sonde einen Zeitpunkt, an dem es nichts zu
 * messen gab -- und haette man die Zahl 0 genommen, waere daraus faelschlich
 * "(600) betrifft nichts" geworden.
 *
 * Deshalb: zaehlen, sobald das erste animierte Objekt da ist, und sonst nach
 * `ASC_GIVE_UP` Bildern EINMAL sagen, dass die Szene die Frage nicht
 * beantwortet. Beide Ausgaenge werden gemeldet; stillschweigend gar nichts
 * zu sagen waere der dritte, schlechteste. */
#define ASC_GIVE_UP 600

void anim_slot_check(void)
{
    static int done, frames;
    const ObjectManager *mgr;
    int i, with_model = 0, with_anim = 0, shifted = 0, ident = 0, noslots = 0;
    int worst = 0;
    const char *worst_name = "-";

    if (done || !getenv("HH_ANIMSLOT_TEST")) return;

    mgr = objman_get_global();
    if (!mgr) { fprintf(stderr, "[animslot] kein Objektverwalter\n"); done = 1; return; }
    frames++;

    for (i = 0; i < MAX_OBJECTS; i++) {
        const GameObject *o = mgr->slots[i];
        const AOBModel *m;
        int k, slots = 0, off = 0, bad = 0;
        if (!o || !o->aob_model) continue;
        with_model++;
        if (!o->anim || o->anim->clip_count <= 0) continue;
        with_anim++;
        m = o->aob_model;
        for (k = 0; k < AOB_MAX_BONE_SLOTS; k++) {
            if (m->slot_to_node[k] < 0) continue;
            slots++;
            if (m->slot_to_node[k] != k) {
                bad = 1;
                if (m->slot_to_node[k] - k > off) off = m->slot_to_node[k] - k;
            }
        }
        if (slots == 0) noslots++;
        else if (bad) {
            shifted++;
            if (off > worst) { worst = off; worst_name = o->name; }
        } else ident++;
    }

    if (with_anim == 0 && frames < ASC_GIVE_UP) return;   /* noch nichts da */
    done = 1;

    fprintf(stderr, "[animslot] nach %d Bildern: %d Objekte mit Modell, %d davon "
            "mit Clip: %d unveraendert, %d VERSCHOBEN, %d ohne Slots\n",
            frames, with_model, with_anim, ident, shifted, noslots);

    /* (603) Und die zweite Frage, die (602) aufgeworfen hat: der Port
     * animiert fast nichts -- liegt das am Anhaengen oder am Bestand?
     * Dafuer zaehlt es nicht die OBJEKTE, sondern die VERSCHIEDENEN
     * Clipdateien, die ueberhaupt in Gebrauch sind. Ein Level mit 26
     * Clipdateien und 0 benutzten sagt etwas anderes als eines mit 5
     * Dateien und 5 benutzten. */
    {
        const char *seen[64];
        int nseen = 0, j;
        for (i = 0; i < MAX_OBJECTS; i++) {
            const GameObject *o = mgr->slots[i];
            const char *p;
            if (!o || !o->anim || o->anim->clip_count <= 0) continue;
            p = o->anim->path;
            if (!p || !*p) continue;
            for (j = 0; j < nseen; j++) if (!strcmp(seen[j], p)) break;
            if (j == nseen && nseen < 64) seen[nseen++] = p;
        }
        fprintf(stderr, "[animslot] %d verschiedene Clipdatei(en) in Gebrauch:\n",
                nseen);
        for (j = 0; j < nseen; j++) fprintf(stderr, "[animslot]   %s\n", seen[j]);
    }

    /* (606) Und taugen die angehaengten Clips ueberhaupt etwas?
     *
     * (604) haengt Zustandsclips aus der `.AAD` an, (605) laesst ueberhaupt
     * erst genug Objekte durch. Beides zaehlt, was ANGEHAENGT wurde -- nicht,
     * ob dahinter brauchbare Daten stehen. Ein Clip mit 0 Knochen oder mit
     * Quaternionen, die keine sind, haengt genauso am Objekt.
     *
     * Gemessen wird an den DATEN, nicht durch Anwenden: eine Sonde, die
     * probeweise eine Pose setzt, muesste den Zustand hinterher exakt
     * zuruecknehmen, und ein unvollstaendiges Zuruecknehmen waere ein
     * echter Fehler zugunsten einer Diagnose. Die Norm der Quaternionen
     * ist dieselbe Probe, mit der das `.AOA`-Format seinerzeit
     * ground-getruethet wurde. */
    {
        int clips = 0, bad_bones = 0, bad_frames = 0, bad_norm = 0, checked = 0;
        float worst = 0.0f;
        for (i = 0; i < MAX_OBJECTS; i++) {
            const GameObject *o = mgr->slots[i];
            int c;
            if (!o || !o->anim) continue;
            for (c = 0; c < o->anim->clip_count; c++) {
                const AoaClip *cl = &o->anim->clips[c];
                clips++;
                if (cl->bone_count  <= 0) { bad_bones++;  continue; }
                if (cl->frame_count <= 0) { bad_frames++; continue; }
                if (!cl->keyframes) continue;
                {   /* erster Keyframe des ersten Knochens */
                    const AoaBoneKeyframe *k = &cl->keyframes[0];
                    float n = k->qx*k->qx + k->qy*k->qy + k->qz*k->qz + k->qw*k->qw;
                    float d = n > 1.0f ? n - 1.0f : 1.0f - n;
                    checked++;
                    if (d > worst) worst = d;
                    if (d > 0.01f) bad_norm++;
                }
            }
        }
        if (clips > 0) {
            fprintf(stderr, "[animslot] %d Clip(s) an den Objekten: %d ohne "
                    "Knochen, %d ohne Bilder, %d mit unbrauchbarem Quaternion "
                    "(groesste Abweichung von 1.0: %.4f ueber %d geprueft)\n",
                    clips, bad_bones, bad_frames, bad_norm, (double)worst, checked);
        }
    }
    if (shifted > 0)
        fprintf(stderr, "[animslot] groesster Versatz %d Knoten bei '%s' -- "
                "diese Objekte posierte der Port vor (600) daneben\n",
                worst, worst_name);
    else if (with_anim > 0)
        fprintf(stderr, "[animslot] kein animiertes Objekt in dieser Szene ist "
                "verschoben -- (600) ist hier eine Richtigstellung ohne "
                "sichtbare Wirkung\n");
    else
        fprintf(stderr, "[animslot] kein Objekt mit Clip -- der Arm faellt aus, "
                "die Szene sagt nichts ueber die Frage\n");
}
