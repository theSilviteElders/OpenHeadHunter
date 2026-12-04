/* ui_marker.h -- die UI-Objektmarkierungen (`API[207]`/`[208]`/`[279]`/
 * `[280]`/`[281]`), todo.md (563).
 *
 * GRUNDWAHRHEIT, aus dem Disassemblat statt aus Ghidra, weil die
 * FPU-Argumente und die `memcpy`-Argumente in der C-Ausgabe fehlen:
 * `FUN_8c0c34f4` (Aufsatz), `FUN_8c0c3624` (Entfernen), `FUN_8c024b58`
 * (`API[207]`s Rumpf, der die sieben Skriptwerte marshallt) und
 * `FUN_8c0269e8` (`API[280]`).
 *
 * DER SATZ ist 0x1c = 28 Byte, Basis `0x8c25f264`, Zaehler `DAT_8c151c74`:
 *
 *     +0x00  int    Schluessel        <- wonach gesucht wird
 *     +0x04  int    zweiter Wert
 *     +0x08  float  x, y, z           <- 12 Byte, per memcpy
 *     +0x14  float  e
 *     +0x18  float  d
 *
 * DIE ARGUMENTREIHENFOLGE ist aus `FUN_8c024b58` abgelesen. Es poppt
 * fuenf Floats und zwei Ints und legt sie so ab:
 *
 *     r4 = zuletzt gepoppter int   -> Schluessel  (+0x00)
 *     r5 = zuerst gepoppter int    -> zweiter Wert (+0x04)
 *     Stapel = (f5, f4, f3)        -> der Vektor  (+0x08)
 *     fr4 = f2                     -> +0x14
 *     fr5 = f1                     -> +0x18
 *
 * In SCHIEBEreihenfolge des Skripts also: `(schluessel, b, x, y, z, e, d)`.
 *
 * `API[280]` setzt denselben Satz fuer das per `API[279]` gewaehlte
 * Objekt, mit festen Werten aus dem eigenen Literalpool: `b = 0`,
 * Vektor `(0, 0, 25)` (das 25.0 liegt bei `0x8c026a2c`), `e = 2.0`,
 * `d = 1.0` (`fldi1 fr5` und `fldi1 fr4; fadd fr4,fr4`).
 *
 * EIN ORIGINALFEHLER, weder repariert noch kopiert. `FUN_8c0c3624`
 * entfernt den Eintrag und rueckt den Rest nach, aber seine Schleife
 * laeuft bis `j < zaehler + gefunden - 1` statt bis `zaehler - 1`. Bei
 * `gefunden > 0` liest sie also ueber den lebenden Bereich hinaus und
 * kopiert Muell in Plaetze jenseits des neuen Zaehlers. Sichtbar ist das
 * nicht -- diese Plaetze liest nie jemand --, aber es ist ein Lesezugriff
 * hinter das Feld. Dieser Port rueckt korrekt nach; der Unterschied ist
 * fuer jeden lebenden Eintrag null.
 *
 * WAS DAS MODUL TUT UND NICHT TUT. Es fuehrt die Registratur -- Aufsatz,
 * Entfernen mit Nachruecken, den gewaehlten Schluessel -- und das ist die
 * ganze Datenschicht, ohne Bildschirm pruefbar. Es ZEICHNET nichts: die
 * DC malt diese Markierungen in ihrer Menue-/HUD-Lage, die dieser Port
 * nicht hat. Dieselbe Grenze, die `map_hud.h` fuer die Karte zieht.
 */
#ifndef HH_UI_MARKER_H
#define HH_UI_MARKER_H

/* Der DC hat keine Obergrenze -- `FUN_8c0c34f4` haengt ungeprueft an.
 * 45 Aufrufstellen in fuenf Skripten, und die groesste Reihe im Korpus
 * bleibt weit darunter; 64 ist reichlich und meldet sich, wenn nicht. */
#define UI_MARKER_MAX 64

typedef struct {
    int   key;        /* +0x00 */
    int   b;          /* +0x04 */
    float pos[3];     /* +0x08 */
    float e;          /* +0x14 */
    float d;          /* +0x18 */
} UiMarker;

/* `API[207]` -- Aufsatz: vorhandenen Schluessel aktualisieren, sonst
 * anhaengen. Ergebnis: der Platz, oder -1 wenn die Reihe voll ist. */
int  ui_marker_set(int key, int b, const float pos[3], float e, float d);

/* `API[208]` -- entfernen und den Rest NACHRUECKEN. Ergebnis: 1 wenn
 * etwas entfernt wurde. */
int  ui_marker_remove(int key);

/* `API[279]` / `API[280]` / `API[281]`. */
void ui_marker_set_current(int key);
int  ui_marker_current(void);
int  ui_marker_mark_current(void);
int  ui_marker_unmark_current(void);

/* Die festen Werte aus `FUN_8c0269e8`s Literalpool. */
#define UI_MARKER_CUR_Z  25.0f
#define UI_MARKER_CUR_E   2.0f
#define UI_MARKER_CUR_D   1.0f

int              ui_marker_count(void);
int              ui_marker_find(int key);
const UiMarker  *ui_marker_at(int index);
void             ui_marker_reset(void);

/* (692) THE DRAWER, FUN_8c0c36b4 (in the 2D pass FUN_8c04dc12): for every
 * entry whose second value is 0, the KEY is an object-type index
 * (_DAT_8c24dab8[key], a named_res handle), whose first sub-object gets
 * alpha byte +4 = (int)(255 * d) and is drawn by the 2D sprite drawer
 * FUN_8c0c57ec(e, model, &pos) -- scale e at pos, (0,0) the screen
 * centre.  That is how the race countdown's text_3/text_2/text_1/text_go
 * and the puzzle markers reach the screen.  Port: one STATIC sprite
 * object per drawn entry, kept in step here each frame; alpha is not
 * applied (no renderer path for it). */
void ui_marker_sync(void);
/* the model behind a named_res handle -- asb_api.c's table; a weak
 * fallback here returns NULL */
const char *asb_named_res_model_path(int handle);
int         asb_named_res_swap_in(int handle);      /* 1 = game_ahf_swap_restore() after */

/* HH_UIMARKER_TEST=1 */
void ui_marker_selftest(void);

#endif /* HH_UI_MARKER_H */
