/* obj_by_name.c -- API[29]/FUN_8c0219d4, gelesen und gebaut.
 *
 * Der Handler trug den Namen `get_object_ref` -- ein Etikett, das nur die
 * Form der Pops beschrieb. Die ROM sagt mehr:
 *
 *   FUN_8c0219d4 holt EINEN STRING vom Stapel (`FUN_8c0dc162`, derselbe
 *   Pop, den API[39] fuer seinen Tag benutzt) und reicht ihn an
 *   `FUN_8c056848` weiter. Das laeuft die globale Liste lebender Objekte ab
 *   -- Anfang in `DAT_8c14b0ac`, Ende in `_DAT_8c23556c`, Schrittweite 0xc,
 *   Objektzeiger bei `eintrag+4` -- und fuehrt je Objekt genau die
 *   Durchmusterung aus, die auch API[39]/`FUN_8c021be0` ausfuehrt:
 *
 *       anzahl      = *(u16*)(*(obj+4) + 6)      <- Modell+6
 *       zeigerreihe = *(int*)(*(obj+4) + 8)      <- Modell+8
 *       name        = *(char**)(reihe[i] + 0x90)
 *       Eintraege, deren erstes Byte != 0 ist, werden uebersprungen
 *
 *   Beim ersten Treffer gibt es den OBJEKTZEIGER zurueck, sonst 0.
 *
 * Der Satz, auf den es ankommt: **die Frage "welches Objekt ist das?"
 * beantwortet die Maschine mit einem Namen, der auf der Geometrie sitzt.**
 * In diesem Pfad gibt es keine getrennte Objektnamensregistratur.
 *
 * Der eine Aufrufer im Korpus, `SXX_SHIP_BIOSTORAGE_AS.ASB` (Befehl 51-54):
 *
 *     ADDR_B 0x18   ; 'Bio_Laser'
 *     CALL_API 29   ; -> Objekt
 *     CALL_API 27   ; -> Wahrheitswert
 *     JMP_IF_Z ...
 *
 * `Bio_Laser` haelt auch von der Datenseite her, unabhaengig von der ROM:
 * dieses Level liefert `OBJECT/SHIP/BIO_LASER.AOB` aus, und seine
 * `GAMEDATA/SHIP/E4_SHIP_BIOSTORAGE.AGD` fuehrt `SHIP\Bio_Laser` unter den
 * Objekten, die sie erzeugt.
 *
 * ZWEI EINSCHRAENKUNGEN, die dazugehoeren:
 *
 *  1. Der Aufrufer liegt auf **cd2**. `SXX_SHIP_BIOSTORAGE.AHF` gibt es nur
 *     dort (Katalogindex 103 von 113). Von den 217 inhaltlich verschiedenen
 *     `.ASB` im Bestand sind 112 nur cd1, 79 nur cd2, 26 auf beiden. cd2
 *     steht bei der Handlerauswahl ausser Reichweite -- das hier ist also
 *     eine Richtigstellung, kein cd1-Effekt.
 *  2. Vorher gab der Handler eine feste 0 zurueck. Fuer das Skript heisst 0
 *     "nicht gefunden", also nahm sein `JMP_IF_Z` immer denselben Zweig.
 *
 * Der Namensvergleich ist gross-/kleinschreibungsblind, wie ueberall sonst
 * beim Namensabgleich in diesem Baum (siehe `name_case_audit.py`): das
 * Skript schreibt `Bio_Laser`, die `.AOB` schreibt `BIO_LASER`.
 *
 * GEMESSEN, nicht nur gebaut. Im richtigen Level (E4_SHIP_BIOSTORAGE,
 * Archiv 103, 203 Objekte davon 201 mit Modell) meldet die Sonde nach dem
 * Spawnlauf der `.AGD` -- die dort wirklich laeuft: `DOOR: 4 spawned`,
 * `ITEM: 2 spawned`, `DYNO: 9 record(s), 9 spawned` --
 *
 *     [objname] Bild 0: 'Bio_Laser' gefunden -> Objekt 188
 *
 * Vorher gab der Handler dort eine 0 zurueck, und API[27] las damit die
 * Sichtbarkeit von Objekt 0 statt der des Lasers.
 *
 * Dass BEIDE Fundorte wirklich tragen, entscheidet ein zweiter Lauf:
 * `HH_OBJNAME_TEST=Bio_Laser01` findet dasselbe Objekt 188. `Bio_Laser01`
 * steht NUR als Knotenname in `BIO_LASER.AOB` -- die `.AGD` nennt das
 * Objekt `SHIP\Bio_Laser`. Der Modellpfad ist also nicht bloss mitgebaut,
 * sondern der, der hier trifft; der Objektnamenpfad deckt die
 * `.ASW`-Levelgeometrie ab, wo die Namen nicht im Modell liegen.
 *
 * EINE FALLE AUF DEM WEG, die festgehalten gehoert: der erste Anlauf hat
 * das FALSCHE LEVEL gemessen. `headhunter.cfg` steht auf `discs=1`, der
 * Katalog hatte damit 81 statt 113 Archive, und `game_main.c`
 *
 *     if (g_current_ahf < 0 || g_current_ahf >= g_ahf_count) g_current_ahf = 0;
 *
 * faellt bei einem Index ausserhalb **stillschweigend auf Archiv 0**
 * zurueck. `--ahf-index 103` lud also `HEADHUNTER.AHF` und damit
 * BEACHAREA -- ohne eine einzige Warnung. Wer ein cd2-Archiv messen will,
 * muss `--discs 3` mitgeben und die geladene `.ASW` im Protokoll
 * nachlesen, sonst misst er ein anderes Level und haelt das Ergebnis fuer
 * eine Aussage.
 *
 * Sonde: HH_OBJNAME_TEST=<name>
 */

