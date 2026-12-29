#ifndef HH_PARTICLE_FX_H
#define HH_PARTICLE_FX_H

/* particle_fx -- die sichtbare Haelfte der Partikelemitter. (763)
 *
 * ================= Die Kette, Glied fuer Glied =================
 *
 * (761) hat `objekt+0x188` als Reihe der **Partikelemitter** benannt,
 * (762) ihren Bauplan `PPAR` vermessen. Was noch fehlte, war die Frage,
 * ob an deren Ende ueberhaupt ein Asset steht. Es steht eines:
 *
 *     Skript   API[408]("PS_...", objekt)  oder  API[410](index, objekt)
 *       -> Emitter aus dem PSYS des Objektmodells
 *            NAME   welcher Emitter        (worauf API[408] vergleicht)
 *            POBJ   das Partikelmodell     <- hier
 *            3DTM   wo am Objekt
 *            PPAR   +0x88 = wie viele      (762)
 *
 * **Gemessen, nicht angenommen** (`tools/aob_walk --psys` ueber 1993
 * Emitter): 51 verschiedene POBJ-Namen, kein Emitter ohne, und **51 von 51
 * loesen auf eine echte `.AOB` unter `OBJECT/PARTICLESYSTEM/` auf** --
 * `3D_SPARK.AOB`, `GLASS_FRAGMENT.AOB`, `RAIN.AOB`, `WOOD_DEBRIS.AOB`.
 * `RAIN.AOB` liegt in `S28_30_HQ_4`, genau dem Archiv, in dem (761) den
 * Emitter `Rain` anlaufen sah.
 *
 * ================= (897) ÜBERHOLT, was hier unten steht =================
 *
 * Die "haelftige Umsetzung" (ein Quad je Emitter) ist ersetzt: die
 * Bewegung ist inzwischen im ROM GELESEN, nicht geraten -- FUN_8c0e3068
 * rechnet die Bauplanwoerter beim Laden in Einheiten um (Grad, Prozent,
 * Daempfung 1-x*0.002), FUN_8c0cae12/FUN_8c0cbd1c/FUN_8c0cbc2e fuehren den
 * Partikelring, FUN_8c0cb494 zeichnet. particle_fx.c baut das nach (todo
 * (897)); der Absatz unten bleibt als Geschichte stehen. Zwei Port-Fehler
 * fielen dabei auf: die 3x4-Matrix ging an eine 4x4-Funktion (Translation
 * hinter dem Feld gelesen), und das Partikelmodell kam ohne Textur an.
 *
 * ================= Was dieser Port daraus macht =================
 *
 * Die BEWEGUNG der Partikel steht nicht fest: von den 47 Bauplanwoertern
 * ist nach (762) eines als Anzahl belegt, zwei als boolesch, der Rest hat
 * eine gemessene GESTALT und keine Bedeutung. Wer daraus Geschwindigkeiten
 * und Lebensdauern ableitet, erfindet sie.
 *
 * Deshalb die haelftige Umsetzung, wie beim Bodenschatten in
 * `object_type.h`: das Partikelmodell wird geladen und **einmal an seinem
 * Emitterpunkt gezeichnet**. Das ist streng weniger als die DC tut (sie
 * zeichnet `PPAR+0x88` Stueck und bewegt sie), aber nichts davon ist
 * geraten -- Modell, Ort und Zeitpunkt stehen alle in den Daten.
 *
 * ---------------------------------------------------------------------
 * (764) WO der Emitter sitzt -- und zwei eigene Fehlgriffe dabei
 * ---------------------------------------------------------------------
 * (763) hat den Ort aus dem `3DTM` des Emitters genommen und bei dessen
 * Fehlen auf den Objektursprung zurueckgegriffen. Die Zaehlung sagt, dass
 * das falsch herum war:
 *
 *     von 1993 Emittern:  mit 3DTM    0
 *                         nur NODE  1990
 *                         weder noch   3
 *
 * (1223) KORREKTUR: falsch gezaehlt. 259 der 1993 Emitter tragen ein 3DTM
 * (30 Figurenmodelle, Muendungsfeuer/Huelsen; nie Einheitsdrehung, Versatz
 * Median 28). Gezaehlt wurde `have_matrix`, und das setzte der Leser nie --
 * er schrieb die Matrix auf den Objektknoten. ROM: Emitter = 3DTM (x)
 * Knotenmatrix (FUN_8c0cae12 0x8c0caeba, FUN_8c011236 = a(x)b, Pruefstand).
 * Der alte Text folgt:
 *
 * **Kein einziger** traegt ein `3DTM`. Der Zweig war toter Code, und der
 * Rueckfall hat alle Emitter eines Objekts auf denselben Punkt gelegt --
 * in S05_LAB waren das vier `Smoke_Red` auf einem Fleck.
 *
 * (1225) ENTSCHIEDEN: KNOCHENPLATZ. FUN_8c0cd668 -> FUN_8c0cd9de fuellt
 * besitzer+0x184 rekursiv in TREE-Reihenfolge: Eintrag k = TREE-Kind k
 * (Matrix model[0x14] + k*0x30, Kinderzahl model[0x10] + k*2). Die 48 Byte
 * unten sprechen also nicht fuer den Knotenindex. 1734/1993 Emitter loesten
 * verschieden auf (fuehrendes OBJ_ belegt Knoten 0). Wie hull_world.c.
 *
 * `NODE` (u16, korpusweit 0..63) ist der Ort. Ob es ein Knotenindex oder
 * ein KNOCHENPLATZ ist, kann der Korpus nicht entscheiden: **beide Lesarten
 * sind fuer alle 1993 gueltig** (1993 im Knotenfeld, 1993 mit gueltigem
 * `slot_to_node[]`-Eintrag). Den Ausschlag gibt eine Groesse aus dem ROM:
 * `FUN_8c0cced4` rechnet `index * 0x30 + besitzer+0x184`, und **0x30 = 48
 * Byte = genau eine 3x4-Matrix** -- also ein Index in eine Reihe von
 * Knotenmatrizen, nicht in eine Platztabelle. So steht es hier, mit dem
 * Grund, damit es jemand umdrehen kann, der einen besseren hat.
 *
 * ---- Zwei Fehlgriffe, die im Trace sichtbar wurden ----
 *
 * **1.** `nodes[].world_matrix` benutzt. Das Feld gehoert dem MODELL und
 * wird nur gefuellt, wenn `object.c` dieses Modell in diesem Bild verwandelt
 * hat; fuer das Objekt in S05_LAB war es nie gefuellt, und die Punkte kamen
 * als reine Modellkoordinaten heraus -- der erste exakt `(0,0,0)`. Ein
 * Zustand, der manchmal stimmt, ist schlimmer als keiner: er sieht richtig
 * aus. Jetzt wird die Kette ueber `local_matrix` und `parent` selbst
 * gebildet.
 *
 * **2.** Eine DRITTE Kopie von `mul_3x4` geschrieben -- und ihre
 * Translationszeile falsch: sie mischte A's Rotationszeilen mit B's
 * Translation, statt A's Translation durch B's Rotation zu drehen. CLAUDE.md
 * haelt ausdruecklich fest, dass `mul_3x4` doppelt existiert und synchron
 * bleiben muss; eine dritte Kopie war schon der Fehler, die Abweichung kam
 * sofort hinterher. Im Trace sah es so aus, dass ein Knoten mit lokalem
 * y = 0 in der Welt bei y = -5249 landete. Jetzt steht dort woertlich die
 * Fassung aus `object.c`.
 *
 * Belegt nach der Korrektur, Zeile fuer Zeile nachrechenbar:
 *
 *     Objekt (-7302, 340, 121) + Knoten lokal (674, 0, 336)
 *       -> Welt (-6628, 340, 457)
 *
 * `PARTICLE_FX_MAX_MODELS` ist die Zahl der gleichzeitig vorgehaltenen
 * Partikelmodelle. 51 verschiedene gibt es korpusweit; je Level sind es
 * weniger, aber die Grenze ist hier grosszuegig, weil ein AOBModel gross
 * ist und ein Ueberlauf sonst still waere.
 */

