/* traffic.h -- der Strassenverkehr, `API[103]`.
 *
 * ---------------------------------------------------------------------
 * Aus dem ROM
 * ---------------------------------------------------------------------
 * `API[103]` -> `FUN_8c0230b4` -> `FUN_8c03a368(anzahl, radius)`.
 *
 * Das Trampolin holt ZWEI Werte und dreht sie dabei um:
 *
 *     uVar1 = pop();            erster Pop  -> radius
 *     uVar2 = pop();            zweiter Pop -> anzahl
 *     FUN_8c03a368(uVar2, uVar1);
 *
 * Im Korpus steht an allen 15 Aufrufstellen dasselbe Muster
 * `PUSH anzahl; PUSH radius; CALL_API 103`, mit anzahl aus {3, 5, 10} und
 * radius aus {50, 150}. Der Rumpf:
 *
 *     *0x8c2070c0 = 0;  *0x8c205998 = 0;
 *     if (*0x8c151d14 == 0) return;          <- keine Strassen, nichts zu tun
 *     radius *= 100;
 *     *0x8c2070c4 = radius;                  ( 5000 bzw. 15000)
 *     *0x8c2070c8 = radius + radius;         (10000 bzw. 30000)
 *     for (i = 0; i < 17; i++)               Fahrzeugtabelle 0x8c148928
 *         if (typtabelle[slot[i].typ] == 0) slot[i].gewicht = 0;
 *         else summe += slot[i].gewicht;
 *     if (summe == 0) { *0x8c205998 = 0; return; }
 *     *0x8c2070c0 = anzahl;  *0x8c205998 = 1;
 *
 * ---------------------------------------------------------------------
 * Woher die Positionen kommen -- die Frage aus todo.md (342)/(343)
 * ---------------------------------------------------------------------
 * Aus den **Strassen der `.ASW`**, nicht aus den Fussgaengerpfaden. Beleg
 * sind zwei Zeilen im Spawnrumpf von `FUN_8c03a368`:
 *
 *     eintrag[0x1e] = FUN_8c0b6cc4(0, *0x8c151d14 - 1);   Zufallsstrasse
 *     satz          = eintrag[0x1e] * 0x6c + *0x8c270d3c;
 *     FUN_8c098d44(&DAT_8c2070cc, eintrag + 6,
 *                  *(int*)(satz + 4) + eintrag[0x1f] * 0xc);
 *
 * `FUN_8c0b6cc4` ist der bestaetigte LCG (`API[48]`), `0x6c` = 108 Byte je
 * Strassensatz, `+4` ist genau der Punktzeiger, den der Strassenleser dort
 * ablegt, und `0xc` die POIN-Schrittweite. Ein Fahrzeug **wuerfelt eine
 * Strasse und laeuft deren Polylinie ab**; `eintrag[0x1f]` ist der
 * Punktindex darin.
 *
 * Die Kette dahinter steht schon im Port: `.ASW`s `WROA` liefert die Anzahl
 * (`0x8c151d14`, danach als Fuellindex wiederverwendet), jedes `ROAS`
 * schreibt einen 108-Byte-Satz (`FUN_8c0ba8d8`, Untertags `POIN`/`2BOX`/
 * `ROAE`) -- geparst in `asw_loader.c`s `g_roas`, byte-exakt gegen 578
 * echte Knoten geprueft. Der Port muss also nichts neu einlesen.
 *
 * ---------------------------------------------------------------------
 * Berichtigung zu ped_path.h
 * ---------------------------------------------------------------------
 * `ped_path.h` sagt noch "`API[103]` setzt Fahrzeuge darauf". Das gilt
 * nicht: eine vollstaendige Aufzaehlung aller Literale im Rumpf von
 * `FUN_8c03a368` enthaelt das Pfadfeld `0x8c25aa10` nicht (todo.md (343)).
 * Die Fussgaengerpfade und der Verkehr sind auf cd1 zwei getrennte Systeme.
 *
 * ---------------------------------------------------------------------
 * Wozu
 * ---------------------------------------------------------------------
 * Der Bodenschatten aus todo.md (329) zeichnet ueber objman-Objekte mit
 * `type_handle`. `API[152]` setzt den Schattenquader an einen FAHRZEUGtyp
 * (`FUN_8c023b50` -> `FUN_8c03eefc`, der einzige Aufrufer) -- deshalb gibt
 * es Schatten nur fuer Verkehr. Alles daran war verdrahtet ausser den
 * Fahrzeugen selbst; dieses Modul liefert sie.
 */
#ifndef HH_TRAFFIC_H
#define HH_TRAFFIC_H

/* Alles vergessen -- pro Levelskriptwechsel, wie die Fahrzeugtabelle. */
void traffic_reset(void);

/* Der Torwaechter aus dem ROM: 0 zurueck, wenn es keine Strassen gibt
 * (`*0x8c151d14 == 0`). `radius` wird wie dort mit 100 multipliziert und
 * gemerkt; verbraucht wird er noch nicht -- auf der DC begrenzt er, wie weit
 * vom Spieler entfernt nachgesetzt wird, und dafuer fehlt hier der
 * Nachsetzer. Rueckgabe ist die Zahl, die platziert werden SOLL. */
int  traffic_begin(int count, int radius);

/* Ein Fahrzeug auf eine gewuerfelte Strasse setzen. `aob_path` und
 * `archive` kommen aus der Fahrzeugtabelle in `asb_api.c`; `archive` darf
 * NULL sein, wenn das Modell im gemounteten Archiv liegt.
 * Rueckgabe: 1 wenn platziert. */
int  traffic_add(int type_handle, int type_space,
                 const char *aob_path, const char *archive);

/* Ein Bild weiter entlang der Polylinie. */
void traffic_tick(float dt);

/* Wie viele Fahrzeuge wirklich stehen -- der Messwert, der "verdrahtet" von
 * "platziert" trennt. */
int  traffic_count(void);

/* Position und Wegzustand eines Fahrzeugs; 0 wenn es den Platz nicht gibt. */
int  traffic_get(int i, float out_pos[3], int *out_road, int *out_point);

/* Wie viele Strassenknoten der aktuelle Level ueberhaupt hat -- die
 * Kontrollgroesse fuer den Selbsttest. */
int  traffic_road_count(void);

#endif /* HH_TRAFFIC_H */
