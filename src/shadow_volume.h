/* shadow_volume.h -- Schattenvolumen: der Verbraucher von `obj+0x1b8`
 * (todo.md 539). Beantwortet die offene Frage aus (483): "was wird
 * gezeichnet".
 *
 * GRUNDWAHRHEIT, vollstaendig aus dem Disassemblat von `FUN_8c03f256`
 * (Aufbau) und `FUN_8c0c4ce0` (Zeichnen), plus den beiden Kamui2-Rumpfen
 * `_kmGenerateStripHead` (0x8c15ac20) und
 * `_kmChangeStripModifierInstruction` (0x8c15a780).
 *
 * (483) hatte den Leser gefunden -- `FUN_8c0c4ce0` liest `obj[0x1b8]`,
 * benutzt `+0xe` als Tor und `+0xc` als Wiederholungszahl, und schiebt
 * 32-Byte-Pakete in die TA-Warteschlange `_DAT_8c240048` -- und die Frage
 * offen gelassen, WAS diese Pakete zeichnen. Die Vorlagen bei
 * `0x8c207340`/`0x8c207540` liegen im RAM, nicht im Abbild (das endet bei
 * 0x8c189340), also war die Frage aus den Daten nicht zu beantworten.
 * Der Erbauer ist es: `FUN_8c03f256`.
 *
 * WAS DER ERBAUER BAUT. Sechsmal dasselbe Muster:
 *
 *     memset(ctx = 0x8c207130, 0, 0x90);      ; KMSTRIPCONTEXT
 *     ctx[0x00] = 0x90;                        ; Strukturgroesse
 *     ctx[0x04] = <Listentyp>;
 *     ctx[0x08] = 0; ctx[0x20] = 0; ctx[0x2c] = 0;
 *     memset(head, 0, 0x40);                   ; KMSTRIPHEAD
 *     _kmGenerateStripHead(head, ctx);
 *     _kmChangeStripModifierInstruction(head, <Instruktion>);
 *
 * Die sechs Koepfe, in Reihenfolge:
 *
 *     0x8c2071c0  Liste 1  Instruktion 0
 *     0x8c207200  Liste 1  Instruktion 0
 *     0x8c207240  Liste 1  Instruktion 0x20000000
 *     0x8c207280  Liste 3  Instruktion 0
 *     0x8c2072c0  Liste 3  Instruktion 0
 *     0x8c207300  Liste 3  Instruktion 0x20000000
 *
 * DASS DAS MODIFIER VOLUMES SIND, sagt nicht der Name, sondern der Rumpf
 * von `_kmGenerateStripHead`:
 *
 *     head[0] = (ctx[1] & 7) << 24 | (ctx[2] & 3) << 16 | v | 0x80804000;
 *     head[1] = (ctx[8] & 3) << 27 | ctx[0xb] | 0x20000;
 *     v = (ctx[0xb] & 0xe0000000) ? 0x40 : 0;
 *
 * `(ctx[1] & 7) << 24` sind die Bits 24-26 des Parameter Control Word --
 * die **Listennummer** des PowerVR2-Tile-Accelerators. Deren Nummerierung
 * ist Hardware, nicht Bibliothek: 0 = Opaque, **1 = Opaque Modifier
 * Volume**, 2 = Translucent, **3 = Translucent Modifier Volume**,
 * 4 = Punch Through. Und `_kmChangeStripModifierInstruction` schreibt in
 * die Bits 29-31 desselben ISP-Worts und setzt dabei PCW-Bit 6 (0x40)
 * genau dann, wenn die Instruktion ungleich 0 ist -- das Volume-Bit.
 * Instruktion 1 (= 0x20000000) heisst auf dieser Hardware "inside last
 * polygon", also: dies ist das **letzte Dreieck des Volumens**.
 *
 * DIE VERTEX-VORLAGE. `FUN_8c03f256` fuellt danach `0x8c207340`:
 *
 *     +0x00 = 0xf0000000       ; PCW: ParaType 7 (Vertex), EndOfStrip
 *     +0x04 = -1.0   +0x08 = -1.0    +0x0c = 0.001     ; A
 *     +0x10 = -1.0   +0x14 = -2.0    +0x18 = 0.001     ; B
 *     +0x1c = -2.0   +0x20 = -1.0    +0x24 = 0.001     ; C
 *
 * Ein Dreieck ausserhalb des Bildes, mit 1/w = 0.001 (sehr fern). Es
 * zeichnet nichts; es traegt nur den Strip-Kopf.
 *
 * Zuletzt: `_kmSetCheapShadowMode(0x99)`. Der Rumpf bei 0x8c15b1e0 setzt
 * `_DAT_8c3208cc = min(arg, 0xff)` und `_DAT_8c3208c8 = (arg >= 0)` --
 * also **Intensitaet 153 von 255** als Startwert.
 *
 * WAS DER ZEICHNER TUT. `FUN_8c0c4ce0(obj)`:
 *
 *     mesh = obj[4][0x48];  rec = obj[0x1b8];
 *     if (*(u8*)(mesh+24) == 1) {          ; Netztyp 1
 *         schritt = rec[0..2];              ; roh, ohne alles
 *         goto zeichnen;
 *     }
 *     laenge = (float)(u16)rec[0x0e];       ; <-- API[154]
 *     if (laenge == 0) return;              ; 0 heisst: kein Schatten
 *     richtung = rec[0..2];
 *     if (_DAT_8c148cb0) drehe richtung in den Kamerraum;
 *     pos = obj+8, in den Kamerraum;
 *     if (!(pos.z > 70)) return;            ; Nahgrenze
 *     if (-0.01 > richtung.z) {             ; Wurf zeigt zur Kamera
 *         a = richtung.z * laenge;
 *         b = pos.z + a - 70;               ; z der Schattenspitze - 70
 *         if (0 > b) laenge *= (1 - b/a);   ; Spitze exakt auf z = 70
 *         if (0 > laenge) return;
 *     }
 *     N = (s8)rec[0x0c];                    ; <-- API[155]
 *     schritt = normalize(richtung) * (laenge / N);
 *   zeichnen:
 *     versatz = (0,0,0);
 *     for (i = 0; i < N; i++) {
 *         for (jeden Strip des Netzes) {
 *             kopf = 0x8c2071c0; Vorlage 0x8c207340 + 0x8c207540 -> TA
 *             kopf = 0x8c207200; FUN_8c011c18(...)   ; echte Dreiecke
 *             kopf = 0x8c207240; Vorlage 0x8c207340 + 0x8c207540 -> TA
 *         }
 *         versatz += schritt;
 *     }
 *
 * `FUN_8c011c18` schreibt zweimal je Durchlauf das Wort `0xf0000000` --
 * dieselbe Vertex-Kennung wie die Vorlage. Es sind also Modifier-Volume-
 * Dreiecke, und die Vorlagen oeffnen und schliessen das Volumen: alle
 * echten Dreiecke laufen unter Instruktion 0, das Schlussdreieck unter
 * Instruktion 1. Genau die Vorschrift des PowerVR2 fuer Volumen.
 *
 * DAMIT HEISST `API[154]` NICHT "Torwert und Skala", sondern die
 * **Wurflaenge des Schattens**; `API[155]` ist die **Scheibenzahl**, und
 * `API[153]` (`FUN_8c023bb0`) die **Schattenintensitaet**.
 *
 * ZWEI KORREKTUREN AN DER EIGENEN DOKU
 *
 *   1. todo.md Zeile 371 las `API[153]` als "pops a float, squares it".
 *      Das war der PR=1-Zweig der Ghidra-Ausgabe, also der tote
 *      Doppelpraezisions-Pfad. Das Disassemblat zeigt eine Multiplikation
 *      mit **2.55** (`DAT_8c023bdc = 0x40233333`), nicht ein Quadrat: das
 *      Skript uebergibt **Prozent**, 0..100 wird 0..255.
 *   2. Das Etikett "HUD/marker-adjacent sub-record" faellt ganz. Nichts an
 *      `obj+0x1b8` beruehrt eine Anzeige.
 *
 * WAS OFFEN BLEIBT -- und als Frage, nicht als Behauptung:
 *
 *   a) Der zweite 32-Byte-Block kommt aus `0x8c207540`. Ein Literalscan
 *      ueber das ganze Abbild findet diese Adresse **genau einmal**: im
 *      Literalpool von `FUN_8c0c4ce0` selbst. Niemand beschreibt sie. Ein
 *      Modifier-Volume-Vertex ist 64 Byte (PCW + 9 Floats + Fuellung), und
 *      die Vorlage bei 0x8c207340 ist bis +0x24 gefuellt -- die zweite
 *      Haelfte davon laege bei 0x8c207360, nicht 0x207540. Ob das eine
 *      vertippte Konstante im Original ist oder ein bewusst leerer Block,
 *      sagt der Code nicht. Hier steht der Befund, nicht die Deutung.
 *   b) Die drei Koepfe der **durchscheinenden** Liste (0x8c207280/2c0/300)
 *      werden gebaut, aber von niemandem benutzt: derselbe Literalscan
 *      findet sie nur im Erbauer. Das Spiel wirft also nur opake Volumen.
 *   c) Die Zeile `if (0 > laenge) return` nach der Klemmung ist im ROM
 *      **unerreichbar**, und das ist beweisbar, nicht geraten: es gilt
 *      `a = dir.z * len < 0` und `b = a + (z - 70)`, und der Zweig wird
 *      nur mit `z > 70` und `b < 0` betreten, also `a < b < 0`, also
 *      `b/a` in (0,1), also Faktor `1 - b/a` in (0,1). Der Selbsttest
 *      misst das ueber das erreichbare Feld statt es zu behaupten.
 *   d) ~~Der Zeichenweg selbst fehlt in diesem Port.~~ **(869) gebaut:**
 *      `shadow_volume_emit()` wirft die Prismen, `kamui2.c` wertet sie im
 *      Stencilpuffer per Paritaet aus (wie der PVR2) und verdunkelt nur
 *      Empfaengerpixel. Was gezeichnet wird, steht jetzt fest: `typ+0x48`
 *      ist das Netz des `SHAD`-Unterobjekts (CHEAPSHADOW, eine vereinfachte
 *      Koerperform, mitgeskinnt), `FUN_8c0bdd40` baut daraus beim Laden je
 *      Streifen Kappe nah/fern und Seitenvierecke, `FUN_8c011b28` legt je
 *      Ecke nah = M*p + versatz und fern = nah + schritt in den Kameraraum
 *      und meldet 0, sobald ein Punkt bei z < 1 liegt.
 *   e) (870) Der Held (Modus 5) und das Motorrad (Modus 6) bekommen ihre
 *      Wurfrichtung je Bild aus `obj+0xfc` (`FUN_8c03f60c`, kopiert 12 Byte
 *      nach `obj+0x1b8`). `obj+0xfc` ist die Richtung des gebundenen
 *      Lichts (todo (75): `obj+0xf8` ist ein Lichtsatz, +4 = Richtung,
 *      `FUN_8c0c7054` blendet sie aus `obj+0x1b0`). Der Port nimmt
 *      `hh_light_bound_dir()`; ohne Bindung bleibt es senkrecht.
 */
