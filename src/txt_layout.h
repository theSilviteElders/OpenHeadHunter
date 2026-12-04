/* txt_layout.h -- der Zeilenumbruch der Rich-Text-Dokumente.
 *
 * `txt_doc_parse()` (src/txt_loader.c) nimmt die Markierungen heraus und
 * liefert farbige Abschnitte. Was fehlte, war die zweite Haelfte von
 * `FUN_8c0e8854`: der UMBRUCH. Er ist kein Beiwerk, sondern bestimmt, was
 * auf eine Seite passt -- und damit, ob die Seitenzahl eines Dokuments
 * stimmt.
 *
 * Der Algorithmus, aus `FUN_8c0e8854` gelesen (Zeilen 110-160 des
 * dekompilierten C):
 *
 *     kasten = param_4 - param_2          Breite
 *     x0     = param_2                    linker Rand
 *     lauf   = 0                          bisherige Breite in der Zeile
 *     Schleife:
 *       Wort sammeln bis NUL, ' ', '\n' oder '{'
 *       w = Summe der Glyphenbreiten des Wortes
 *       w += Breite des TRENNZEICHENS            <- zaehlt mit!
 *       wenn (kasten < w + lauf) oder Zwangsumbruch:
 *           neue Zeile, lauf = 0
 *           wenn Zeilenzahl erreicht: hier abbrechen, Rest ist die
 *           naechste Seite
 *       Wort zeichnen bei x0 + lauf            (LINKSBUENDIG)
 *       lauf += w
 *       '\n' setzt den Zwangsumbruch fuer den naechsten Durchgang
 *
 * Zwei Eigenheiten, die ein "vernuenftiger" Nachbau anders machen wuerde
 * und die deshalb hier ausdruecklich stehen:
 *
 *  1. Die Breite des Trennzeichens zaehlt in die Passprobe. Ein Wort mit
 *     folgendem Leerzeichen muss also samt Leerzeichen in die Zeile passen.
 *  2. Es gibt KEINEN Umbruch INNERHALB eines Wortes. Ein Wort, das breiter
 *     ist als der Kasten, wird trotzdem gezeichnet und laeuft heraus. Ob
 *     das im Korpus vorkommt, ist eine Frage an die Daten -- der Selbsttest
 *     zaehlt es.
 */

#ifndef TXT_LAYOUT_H
#define TXT_LAYOUT_H

#include "txt_loader.h"

/* Breite einer Zeichenkette in denselben Einheiten wie `box_w`. */
typedef float (*TxtWidthFn)(const char *s, void *ud);

typedef struct {
    float        x;       /* linker Rand des Stuecks, relativ zu x0 */
    int          line;    /* 0-basierte Zeile innerhalb der Seite   */
    unsigned int argb;
    const char  *text;    /* zeigt in den Abschnittstext, nicht kopiert */
    int          len;     /* Laenge in Bytes                        */
} TxtDocPiece;

typedef struct {
    int lines;        /* belegte Zeilen                                  */
    int pieces;       /* geschriebene Stuecke                            */
    int truncated;    /* 1 = `max_lines` erreicht, Rest passt nicht mehr */
    int overflow;     /* Woerter, die allein breiter sind als der Kasten */
    float widest;     /* breiteste erreichte Zeile                       */
} TxtDocLayout;

/* Bricht die Abschnitte der Seite `page` in `box_w` breite Zeilen um.
 * `out`/`max_pieces` duerfen NULL/0 sein -- dann wird nur gezaehlt.
 * Gibt 1 zurueck, wenn die Seite existiert. */
int txt_doc_layout(const TxtDocument *d, int page, float box_w,
                   int max_lines, TxtWidthFn width, void *ud,
                   TxtDocPiece *out, int max_pieces, TxtDocLayout *info);

#endif /* TXT_LAYOUT_H */
