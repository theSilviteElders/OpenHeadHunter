#ifndef HH_BANKHACK_H
#define HH_BANKHACK_H

/* (987) Das BANKHACK-Raetsel hinter API[398] -- die LOGIK, ohne Grafik.
 *
 * ROM: FUN_8c0aa138 (Rahmen), Haken FUN_8c0aa328 (je Bild), FUN_8c0a9b68
 * (Brett), FUN_8c0a9b24 (Folge), FUN_8c0aa034 (Setzen), FUN_8c0aa2aa
 * (Vergleich).  Zeitbasis G_8c147b28 (Sekunden).
 *
 *   Stufe G_8c25aeac, Ziel G_8c25aeb0, Stempel G_8c25aeb8.
 *   Weichen Stufe und Ziel ab, gleitet die Kamera (Fortschritt
 *   G_8c25aeb4 = Stufe + 0,6665 * dt); nach 1,5 s oder auf Druck wird das
 *   Ziel zur Stufe.  Beim Eintritt:
 *     1/3/5  Brett (Stufe-1)>>1 einrichten: 2x2, 3x2, 3x3; CODE je Feld aus
 *            der Vorlage 0x8c1518dc + rand(0,3)*16 (rand schliesst hi aus,
 *            also Vorlage 0..2); EINGABE je Feld = 4 (leer).
 *     2/4/6  Cursor (1,1), Folge FUN_8c0a9b24.
 *   Stufe 1/3/5 (CODE ZEIGEN): nach 15 s oder auf Druck Ziel + 1.
 *   Stufe 2/4/6 (EINGEBEN), Limit L = 15/15/20 s (0x8c13cc3c):
 *     t > L + 8          -> Ergebnis 1 (Game Over), Ende (0x8c0aa9a6).
 *     t > L + 3          -> Auswertung, falls noch Versuche (G_8c25aecc, 3):
 *                           geloest -> Ziel + 1; sonst Versuch - 1 und,
 *                           falls noch einer bleibt, zurueck zum Zeigen
 *                           (Stufe 2 -> 1, sonst Stufe - 3).  Ohne Versuch
 *                           passiert nichts mehr -- bis L + 8.
 *     t < L              -> Cursor (Kreuz/Stick, an den Rand geklemmt;
 *                           "hoch" = Zeile + 1, Zeile 0 liegt unten);
 *                           eine der vier Tasten setzt Wert 0..3 ins Feld.
 *                           Gleicht die Eingabe dem Code, springt t auf L
 *                           (Ansage "EncriptionCodeVerified_1/_2").
 *     t >= L ungeloest   -> Ansage "EncriptionCodeError_1/_2".
 *   Ansagen sind SPRACHSTROEME (STREAMS/<name>.ADP, Kanal 3): vorbereitet
 *   beim Loesen bzw. Zeitablauf, gestartet bei der Auswertung L + 3.
 *   Stufe 7: nach 4,5 s Ergebnis 2.
 *   G_8c1518c4 = 0 von aussen -> Ergebnis 0.
 */

typedef struct {
    int   dx, dy;      /* Cursorschritt -1/0/+1 dieses Bildes (Flanke) */
    int   button;      /* gedrueckte Aktionstaste 0..3, -1 = keine     */
    int   press;       /* irgendeine Taste (beschleunigt Uebergaenge)  */
} BankhackInput;

void bankhack_start(void);
/* Ein Bild.  Rueckgabe: -1 = laeuft, sonst Ergebnis 0/1/2 (G_8c25aed0). */
int  bankhack_tick(float dt, const BankhackInput *in);
int  bankhack_active(void);

/* Fuer Zeichner und Spur. */
int         bankhack_stage(void);          /* G_8c25aeac */
int         bankhack_target_stage(void);   /* G_8c25aeb0 */
float       bankhack_stage_time(void);     /* t - G_8c25aeb8 */
float       bankhack_limit(void);          /* L der aktuellen Stufe, 0 = keins */
int         bankhack_tries(void);          /* G_8c25aecc */
void        bankhack_board(int *w, int *h);
int         bankhack_code(int cell);       /* 0x8c25ad84 */
int         bankhack_entry(int cell);      /* 0x8c25adb4 */
void        bankhack_cursor(int *x, int *y);
/* Feldversatz zur Brettposition (FUN_8c0a9b68, drei Anordnungen), DC-Welt. */
void        bankhack_cell_pos(int cell, float out[3]);
const char *bankhack_message(void);        /* vorbereitete Ansage oder NULL */
/* Die Ansage, die dieses Bild startet (Sprachstrom STREAMS/<name>.ADP,
 * Kanal 3), einmal; sonst NULL. */
const char *bankhack_take_cue(void);

/* (992) Klaenge: FUN_8c0d6a64(gruppe, nr, ..., lautst.) an den ROM-Stellen.
 * Ohne Rueckruf bleibt die Logik stumm (Selbsttest). */
void bankhack_set_sound_fn(void (*fn)(int group, int idx, float vol, int cents));

/* Ein Spieler, der den Code kennt (Selbsttest, HH_BANKHACK_AUTO=play). */
void bankhack_perfect_input(BankhackInput *in);

/* HH_BANKHACK_SELFTEST=1: spielt einen fehlerfreien und einen untaetigen
 * Spieler durch und druckt Stufen, Zeiten und Ergebnis. */
void bankhack_selftest(void);

#endif