#ifndef HH_SHADOW_VOLUME_H
#define HH_SHADOW_VOLUME_H

/* ---- Konstanten aus dem ROM ------------------------------------- */

/* Nahgrenze im Kamerraum: `DAT_8c0c4e18` = 70.0f. Objekte davor werfen
 * keinen Schatten, und die Schattenspitze wird darauf geklemmt. */
#define SHADOW_NEAR_Z          70.0f

/* `DAT_8c0c4e1c` = -0.01f. Nur wenn `richtung.z` DARUNTER liegt (Wurf
 * zeigt zur Kamera), wird ueberhaupt geklemmt. */
#define SHADOW_DIR_Z_EPS      (-0.01f)

/* `DAT_8c023bdc` = 2.55f -- Prozent nach 0..255. */
#define SHADOW_CHEAP_SCALE     2.55f
#define SHADOW_CHEAP_MAX       255
/* `FUN_8c03f256` ruft `_kmSetCheapShadowMode(0x99)`. */
#define SHADOW_CHEAP_INIT      0x99

/* `*(u8*)(mesh+24) == 1`: Richtungsvektor roh als Schritt, ohne Tor,
 * ohne Nahgrenze, ohne Normalisierung. */
#define SHADOW_MESH_TYPE_DIRECT 1

/* PowerVR2-Listennummern (PCW-Bits 24-26). */
#define SHADOW_LIST_OPAQUE_MOD  1
#define SHADOW_LIST_TRANS_MOD   3
/* Volume Instruction 1: "inside last polygon". */
#define SHADOW_VOL_INSTR_LAST   0x20000000u
/* PCW der Vertex-Vorlage: ParaType 7 + EndOfStrip. */
#define SHADOW_VERTEX_PCW       0xf0000000u

