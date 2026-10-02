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
 *         dxz = FUN_8c011574(&DAT_8c2e1a64, pos);  // WAAGERECHTES Quadrat
 *         d3  = FUN_8c01155a(&DAT_8c2e1a64, pos);  // RAEUMLICHES Quadrat
 *         if (d3 > 25600) continue;             // 160 Einheiten, RAEUMLICH
 *         if (dxz >= 1600 && !FUN_8c09dcf8(o)) continue;  // 40: der Kegel
 *         for (k = 0; k < *(u16*)(o+0x1e0); k++)
 *             if (FUN_8c0ce4c6(o->skript[k], 6) &&      // HANDLER fuer 6!
 *                 dxz < _DAT_8c24d50c) {
 *                 _DAT_8c24d50c = dxz;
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
 * **(745) Die beiden Abstaende sind NICHT derselbe**, und das steht nur im
 * Rohdisassemblat (Ghidras `CONCAT44`-Brei verdeckt es): `FUN_8c011574`
 * rechnet mit `mov #8,r0` nur ueber die Komponenten 0 und 2, ist also
 * **waagerecht**; `FUN_8c01155a` macht drei `fsub` und ein
 * `fipr fv0,fv0`, ist also **raeumlich**. Die DC benutzt sie an drei
 * Stellen verschieden:
 *   0x8c09def2  `fcmp/gt 25600, d3`   -- die Reichweite ist RAEUMLICH;
 *   0x8c09df02  `fcmp/gt d_xz, 1600`  -- die Kegelschwelle WAAGERECHT;
 *   0x8c09df58  Bestwert gegen `@(52,r15)` = **d_xz** -- das "naechste"
 *               Objekt wird WAAGERECHT gewaehlt, die Hoehe zaehlt nicht.
 * Und 0x8c09dfb0 vergleicht denselben waagerechten Bestwert noch einmal
 * gegen 25600, bevor der Hinweis erscheint: ein Ziel kann raeumlich in
 * Reichweite und trotzdem zu weit fuer den Hinweis sein.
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
 * ---- Der Hinweis auf dem Bildschirm ----
 *
 * Der Schwanz von `FUN_8c09ddfc` zeigt ihn:
 *
 *     FUN_8c0822cc(0x69, 0x46, 0x1a4, 5, *(u8*)(objekt + 0x1ea));   // zeigen
 *     FUN_8c0824d0(0x69, 5, 1);                                      // verbergen
 *
 * Das ist das schon portierte **Indicator**-System (indicator.h), Kennung
 * 0x69 = 105, Ort (0x46, 0x1a4) = **(70, 420)** im 640x480-Raum, 5 Bilder
 * Blende. Und das letzte Argument ist keine Symbolnummer, sondern eine
 * **Zeile aus STRING_COLLECTION.CSV**: `FUN_8c0822cc` kopiert
 * `DAT_8c2e2f0c[nummer]`, und diese Tabelle fuellt `FUN_8c07b7f8` mit
 * `FUN_8c07b3b8(&DAT_8c2e2f0c, "...Locale\String_Collection.csv", 0xae)`
 * -- 174 Zeilen, 0-basiert, genau die Zeilenzahl der Datei.
 *
 * Damit ist `obj+0x1ea` das **VERB** des Hinweises, und der Block um den
 * Vorgabewert 0x35 liest sich von selbst:
 *
 *     50 Dismount   51 New objective   52 New file   53 **Action**
 *     54 Pick up    55 Open            56 Move       57 Stealth
 *
 * `link_script` stempelt 53 = "Action". Das Korpus bestaetigt es von der
 * anderen Seite: `API[43]` (der einzige Setzer) wird an 54 Stellen mit genau
 * vier Werten gerufen -- **0** (46x, Hinweis aus), **53**, **55** ("Open")
 * und 1. "Stealth" (57) gehoert zum lautlosen Angriff aus (728), "Move" (56)
 * zum Kistenschieben, "Dismount" (50) zu den `DISMOUNT_*`-DYNO-Saetzen, die
 * agd_loader.h aufzaehlt.
 *
 * Zwei Tore stehen davor:
 *   `DAT_8c151474` -- **API[599]** (`FUN_8c02aa54`) schaltet den Hinweis ab;
 *                     ohne ihn wird nichts gezeigt, gedrueckt werden darf.
 *   `DAT_8c151478` -- jeder `FUN_8c073870` (Spielmoduswechsel) setzt ihn auf
 *                     1, und dann bleibt der Hinweis **5 Bilder** aus. Eine
 *                     Entprellung, damit er nach einem Moduswechsel nicht
 *                     aufblitzt.
 * Ist die Sichtlinie verdeckt, kehrt die DC zurueck, **ohne** zu verbergen --
 * der Hinweis bleibt stehen, wie er war.
 *
 * ================= Was dieser Port daraus macht =================
 *
 * (746) Die Sperren sind KEINE fremden Globale: der Heldenkontext liegt bei
 * 0x8c2e1a14, also sind es Felder davon --
 *   0x8c2e1b10 = **ctx+0xfc**  der Rennfaktor (hero_input.h, hero_run_factor())
 *   0x8c2e1b9c = **ctx+0x188** Bildzaehler einer geskripteten Heldenaktion
 *                (gegen ctx+0x18c, Zustand ctx+0x194 = 0x4d/0x4e --
 *                FUN_8c01c694, FUN_8c0b4306)
 *   0x8c2e1ad8 = ctx+0xc4, 0x8c2e1b6c = ctx+0x158, 0x8c2e1d3c = ctx+0x328:
 *                offen, und NICHT geraten. todo.md (711) findet dieselbe
 *                Gruppe in der Kamerataste wieder.
 * Gebaut sind drei Tore: Spielmodus 5 (0x8c04d4c8), `hero_run_factor() == 0`
 * und `player_control_enabled()` als Portgegenpart zu ctx+0x188.
 * `obj+0x1ea` ist `GameObject.state_machine` (object.h). Die Entprellung
 * nach dem Moduswechsel erkennt dieses Modul selbst, indem es
 * `game_mode_get()` mitfuehrt -- die DC bekommt sie in `FUN_8c073870`
 * gesetzt, wo der Port keinen Haken hat.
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
/* `obj+0x1ea` des Ziels (0 = keins) -- die Zeile aus STRING_COLLECTION.CSV,
 * also das VERB des Hinweises. */
int  obj_use_verb(void);
/* 1, wenn die Sichtlinie frei ist (DC: `DAT_8c15147c`). */
int  obj_use_visible(void);
/* Der WAAGERECHTE Abstand zum Ziel (0x8c24d50c), oder 0. */
float obj_use_distance(void);

/* Die Aktionstaste wurde gedrueckt. Feuert Ereignis 6 wie `FUN_8c09e114`
 * -- mit dem Objektplatz, oder mit -1, wenn nichts in Reichweite ist.
 * Rueckgabe: der gemeldete Wert. */
int  obj_use_press(void);
/* (847) FUN_8c09e400: use an inventory item on the nearest object whose
 * script handles event 17 -- the ITEM page's path for e.g. the Medallion */
int  obj_use_item(const struct GameObject *hero, int item_id);
/* the two halves: the search (script slot or -1, *arg = object or -1) and
 * the send, so a caller can act in between */
int  obj_use_item_find(const struct GameObject *hero, int item_id, int *arg);
void obj_use_item_fire(int script, int arg, int item_id);

/* API[599] / FUN_8c02aa54 -> DAT_8c151474. Vorgabe: an. */
void obj_use_set_prompt_enabled(int on);
int  obj_use_prompt_enabled(void);

void obj_use_reset(void);

/* HH_OBJ_USE=0 schaltet die Suche ab, HH_OBJ_USE_TRACE=1 druckt jeden
 * Zielwechsel, HH_OBJ_USE_TEST=<Bild> listet einmal alle Kandidaten mit
 * Abstand und Winkel und drueckt in diesem Bild die Taste. */

#endif /* HH_OBJ_USE_H */
