/* object_type.h -- die typindizierten Zusatzdatensaetze, `API[54]`/`[55]`/`[152]`.
 *
 * RUECKNAHME zu todo.md (325). Dort stand, die drei APIs haengen an einer
 * "typindizierten Objekttabelle, die der Port nicht hat". Der Port hat sie:
 * `API[49]`/`asb_named_res_register()` **ist** die Portfassung von
 * `FUN_8c0a1914`, und der zurueckgegebene Griff ist derselbe
 * Ladereihenfolge-Index, den die DC als Typindex benutzt (belegt in
 * todo.md (17)/(18)). Der Griff ist der Schluessel hier.
 *
 * Was fehlte, waren nur die zwei Nutzlastfelder des DC-Typdatensatzes:
 *
 *     typ+0x48  Schattenquader   <- API[152]
 *     typ+0x4c  LOD-Kette        <- API[54] legt an, API[55] fuellt
 *
 * ---------------------------------------------------------------------
 * Der Schattenquader, FUN_8c03eefc ausgelesen
 * ---------------------------------------------------------------------
 * Der Wrapper `FUN_8c023b50` poppt vier Floats und einen int und ruft
 * `FUN_8c03eefc(r4=typ, fr4, fr5, fr6, fr7)`. Die vier Floats sind nicht
 * austauschbar -- jeder hat seine Stelle:
 *
 *     fr5  ->  minx -= fr5;  maxx += fr5     der Rand in X
 *     fr4  ->  minz -= fr4;  maxz += fr4     der Rand in Z
 *     fr6  ->  die feste Hoehe aller vier Ecken
 *     fr7  ->  ftrc, dann u16 nach rec+0x1a  die Toenung
 *
 * Davor laeuft die Funktion die Vertexliste des Typmodells ab (ueber den
 * Zeiger bei `typ+0x08`, dann `+80`, Schrittweite 12) und bildet die
 * **XZ-Huellbox**: `min/max` ueber x bei `+0` und z bei `+8`. Der Datensatz
 * selbst ist 28 Byte (`FUN_8c09bf34(pool, 28)`), wird bei `typ+0x48`
 * eingehaengt und traegt bei `+0x18` eine 1.
 *
 * Es ist also: **passe ein flaches Viereck an die Grundflaeche dieses
 * Objekttyps an, auf gegebener Hoehe, mit gegebenem Rand und gegebener
 * Toenung** -- ein Schlagschatten.
 *
 * (869) KORREKTUR "Toenung": `rec+0x1a` ist keine Toenung. Derselbe 28-Byte-
 * Satz ist das Schattennetz des Typs (`typ+0x48`), und der Objekt-Erbauer
 * `FUN_8c09934a` macht aus `+0x1a` die WURFLAENGE des Schattenvolumens
 * (`obj+0x1b8`: Laenge = +0x1a, Richtung (0, -L, 0), 1 Scheibe) -- genau wie
 * beim SHAD-Netz der Figuren. `+0x18 = 1` ist der "Netztyp 1" in
 * `FUN_8c0c4ce0`: dort wird die Richtung ROH als Schritt genommen, ohne Tor
 * und ohne Drehung -- im Kameraraum, in dem die Punkte liegen. Das Viereck
 * ist also der Deckel eines Quaders, der um 100 (alle 150 Korpusstellen)
 * nach unten reicht, und abgedunkelt wird mit der globalen Cheap-Shadow-
 * Intensitaet. (871) So zeichnet es jetzt auch der Port
 * (`shadow_volume.c`, `sv_emit_box`); das flache Viereck unten bleibt nur
 * fuer einen GL-Kontext ohne Stencilpuffer.
 *
 * NICHT hier: das Zeichnen. Der Port hat keinen Schattenrenderer (siehe
 * `API[153]`/`kmSetCheapShadowMode`). Was hier steht, ist die Geometrie --
 * gerechnet aus dem echten Modell, nicht geraten -- und `objtype_dump()`
 * zeigt sie. Das ist bewusst die halbe Umsetzung: die Daten sind belegbar,
 * der Zeichner waere ein eigener Baustein.
 *
 * ---------------------------------------------------------------------
 * `objekt+0x188` -- die UNTERKOMPONENTEN, die aus dem Typsatz kommen (760)
 * ---------------------------------------------------------------------
 * Derselbe Typdatensatz traegt eine dritte Nutzlast, und sie erklaert eine
 * ganze Reihe von Skript-APIs, die einzeln jahrelang als "irgendein
 * Teilsystem, das es hier nicht gibt" abgelegt waren. Der generische
 * Objektspawner `FUN_8c09934a` legt sie beim Anlegen JEDES Objekts an:
 *
 *     n = *(u16 *)(typ + 0x28);                       // wie viele
 *     objekt[0x188] = alloc(n * 0xa4);
 *     fuer i < n:
 *         FUN_8c0cabf0( objekt[0x188] + i*0xa4,       // der Satz
 *                       *(u32 *)( *(u16 *)(typ+0x2c + i*2) * 4
 *                                 + *(int *)(typ + 8) ),   // sein Bauplan
 *                       objekt );                     // sein Besitzer
 *         FUN_8c0a10c6(&DAT_8c270df8, objekt[0x188] + i*0xa4);
 *
 * Die letzte Zeile ist die wichtige: jeder Satz wird in das **globale
 * Objektfeld** eingetragen -- dasselbe `_DAT_8c270df8`, das der
 * Bewegungsspurentakt aus (754) und die Gegnerschleife aus (755) ablaufen.
 * Unterkomponenten sind also keine Nutzdaten am Objekt, sondern selbst
 * Objekte im Takt der Engine.
 *
 * Je Satz (0xa4 Byte) -- die meisten Felder benennt (765) der Bildtakt:
 *
 *     +0x14  laeuft             +0x1c  stoesst noch aus
 *     +0x18  zweite Stufe       +0x54  ALTER in Bildern
 *     +0x58  wie viele leben    +0x60  Ring: der NEUESTE
 *     +0x64  Ring: der AELTESTE
 *     +0x68/+0x6c  1 - k*k      +0x98  der Besitzer
 *     +0x9c  der Bauplan        +0xa0  die PARTIKEL, 0x5c je Stueck
 *
 * Der Takt (`FUN_8c0cb41c`, gerufen aus `FUN_8c0f1c86` ueber die Liste, die
 * `FUN_8c0f1bd8` je Bild aus den Art-4-Saetzen einsammelt):
 *
 *     if (+0x14 == 0) return;                   // laeuft nicht
 *     +0x54 += 1;                               // altern
 *     FUN_8c0cbc2e(satz);                       // Partikel bewegen
 *     if (+0x1c == 1) {
 *         if (+0x54 < bauplan[0x7c]) FUN_8c0cae12(satz);  // NEUE ausstossen
 *         else                       +0x1c = 0;           // Ausstoss aus
 *     }
 *     if (+0x18 == 1) FUN_8c0cbd1c(satz);
 *     FUN_8c0cced4(satz);                       // einreihen/zeichnen
 *
 * `+0x60` startet bei `bauplan[0x88] - 1` und laeuft im Ring -- deshalb
 * trifft der erste Ausstoss Partikel 0. Zwei Lesungen aus verschiedenen
 * Funktionen, die sich decken.
 *
 * ---- (766) `FUN_8c0cbc2e` ist der EINSAMMLER, nicht die Bewegung ----
 *
 * Der Name stand hier als "Partikel bewegen". Das Rohdisassemblat zeigt
 * etwas anderes, und zwar ohne eine einzige Gleitkommaoperation:
 *
 *     if (satz+0x58 < 1) return;                    // keiner lebt
 *     do {
 *         p = satz+0x64 * 0x5c + satz+0xa0;         // der AELTESTE
 *         if (p+0x18 < bauplan[0x80]) return;       // noch jung -> fertig
 *         satz+0x64 = (satz+0x64 + 1) % bauplan[0x88];
 *         satz+0x58 -= 1;
 *     } while (satz+0x58 != 0);
 *     if (satz+0x54 >= bauplan[0x7c]) { satz+0x14 = 0; satz+0x18 = 0; }
 *
 * Damit ist der Ring vollstaendig: **`+0x60` zeigt auf den neuesten,
 * `+0x64` auf den aeltesten**, `+0x58` zaehlt dazwischen. Und drei weitere
 * Felder haben einen Namen:
 *
 *     `partikel+0x18`  das ALTER eines Partikels
 *     `bauplan[0x80]`  seine LEBENSDAUER (korpusweit 2..60 Bilder,
 *                      in allen 1993 gesetzt)
 *     `satz+0x14`      der Emitter schaltet sich SELBST ab, sobald alle
 *                      Partikel eingesammelt sind UND die Ausstossdauer um
 *                      ist -- nicht nur das Skript schaltet ihn aus.
 *
 * Dass der Einsammler beim ersten noch jungen Partikel abbricht, heisst:
 * Partikel sterben streng in der Reihenfolge ihres Entstehens. Das geht nur
 * mit EINER Lebensdauer je Emitter -- was `bauplan[0x80]` als einzelnen Wert
 * bestaetigt.
 *
 * `FUN_8c0cace2(satz)` startet ihn (idempotent -- `+0x14` ist die Sperre),
 * `FUN_8c0cada8(satz)` haelt ihn an. `FUN_8c0cced4` baut aus dem Bauplan
 * (`+0x14`/`+0x24`/`+0x34`) einen Punkt und reicht ihn mit einem Eintrag
 * der bildlokalen Geometrie des Besitzers (`besitzer+0x184`, Schrittweite
 * 0x30, bei Bedarf von `FUN_8c0cd668` gefuellt -- dem belegten
 * Zeichenwegwaehler) an `FUN_8c0cd164`.
 *
 * **Dasselbe Feld, verschiedene Zwecke je Objekttyp**: das Motorrad fuehrt
 * darin seine Raeder (`API[410]`/`[411]`), Gegnerobjekte einen
 * Namensnachschlag (`API[604]`-`[606]`), der Held neun Eintraege
 * (`API[575]`). Das ist kein Namenszufall, sondern ein generischer
 * "N angehaengte Unterbauteile"-Platz.
 *
 * WAS SIE SIND (761): **Partikelemitter**. Die Antwort stand nicht in der
 * Funktionskette -- dort gibt es keine Zeichenkette --, sondern im KORPUS,
 * und zwar seit (23) im Kommentar von `API[408]`: die Namensvariante
 * derselben Start/Stopp-Paare loest ueber `FUN_8c0ca314` den Namen einer
 * Unterkomponente auf, und **alle 57 verschiedenen Namen des Korpus** sind
 * `PS_Smoke`, `PS_Sparks`, `PS_Glass_Break_1`, `DSO_Barrel_Fire_01`,
 * `fx_bike_smoke_1`, ... -- kein einziger eine Animation.
 *
 * Damit haengt die ganze Familie an einem Begriff:
 *
 *     API[408]/[409]   nach NAME starten/anhalten   116 + 91 Aufrufe
 *     API[410]/[411]   nach INDEX                     3 +  1
 *     API[575]         neun Indizes des Helden         4
 *
 * "Physikmodell" und "per-wheel suspension" waren Vermutungen aus der
 * Code-GESTALT (0xa4-Satz, `1 - k*k`, ein `== 0`-Waechter) und sind aus den
 * Etiketten entfernt.
 */