#include "aob_loader.h"

#define PARTICLE_FX_MAX_MODELS 24

struct GameObject;

/* Das Partikelmodell zu einem POBJ-Namen, aus dem Archiv oder von der
 * Platte. NULL, wenn es nicht gefunden wurde (einmal gemeldet, nicht je
 * Bild). Wiederholte Aufrufe kosten nur einen Namensvergleich. */
const AOBModel *particle_fx_model(const char *pobj);

/* Ein Emitter am Objekt: Modell holen und an seinem Punkt zeichnen.
 * Rueckgabe 1, wenn etwas gezeichnet wurde. */
int  particle_fx_draw(const struct GameObject *owner, const AobEmitter *e);

/* (766) Der Emitter schaltet sich SELBST ab. `FUN_8c0cbc2e`, der Einsammler,
 * endet mit
 *
 *     if (satz+0x54 >= bauplan[0x7c]) { satz+0x14 = 0; satz+0x18 = 0; }
 *
 * -- und zwar erst, nachdem alle Partikel eingesammelt sind. `+0x7c` ist die
 * Ausstossdauer (765), `+0x80` die Lebensdauer eines Partikels (`FUN_8c0cbc2e`
 * vergleicht das Alter `partikel+0x18` dagegen; korpusweit 2..60 Bilder, in
 * allen 1993 gesetzt). Das letzte Partikel entsteht kurz vor `+0x7c` und
 * stirbt `+0x80` spaeter -- der Emitter geht also bei
 *
 *     alter >= bauplan[0x7c] + bauplan[0x80]
 *
 * aus. Das ist HERGELEITET, nicht abgelesen: dieser Port fuehrt keine
 * einzelnen Partikel, kann also nicht "alle tot" pruefen, und die Summe ist
 * die engste Schranke, die ohne sie zu haben ist. Ohne diese Regel zeichnete
 * ein einmal gestarteter Emitter bis zum Levelende weiter, was die DC nicht
 * tut.
 *
 * Die drei Neunerwerte aus (765) (99999, 999999, 9999999) ueberleben das:
 * ihre Summe ist immer noch "nie". */