/* Die sechs Strip-Koepfe aus `FUN_8c03f256`, in ROM-Reihenfolge. */
typedef struct {
    unsigned     addr;    /* nur zur Nachvollziehbarkeit */
    int          list;    /* ctx+0x04 */
    unsigned     instr;   /* Argument an _kmChangeStripModifierInstruction */
} ShadowStripHead;
#define SHADOW_STRIP_HEADS 6
extern const ShadowStripHead shadow_strip_heads[SHADOW_STRIP_HEADS];

/* ---- Der Satz bei `obj+0x1b8` ------------------------------------ */
typedef struct {
    float dir[3];   /* +0x00  Wurfrichtung */
    int   slices;   /* +0x0c  (s8)  Scheibenzahl   <- API[155] */
    int   length;   /* +0x0e  (u16) Wurflaenge     <- API[154], 0 = aus */
} ShadowDesc;

void shadow_desc_reset(ShadowDesc *d);
void shadow_desc_set_length(ShadowDesc *d, int v);   /* API[154] */
void shadow_desc_set_slices(ShadowDesc *d, int v);   /* API[155] */

/* Der DC haelt den Satz IM Objekt (`obj+0x1b8`, angelegt in
 * `FUN_8c09934a`). Dieser Port hat das Feld nicht, also eine duenne
 * Nebentabelle -- benannte Abweichung. Der Korpus hat je Skript genau
 * eine `API[154]`-Stelle, also sind das wenige Objekte je Level. Laeuft
 * sie ueber, meldet das der Log und der Aufruf faellt aus (der DC kann
 * nicht ueberlaufen, sein Satz haengt am Objekt). */
