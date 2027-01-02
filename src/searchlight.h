/* searchlight.h -- das Scheinwerfer-/ScanCam-System, API[553]..[556].
 *
 * GRUNDWAHRHEIT (todo.md 512). Vier ASB-APIs, zehn Aufrufstellen, vier
 * Skripte: `LICENCE_A04`, `SXX_LAB_CORRIDOR` (sechs davon),
 * `SXX_SHIP_DECK_WATER` und `SXX_SHIP_MAIN_F3`. Die Skripte reichen genau
 * zwei Namenspaare herum -- `("ScanCam", "ScanCam_Lightmap_02")` und
 * `("Searchlight", "Lightmap_Search")` --, und beide Modelle liegen als
 * `.AOB` unter `OBJECT/FX/` der jeweiligen Archive vor.
 *
 * DIE TABELLE. `FUN_8c0e4264` schreibt in eine Tabelle bei **0x8C2D3460**
 * mit Schrittweite **0x88**; der Zaehler ist `DAT_8c151e3c`. Die Kapazitaet
 * steht nicht im Code, laesst sich aber ausrechnen: das naechste benutzte
 * Global ist `_DAT_8c2d39b0` (der Typindex aus `API[553]`), und
 * (0x8c2d39b0 - 0x8c2d3460) / 0x88 = **10**. Zehn Plaetze, und der Korpus
 * hat genau zehn Aufrufstellen -- die Tabelle ist exakt auf das gebaut, was
 * die Skripte anfordern.
 *
 *     +0x30  int    Modus            aus API[554]s letztem Argument
 *     +0x34  int    lebt             1 beim Anlegen
 *     +0x38  vec3   ZIELPUNKT        Startwert aus API[554], dann API[555]
 *     +0x44  ptr    Zielobjekt       API[555]
 *     +0x5c/+0x60   von FUN_8c0e4584 beim Eintritt genullt
 *     +0x64  float  GROESSE          treibt den Leuchtradius
 *     +0x6c  float  1.0
 *     +0x70  ptr    das FX-Objekt    FUN_8c09934a mit dem Typindex aus [553]
 *     +0x74  ?      aus obj->+4 +0xc
 *
 * WAS DIE VIER APIS TUN
 *
 *   API[553]  FUN_8c0e4208  `_DAT_8c2d39b0 = FUN_8c0a1914("FX\", name)`
 *             -- der Typgriff, den [554] beim Spawnen benutzt --, dann
 *             `DAT_8c151e3c = 0` (Vorrat leeren), 0x30 Byte bei 0x8c2d39b4
 *             nullen, und `_DAT_8c2d39e4 = FUN_8c095930(lightmap)` -- der
 *             Lightmap-Platz, denselben Lader benutzt `API[238]`.
 *   API[554]  FUN_8c0e4264  einen Platz anlegen: 0x88 Byte nullen, das
 *             FX-Objekt erzeugen, Modus, Groesse und den Startpunkt
 *             eintragen, `+0x34 = 1`. Rueckgabe: der Platz.
 *   API[555]  FUN_8c0e4512  `+0x44 = objekt`, und wenn es nicht 0 ist,
 *             `FUN_8c09aeb2(objekt + 8, +0x38)` -- die Translation aus der
 *             Objektmatrix wird zum Zielpunkt. Damit ueberschreibt der
 *             erste [555]-Aufruf den Startpunkt aus [554]; genau deshalb
 *             ist der an allen zehn Aufrufstellen byte-identisch.
 *   API[556]  FUN_8c0e4584  der Richtungsloeser. NACHGEBAUT (todo.md 528),
 *             aus dem Disassemblat; siehe den zweiten Block unten.
 *
 *     +0x48  ptr    das Strahlobjekt   aus API[556]
 *     +0x54  float  MITTE Gierwinkel   aus API[556]
 *     +0x58  float  MITTE Neigung      aus API[556]
 *     +0x5c  float  HALBE Gierspanne   aus API[556]
 *     +0x60  float  HALBE Neigungsspanne
 *
 * DER RICHTUNGSLOESER (todo.md 528). Ghidras Ausgabe fuer `FUN_8c0e4584`
 * ist unbrauchbar (546 Zeilen `in_FPSCR_SZ`-Rauschen); das hier steht aus
 * `tools/sh4_disasm.py`. Er rechnet KEINE Blickrichtung auf ein Ziel,
 * sondern die WINKELHUELLE, die der Strahl braucht, waehrend sich der
 * Scheinwerfer laengs seines eigenen Clips bewegt:
 *
 *     p    = Weltposition des Objekts (m[3]/m[7]/m[11], also +0x14/+0x24/+0x34)
 *     acc  = p
 *     gier = atan2(ziel.x - p.x, ziel.z - p.z)       ; +Z ist 0
 *     neig = acos((ziel.y - p.y) / |ziel - p|)       ; Polarwinkel VON +Y
 *     fuer Bild i = 1 .. clip->frames-1:
 *         acc += wurzelbewegung(clip, Knochen 0, Bild i)   ; SUMMIEREND
 *         p    = acc
 *         gier/neig neu; dmin/dmax = min/max von wrap(gier - gier0),
 *         nmin/nmax = min/max der Neigung
 *     +0x54 = (gier0+dmin) + 0.5 * wrap(dmax - dmin)     ; Mitte
 *     +0x5c = |wrap(dmax - dmin)| * 0.5                  ; halbe Spanne
 *     +0x58 = (nmax + nmin) / 2
 *     +0x60 = |nmax - nmin| / 2
 *
 * Drei Dinge, die nur das Disassemblat sagt:
 *
 *   1. Es ist `acos`, nicht `asin`. Der Aufruf geht auf 0x8c124120, und
 *      Ghidras FID-Datenbank hat DORT keinen Namen -- sie hat `asinf` an
 *      0x8c124210 gehaengt. Die Hitachi-libm legt zu jedem Kern ZWEI
 *      gleich aussehende Fehlerbehandlungs-Huellen; der Aufruf trifft die
 *      erste des Paares, die FID-Namen sitzen auf der zweiten.
 *      Entscheidend ist der Kern: 0x8c124120 ruft `__in_acoss`
 *      (0x8c126014), 0x8c124210 ruft `__in_asins` (0x8c126030). Also
 *      Polarwinkel von +Y, nicht Elevation von der Waagerechten -- ein
 *      Unterschied von 90 Grad, und der FID-Name haette ihn verdeckt.
 *   2. Die Wurzelbewegung wird AUFSUMMIERT (`FUN_8c0a78f0` ist
 *      `dst += src`, kein Kopieren). Der Abtaster `FUN_8c020296` liefert
 *      pro Bild drei Werte aus den Kanaelen bei `clip->[0x10] + 0*0x20`
 *      (+4/+0xc/+0x14), und die addiert der DC auf die Startposition
 *      DRAUF -- Bild fuer Bild, ohne Zuruecksetzen.
 *   3. Der Winkelabstand kommt aus `FUN_8c0e4450(a, b)` = `wrap(b - a)`
 *      auf (-pi, pi]. Deshalb ist eine Wanderung ueber die +-pi-Naht eine
 *      KLEINE Spanne und keine von fast 2pi.
 *
 * Der gemeinsame Schluss (beide Zweige, auch der Fruehausstieg):
 * `+0x48 = obj`, dann werden ALLE Flaechen des Objekts unsichtbar gesetzt
 * (`obj+0x1a4[i] = 0` fuer `i < objtyp->[6]`, dieselbe
 * Flaechen-Sichtbarkeitstabelle wie in `map_hud.c`) und `obj+3 = 1`. Das
 * Modell verschwindet also; was man sieht, zeichnet erst `FUN_8c0e4ac6`.
 * Dieser Port reicht das ueber `searchlight_set_hide_fn()` heraus, weil
 * die Flaechenliste am Modell und damit am Archiv haengt.
 *
 * DIE AUSRICHTUNG JE BILD (todo.md 529). Die erste Hälfte von
 * `FUN_8c0e4ac6` -- ebenfalls aus dem Disassemblat. Sie beantwortet, wozu
 * die Hülle aus (528) überhaupt da ist: sie ist eine **Klemme**, keine
 * Richtung. Je Platz und Bild:
 *
 *   A  = Peilung vom zuletzt gesehenen Ort des Helden (+0x78..+0x80,
 *        siehe die Korrektur unten) auf den Lichtfleck,
 *        mit `FUN_8c0e44c0` in die Hülle geklemmt:
 *        A = mitte + clamp(wrap(gemessen - mitte), halbe Spanne)
 *   B  = Peilung vom Strahlobjekt (+0x48) selbst -- ODER, wenn keines
 *        gesetzt ist, der LEERLAUFSCHWENK:
 *            gier = +0x54 + (+0x5c) * sin(t / 2.0)
 *            neig = +0x58 + (+0x60) * cos(t / 11.0)
 *        Dieselbe Hülle, jetzt als Amplitude.
 *   dt = t - (+0x84), ein Auslösezeitstempel
 *
 *   dt <  0.5 :  B -> A, linear:  B + 2*dt*(A-B)
 *   dt <  2.0 :  A, fest
 *   dt <  3.5 :  A -> B, linear:  A + (dt-2.5)*(B-A)
 *   sonst     :  B
 *
 * Also: der Scheinwerfer springt binnen einer halben Sekunde auf die
 * geklemmte Peilung, hält sie anderthalb Sekunden, und kehrt über
 * anderthalb Sekunden zu seinem normalen Verhalten zurück. Ergebnis in
 * `+0x4c` (Gier) und `+0x50` (Neigung).
 *
 * Zwei Tore davor:
 *   - `+0x34` (lebt) muss gesetzt sein, sonst wird der Platz übersprungen.
 *   - **Modusbit 3 (`+0x30 & 8`)** wählt den Zweig: gesetzt = der Zeitplan
 *     oben, gelöscht = B unmittelbar. Nicht an/aus. Und genau dieses Bit
 *     wird weiter oben GELÖSCHT, wenn das Zielobjekt einen Animationsclip
 *     hat -- ein animiertes Ziel überspringt also den Zeitplan und folgt
 *     seiner eigenen Bewegung.
 *
 * `t` ist `DAT_8c147b28`. Der Port führte dafür zwei widersprechende
 * Beschreibungen: `skillpoint_hud.c` nennt es „seconds since init",
 * `todo.md` (2026-07-23) „frame-rate-normalization scalar ... consumed
 * elsewhere for dt-scaling". Der Schreiber `FUN_8c016df8` entscheidet:
 * `DAT_8c147b28 = (float)DAT_8c14a220 * (1/30)` im 60-Hz-Zweig und
 * `* (1/25)` im 50-Hz-Zweig, verzweigt über `_DAT_8c149f5c` -- dieselbe
 * 60-Hz-Flagge wie `API[533]`, und dieselben 30/25 wie
 * `video_tick_rate()`. Es sind **Sekunden**, kein Skalar.
 *
 * WAS HIER NICHT DRIN IST.
 * Die zweite Hälfte von `FUN_8c0e4ac6` (1507 Zeilen: je Bild zwei Strahlen gegen die `.ACT`-Ebene,
 * Eintrag einer projizierten Lightmap in den 10-Platz-Leuchtvorrat bei
 * 0x8c2483ac mit Staerke 70.8 und Lebensdauer 3 Bildern, und beim Erfassen
 * des Spielers Ereignis 0x1e). Auch das ist FPU-schwer, und Ghidras
 * Rendering ist dort nicht belastbar -- das braucht das Disassemblat.
 */
