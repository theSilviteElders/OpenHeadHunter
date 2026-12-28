/* avt_loader.h -- `.AVT`, die vorberechneten Schattenvolumen (todo.md 545).
 *
 * GRUNDWAHRHEIT: `FUN_8c0cf654`, das Ziel von `API[483]`, Anweisung fuer
 * Anweisung gelesen. Der Pfad, den es baut:
 *
 *     strcpy(pfad, <Raumname aus dem RAM, 0x8c238954>);
 *     strcat(pfad, "ShadowVolumes\\");     ; 0x8c13ef2c
 *     strcat(pfad, <Argument>);
 *     strcat(pfad, ".avt");                ; 0x8c13ef3c
 *     f = fopen(pfad, "rb");               ; 0x8c13ef44
 *
 * DAS BYTEFORMAT, aus den `fread`-Argumenten:
 *
 *     u16 plane_count
 *     plane_count x 20 Byte                ; fread(buf, 20, plane_count, f)
 *     u16 group_count
 *     group_count mal:
 *         s8  a                            ; fread(&g[2], 1, 1, f), danach NEGIERT
 *         s8  b                            ; fread(&g[3], 1, 1, f), danach NEGIERT
 *         u16 sub_count                    ; fread(&g[0], 1, 2, f)
 *         sub_count x 20 Byte              ; fread(g->sub, 4, sub_count*5, f)
 *
 * Die Lesereihenfolge je Gruppe ist **a, b, sub_count** -- der DC schreibt
 * sie in einen 8-Byte-Satz mit `sub_count` an +0 und den zwei Bytes an +2/+3,
 * also NICHT in Dateireihenfolge. Wer die frueheren Notizen liest, achte
 * darauf: dort stand die Speicherform, als waere sie die Dateiform, und der
 * Zeiger an +4 steht ohnehin nicht auf der Platte.
 *
 * NACHGEMESSEN, nicht angenommen: alle fuenf echten `.AVT` gehen mit
 * **null Restbytes** auf.
 *
 *     BEACHAREA.AVT     3428 B  planes= 86 groups= 6 subs= 84
 *     FACTORYAREA.AVT   9144 B  planes=213 groups=20 subs=240
 *     GASSTATION.AVT    3172 B  planes= 73 groups= 7 subs= 84
 *     E2_HQ1.AVT        2408 B  planes= 43 groups= 6 subs= 76
 *     MALL_SHOP.AVT      732 B  planes= 12 groups= 2 subs= 24
 *
 * DER 20-BYTE-SATZ, jetzt entschluesselt. Die frueheren Notizen liessen ihn
 * offen ("plausibly a plane-equation shape ... not disassembly-confirmed").
 * Die Daten entscheiden das:
 *
 *     +0x00  float normal[3]     -- **935 von 935** Saetzen haben Laenge 1.0
 *     +0x0c  float d             -- -101241 .. +99099, also Weltmassstab
 *     +0x10  vier Byte, die sich NACH EBENE UNTERSCHEIDEN:
 *
 *              in den Gruppen-Untersaetzen: ein echter float, 0 .. 974.5,
 *                  508 von 508 normalisiert -- kein einziger denormal.
 *              im Kopf-Array:               KEIN float. 364 von 427 sind
 *                  denormal oder NaN. Als zwei Halbworte gelesen ergibt
 *                  das niedrige einen kleinen Index (336 von 427 sind 0, der
 *                  Rest fast durchweg <= 23) und das hohe ein kleines
 *                  Vorzeichenwort zwischen -20 und 212.
 *
 * Die Ebenengleichung ist damit belegt, das letzte Feld nicht. Was hier
 * steht, ist die Messung; die Deutung der vier Byte bleibt offen -- und dass
 * sie sich zwischen den zwei Ebenen unterscheiden, widerlegt die frueheren
 * Notiz "same 20-byte shape as the top-level one": die GESTALT ist dieselbe,
 * das letzte Feld nicht.
 *
 * WOZU. `.AVT` sind die Volumen, deren *Zeichenweg* in (539) gelesen wurde
 * (`FUN_8c03f256`s Modifier-Volume-Strip-Koepfe). Dieser Port hat den
 * Zeichenweg nicht -- Modifier Volumes sind PowerVR2-Hardware. Was er ab
 * jetzt hat, sind die Daten.
 */
#ifndef HH_AVT_LOADER_H
#define HH_AVT_LOADER_H

/* Pfadbestandteile, wie `FUN_8c0cf654` sie zusammensetzt. */
#define AVT_DIR "SHADOWVOLUMES\\"
#define AVT_EXT ".AVT"

/* Ein 20-Byte-Satz. `tail` sind die vier Byte an +0x10, roh -- ihre Deutung
 * haengt an der Ebene, siehe Kopfkommentar. */
typedef struct {
    float    normal[3];
    float    d;
    unsigned tail;
} AvtPlane;

typedef struct {
    int       a, b;          /* die zwei Bytes, bereits NEGIERT wie im DC */
    int       count;
    AvtPlane *planes;
} AvtGroup;

typedef struct {
    int        plane_count;
    AvtPlane  *planes;
    int        group_count;
    AvtGroup  *groups;
    int        bytes_used;   /* wie weit der Parser gekommen ist */
} AvtFile;

/* 1 bei Erfolg. `bytes_used` sagt danach, ob etwas uebrig blieb. */
int  avt_parse(const unsigned char *data, int size, AvtFile *out);
/* Ueber das laufende AHF-Archiv, wie `seq_load`. */
int  avt_load(const char *path, AvtFile *out);
void avt_free(AvtFile *f);

/* Der Anteil der Saetze mit Einheitsnormale -- der Wert, an dem die
 * Ebenengleichung haengt. Gibt die Zahl der geprueften Saetze in `total`. */
int  avt_unit_normal_count(const AvtFile *f, int *total);

/* (1957) THE CONSUMER.  FUN_8c0c7216 (the figure's light gather) asks for every
 * SUN light, when 0x8c296130 is set: FUN_8c0cf400 walks the head array as a
 * BSP tree from node 0 with the figure's origin (hip) -- n.p + d < 0 takes the
 * s16 at +0x12, else the one at +0x10; > 0 = node, 0 = no shade, < 0 = group
 * -1 - c -- and FUN_8c0cf582 gives the group's factor:
 *     f = product over the EVEN sub planes of min(1, |n.p + d| / tail)
 *     1 - f * 0.01 * a        (a = darkness in percent, tail = soft edge)
 * It scales the sun's scalar (obj+0x1c8) and both its colours. */
void  avt_level_set(AvtFile *f);              /* takes the file over; NULL = none */
float avt_occlusion(const float p[3], int *group);

/* HH_AVT_TEST=1 */
void avt_selftest(void);

#endif /* HH_AVT_LOADER_H */
