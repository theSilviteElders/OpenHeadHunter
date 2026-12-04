#ifndef HH_CHOICE_MENU_H
#define HH_CHOICE_MENU_H

/* (985) API[327] -- die Auswahlabfrage ("DO YOU WANT TO CLIMB THE ROPE:YES:NO:").
 *
 * ROM
 * ---
 * FUN_8c027094 -> FUN_8c0c83b8 (G_8c270b40 = 0, der Cursor) -> FUN_8c0c8130:
 *   - Modus merken (FUN_8c073980), Modus 8 setzen (FUN_8c073870(8)).
 *   - Den Text an ':' zerlegen, hoechstens 150 Stuecke: das erste ist der
 *     TITEL (0x8c26f2d0), jedes weitere eine OPTION (0x8c26f3d0, je 40 Byte).
 *     G_8c151cb8 = Zahl der Optionen.  Breiten ueber die Schrift
 *     0x8c151cd0 (FUN_8c0e9ab4) -- ein NAME, Vorgabe "Font_Estile"; nur das
 *     Debugmenue (0x8c04f352) setzt "DebugFont".
 *   - Hoehe: Titel = Zeilenhoehe lh (Schrift+0x212a), je Option lh + 1;
 *     ueber 460 Pixel wird in eine neue SPALTE umgebrochen (G_8c151cbc =
 *     Optionen je Spalte).  Kastenmass G_8c270b48/G_8c270b4c.
 *   - FUN_8c04efe0(0): eine VERSCHACHTELTE Hauptschleife, die Bilder zeichnet
 *     und den Rueckruf des Modus ruft, bis er 0 liefert.  Danach der alte
 *     Modus; Rueckgabe G_8c151cc0.
 * Modus 8 = {Flaggen 0x241, FUN_8c0c8490} (Tabelle 0x8c14b500).  Der Rueckruf:
 *   - Achse aus *(float *)0x8c23eca4, sonst Kreuz (Taste 14) = -1.
 *   - Sperre G_8c151cc4 (Anfang 10 Bilder): laeuft sie, zaehlt sie herunter
 *     und faellt bei ruhendem Stick (|a| <= 0,5) auf 0.
 *   - ohne Sperre: Achse 2 (Bestaetigen) -> Ergebnis = Cursor + 1, Ende;
 *     Achse 3 (Abbrechen) -> Ergebnis = Optionenzahl, Ende;
 *     a > 0,5 -> Cursor - 1 (Umlauf), a < -0,5 -> Cursor + 1; Sperre 3.
 *   - Zeichnen: Viereck (Alpha 128) von (x0-2, y0-2) bis (Spalten*B, H),
 *     Titel weiss bei (x0, y0) = (10, 40), Option i bei
 *     (Spalte*B + x0, (Zeile + 2)*lh + y0), gewaehlt 0xff00ff00, sonst
 *     0xffbbbbbb.
 *
 * PORT
 * ----
 * Statt der verschachtelten Schleife haelt das rufende Skript an (wie
 * interaction_mode.c): ein Platzhalter liegt auf dem Stapel, beim Ende wird
 * die Antwort hineingeschrieben.  Der Spieler steht still; die Welt laeuft
 * weiter (wie beim Modaldialog API[351]).
 * HH_CHOICE_AUTO=<bilder>[:<antwort>] beantwortet unbeaufsichtigt (Vorgabe:
 * Option 1), HH_API327=0 = alter Stummel (gibt 0 zurueck). */

struct asb_script;

/* 1 = geoeffnet und das Skript wartet, 0 = nichts zu fragen. */
int  choice_menu_open(struct asb_script *s, const char *text);
int  choice_menu_active(void);
int  choice_menu_blocks(struct asb_script *s);
void choice_menu_init(void);

#endif
