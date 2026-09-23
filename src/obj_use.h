#ifndef HH_OBJ_USE_H
#define HH_OBJ_USE_H

/* obj_use -- die BENUTZUNGSGESTE: welches Objekt Jack gerade benutzen kann,
 * und was beim Druck auf die Aktionstaste passiert. (743)
 *
 * ================= Grundlage im ROM =================
 *
 * Zwei Funktionen, beide aus dem Bildtakt `FUN_8c04ceac` heraus, und zwar
 * in dieser Reihenfolge (0x8c04d4c2 .. 0x8c04d4fc):
 *
 *     if (FUN_8c073980() != 5) ueberspringen;      // nur im LEVEL (Modus 5)
 *     if (*(float*)0x8c2e1b10 != 0.0f) ueberspringen;
 *     FUN_8c09ddfc();                              // die SUCHE
 *     if (*(float*)0x8c2e1b10 != 0.0f) ueberspringen;
 *     if (FUN_8c08d890(pad, 2) != 0.0f)            // die AKTIONSTASTE
 *         FUN_8c09e114();                          // -> Ereignis 6
 *
 * Padachse **2** ist dieselbe, die (728) fuer den lautlosen Angriff
 * gefunden hat: auf der DC macht EINE Taste beides, und welches System sie
 * bekommt, entscheidet sich daran, wer ein Ziel hat. Dieser Port legt sie
 * auf `E` und laesst dem Angriff (Taste `Q`) den Vortritt -- siehe
 * [[reference_pad_mapping]] und `hero_stealth.h`.
 *
 * ---- `FUN_8c09ddfc`: die Suche, Zeile fuer Zeile ----
 *
 *     DAT_8c151480 = 0;                         // kein Ziel
 *     if (!DAT_8c152510) return;                // kein Held
 *     if (_DAT_8c2e1ad8 || _DAT_8c2e1b9c != 0 ||
 *         _DAT_8c2e1d3c != 0 || _DAT_8c2e1b6c) return;   // vier Sperren
 *     for (i = 0; i < DAT_8c15251c; i++) {
 *         o = DAT_8c2e3518[i];
 *         if (o[0] != 3 || !o[3] ||             // Typ 3, sichtbar
 *             !*(u16*)(o+0x1e0) ||              // mindestens EIN Skript
 *             !*(u8*)(o+0x1ea)) continue;       // und ein Symbol
 *         d = FUN_8c01155a(&DAT_8c2e1a64, pos); // QUADRAT des Abstands
 *         if (d > 25600) continue;              // 160 Einheiten
 *         if (d >= 1600 && !FUN_8c09dcf8(o)) continue;  // 40: der Kegel
 *         for (k = 0; k < *(u16*)(o+0x1e0); k++)
 *             if (FUN_8c0ce4c6(o->skript[k], 6) &&      // HANDLER fuer 6!
 *                 d < _DAT_8c24d50c) {
 *                 _DAT_8c24d50c = d;
 *                 DAT_8c151480  = o->skript[k];
 *                 _DAT_8c24d508 = o;
 *             }
 *     }
 *
 * Das entscheidende Kriterium steht in `FUN_8c0ce4c6(skript, 6)`: die
 * Funktion durchsucht die Sprungtabelle des Skripts (`skript+0x1c`,
 * `skript+0xa4` Eintraege) nach dem Ereignistyp. **Benutzbar ist ein
 * Objekt genau dann, wenn eines seiner angehaengten Skripte einen
 * Ereignis-6-Handler hat.** Damit schliesst sich der Kreis zu (741): dass
 * Ereignis 6 in den HQ-Skripten die Kennung des benutzten Objekts traegt,
 * ist keine Konvention dieser Skripte, sondern die Bauart der Engine.
 *
 * `FUN_8c09dcf8(o)` ist der Kegeltest: `FUN_8c098d44` baut die Drehung vom
 * Heldenanker (`DAT_8c2e1a64`) zum Objekt, davon wird die Heldengierung
 * (`_DAT_8c2e1a9c`) abgezogen, **pi** addiert (0x8c09dd88 -- Jacks Modell
 * blickt nach -Z, siehe (728)), alle drei Winkel gewickelt
 * (`FUN_8c06f842` = 3x `FUN_8c06f62c`), und dann gilt
 * `|Gierung| < 0.872665` -- **50 Grad** (0x8c09dd94).
 *
 * Darauf folgt im Original noch ein Sichttest: `FUN_8c0476e0(DAT_8c148ce0,
 * ...)` gegen den `_dec`-Baum, von Jacks Anker auf Hoehe **+80**
 * (0x8c09e030) zur Objektmatrix. Trifft etwas dazwischen, verschwindet das
 * Symbol wieder.
 *
 * ---- `FUN_8c09e114`: der Druck ----
 *
 *     if (DAT_8c151480 && abstand < 25600 && DAT_8c15147c)
 *         FUN_8c0dc278(DAT_8c151480, 6, _DAT_8c24d508, 0);
 *     else
 *         FUN_8c0dc278(DAT_8c151480, 6, -1, 0);
 *
 * Es wird also IMMER gemeldet -- ohne Ziel mit **-1**. Das erklaert die
 * `-1`-Zeile in todo.md (118)s Senderliste.
 *
 * ================= Was dieser Port daraus macht =================
 *
 * Die vier Sperren (`0x8c2e1ad8` usw.) sind Heldenzustaende, die dieser
 * Port nicht fuehrt; statt sie zu erraten, prueft er nur, was er hat.
 * `obj+0x1ea` ist `GameObject.state_machine` (object.h): die DC schreibt
 * dort beim Anhaengen eines Skripts 0x35 und reicht den Wert als letztes
 * Argument an das Anzeigewidget `FUN_8c0822cc(0x69, 0x46, 0x1a4, 5, ...)`
 * weiter. Dieser Port fuehrt ihn mit, zeichnet aber noch kein Symbol --
 * das waere eine eigene Schicht.
 */

