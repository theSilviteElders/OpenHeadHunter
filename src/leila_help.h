#ifndef HH_LEILA_HELP_H
#define HH_LEILA_HELP_H

/* leila_help -- das Menue-Meldungsfenster der Hilfetexte. (756)
 *
 * ================= Grundlage im ROM =================
 *
 * `API[602]` hiess `show_menu_message_box` und trug die Absage "No menu
 * system exists on this port". Die ist ueberholt -- dieser Port hat seit
 * (565)-(588) ein Pausenmenue, seit (670) ein Hauptmenue und seit (676) ein
 * VR-Menue --, und was der Eintrag zeigt, ist ausserdem vollstaendig
 * belegt. Drei Eintraege gehoeren zusammen:
 *
 *   `API[600]` -> `FUN_8c094660`  laedt **sechs** Dateien `LEILA_HELP_<n>.TXT`
 *       (n = 0..5) und legt sie in einer Tabelle von 6 x 12 Byte ab
 *       (`FUN_8c09bf34(..., 0x48)`), je Satz drei Zeichenkettenzeiger.
 *   `API[601]` -> `DAT_8c150e54 = n`  waehlt den Satz.
 *   `API[602]` -> `FUN_8c094700`  zeigt ihn.
 *
 * ---- Was in den drei Zeigern steht ----
 *
 * `FUN_8c094454` liest die Datei und teilt sie an den ersten **zwei**
 * Zeilenumbruechen: erste Zeile -> `+0x00`, zweite -> `+0x04`, **der ganze
 * Rest** -> `+0x08`. Die Dateien sagen selbst, was das ist:
 *
 *     Normal mode and the action button          <- Titel
 *     How to interact with objects!              <- Frage
 *     Use the analog stick to walk up to an ...  <- Rumpf
 *
 * Das sind die Lernhilfen des VR-Trainings, und `API[600]`s Etikett
 * (`init_leila_hints`) war schon richtig -- nur hat niemand die drei
 * zusammengehaengt.
 *
 * ---- Die Masse des Fensters ----
 *
 * `FUN_8c094700` setzt einen Mindestzaehler von **10** Bildern
 * (`_DAT_8c2d345c`), haengt `FUN_8c0948d2` als Bildhaken ein
 * (`FUN_8c073eba(0x207, ...)`) und zeigt den Hinweis `0x6d` bei (0x140,
 * 0x185) mit Zeile **0x3a** der `STRING_COLLECTION.CSV` -- derselbe
 * Hinweismechanismus wie in (744).
 *
 * `FUN_8c0948d2` zeichnet zwei Rechtecke (`0x80000000` und `0xff000000`,
 * also halbdurchsichtiges und volles Schwarz) und darueber drei Bloecke:
 *
 *     Zeile 1  Schrift `Font_Options_Small`, Farbe 0xffffffff
 *     Zeile 2  Schrift `Font_menu`,          Farbe 0xffff6000  (orange)
 *     Zeile 3  Schrift `Font_menu`, ueber FUN_8c0e8854 mit Breite 0x22b
 *
 * Zwischen den Bloecken bleibt je eine Zeile frei (`local_c = local_c + 1`).
 * Gesetzt wird bei **x = 0x55 = 85**, **y = Zeile * 0x14 + 0x73**, also
 * Zeilenhoehe 20 ab 115.
 *
 * `FUN_8c0947ce` ist der Umbruch, und er ist eine SCHLEIFE, kein einmaliges
 * Kuerzen: solange die gemessene Breite (`FUN_8c0e9ab4`) groesser als
 * **0x1d6 = 470** ist, sucht `FUN_8c094776` die letzte passende Wortgrenze
 * und schneidet dort; der Rest kommt in die naechste Zeile. Gezeichnet wird
 * ueber `FUN_8c0e8460` -- die Funktion mit der Gross-/Kleinschreibungsregel
 * aus (744).
 *
 * Geschlossen wird erst, wenn der Zaehler abgelaufen ist, und dann auf
 * **einen von drei** Knoepfen: `FUN_8c08d910(pad, 6|2|3)`.
 *
 * ================= Was dieser Port daraus macht =================
 *
 * Der Lader sucht die Dateien unter den Asset-Wurzeln; im Korpus liegen sie
 * nur in einem Archiv (`S01_04_MOVIE`), deshalb wird jede Archivmappe
 * durchgesehen statt ein Pfad geraten. Die Sprache kommt aus
 * `g_config.language`, die Mappennamen sind die der Platte (ENGLISH,
 * GERMAN, FRENCH, SPANISH, ITALIAN) -- `locale.h` fuehrt nur vier Felder,
 * die Platte hat fuenf Mappen, und das ist hier kein Widerspruch, sondern
 * ein anderer Traeger.
 *
 * ---- Was hier NICHT gebaut ist ----
 *
 * Zwei Dinge des DC-Fensters fehlen, und zwar benannt statt verschwiegen:
 *
 *   Die zwei **Hintergrundrechtecke**. `FUN_8c0948d2` schiebt sie ueber
 *       `(*_DAT_8c1899f4)(...)` mit `0x80000000` und `0xff000000` in die
 *       Zeichenliste; dieser Port hat fuer diesen Haken keine Flaechenroutine,
 *       und eine zu erfinden hiesse, die Masse zu raten -- der Aufruf gibt
 *       vier Eckpunkte aus einem Stapelfeld weiter, das Ghidra in Floatpaaren
 *       zerlegt. Der Text steht deshalb direkt auf dem Bild.
 *   Der **Hinweis 0x6d** aus `FUN_8c0822cc(0x6d, 0x140, 0x185, 0, 0x3a)`.
 *       Die Hinweisschicht dieses Ports (`indicator.c`, `use_prompt.c`) kann
 *       ihn, die Zeile 0x3a der `STRING_COLLECTION.CSV` ist da -- aber die
 *       Kopplung an dieses Fenster ist ungeprueft, und eine ungepruefte
 *       Kopplung ist kein Gewinn.
 */