#ifndef HH_OBJECT_TYPE_H
#define HH_OBJECT_TYPE_H

#define OBJTYPE_MAX      256      /* (972) Griffe = Index + 95 (DC), ASB_NAMED_RES_MAX 128 */
#define OBJTYPE_LOD_MAX    8
/* 128, NICHT 64 -- und das ist kein Puffer, sondern eine gemessene Zahl.
 * `aad_loader.h` warnt woertlich vor genau diesem Fehler: "The first draft of
 * this header used 64 clips, which silently truncated JACK.AAD's 81 -- and the
 * run log's '64 clip(s), 64 loaded' read like a success." Meine erste Fassung
 * stand auf 64 und haette dasselbe getan; die Gegnermanifeste haben 54-55, es
 * waere also erst bei JACK.AAD aufgefallen. Gleicher Wert wie AAD_MAX_CLIPS,
 * damit die beiden nicht auseinanderlaufen koennen. */
#define OBJTYPE_CLIP_MAX  128

/* Aus WELCHEM Indexraum der Schluessel stammt. Auf der DC gibt es nur einen
 * (`_DAT_8c24dab8`, gefuellt von FUN_8c0a1914); dieser Port fuehrt zwei --
 * die Namensregistrierung aus `API[49]` und die Fahrzeugtypen aus `API[104]`
 * --, und beide vergeben kleine Zahlen ab 1. Ohne diese Kennzeichnung trifft
 * ein Gegner mit Namensgriff 2 den Schatten des Fahrzeugtyps 2. Genau das ist
 * beim ersten Messen passiert: 4 Vierecke unter Gegnern, die zu Autos
 * gehoerten. */
