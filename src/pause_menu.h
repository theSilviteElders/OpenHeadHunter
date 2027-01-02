/* pause_menu.h -- das Pausenmenue (todo.md 565).
 *
 * GRUNDWAHRHEIT. Die Kette ist seit 2026-07-16 vollstaendig kartiert und
 * steht in `todo.md`s Pausenmenue-Eintraegen; hier nur, was zum Bauen
 * noetig ist:
 *
 *   FUN_8c04ceac   je Bild: Analogachse 6 + Taste 0x20, torgesteuert
 *                  ueber Flagge 0xbd -- oeffnet mit FUN_8c073870(2),
 *                  schliesst mit FUN_8c073870(vorheriger Modus).
 *                  Ist Flagge 0xbd noch 0, kommt statt des Menues der
 *                  VRMenu-Schieber (Erststart, VRMENU.ASB loescht sie).
 *   FUN_8c073980() == 2   -> das Menue ist offen. Spielmodus 2 IST das
 *                  Pausenmenue, wie 0xc das Raetsel und 0x12 der Dialog.
 *   FUN_8c04ddb4   je Bild, wenn Modus 2: FUN_8c0854c0, FUN_8c08bdec
 *                  und FUN_8c087d28.
 *   FUN_8c083bcc   `API[289]`, 972 Zeilen: baut den Widgetsatz.
 *
 * DIE REITER, korrigiert (567 hatte zwei Zeichner und einen falschen
 * Namen). Ein Literalscan nach `FUN_8c0837ac` -- dem Zeichenaufruf, der
 * den Anker `DAT_8c14b73c` zur x-Position addiert -- findet 59
 * Zeichenaufrufe in ACHT Funktionen:
 *
 *   FUN_8c0866a4  DATA  20 Aufrufe; zeichnet als EINZIGES alle vier
 *                       TOP_submenu + alle vier TOP_submenu_plate,
 *                       also die vollstaendige Reiterleiste
 *   FUN_8c0854c0  ITEM  16   (+ bsr FUN_8c087998: die Waffenanzeige)
 *   FUN_8c08bdec  MAP    7   (+ bsr FUN_8c08bc4c/FUN_8c08bd1c: MAP_arrows)
 *   FUN_8c087d28  der SCHIEBER, 8 Zeichenaufrufe. (568) taufte es "der
 *                       STAT-Reiter", weil es STAT_frame/STAT_license
 *                       zeichnet -- gelesen war nur sein RUMPF. Sein KOPF
 *                       sagt, was es ist: `DAT_8c14da98 == 0` -> sofort
 *                       `bra` ans Ende (ein Aktivschalter: ein Leser hier,
 *                       zwei Schreiber in der Schiebeverwaltung), danach
 *                       wickelt es den Anker mit +-0x280 um, also genau
 *                       eine Bildschirmbreite. (567) hatte recht.
 *                       Welcher Zeichner den STAT-Reiter im Normalbetrieb
 *                       fuellt, beantwortet (573): es ist FUN_8c087998.
 *   FUN_8c087998  STAT -- die Reiterverwaltung bei 0x8c087ff4 verzweigt im
 *                       Ruhezustand auf den AKTIVEN Reiter DAT_8c14b730:
 *                         == 0 -> DAT_8c14d758 = 1  (die MAP-Flagge)
 *                         == 1 -> jsr FUN_8c0866a4  (DATA)
 *                         == 2 -> DAT_8c14d75c = 1  (die ITEM-Flagge)
 *                         == 3 -> bsr FUN_8c087998  (STAT)
 *                       MAP und ITEM haben eigene, unbedingt gerufene
 *                       Zeichner und brauchen nur ihre Flagge; DATA und
 *                       STAT haben keine und werden direkt gerufen.
 *
 * Die Sprungtabelle auf `DAT_8c14b740` liegt in der Funktion, die bei
 * 0x8c087ff4 beginnt (sie setzt beide Reiterflaggen auf 0 und prueft
 * DAT_8c14b738) -- NICHT in `FUN_8c087e30`, wie (568)-(572) schrieben:
 * Ghidra fuehrt 49 Funktionen dieses Blocks als eine einzige, siehe
 * todo.md (573).
 *
 * `FUN_8c04ddb4` ruft bei Modus 2 die drei UNBEDINGT, ohne Reiterzweig --
 * MAP, ITEM und den Schieber. DATA kommt ueber `FUN_8c087e30`.
 *
 * `DAT_8c14b740` ist NICHT der aktive Reiter (das ist `DAT_8c14b730`,
 * von allen vier Zeichnern gelesen), sondern der, von dem ein LAUFENDER
 * Schiebevorgang ausgeht; -1 heisst "steht still". `FUN_8c087e30`
 * verzweigt darauf: 1 -> FUN_8c0866a4, 3 -> FUN_8c087998, 0 und 2 setzen
 * je eine Anforderungsflagge (`DAT_8c14d758`/`DAT_8c14d75c`). Der Anker
 * selbst laeuft als Rampe: `DAT_8c14b73c = DAT_8c14b748 + 80 *
 * DAT_8c14b744` je Bild -- daher schiebt der Reiterwechsel.
 *
 * WAS EIN WIDGET IST -- gelesen aus `FUN_8c09ccac`, das `FUN_8c083bcc`
 * 102-mal ruft (95 Aufrufstellen, eine davon
 * achtfach durchlaufen):
 *
 *     typ = FUN_8c0a1914(verzeichnis, name)   Objekttyp aus dem Namen
 *     FUN_8c0a16b0(typ)                       <- API[51]s Ziel!
 *     obj = FUN_8c09934a(..., typ, ...)       Objekt anlegen
 *     FUN_8c0a10f4(&DAT_8c270df8)             auf den 2D-Widget-Stapel
 *     FUN_8c011498(x, y, z, obj+8)            Position in die Matrix
 *
 * Also: **jedes Widget ist ein ganz gewoehnliches `.AOB`-Objekt**, so wie
 * die Karte in `map_hud.c`. Die Dateien liegen als
 * `OBJECT/INGAMEMENU/<NAME>.AOB` in 88 Archiven.
 *
 * Zwei Nebenbefunde, die dabei abfielen:
 *
 *   * `FUN_8c0a16b0` ist genau das Ziel von `API[51]`
 *     (`exclude_object_type_from_modifier_volumes`). JEDES 2D-Widget wird
 *     davon ausgenommen -- UI-Flaechen duerfen keinen Schatten empfangen.
 *     Das ist der Verwendungsbeleg, den `api_051`s Notiz nicht hatte.
 *   * `DAT_8c270df8` ist der 2D-Widget-Stapel. In (550) fiel dieselbe
 *     Adresse als "aus ueber 60 Funktionen geladen" auf und war der
 *     Kontrollpunkt, der einen geratenen Adressbereich umwarf; jetzt hat
 *     sie einen Namen.
 *
 * DIE POSITIONEN sind aus dem Befehlsstrom gezogen, nicht aus Ghidra:
 * `fr4`/`fr5`/`fr6` werden einzeln per `mova`+`fmov.s` geladen, und die
 * C-Ausgabe faltet sie zu zwei `undefined8` und macht aus dem dritten
 * Literal einen Zeiger. `tools/extract_menu_layout.py` liest sie; die
 * Tabelle in `pause_menu.c` ist seine Ausgabe.
 *
 * Der Koordinatenraum ist um 0 zentriert -- x von -235,0 bis 346,8, y von
 * -195,2 bis 195,8, z von -0,1 bis 1,0. Bei 640x480 heisst das: Ursprung
 * in der Bildmitte, z ist die Ebene.
 *
 * DIE VIER REITER stehen im Zahlenmaterial: die vier `TOP_submenu` liegen
 * bei x = -227,1 / -137,1 / -47,1 / +43,1 -- **exakt 90,0 auseinander**.
 *
 * WAS DIESES MODUL TUT UND NICHT TUT. Es fuehrt den Widgetsatz und den
 * Zustand -- offen/zu, welcher Reiter, die Schiebeanimation -- und laedt
 * die Meshes. Gezeichnet wird in einem eigenen Durchgang; siehe
 * `pause_menu_draw()`. Der Inhalt der Reiter (Auftragstext, Inventar,
 * Karte, Statistik) ist NICHT Teil dieses Moduls: dafuer gibt es
 * `ui_text.c`, `inventory.c`, `map_hud.c` und `licence.c`, und sie
 * anzuschliessen ist der naechste Schritt, nicht dieser.
 */