#define SHADOW_DESC_SLOTS 64
ShadowDesc       *shadow_desc_for(int obj_handle);    /* legt bei Bedarf an */
const ShadowDesc *shadow_desc_peek(int obj_handle);   /* ohne Anlegen */
void              shadow_desc_clear_all(void);
int               shadow_desc_used(void);

/* ---- API[153]: `_kmSetCheapShadowMode((int)(prozent * 2.55f))` ---- */
void shadow_set_cheap_percent(float percent);
int  shadow_cheap_intensity(void);   /* _DAT_8c3208cc, 0..255 */
int  shadow_cheap_enabled(void);     /* _DAT_8c3208c8 */

/* ---- Die Rechnung von `FUN_8c0c4ce0` ----------------------------- */
/* `pos_cam`  = Objektposition im Kamerraum (nach FUN_8c0cd38c),
 * `mesh_type`= `*(u8*)(obj[4][0x48] + 24)`,
 * `out_step` = der Versatz JE SCHEIBE.
 * Rueckgabe: Zahl der Scheiben, oder 0 wenn nichts gezeichnet wird. */
int shadow_volume_step(const ShadowDesc *d, int mesh_type,
                       const float pos_cam[3], float out_step[3]);

/* Versatz der Scheibe `slice` (0-basiert): `(slice + 1) * step` --
 * `FUN_8c0c4ce0` addiert am SCHLUSS jedes Durchlaufs, die erste Scheibe
 * zeichnet also bei Versatz 0. Diese Funktion gibt den Versatz VOR
 * Scheibe `slice`, also `slice * step`. */
void shadow_volume_offset(const float step[3], int slice, float out[3]);

/* ---- (869) Der Zeichenweg ---------------------------------------- *
 * `FUN_8c0c4ce0` fuer ein Objekt: hat sein Modell ein SHAD-Netz
 * (`AOBModel.shadow_len`), wird je Streifen und Scheibe ein geschlossenes
 * Prisma an `kmyShadowVolume*` gegeben -- Kappe nah, Kappe fern, Seiten
 * entlang der geraden und der ungeraden Eckenkette und an beiden Enden,
 * genau die Vierecke, die `FUN_8c0bdd40` beim Laden vorbaut. Scheibe i
 * reicht von p + i*schritt bis p + (i+1)*schritt (`FUN_8c011b28`:
 * nah = M*p + versatz, fern = nah + schritt; der Versatz waechst je
 * Scheibe um den Schritt). Gibt die Zahl der geworfenen Volumen zurueck.
 * Erwartet die Knotenmatrizen des laufenden Bildes (Aufruf aus dem
 * Objektzeichner). */
struct GameObject;
int shadow_volume_emit(const struct GameObject *obj);

/* Empfaengt dieses Objekt Schatten? Nein, wenn sein Typ per `API[51]`
 * ausgenommen ist -- ODER wenn sein Modell selbst ein Schattennetz traegt:
 * der Objektlader `FUN_8c0bfd46` ruft nach `FUN_8c0bdd40` bei gesetztem
 * `typ+0x48` von sich aus `FUN_8c0a16b0(typ)`, dieselbe Funktion wie
 * `API[51]`. Ein Schattenwerfer liegt nie im eigenen Volumen. */
int shadow_volume_receives(const struct GameObject *obj);

/* HH_SHADOW_TEST=1 */
void shadow_volume_selftest(void);

#endif /* HH_SHADOW_VOLUME_H */
