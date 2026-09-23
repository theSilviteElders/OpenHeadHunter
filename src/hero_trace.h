/* hero_trace.h -- (738) Wer versetzt den Helden?
 *
 * Der Port hat drei Stellen, die Jack in den ersten Bildern eines Levels
 * setzen -- die Szenenregistratur, `place_player_on_floor()` und das
 * Eroeffnungs-Cutscene --, und keine davon sagt hinterher, welche gewonnen
 * hat. Diese Spur beantwortet genau das: die Position je Sekunde, und
 * ZUSAETZLICH jedes Bild, in dem sie um mehr als 50 Einheiten springt.
 *
 * `HH_LOCO_TRACE=1` schaltet sie ein; ohne die Variable kostet sie einen
 * Vergleich je Bild. */
#ifndef HERO_TRACE_H
#define HERO_TRACE_H

struct GameObject;

/* Ein Bild. `sim` = laeuft die Levelsimulation ueberhaupt (unter dem
 * Pausenmenue steht sie, und dann ist Stillstand kein Befund). */
void hero_trace_tick(const struct GameObject *hero, int sim);

/* Die Bildzaehlung von vorn. Bewusst NICHT an den AGD-Ladehaken gehaengt:
 * der laeuft mitten in den ersten Bildern und haette die Spur genau dort
 * zurueckgesetzt, wo sie am meisten zeigt -- zwei Zeilen "Bild 0" waren
 * das Ergebnis des ersten Versuchs. */
void hero_trace_reset(void);

#endif