#include "obj_by_name.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aob_loader.h"
#include "object.h"

/* ZWEI Fundorte, weil dieser Port dieselbe Zeichenkette an zwei Stellen
 * ablegt -- gemessen, nicht vermutet (siehe die Sonde weiter unten):
 *
 *   - Ein Prop, das aus einer eigenen `.AOB` entsteht (die `.AGD`-DYNO-
 *     Schleife tut das), traegt seine Namen IM MODELL: `BIO_LASER.AOB` hat
 *     die Knoten `BIO_LASER` und `Bio_Laser01`. Das ist der Ort, den die
 *     DC liest (`modell+8`-Reihe, Name bei `+0x90`).
 *   - Levelgeometrie aus dem `.ASW` bekommt ihren `OBJS`+`NAME` dagegen
 *     auf das GameObject geschrieben (`asw_loader.c`, `obj->name`), und
 *     ihre eingebetteten Modellknoten bleiben namenlos.
 *
 * Die Messung, die das entschied (BEACHAREA, 3568 Objekte, 2266 mit
 * Modell): **genau eines** dieser Modelle hatte ueberhaupt einen benannten
 * Knoten -- Jacks `Goggles` --, waehrend **3568 von 3568** Objekten einen
 * Namen am Objekt trugen. Haette die Suche nur im Modell gesucht, waere
 * sie auf allem ausser Jack blind gewesen, und ihr Nullergebnis haette
 * wie eine Aussage ueber das Spiel ausgesehen statt ueber die Ablage. */
int obj_find_by_submesh_name(const char *name)
{
    ObjectManager *mgr;

    if (!name || !*name) return -1;
    mgr = objman_get_global();
    if (!mgr) return -1;

    for (int i = 0; i < mgr->count; i++) {
        GameObject *o = mgr->slots[i];
        if (!o) continue;
        if (o->aob_model && aob_find_surface_by_name(o->aob_model, name) >= 0)
            return i;
        if (o->name[0] && strcasecmp(o->name, name) == 0)
            return i;
    }
    return -1;
}