#ifndef HH_SEARCHLIGHT_H
#define HH_SEARCHLIGHT_H

/* Aus dem Adressabstand hergeleitet, nicht gewaehlt: siehe oben. */
#define SEARCHLIGHT_MAX 10

/* Levelwechsel: Vorrat leeren, Typgriff und Lightmap vergessen. */
void searchlight_reset_all(void);

/* API[553] / FUN_8c0e4208. `fx_type` ist der Griff aus der
 * Namensregistratur (`FX\<name>`), `lightmap` der Platz aus dem
 * Lightmap-Lader -- beide loest der Aufrufer auf, weil beides am Archiv
 * haengt. -1 heisst "nicht aufgeloest". Leert den Vorrat, wie der DC. */
void searchlight_init(int fx_type, int lightmap);
int  searchlight_fx_type(void);
int  searchlight_lightmap(void);

/* API[554] / FUN_8c0e4264. Das FX-Objekt erzeugt der Aufrufer (das haengt
 * am Archiv) und reicht seinen objman-Griff herein; -1 ist erlaubt und
 * heisst "kein Modell", der Platz entsteht trotzdem -- so wie der DC einen
 * Platz auch dann anlegt, wenn FUN_8c09934a nichts liefert.
 * Rueckgabe: der Platz, oder -1 wenn die zehn voll sind. */