#ifndef HH_PAUSE_MENU_H
#define HH_PAUSE_MENU_H

/* Der Spielmodus, der das Menue bedeutet (FUN_8c073980() == 2). */
#define PAUSE_MENU_GAME_MODE 2

/* Die vier Reiter in der Reihenfolge des ROM. Die stand hier schon als
 * Anspruch ("in der Reihenfolge ihrer TOP_submenu-Plaetze") und war
 * trotzdem falsch belegt -- DATA/ITEM/MAP/STAT ist die Reihenfolge, in
 * der die Namen in `FUN_8c083bcc` zuerst auffallen, nicht die auf dem
 * Bildschirm. Zwei unabhaengige Quellen sagen MAP/DATA/ITEM/STAT:
 *
 *   * die x-Werte der vier Beschriftungen -- map -227,1 < data -138,6
 *     < item -49,1 < stat +39,9, und die vier `TOP_submenu`-Knoepfe
 *     stehen exakt darunter (-227,1 / -137,1 / -47,1 / +43,1);
 *   * welche `_hi`-Fassung in welchem `DAT_8c14b730`-Zweig gezeichnet
 *     wird: Zweig 0 -> `TOP_text_map_hi`, Zweig 2 -> `TOP_text_item_hi`,
 *     uebereinstimmend in vier verschiedenen Zeichnern.
 *
 * `DAT_8c14b730` ist der aktive Reiter (alle vier Zeichner LESEN ihn);
 * `DAT_8c14b740` ist der Reiter, von dem ein laufender Schiebevorgang
 * ausgeht (-1 = steht still), `DAT_8c14b744` seine Richtung (+1/-1). */