#define LEILA_HELP_COUNT    6        /* die Schleife in FUN_8c094660 */
#define LEILA_HELP_LINES    3        /* 12 Byte je Satz, drei Zeiger */
#define LEILA_HELP_WRAP   470.0f     /* 0x1d6, die Umbruchbreite */
#define LEILA_HELP_X        85       /* 0x55 */
#define LEILA_HELP_Y0      115       /* 0x73 */
#define LEILA_HELP_STEP     20       /* 0x14 */
#define LEILA_HELP_BODY_W  555       /* 0x22b, die Breite der dritten Zeile */
#define LEILA_HELP_HOLD     10       /* _DAT_8c2d345c */
#define LEILA_HELP_PROMPT  0x3a      /* Zeile 58 der STRING_COLLECTION.CSV */
#define LEILA_HELP_IND     0x6d      /* der Hinweis aus FUN_8c0822cc */

/* Die zwei Schriften und die zwei Farben, wie FUN_8c0948d2 sie nennt. */
#define LEILA_HELP_FONT_TITLE "Font_Options_Small"
#define LEILA_HELP_FONT_BODY  "Font_menu"
#define LEILA_HELP_COL_TITLE  0xffffffffu
#define LEILA_HELP_COL_ASK    0xffff6000u

/* API[600]: die sechs Dateien laden. Rueckgabe: wie viele gelesen wurden. */
int  leila_help_load(void);

/* API[601]/API[602]. */
void leila_help_select(int index);
int  leila_help_selected(void);
void leila_help_show(void);
/* Den Bildhaken einhaengen -- `leila_help_show()` tut es selbst, wie
 * FUN_8c094700 seinen Haken erst beim Anzeigen setzt. */
void leila_help_install(void);
void leila_help_dismiss(void);
int  leila_help_active(void);

/* Ein Bild des Fensters. `confirm` = einer der drei Knoepfe liegt an.
 * Rueckgabe 1, wenn das Fenster in diesem Bild geschlossen hat. */
int  leila_help_tick(int confirm);

/* Wie viele Bilder der Mindestzaehler noch laeuft (0 = entlassbar). */
int  leila_help_hold_left(void);

/* Eine der drei Zeilen des gewaehlten Satzes, nie NULL. */
const char *leila_help_line(int index, int line);

/* Der Umbruch aus FUN_8c0947ce: `text` in Zeilen zerlegen, die bei der
 * gegebenen Messfunktion hoechstens `LEILA_HELP_WRAP` breit sind. Schreibt
 * bis `max` Zeiger in `out` (Zeiger in `buf`, das beschrieben wird).
 * Rueckgabe: Zahl der Zeilen. `measure` darf NULL sein -- dann wird nach
 * Zeichenzahl umgebrochen, was fuer den Selbsttest reicht. */
int  leila_help_wrap(const char *text, char *buf, int buf_size,
                     const char **out, int max,
                     float (*measure)(const char *, void *), void *ctx);

void leila_help_reset(void);

/* HH_LEILA_HELP_TRACE=1 druckt das Laden, jede Auswahl und jeden Umbruch.
 * HH_LEILA_HELP_TEST=1 rechnet den Umbruch einmal nach und prueft, dass kein
 * Wort verloren geht. */
int  leila_help_tracing(void);
void leila_help_selftest(void);

#endif /* HH_LEILA_HELP_H */