int  searchlight_spawn(int mode, const float pos[3], float size, int fx_obj);

/* API[555] / FUN_8c0e4512. `obj` = 0/-1 loescht das Ziel, ohne den Punkt
 * anzufassen -- genau wie der DC, der den Punkt nur beim Nicht-Null-Fall
 * schreibt. */
void searchlight_set_target(int slot, int obj);

/* Inspektion. */
void searchlight_set_enabled(int slot, int on);   /* (1760) API[558] */
int   searchlight_count(void);
int   searchlight_alive(int slot);
int   searchlight_mode(int slot);
float searchlight_size(int slot);
int   searchlight_fx_obj(int slot);
int   searchlight_target(int slot);
const float *searchlight_point(int slot);   /* +0x38, oder NULL */

/* KORRIGIERT (todo.md 532). (214) las den Leuchtradius als
 * `(+0x64)^2 * 1150.0` -- zweimal dasselbe Feld. Die Stelle bei
 * 0x8c0e596a..0x8c0e5982 liest aber **zwei verschiedene**:
 *
 *     0x8c0e596c:  add r1,r2         ; r2 = 0x8c2d34c4 + platz*0x88   -> +0x64
 *     0x8c0e596e:  fmov @r2,fr3      ; fr3 = GROESSE
 *     0x8c0e5972:  add #36,r1        ; r1 = r15 + 36
 *     0x8c0e5974:  fmov @r1,fr2      ; fr2 = die laufende REICHWEITE (+0x6c)
 *     0x8c0e5976:  fmul fr3,fr2
 *     0x8c0e597e:  fmul fr3,fr2      ; * 1150.0
 *
 * Also `+0x64 * +0x6c * 1150.0`. `+0x6c` steht beim Anlegen auf **1.0**
 * (`fldi1` bei 0x8c0e4328) und wandert dann mit der gemessenen Strecke;
 * gedeckelt ist es bei `+0x68` = **4.5**, einem Literal in `API[554]`
 * (0x8c0e440c), nicht bei der Groesse. Fuer Groesse 0.6 heisst das 690
 * beim Anlegen und hoechstens 3105 -- nicht die 414, die (214) nannte.
 * Die beiden fallen nur dann zusammen, wenn Reichweite und Groesse
 * gleich sind, und das ist nie der Fall. */