#define OBJTYPE_SPACE_NONE     0
#define OBJTYPE_SPACE_NAMEDRES 1
#define OBJTYPE_SPACE_VEHICLE  2

typedef struct {
    int   used;
    int   space;              /* OBJTYPE_SPACE_*                          */

    /* API[152] */
    int   shadow;             /* 1, sobald gesetzt                        */
    float shadow_min[2];      /* XZ-Huellbox des Modells, schon geraendert */
    float shadow_max[2];
    float shadow_y;           /* fr6 -- die Hoehe aller vier Ecken         */
    int   shadow_tint;        /* fr7 als u16, DC-Feld +0x1a                */
    int   shadow_verts;       /* wie viele Vertices die Box gebildet haben */

    /* (869) API[51]: jede Oberflaeche jedes Unterobjekts dieses Typs bekommt
     * Bit 0x20 (`0x1020` = Grund- und ENVM-Schicht) -- sie EMPFAENGT keinen
     * Schatten mehr. Gelesen vom Objektzeichner ueber kmySetStripNoShadow. */
    int   no_modvol;

    /* API[82]: die Klammern, die das .AAD-Manifest dieses Typs nennt.
     *
     * `api_082` hat sie bisher geladen, geprueft und **sofort wieder
     * freigegeben** -- mit der ausdruecklichen Begruendung "this port has
     * nowhere to keep a per-object-type clip pool". Seit (326) gibt es den
     * Ort: genau hier. Gespeichert werden Pfad und Name, nicht die geparsten
     * Daten -- `obj_play_anim()` laedt selbst, und ein zweiter Satz Kurven je
     * Typ waere Verschwendung. */
    char  aad_dir[96];                 /* das Verzeichnis des Manifests   */
    int   clip_count;
    char  clip_name[OBJTYPE_CLIP_MAX][48];
    char  clip_path[OBJTYPE_CLIP_MAX][160];  /* Archivpfad, "" = nicht da  */

    /* API[89] -- reservierte Klammerplaetze je ART (todo.md 560).
     *
     * Der DC haelt DREI getrennte Platzreihen am Typdeskriptor, eine je
     * Containerart, und `API[89](typ, anzahl, art)` legt genau die an:
     *
     *     art 0 = .AOA  -> objtype+0x18   (Leser FUN_8c0bcf24)
     *     art 1 = .AIA  -> objtype+0x40   (Leser FUN_8c0bdaac)
     *     art 2 = .AMA  -> objtype+0x20   (Leser FUN_8c0bd5f8)
     *
     * Es ist dieselbe Artennummer, die `API[88]` als `kind` bekommt --
     * die Entsprechung ist 1:1 und aus den drei Lesern nachgelesen, nicht
     * aus der Tabellenposition geraten. Dieser Port fuehrt EINE flache
     * Klammerliste je Typ; hier steht nur, wie viele Plaetze das Skript
     * je Art angemeldet hat, damit `API[88]` gegen die echte Kapazitaet
     * pruefen kann statt gegen `OBJTYPE_CLIP_MAX`. */
    int   clip_slots[3];
    /* (972) API[88] Art 0 -> FUN_8c0bcf24(typ, fach, ..): der AOA-Satz im
     * Fach traegt bei +0xa die Bildzahl aus NUM_ (erstes u16; das zweite
     * prueft der Lader gegen die Knochenzahl typ+4).  API[37] liest sie
     * ueber typ+0x18 -> +8[obj+0x1e7] -> +0xa.  0 = Fach leer. */
    unsigned short aoa_slot_frames[OBJTYPE_CLIP_MAX];
    /* (973) und der Archivpfad dazu -- API[34] (Zeichenmodus 2) startet
     * diesen Clip am Objekt (FUN_8c0cda90-Uhr +0x1e4).  Nur die ersten
     * acht Faecher; der Korpus nutzt Fach 0. */
#define OBJTYPE_AOA_PATH_SLOTS 8
    char  aoa_slot_path[OBJTYPE_AOA_PATH_SLOTS][160];

    /* API[54] / API[55] */
    int   lod_slots;          /* wie viele Plaetze API[54] angelegt hat    */
    int   lod_count;          /* wie viele API[55] gefuellt hat            */
    float lod_threshold[OBJTYPE_LOD_MAX];
    char  lod_name[OBJTYPE_LOD_MAX][64];
} ObjTypeRecord;