typedef enum {
    PM_TAB_MAP = 0, PM_TAB_DATA, PM_TAB_ITEM, PM_TAB_STAT, PM_TAB_COUNT
} PmTab;

/* Der Abstand zweier Reiterknoepfe, aus den vier `TOP_submenu`-x-Werten. */
#define PM_TAB_SPACING 90.0f

/* `FUN_8c087d28` schiebt den gemeinsamen Menueanker um eine volle
 * Bildschirmbreite, 0x280 = 640. */
#define PM_SLIDE_WIDTH 640.0f

/* Wie weit der Anker je BILD laeuft: die Reiterverwaltung rechnet
 * `DAT_8c14b748 += 80 * DAT_8c14b744` (Richtung +-1), und `DAT_8c14b73c`
 * uebernimmt. 640 / 80 = acht Bilder je Reiterschritt. */
#define PM_SLIDE_STEP 80.0f

/* `API[289]`. `full_init` ist das Skriptargument: 1 im ersten Level eines
 * Lizenzkapitels, 0 in dessen Fortsetzungen. Ergebnis: wie viele Widgets
 * ein Mesh bekommen haben. */
int  pause_menu_init(int full_init);

/* Je Bild aus dem Szenentakt. Oeffnet und schliesst sich selbst anhand des
 * Spielmodus und treibt die Schiebeanimation. */
void pause_menu_tick(float dt);
void pause_menu_swallow_start(void);   /* (1720) */
/* (1395) API[596]: the end of disc 1 -- the menu opens save-only; after the save, black */
void pause_menu_disc_end(void);
void pause_menu_new_game_plus(void);               /* (1763) the same page after the credits */
int  pause_menu_disc_end_active(void);

int  pause_menu_open(void);          /* 1 = Modus 2 laeuft */
PmTab pause_menu_tab(void);
void pause_menu_set_tab(PmTab t);    /* startet die Schiebeanimation */
float pause_menu_slide(void);
float pause_menu_anchor(void);

/* Die Lizenztafel `STAT_license` hat zehn Oberflaechen; `FUN_8c0877f6`
 * blendet je nach Zahlenflagge 12 (Lizenzstufe, -1..3) eine Auswahl ein.
 * Siehe den Block ueber `pm_licence_tier()` in pause_menu.c. */
#define PM_LICENCE_SURFACES 10
#define PM_WIDGET_STAT_LICENSE 63     /* Index in k_widgets[] */

/* Die Regel ohne Mesh: fuellt `out[i]` mit 0/1 und gibt die Anzahl der
 * sichtbaren Oberflaechen zurueck. HH_PAUSEMENU_TIER erzwingt eine Stufe. */
int pause_menu_licence_mask(int tier, unsigned char out[PM_LICENCE_SURFACES]);