float searchlight_radius(int slot);
#define SEARCHLIGHT_RADIUS_SCALE 1150.0f
#define SEARCHLIGHT_REACH_INIT   1.0f     /* +0x6c beim Anlegen */
#define SEARCHLIGHT_REACH_MAX    4.5f     /* +0x68, Literal 0x8c0e440c */

/* ---- API[556] / FUN_8c0e4584: der Richtungsloeser ------------------
 *
 * Die Wurzelbewegungsspur kommt kanalweise herein -- genau so, wie der DC
 * sie abtastet (drei unabhaengige Kanaele, kein verschraenktes Feld), und
 * genau so, wie `AoaClip.pos_tracks` sie fuehrt: `[Platz][3][Bilder]`.
 * `tx`/`ty`/`tz` zeigen auf die drei Bild-Reihen des Platzes 0.
 *
 * `origin`  Weltposition des Scheinwerferobjekts (m[3]/m[7]/m[11]).
 * NULL bei einem der Zeiger oder `frames <= 0` ist der FRUEHAUSSTIEG:
 * der DC springt an derselben Stelle (kein Clip) zum Schluss, rechnet
 * also nichts, macht den Rest aber trotzdem.
 *
 * Rueckgabe: 1 wenn gerechnet wurde, 0 beim Fruehausstieg. */
int searchlight_aim(int slot, int obj, const float origin[3],
                    const float *tx, const float *ty, const float *tz,
                    int frames);

float searchlight_yaw(int slot);          /* +0x54 Mitte Gierwinkel  */
float searchlight_pitch(int slot);        /* +0x58 Mitte Neigung     */
float searchlight_yaw_half(int slot);     /* +0x5c halbe Gierspanne  */
float searchlight_pitch_half(int slot);   /* +0x60 halbe Neigung     */
int   searchlight_beam_obj(int slot);     /* +0x48                   */

/* Der Schluss von FUN_8c0e4584: alle Flaechen des Objekts verbergen und
 * obj+3 auf 1 setzen. Haengt am Modell, also am Archiv -- deshalb
 * herausgereicht. Ohne gesetzten Haken passiert an der Stelle nichts. */