/* API[54]: `slots` leere Plaetze anlegen, Platz 0 mit `threshold` besetzen. */
int objtype_init_lod_chain(int type, int space, int slots, float threshold);

/* API[55]: den naechsten freien Platz fuellen. Gibt den Platz zurueck, -1
 * wenn die Kette voll ist -- die DC bricht hier mit "Error: Trying to load
 * more LOD levels" ab, dieser Port meldet und macht weiter. */
int objtype_add_lod_level(int type, int space, const char *name, float threshold);

/* API[152]. `min`/`max` sind die ROHE XZ-Huellbox; die Raender kommen hier
 * drauf, damit der Aufrufer nichts vorrechnen muss. */
int objtype_set_ground_shadow(int type, int space,
                              const float bmin[2], const float bmax[2],
                              int nverts, float pad_x, float pad_z,
                              float y, int tint);

const ObjTypeRecord *objtype_get(int type, int space);
/* (869) API[51] */
int  objtype_set_no_shadow(int type, int space);
int  objtype_count(void);
void objtype_reset_all(void);

/* API[97] / FUN_8c09bbfc -- gib jeden Datensatz ab Griff `first_type` frei.
 *
 * Der DC fuehrt seine Registraturen nicht bis zum Levelwechsel, sondern in
 * GELTUNGSBEREICHEN: `API[96]` merkt sich den Stand aller Zaehler, `API[97]`
 * setzt sie zurueck und gibt den ganzen Speicher dazwischen frei (siehe
 * todo.md 492). Diese Tabelle haengt am selben Griff wie `asb_named_res`
 * -- `type` IST der Griff -- also muss sie mitwandern, sonst ueberlebt ein
 * Datensatz den Griff, auf den er zeigt, und der naechste Nutzer desselben
 * Griffs erbt ihn. */