struct GameObject;

/* 0x8c09df30 / 0x8c09df34 -- QUADRATE, die DC vergleicht nie die Wurzel. */
#define OBJ_USE_RANGE2   25600.0f   /* 160 Einheiten */
#define OBJ_USE_NEAR2     1600.0f   /*  40 Einheiten: darunter kein Kegel */
#define OBJ_USE_CONE      0.872665f /* 0x8c09dd94 = 50 Grad */
#define OBJ_USE_EYE          80.0f  /* 0x8c09e030 */

/* Ein Bild der Suche. `hero` darf NULL sein (dann gibt es kein Ziel). */
void obj_use_tick(const struct GameObject *hero);

/* Das gefundene Ziel als OBJEKTPLATZ, oder -1. */
int  obj_use_target(void);
/* Der Skriptplatz, dessen Sprungtabelle Ereignis 6 traegt, oder -1. */
int  obj_use_script(void);
/* `obj+0x1ea` des Ziels (0 = keins) -- das Symbol, das die DC anzeigt. */
int  obj_use_icon(void);
/* 1, wenn die Sichtlinie frei ist (DC: `DAT_8c15147c`). */
int  obj_use_visible(void);

/* Die Aktionstaste wurde gedrueckt. Feuert Ereignis 6 wie `FUN_8c09e114`
 * -- mit dem Objektplatz, oder mit -1, wenn nichts in Reichweite ist.
 * Rueckgabe: der gemeldete Wert. */
int  obj_use_press(void);

void obj_use_reset(void);

/* HH_OBJ_USE=0 schaltet die Suche ab, HH_OBJ_USE_TRACE=1 druckt jeden
 * Zielwechsel, HH_OBJ_USE_TEST=<Bild> listet einmal alle Kandidaten mit
 * Abstand und Winkel und drueckt in diesem Bild die Taste. */

#endif /* HH_OBJ_USE_H */