typedef void (*SearchlightHideFn)(int obj);
void searchlight_set_hide_fn(SearchlightHideFn fn);

/* `FUN_8c0e4450(a, b)` = `wrap(b - a)` auf (-pi, pi]. Oeffentlich, weil
 * der Strahl (FUN_8c0e4ac6) dieselbe Funktion braucht. */
float searchlight_angle_delta(float a, float b);

/* ---- Die Ausrichtung je Bild (erste Hälfte von FUN_8c0e4ac6) ------
 *
 * Die Zeitgrenzen stehen als Literale im ROM: 0.5 (0x8c0e4fe8) / 2.5
 * (0x8c0e5068) / 3.5 (0x8c0e5108), und 2.5 als Nullpunkt des Rückwegs.
 * (2098): hier stand 2.0, der Rückweg begann damit eine halbe Sekunde zu
 * früh und mit negativem Anteil. */
#define SEARCHLIGHT_LOCK_IN     0.5f
#define SEARCHLIGHT_LOCK_HOLD   2.5f
#define SEARCHLIGHT_LOCK_OUT    3.5f
#define SEARCHLIGHT_LOCK_MID    2.5f
/* Der Leerlaufschwenk: sin(t/2) auf dem Gierwinkel, cos(t/11) auf der
 * Neigung -- zwei teilerfremde Perioden, also eine Lissajous-Figur, die
 * sich nicht wiederholt. */
#define SEARCHLIGHT_SWEEP_YAW_PERIOD    2.0f
#define SEARCHLIGHT_SWEEP_PITCH_PERIOD 11.0f
/* Modusbit 3 in +0x30. **Nicht** an/aus, sondern die Wahl des Zweigs:
 * gesetzt = der Zeitplan A<->B unten; gelöscht = B unmittelbar, ohne
 * Zeitplan (der DC springt dann nach 0x8c0e5118 und schreibt dort
 * `+0x4c = B_gier; +0x50 = B_neig`). Beide Zweige schreiben. */
#define SEARCHLIGHT_MODE_AIM 8

/* KORREKTUR (todo.md 531): `+0x78` ist KEIN Ursprung. (529) nannte es so,
 * weil es dort nur als Basis der A-Peilung auftauchte. Der Schreiber
 * steht bei 0x8c0e54e4 und kopiert die **Heldenposition** hinein -- und
 * zwar genau in dem Bild, in dem der Scheinwerfer ihn erfasst. `+0x78`
 * ist also der **zuletzt gesehene Ort des Helden**, und A ist damit die
 * Peilung zwischen diesem Ort und dem Lichtfleck. `+0x84` schreibt
 * dieselbe Stelle. Beide werden ausschliesslich von `FUN_8c0e4ac6`
 * geschrieben (Literalsuche nach 0x8c2d34d8 / 0x8c2d34e4: zwei bzw. drei
 * Stellen, alle dort), `API[554]` nullt die vollen 0x88 Byte. */
void  searchlight_set_origin(int slot, const float o[3]);   /* +0x78 */
const float *searchlight_origin(int slot);
void  searchlight_set_mode_bits(int slot, int mode);        /* +0x30 */
void  searchlight_set_trigger(int slot, float t);           /* +0x84 */

/* `now`          Sekunden (DAT_8c147b28).
 * `beam_pos`     Weltposition des Strahlobjekts, oder NULL (+0x48 == 0)
 *                -- dann läuft der Leerlaufschwenk.
 * `target_pos`   Weltposition des Zielobjekts, oder NULL (+0x44 == 0).
 *                Nicht-NULL zieht den Zielpunkt nach, wie FUN_8c09aeb2.
 * `target_has_clip`  ob das Zielobjekt einen Clip an
 *                [+0x1e7][+0x1d8] hat -- löscht dann Modusbit 3.
 * Rückgabe: 1 wenn +0x4c/+0x50 geschrieben wurden, 0 sonst. */
int   searchlight_aim_tick(int slot, float now,
                           const float *beam_pos, const float *target_pos,
                           int target_has_clip);
float searchlight_aim_yaw(int slot);
float searchlight_trigger(int slot);
void  searchlight_turn_lamp(int slot);   /* (2098) 0x8c0e4bdc */      /* +0x4c */
float searchlight_aim_pitch(int slot);    /* +0x50 */