/* Je Bild, nicht einmal beim Levelstart. Die Objekte, um die es geht,
 * entstehen aus der `.AGD`, und die laeuft nicht zwangslaeufig schon im
 * ersten Bild -- eine Zaehlung in `level_scene_init()` haette denselben
 * Fehler gemacht wie der erste Anlauf von `anim_slot_check`: einen
 * Zeitpunkt gemessen, an dem es nichts zu messen gab. */
void obj_by_name_check(void)
{
    static int frames = 0;
    static int done = 0;
    const char *want;

    if (done) return;
    want = getenv("HH_OBJNAME_TEST");
    if (!want || !*want) { done = 1; return; }

    {
        ObjectManager *mgr = objman_get_global();
        int with_model = 0;
        int idx;

        if (mgr) {
            for (int i = 0; i < mgr->count; i++)
                if (mgr->slots[i] && mgr->slots[i]->aob_model) with_model++;
        }

        idx = obj_find_by_submesh_name(want);
        if (idx >= 0) {
            printf("[objname] Bild %d: '%s' gefunden -> Objekt %d "
                   "(%d von %d Objekten haben ein Modell)\n",
                   frames, want, idx, with_model, mgr ? mgr->count : 0);
            done = 1;
            return;
        }

        if (++frames >= 600) {
            /* Ein Nullergebnis ist nur dann eine Aussage, wenn die Suche
             * belegen kann, dass sie ueberhaupt Namen zu sehen bekam.
             * Deshalb nennt die Aufgabe-Meldung Beispiele: stehen dort
             * echte Namen, hat das Feld Inhalt und der Vergleich lief --
             * bleibt sie leer, ist die Messung wertlos und nicht das
             * Gesuchte fehlt, sondern das Mass. */
            int reachable = 0;   /* Name UEBER surf_obj_node erreichbar   */
            int any_named  = 0;   /* Modell hat ueberhaupt benannte Knoten */
            int no_surf    = 0;   /* Modell ganz ohne Oberflaechen         */
            int obj_named  = 0;   /* Name direkt am GameObject             */
            char sample[240];
            sample[0] = '\0';
            if (mgr) {
                for (int i = 0; i < mgr->count; i++) {
                    GameObject *o = mgr->slots[i];
                    const AOBModel *m = o ? o->aob_model : NULL;
                    int hit = 0;
                    if (o && o->name[0]) obj_named++;
                    if (!m) continue;
                    if (m->surface_count <= 0) no_surf++;
                    for (int si = 0; si < m->surface_count; si++) {
                        int ni = m->surf_obj_node[si];
                        if (ni < 0 || ni >= m->node_count) continue;
                        if (!m->nodes[ni].name[0]) continue;
                        hit = 1;
                        break;
                    }
                    reachable += hit;
                    for (int ni = 0; ni < m->node_count; ni++) {
                        if (!m->nodes[ni].name[0]) continue;
                        any_named++;
                        if (!hit && any_named - reachable <= 4) {
                            strncat(sample, sample[0] ? ", " : "",
                                    sizeof(sample) - strlen(sample) - 1);
                            strncat(sample, m->nodes[ni].name,
                                    sizeof(sample) - strlen(sample) - 1);
                        }
                        break;
                    }
                }
            }
            printf("[objname] AUFGEGEBEN nach %d Bildern: '%s' nirgends. "
                   "%d von %d Objekten haben ein Modell; %d davon haben "
                   "ueberhaupt einen benannten Knoten, aber nur %d einen, "
                   "den surf_obj_node erreicht; %d Modelle haben gar keine "
                   "Oberflaeche; %d Objekte tragen einen Namen am Objekt "
                   "selbst. Nur benannt, aber unerreichbar: %s\n",
                   frames, want, with_model, mgr ? mgr->count : 0,
                   any_named, reachable, no_surf, obj_named,
                   sample[0] ? sample : "(keine)");
            done = 1;
        }
    }
}
