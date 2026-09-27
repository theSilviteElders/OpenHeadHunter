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

#endif /* HH_PARTICLE_FX_H */