/* ---- Der Erfassungstest (todo.md 530) -----------------------------
 *
 * Aus dem Block bei 0x8c0e5282..0x8c0e533e, wörtlich:
 *
 *     v      = normalize(held - (+0x38))          ; vom Lichtfleck zum Helden
 *     kegel  = normalize( (1, (+0x64)*0.5, 0) )   ; nur die x-Komponente zählt
 *     if (dot(strahlrichtung, v) > kegel.x) {
 *         FUN_8c0470da(_DAT_8c148ce0, (+0x38), v, 3, &treffer)
 *         erfasst = ( |held - (+0x38)| <= |treffer - (+0x38)| )
 *     }
 *
 * Der Kegel hat seine Spitze also im **Lichtfleck** (+0x38), nicht am
 * Scheinwerfer, und sein halber Öffnungswinkel ist `atan((+0x64) * 0.5)`
 * -- die Größe aus `API[554]`, dieselbe, aus der (214) den Leuchtradius
 * `size^2 * 1150` gerechnet hat. Der Test fragt damit schlicht: **liegt
 * der Held im Lichtkegel und ist er von dort aus ungehindert sichtbar.**
 *
 * `kegel.x` ist `1/sqrt(1 + (size*0.5)^2)`, also der Kosinus des halben
 * Öffnungswinkels -- der DC normalisiert einen Vektor, um ihn zu
 * bekommen, statt einen Kosinus zu rechnen.
 *
 * Die Maske 3 kennt dieser Port schon: `projectile.h` nennt sie „the
 * next hit query, mask 3", `fake_soldier.h` benutzt dieselbe Funktion mit
 * Maske 1 gegen den `_dec`-Baum.
 *
 * WAS HIER EINE ANNAHME IST, benannt. Die Strahlrichtung baut der DC aus
 * `+0x4c`/`+0x50` über `FUN_8c09a69c` (Euler->Matrix) und `FUN_8c011236`
 * (Matrixprodukt) und nimmt dann die Translationsspalte von
 * `_DAT_8c2d39b4` -- ein 3x4-Puffer, und genau die 0x30 Byte, die
 * `API[553]` nullt. `searchlight_aim_direction()` rechnet stattdessen die
 * **Umkehrung der in (528)/(529) gemessenen Winkeldefinitionen**:
 *
 *     dir = ( sin(neig)*sin(gier), cos(neig), sin(neig)*cos(gier) )
 *
 * BERICHTIGT (1760): die Kette ist gelesen, sie dreht (0, -L, 0) -- die
 * Strahlrichtung ist das NEGATIVE davon (Winkel: Zielobjekt -> Licht,
 * Strahl: Licht -> Zielobjekt). Deshalb steht die Richtung als eigene Funktion
 * da und nicht fest im Test: wer sie besser kennt, reicht sie herein.
 */
float searchlight_cone_cos(int slot);
void  searchlight_aim_direction(int slot, float out[3]);
void  searchlight_place_fx(int slot);           /* (1760) matrix of the FX cone */

/* Der Strahlwurf hängt am Kollisionsbaum, also am Level -- deshalb
 * herausgereicht. Rückgabe: Abstand des ersten Treffers von `from`
 * entlang `dir`, oder **negativ**, wenn nichts getroffen wurde.
 * Ohne gesetzten Haken gilt "nichts getroffen", der Held ist dann nur
 * durch den Kegel begrenzt -- eine ABWEICHUNG, weil der DC dort den
 * Inhalt seines Trefferpuffers benutzt, was immer darin steht. */
typedef float (*SearchlightRayFn)(const float from[3], const float dir[3], float len);   /* (1257) len = Streckenlaenge */
float searchlight_reach_max(int slot);
void searchlight_set_ray_fn(SearchlightRayFn fn);

/* 1 = der Held ist erfasst. `dir` ist die Strahlrichtung; NULL nimmt
 * `searchlight_aim_direction()`. */
int  searchlight_detect(int slot, const float hero[3], const float *dir);