/* `FUN_8c07100c(0xbd, 1) == 0` -- 1 = der Start-Knopf oeffnet das
 * Pausenmenue, 0 = die DC zeigte stattdessen den VRMenu-Schieber.
 * VRMENU.ASB loescht das Bit beim Bestaetigen, der Normalfall ist also 1. */
int pause_menu_start_gate(void);

/* Die Textschicht: Schrift, Ort und Farbe je Zeile, aus dem ROM erhoben
 * (`tools/extract_menu_layout.py --text`). Der INHALT steht nicht im ROM --
 * er liegt zur Laufzeit im RAM -- und bleibt leer, bis eine Quelle ihn
 * setzt. `HH_PAUSEMENU_TEXTGRID=1` zeigt statt des Inhalts den
 * Schriftnamen; das ist eine Diagnose, kein Platzhaltertext. */
/* Die vier Unterseiten des DATA-Reiters (`DAT_8c14da20`). Die Zahlen sind
 * die des ROMs, nicht erfunden: `FUN_8c0866a4` verzweigt darauf, und die
 * drei Schreiber (`FUN_8c0835e8`, `FUN_8c08a434`, `FUN_8c083534`) legen
 * fest, welche Zahl welche Seite oeffnet. */
void pause_menu_draw_vr_model(const char *name, float wx, float wy);   /* (1829) */
#define PM_DATA_DATABASE  0
#define PM_DATA_OBJECTIVE 1
#define PM_DATA_SAVE      2
#define PM_DATA_OPTIONS   3
#define PM_DATA_COUNT     4

int  pause_menu_data_submode(void);
/* (833) the ITEM page's column DAT_8c14da5c: 0 = items, 1 = weapons */
int  pause_menu_item_column(void);
/* (836) DAT_8c14da60: 0 = browse, 1 = the Use|Equip / Cancel choice is open */
int  pause_menu_item_state(void);
void pause_menu_set_data_submode(int m);

int  pause_menu_text_slots(void);
/* (670) Die drei Ausrichtungen, jetzt im Header, weil der Titelbildschirm
 * dieselbe Platzierung benutzt. Werte wie bisher in pause_menu.c. */
#define PM_ALIGN_L 0
#define PM_ALIGN_C 1
#define PM_ALIGN_R 2

/* `align`: PM_ALIGN_L/C/R -- welcher der drei ROM-Zeichner die Zeile setzt,
 * und damit, ob `x` ihr Anfang, ihre Mitte oder ihr Ende ist. */
int  pause_menu_slot_info(int i, int *tab, int *x, int *y, unsigned int *argb,
                          const char **font, int *align);
void pause_menu_set_slot_text(int i, const char *s);
float pause_menu_text_width(const char *font, const char *text);

/* Ort und Glyphengroesse einer Menuezeile, als reine Rechnung. `align` ist
 * 0/1/2 (links/zentriert/rechts), `w_units` die gemessene Breite aus
 * `pause_menu_text_width()`. Alles in EINEM Raster: die Ausgabe ist in
 * Geraetepixeln, die Groesse ist `min(vw/640, vh/480)`. */
void pause_menu_place_text(int vw, int vh, float dcx, float dcy, int align,
                           float w_units, float *px, float *py, float *scale);
    /* der Anker selbst, in Menueeinheiten */        /* 0 = angekommen, sonst der Rest */

int  pause_menu_widget_count(void);  /* wie viele Eintraege die Tabelle hat */
int  pause_menu_loaded_count(void);  /* wie viele davon ein Mesh haben */
const char *pause_menu_widget_name(int i);
int  pause_menu_widget_pos(int i, float out[3]);
void pause_menu_reset(void);
/* Wie viele Widgets das letzte Bild gezeichnet hat (fuer den Selbsttest).
 * `HH_PAUSEMENU_FORCE=1` zeichnet auch ohne Spielmodus 2 -- ohne das
 * waere Stufe 2 nicht zu sehen, solange der Start-Knopf fehlt. */
int  pause_menu_drawn_widgets(void);
void pause_menu_item_ok(void);         /* (2087) API[552] during the goggles' event 17 */
void pause_menu_item_taken(void);      /* (2087) API[300] during the item's event 17 */

/* HH_PAUSEMENU_TEST=1 */
void pause_menu_selftest(void);

#endif /* HH_PAUSE_MENU_H */