int  particle_fx_expired(const AobEmitter *e, int age_frames);

/* (900) FUN_8c0cada8: Emitter abschalten -- die Partikel leben aus und
 * werden von particle_fx_draw_orphans() weitergezeichnet. finished = 1,
 * sobald die Simulation selbst aus ist (FUN_8c0cbc2e); sim_active = die
 * Simulation laeuft ueberhaupt (sonst gilt particle_fx_expired). */
void particle_fx_stop(const struct GameObject *owner, const AobEmitter *e);
void particle_fx_start(const struct GameObject *owner, const AobEmitter *e);   /* (2007) */
int  particle_fx_finished(const struct GameObject *owner, const AobEmitter *e);
int  particle_fx_emitting(const struct GameObject *owner, const AobEmitter *e);
int  particle_fx_sim_active(void);
void particle_fx_draw_orphans(void);

/* Wie viele verschiedene Partikelmodelle geladen sind, und wie viele Namen
 * sich nicht aufloesen liessen -- fuer die Messung. */
int  particle_fx_loaded(void);
int  particle_fx_missing(void);
/* Wie oft gezeichnet wurde -- der Messwert gegen HH_PARTICLE_FX=0. */
long particle_fx_draws(void);
void particle_fx_reset(void);

/* HH_PARTICLE_FX=0 schaltet das Zeichnen ab (Kontrollarm).
 * HH_PARTICLE_FX_TRACE=1 druckt jede Aufloesung und die ersten Punkte. */
int  particle_fx_enabled(void);
int  particle_fx_tracing(void);
/* HH_PARTICLE_FX_TEST=1 rechnet die Abschaltregel einmal nach. */
void particle_fx_selftest(void);

#endif /* HH_PARTICLE_FX_H */