/* ---- Erfassung und Reichweite (todo.md 531) -----------------------
 *
 * DER ERFASSUNGSZWEIG, 0x8c0e5496..0x8c0e55ce:
 *
 *     if (!erfasst) ueberspringen
 *     if (!( (+0x6c) * 1300 > |held - (+0x38)| )) ueberspringen
 *     (+0x78) = held                       ; zuletzt gesehener Ort
 *     dt = t - (+0x84)
 *     if (0.3 > dt) { FUN_8c05da66();                  ; GEGNERALARM
 *                     FUN_8c0dc7e4(-2, 30, -1, -1); }  ; Ereignis 0x1e
 *     if (dt > 0.5) (+0x84) = t - 0.6
 *     if (dt > 2.5) (+0x84) = (dt - 2.5) * 0.5 + t - 0.5
 *     if (dt > 3.5) (+0x84) = t
 *
 * Vier **aufeinanderfolgende** `if`, kein `else if` -- bei grossem dt
 * gewinnt das letzte. Der Zweck ist der Zeitplan aus (529): solange der
 * Held erfasst bleibt, wird `+0x84` auf `t - 0.6` gehalten, dt bleibt
 * also in der Haltephase [0.5, 2.0) und der Strahl klebt auf der
 * geklemmten Peilung. War der Scheinwerfer schon auf dem Rueckweg
 * (dt > 2.5), halbiert die dritte Zeile den Abstand zurueck -- eine
 * weiche Wiedererfassung statt eines Sprungs.
 *
 * `FUN_8c0dc7e4(-2, 30, -1, -1)` ist `FUN_8c0dc278(_DAT_8c151de8, 0x1e,
 * -1, -1)`: Ereignis **0x1e** an das Levelskript. (214) hatte das
 * vorhergesagt; hier stehen die Argumente dazu. `FUN_8c05da66` kennt
 * dieser Port schon aus `fake_soldier.h` -- der Gegneralarm, der jedem
 * Gegner die Heldenposition + 80 gibt.
 *
 * DIE REICHWEITE, 0x8c0e55d0..0x8c0e5646:
 *
 *     ziel = (strahllaenge / 1000) * 0.95
 *     FUN_8c0e4190(&(+0x6c), ziel, 0.02)      ; +-0.02 je Bild, dann klemmen
 *     if ((+0x6c) > (+0x68)) (+0x6c) = (+0x68)
 *
 * `+0x6c` ist die **laufende** Reichweite, `+0x68` die maximale. Der
 * Strahl zieht sich weich auf 95 % der tatsaechlich freien Strecke
 * zusammen, wenn er auf eine Wand trifft, und waechst genauso weich
 * wieder heraus. Und `+0x6c * 1300` ist genau das Tor, das der
 * Erfassungszweig benutzt: **was der Strahl nicht erreicht, sieht er auch
 * nicht.** */
#define SEARCHLIGHT_REACH_SCALE 1300.0f   /* +0x6c * 1300 = Weltdistanz */
#define SEARCHLIGHT_REACH_UNIT  1000.0f
#define SEARCHLIGHT_REACH_FILL  0.95f
#define SEARCHLIGHT_REACH_RATE  0.02f
#define SEARCHLIGHT_CATCH_FRESH 0.3f      /* dt darunter -> Alarm + 0x1e */

/* `FUN_8c0e4190(&wert, ziel, rate)`: ein Schritt auf `ziel` zu, dann
 * klemmen, damit nicht darueber hinausgeschossen wird. */
void  searchlight_approach(float *value, float target, float rate);

void  searchlight_set_reach_max(int slot, float m);   /* +0x68 */
float searchlight_reach(int slot);                    /* +0x6c */
void  searchlight_update_reach(int slot, float ray_len);
const float *searchlight_last_seen(int slot);         /* +0x78 */

/* Der Alarm im Erfassungsbild: Gegneralarm + Ereignis 0x1e. Beides haengt
 * am Levelskript und an der Gegnerliste, also herausgereicht. */
typedef void (*SearchlightCaughtFn)(int slot, const float hero[3]);
void searchlight_set_caught_fn(SearchlightCaughtFn fn);

/* Rueckgabe: 1 wenn der Held in diesem Bild erfasst wurde (im Kegel,
 * sichtbar UND in Reichweite). */
int  searchlight_capture(int slot, float now, const float hero[3], int detected);

