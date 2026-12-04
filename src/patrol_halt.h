#ifndef HH_PATROL_HALT_H
#define HH_PATROL_HALT_H

/* patrol_halt -- die Haltepunkte einer Patrouillenroute. (751)
 *
 * ================= Grundlage im ROM =================
 *
 * Eine eigene Tabelle bei `0x8c241f3c`, Schrittweite **0x58**, hoechstens
 * **8** Eintraege (`DAT_8c14b654` zaehlt sie). Je Eintrag:
 *
 *     +0x00  der Pfad (Zeiger in die registrierte Pfadtabelle 0x8c24fa04)
 *     +0x04  bis zu **20** Knotennummern
 *     +0x54  wie viele davon belegt sind
 *
 * Drei Funktionen fassen sie an, und nur drei -- die Literalsuche ueber
 * `0x8c241f3c`/`0x8c241f40`/`0x8c14b654` findet alle Stellen im Bereich
 * `0x8c07ab48..0x8c07ad50`:
 *
 *   `FUN_8c07ab84(pfad, pos)`  haengt an. Ueber `FUN_8c0a1d7c(pfad, pos)`
 *       wird die Weltposition erst zu einer KNOTENNUMMER. Die zwei
 *       Fehlermeldungen benennen die Grenzen selbst: "Too many halt points
 *       in patrol path..." (20) und "Too many patrol paths. Increase
 *       MAX_PATROL_PATHS..." (8). Das ist `API[574]`.
 *   `FUN_8c07ab48()`           setzt alles zurueck, aus `FUN_8c094e6c`,
 *       dem belegten Level-Vollreset.
 *   `FUN_8c07ac9c(pfad, knoten)` fragt **"ist dieser Knoten ein
 *       Haltepunkt?"** -- zwei geschachtelte Schleifen, Rueckgabe 0/1.
 *
 * **Der Leser war fast unsichtbar.** Ueber die Ghidra-Symbolnamen fand sich
 * nur ein Schreiber und ein Ruecksetzer -- `FUN_8c07ac9c` rechnet die
 * Adressen selbst aus (`i * 0x58 + -0x73dbe0c0`) und nennt `DAT_8c14b654`
 * nie. Erst die Suche nach der Adresse als LITERAL im Rohdisassemblat hat
 * ihn gezeigt. Ohne sie waere der Schluss "tote Daten" gewesen -- falsch.
 *
 * ---- Was ein Haltepunkt bewirkt ----
 *
 * Sein einziger Verbraucher ist `FUN_8c0635e0`, ein Gegner-Zielhandler:
 *
 *     if (knoten.verbindungen == 1 || FUN_8c07ac9c(pfad, knoten)) {
 *         FUN_8c0e0e00(gegner, 0, 0x5a);
 *         FUN_8c0e0a4c(gegner, 0, 1);
 *     }
 *
 * Ein Haltepunkt wirkt also **genau wie eine Sackgasse**: an beiden haelt
 * der Patrouillierende an. `0x5a` = **90** -- bei 30 Bildern je Sekunde
 * drei Sekunden. Die zwei `FUN_8c0e0...` sind Subgoal-Schieber aus
 * derselben Familie wie (728)s `FUN_8c0e1ec0`.
 *
 * ================= Was dieser Port daraus macht =================
 *
 * Die DC haelt den Pfad als Zeiger; dieser Port kennt Pfade als Index in
 * `AgdFile.paths[]`, also ist der Schluessel hier der Index. Die Umrechnung
 * Position -> Knoten macht `patrol_halt_add()` selbst: der naechste Punkt
 * des Pfades in der XZ-Ebene, wie es der Patrouillenlaeufer beim Anfangen
 * auch schon tut.
 *
 * Was `FUN_8c0a1d7c` GENAU rechnet, ist nicht gelesen -- die Funktion ist
 * FPU-verkleistert. "Naechster Punkt" ist die naheliegende Deutung und
 * steht hier als solche, nicht als Befund. **Gemessen** an den drei auf cd1
 * erreichbaren Skripten (34 Haltepunkte -- genau die 46 des Korpus minus
 * S69_DNs 12, dessen Archiv auf cd1 fehlt):
 *
 *     21 von 34 landen **hoechstens 2 Einheiten** vom Knoten entfernt
 *     13 liegen weiter weg, von 23 bis 571 Einheiten
 *
 * Die Mehrheit spricht fuer die Deutung -- der Autor hat die Punkte auf die
 * Knoten gesetzt. Die dreizehn anderen sprechen dagegen, dass sie die ganze
 * Wahrheit ist: entweder rechnet `FUN_8c0a1d7c` auf die STRECKE zwischen
 * zwei Knoten statt auf den Knoten, oder es gibt eine zweite Regel. Das ist
 * die offene Frage dieses Moduls, und sie ist hier notiert statt geglaettet.
 */

#define PATROL_HALT_MAX_PATHS   8     /* MAX_PATROL_PATHS, aus der Fehlermeldung */
#define PATROL_HALT_MAX_POINTS  20    /* 0x14, ebenso */
#define PATROL_HALT_FRAMES      90    /* 0x5a in FUN_8c0635e0, bei 30 Hz = 3 s */

#include "agd_loader.h"   /* AgdPath ist ein typedef, keine benannte Struktur */

/* API[574]: Weltposition -> naechster Knoten von `path`, und den anhaengen.
 * Rueckgabe: die Knotennummer, oder -1 (Pfad leer, Tabelle voll). */
int  patrol_halt_add(int path_index, const AgdPath *path,
                     float x, float y, float z);

/* FUN_8c07ac9c: ist `node` auf `path_index` ein Haltepunkt? */
int  patrol_halt_is(int path_index, int node);

/* Wie viele Haltepunkte ein Pfad hat (0, wenn er keiner ist). */
int  patrol_halt_count(int path_index);

/* FUN_8c07ab48, aus dem Level-Vollreset. */
void patrol_halt_reset(void);

/* HH_PATROL_HALT=0 schaltet das Anhalten ab (Kontrollarm), =1 ist Vorgabe.
 * HH_PATROL_HALT_TRACE=1 druckt jeden eingetragenen Punkt und jeden Halt. */
int  patrol_halt_enabled(void);
int  patrol_halt_tracing(void);

#endif /* HH_PATROL_HALT_H */