void objtype_truncate(int first_type);
void objtype_dump(const char *why);

/* API[82]: eine Klammer des Manifests ablegen. `path` ist der Archivpfad,
 * NULL/"" wenn die Datei fehlt -- auch dann wird der Name behalten, damit
 * eine Luecke sichtbar bleibt statt zu verschwinden. */
int  objtype_add_clip(int type, int space, const char *dir,
                      const char *name, const char *path);

/* Die Klammerliste eines Typs leeren, bevor ein Manifest sie fuellt.
 *
 * Noetig, weil `API[82]` fuer denselben Typ mehrfach aufgerufen werden kann --
 * die DC ERSETZT dabei den Satz, dieser Port hat anfangs angehaengt und lief
 * dadurch mit dem zweiten Manifest ueber (gemeldet als Kuerzungswarnung, was
 * genau der Zweck der Warnung war). */
void objtype_reset_clips(int type, int space);

/* `API[89]`. `kind` ist 0=.AOA, 1=.AIA, 2=.AMA -- dieselbe Nummer wie
 * `API[88]`s `kind`. Ergebnis: 1 wenn vermerkt. */
int objtype_reserve_clip_slots(int type, int space, int kind, int count);
/* 0 = nichts angemeldet. */
int objtype_reserved_clip_slots(int type, int space, int kind);
/* (972) Bildzahl des AOA in Fach `slot` (API[88] Art 0), 0 = leer */
void objtype_set_aoa_slot_frames(int type, int slot, int frames);
int  objtype_aoa_slot_frames(int type, int slot);
void objtype_set_aoa_slot_path(int type, int slot, const char *path);
const char *objtype_aoa_slot_path(int type, int slot);   /* NULL = leer */
/* HH_CLIPSLOT_TEST=1 */
void objtype_clip_slot_selftest(void);