/* ---- Das Bild: FX-Objekt und Leuchtvorrat (todo.md 532) -----------
 *
 * DIE MATRIX AM PLATZ. `FUN_8c123e14(platz, 0x8c2d39b4, 48)` bei
 * 0x8c0e594e kopiert die zusammengesetzte 3x4-Matrix in den Platz
 * **an Versatz 0**. Deshalb faengt die Feldkarte aus (512) erst bei
 * `+0x30` an: `+0x00..+0x2f` ist der Strahl als Matrix, und `+0x0c`,
 * `+0x1c`, `+0x2c` sind ihre Translationsspalte.
 *
 * DAS FX-OBJEKT, 0x8c0e56cc..0x8c0e5822:
 *
 *     fxobj->typ->[0x0c] = (+0x74) * reichweite
 *     skalierung = diag( groesse*reichweite*0.6,
 *                        reichweite*0.6,
 *                        groesse*reichweite*0.6 )
 *     FUN_8c09a69c(rot, (+0x50), (+0x4c), 0)
 *     FUN_8c011236(fxobj + 8, skalierung, rot)
 *     fxobj->[0x14] = (+0x38)     ; m[3]  = Lichtfleck x
 *     fxobj->[0x24] = (+0x3c)     ; m[7]
 *     fxobj->[0x34] = (+0x40)     ; m[11]
 *
 * Die mittlere Diagonale ist die einzige **ohne** die Groesse -- die
 * Laengsachse des Strahlmodells ist also **+Y**, und genau von dort misst
 * `acos` in (528). Zwei unabhaengige Stellen, dieselbe Achse.
 *
 * `+0x74` ist der Wert, den `API[554]` beim Anlegen aus
 * `fxobj->typ->[0x0c]` gesichert hat; hier wird er je Bild mit der
 * Reichweite skaliert und zurueckgeschrieben.
 *
 * DER LEUCHTVORRAT, 0x8c0e5954..0x8c0e5a78. `FUN_8c0e4ac6` ruft **keinen**
 * Erzeuger -- es schreibt den 44-Byte-Eintrag bei `0x8c2483ac + platz*44`
 * Feld fuer Feld selbst:
 *
 *     +0x00 = 1                          aktiv
 *     +0x02 = *(u16 *)0x8c2d39e4         der Lightmap-Platz aus API[553]
 *     +0x04 = &platz                     verfolgt wird die MATRIX oben
 *     +0x14 = groesse * reichweite * 1150
 *     +0x18 = 1 / (+0x14)                der Kehrwert, fuer die UV-Projektion
 *     +0x1c = 70.8                       Startwert
 *     +0x20 = 3                          Lebensdauer, drei Bilder
 *     +0x22 = 0                          Zaehler
 *     +0x24 = 80.0                       Rate
 *     +0x28 = 0.0                        Beschleunigung
 *
 * Ein Platz je Scheinwerfer, jedes Bild neu -- die drei Bilder Laufzeit
 * sind nur der Puffer bis zum naechsten Mal. Und weil `+0x04` auf den
 * Scheinwerferplatz zeigt, liest der Takt des Vorrats (`FUN_8c095b08`,
 * todo.md 209-213) `obj[0x0c]/[0x1c]/[0x2c]` -- also genau die
 * Translationsspalte der Matrix, die oben hineinkopiert wurde. Das Licht
 * sitzt am Strahlende.
 *
 * `+0x18 = 1/(+0x14)` ist hier exakt der Kehrwert; beim Explosionspfad
 * aus (211) sind es 900 und 0.00075 (also 1/1333), zwei unabhaengige
 * Zahlen. Beides steht so da, und der Unterschied wird hier nur benannt,
 * nicht gedeutet. */
#define SEARCHLIGHT_FX_SCALE    0.6f     /* 0x8c0e57d0 */
#define SEARCHLIGHT_GLOW_STRIDE 44       /* 0x2c, Vorrat 0x8c2483ac */
#define SEARCHLIGHT_GLOW_VALUE  70.8f    /* +0x1c */
#define SEARCHLIGHT_GLOW_LIFE   3        /* +0x20 */
#define SEARCHLIGHT_GLOW_RATE   80.0f    /* +0x24 */

/* Der Satz selbst liegt seit (533) in `glow_pool.h` -- eine Tabelle,
 * zwei Schreiber, wie im ROM. */
#include "glow_pool.h"

/* Die drei Diagonalglieder der FX-Skalierung. */
void searchlight_fx_scale(int slot, float out[3]);

/* Schreibt den Leuchtvorrat-Eintrag dieses Platzes neu -- an den Index
 * `slot`, nicht an den ersten freien. */
void searchlight_build_glow(int slot);
const GlowSlot *searchlight_glow(int slot);

void searchlight_dump(const char *why);

/* HH_SEARCHLIGHT_TEST=1 -- Selbsttest, aus API[553] gerufen. */
void searchlight_selftest(void);

#endif /* HH_SEARCHLIGHT_H */