/* Den Archivpfad einer Klammer nach Namen; NULL wenn es sie nicht gibt.
 * Ohne Namen (NULL) die erste, die wirklich eine Datei hat -- die
 * Ruhehaltung ist in allen Manifesten die erste vorhandene. */
const char *objtype_clip_path(int type, int space, const char *name);

/* Wie oben, aber bevorzugt eine Klammer, die im SELBEN Verzeichnis liegt wie
 * `model_path`.
 *
 * Noetig, weil `preload_object_clip()` per Endungsvergleich sucht: ein
 * Manifest, dessen Verzeichnisangabe leer ist, laesst `"Stand.aoa"` auf
 * `OBJECT\JACK\STAND.AOA` passen. Gemessen -- ein Gegner bekam Jacks
 * Ruhehaltung (todo.md (336)). Der Verzeichnisvergleich entscheidet das,
 * ohne den Sucher selbst anzufassen, den auch andere benutzen. */
const char *objtype_clip_path_near(int type, int space, const char *name,
                                   const char *model_path);

/* Eine Klammer im Verzeichnis von `model_path` -- ueber ALLE Typdatensaetze,
 * ohne Schluessel.
 *
 * Der Grund ist eine Ruecknahme (todo.md (339)): `API[82]`s `type`-Argument
 * ist eine **Rolle**, die das Skript selbst vergibt (`API[50]` registriert
 * unter derselben Zahl), waehrend `api_173`s Griff ein Index in die
 * Namensregistrierung ist. Zwei Zahlenraeume, beide klein und ab 0 -- in
 * S22_GS ueberlappen sie zufaellig (Rollen 2/3/4/6 gegen Griffe 2/3/4), und
 * (336)s Treffer kamen genau daher, nicht aus einer Zuordnung.
 *
 * Bis der Port den Objekttyp-Indexraum der DC (`_DAT_8c24dab8`) einheitlich
 * fuehrt, ist das VERZEICHNIS der belastbare Bezug: die Klammern eines
 * Gegners liegen bei seinem Modell. Kein Schluessel ist besser als ein
 * zufaellig passender.
 *
 * WIDERRUFEN durch (937): die Raeume sind EINER. `API[82]`s `type` geht als
 * r4 an FUN_8c0209a8 und indiziert `_DAT_8c24dab8`; das Skript reicht den
 * Rueckgabewert von `API[49]` durch. Gegner suchen ueber die `_t`-Fassungen
 * unten (Typ zuerst); diese Verzeichnissuche ist nur noch der Rueckfall. */
const char *objtype_find_clip(const char *model_path, const char *name);
const char *objtype_find_clip_like(const char *model_path, const char *needle);   /* (642) */
const char *objtype_find_clip_index(const char *model_path, int index);      /* (936) AAD-Reihenfolge */
const char *objtype_type_clip(int type, int index);          /* (937) Fach des TYPS */
const char *objtype_type_clip_name(int type, int index);
int         objtype_type_clip_count(int type);
const char *objtype_find_clip_t(int type, const char *model_path, const char *name);        /* (937) */
const char *objtype_find_clip_like_t(int type, const char *model_path, const char *needle);
const char *objtype_find_clip_index_t(int type, const char *model_path, int index);

/* Haengt den Zeichenhaken ein. Mehrfachaufruf ist harmlos.
 *
 * Gezeichnet wird in WELTkoordinaten, und die Matrizen kommen ueber
 * `camera_get_world_matrices()` -- nicht aus dem GL-Zustand, den die
 * 2D-Ueberlagerungen vor uns beliebig umgestellt haben koennen. Jede Instanz
 * mit `type_handle != 0` und einem Schattenquader an ihrem Typ bekommt ein
 * flaches Viereck unter sich. */
void ground_shadow_init(void);

/* Wie viele Vierecke im letzten Bild wirklich gezeichnet wurden -- der
 * Messwert, der "verdrahtet" von "sichtbar" trennt. */
int  ground_shadow_drawn(void);

#endif /* HH_OBJECT_TYPE_H */
