/* fake_soldier.h -- die "fake soldiers" aus S37_39_MALL_SHOP, API[584]..[587].
 *
 * GRUNDWAHRHEIT (todo.md 513). Vier APIs, ein einziges Skript, und eine
 * geschlossene Kette:
 *
 *     API[584] init_fake_soldier_pool(3)
 *     API[585] spawn_fake_soldier(...)      -> Griff -> arr[0..2]
 *     API[586] attach_laser_sight(arr[i], 1, 2, 10, 4, 50.0)
 *     API[587] set_field_0x4c(arr[i], 0/1)
 *
 * DIE ABSAGE VON (490) WAR ZU FRUEH. Dort stand: der Vorrat "legt kein
 * Modell an, sondern nur Saetze -- zu sehen waere hier also nichts". Der
 * erste Halbsatz stimmt (`FUN_8c07043c` ist reine Satzverwaltung), der
 * zweite folgt nicht daraus. Der Verbraucher steht woanders:
 *
 *     FUN_8c0705a0, 524 Zeilen, gerufen je Bild aus FUN_8c04d830
 *
 * und was er tut, sagen seine Aufrufziele:
 *
 *     FUN_8c0470da(DAT_8c148ce0, von, nach, 1, treffer)   Strahl gegen `_dec`
 *     FUN_8c0b6cc4(-5, 5)   dreimal                       Streuung je Achse
 *     FUN_8c06f842(&punkt)                                Einschlageffekt
 *     FUN_8c05da66()  -> FUN_8c05ddcc(gegner, flags)      GEGNERALARM
 *     FUN_8c0d80c8(satz, &lokal, 0, +0x5c, 0)             ein PROJEKTIL
 *     FUN_8c0d6462 (zweimal)                              zwei Klaenge
 *
 * Das ist kein unsichtbarer Datensatz, das ist **Phantom-Beschuss**: die
 * "fake soldiers" schiessen, der Strahl trifft die Welt, der Einschlag
 * macht einen Effekt und Laerm, und der Laerm alarmiert die echten Gegner.
 * Ein Hinterhalt ohne modellierte Schuetzen.
 *
 * > Eine Absage, die den ERZEUGER misst und ueber das SYSTEM urteilt,
 * > misst die falsche Funktion.
 *
 * DER SATZ, aus dem Disassemblat von `FUN_8c07043c` (Schrittweite 0x98,
 * Basis `DAT_8c14b418`, Zaehler `DAT_8c14b41c`, Kapazitaet `DAT_8c14b420`):
 *
 *     +0x00  vec3   Schuetzenposition            (Parameter a)
 *     +0x0c  vec3   Winkel, laufend              (Euler a->b)
 *     +0x18  vec3   Winkel, Ausgangslage         (derselbe Euler)
 *     +0x24  vec3   dritter Parameter
 *     +0x30  vec3   (0,0,0)                      FUN_8c0a78a2
 *     +0x48  int    0
 *     +0x4c  float  0                            <- hier schreibt API[587]
 *     +0x50  int    0
 *     +0x54  int    0
 *     +0x64  vec3   Kopie von +0x00              FUN_8c011130
 *     +0x94  int    0
 *
 * Der Winkel kommt aus `FUN_8c098b88(&DAT_8c23fc74, a, b)` -- dieselbe
 * Blickwinkelfunktion, die (507) fuer die Spinnen gelesen hat: `atan2(dx,
 * dz)` mit +Z als 0. Zweimal abgelegt, laufend und als Ausgangslage; das
 * Schwenken zwischen beiden macht der Bildverbraucher.
 *
 * WAS HIER NICHT DRIN IST. `FUN_8c0705a0` (der Beschuss) und `API[586]`
 * (das Laservisier, ein eigener 72-Byte-Vorrat mit dem Fehlertext "Too
 * many laser sights"). Beides sind eigene Schritte. Dieses Modul ist der
 * VORRAT -- anlegen, belegen, beschreiben --, und das ist genau der Teil,
 * den die vier APIs anfassen.
 */
#ifndef HH_FAKE_SOLDIER_H
#define HH_FAKE_SOLDIER_H

/* Der DC allokiert `count * 0x98` zur Laufzeit; das Skript fordert 3 an.
 * Ein festes Maximum ist hier die einfachere Wahl und wird gemeldet, wenn
 * es greift -- der DC bricht an derselben Stelle mit "Too many fake
 * soldiers created!" ab. */
#define FAKE_SOLDIER_MAX 16

/* API[584] / FUN_8c07039c -- Kapazitaet setzen, Zaehler auf 0. */
void fake_soldier_init(int count);

/* API[585] / FUN_8c07043c. `from` ist die Schuetzenposition, `to` der
 * Punkt, auf den gezielt wird (daraus der Winkel), `extra` der dritte
 * Vektor. Rueckgabe: der Platz, oder -1 wenn voll. */
int  fake_soldier_spawn(const float from[3], const float to[3], const float extra[3]);

/* API[587] / FUN_8c02a52c -- `*(float *)(satz + 0x4c) = wert`. */
void fake_soldier_set_field_4c(int slot, float value);

/* FUN_8c0703f0 -- `+0x48` jedes Satzes auf 0. Kein API haengt daran, und
 * es ist AUSDRUECKLICH KEIN Bildaufraeumer (todo.md 517): sein einziger
 * Aufrufer ist `FUN_8c0dcc50`, eine Abbausequenz, die ein Dutzend
 * Teilsysteme hintereinander zuruecksetzt. `+0x48` ist ein Gedaechtnis. */
void fake_soldier_clear_field_48(void);

/* FUN_8c0703e0 -- Zaehler UND Kapazitaet auf 0 (Levelwechsel). */
void fake_soldier_reset_all(void);

/* Inspektion. */
int          fake_soldier_count(void);
int          fake_soldier_capacity(void);
const float *fake_soldier_pos(int slot);     /* +0x00 */
const float *fake_soldier_angle(int slot);   /* +0x0c, laufend */
const float *fake_soldier_angle0(int slot);  /* +0x18, Ausgangslage */
float        fake_soldier_field_4c(int slot);
int          fake_soldier_field_48(int slot);

void fake_soldier_dump(const char *why);

/* ------------------------------------------------------------------ */
/* DAS ZIELEN -- FUN_8c0705a0, erste Haelfte (todo.md 514)              */
/*                                                                      */
/* Je Bild, je Satz mit `+0x4c != 0` (dem Aktivschalter aus API[587]):  */
/*                                                                      */
/*     richtung = (0, 0, 5000) gedreht um den Winkel (+0x0c)            */
/*     ende     = pos(+0x64) + richtung                                 */
/*     if (strahl(_dec, pos, ende) trifft den HELDEN) {                 */
/*         +0x48 = 1;  +0x54 = 0;            gefunden, Zielen stoppt    */
/*     } else if (--(+0x94) lief ab) {                                  */
/*         +0x94 = 15;                        16 Bilder                 */
/*         fuer jede Achse: +0x30+i += rand(-5,5) * 0.001               */
/*                          geklemmt auf +-0.01                          */
/*     }                                                                */
/*     winkel += versatz;                                               */
/*     abw = normalisiert(winkel - ausgangswinkel);                     */
/*     if (abw < -grenze) { winkel = ausgang - grenze; versatz = +0.005 } */
/*     if (abw >  grenze) { winkel = ausgang + grenze; versatz = -0.005 } */
/*                                                                       */
/* Also: der Schuetze **sucht**. Sein Zielstrahl wandert per Zufallslauf */
/* in einem Kegel um seine Ausgangsrichtung, und wenn er dabei den       */
/* Spieler streift, rastet er ein.                                       */
/*                                                                       */
/* DIE GRENZE IST DAS, WAS API[585] ALS LETZTES UEBERGIBT. `api_585`s    */
/* Kommentar hielt fest, die beiden 30-Grad-Werte seien „named as        */
/* measured, not as guessed" -- ihre Bedeutung sei offen. Sie liegen bei */
/* `+0x24`, und `FUN_8c0705a0` liest genau `+0x24` als Kegelgrenze. Die  */
/* Umrechnung `_DAT_8c02a4bc = 0.017453292` (pi/180) in `FUN_8c02a430`   */
/* passt dazu: 30 Grad Kegelhalbwinkel.                                  */
/*                                                                       */
/* DIE DREHKONVENTION IST GEGEN ECHTE DATEN GEPRUEFT. `FUN_8c01143a`     */
/* baut die 3x4-Matrix aus den drei Winkeln (drei `fsca` hintereinander, */
/* Skalierung 65536/2pi) -- dieselbe, die `object.c` seit dem            */
/* Rotations-Fix fuehrt --, und `FUN_8c09aee0` multipliziert als          */
/* Zeilenvektor. Probe mit der gemessenen Aufstellung: Schuetze auf      */
/* y=1986, Ziel y=830, gleiches XZ. `FUN_8c098b88` gibt Neigung pi/2 und */
/* (entarteten) Gierwinkel -pi/2; damit wird aus (0,0,5000) exakt        */
/* (0, -5000, 0) -- senkrecht nach unten, genau wohin die zwei Punkte    */
/* zeigen. Zwei Konventionen, eine Messung, kein Rest.                   */
/*                                                                       */
/* KORREKTUR zu (514), todo.md (515): 0x8c0708b6..0x8c070964 ist NICHT   */
/* der Schuss, sondern die Kegelklemmung der beiden anderen Achsen --   */
/* Zeile fuer Zeile dieselbe Prueffolge wie fuer Achse 0, nur mit deren */
/* Offsets (`extra[k]`, `angle0[k]`, `angle[k]`, `zero[k]`). Alle drei  */
/* Achsen sind jetzt nachgebaut. Achse 2 bekommt von `API[585]` keine   */
/* Grenze, ist also auf 0 geklemmt und damit an ihre Ausgangslage       */
/* genagelt -- der schaerfste Kontrollpunkt im Test.                    */
/*                                                                      */
/* KORREKTUR zu (513), todo.md (518): `FUN_8c0d80c8` ist KEIN            */
/* Klangemitter, sondern der **Projektil-Spawner** -- dieser Port fuehrt */
/* ihn seit langem als solchen (`src/projectile.c`, 30 Plaetze,          */
/* Schrittweite 0x38 bei 0x8c2ce9b4). Der Schuetze feuert also eine      */
/* echte Kugel durch den vorhandenen Pool, kein blosses Geraeusch.       */
/*                                                                      */
/* UND `+0x5c` IST DER PROJEKTIL-DESKRIPTOR. `FUN_8c0d80c8` legt sein    */
/* viertes Argument nach `satz+0x2c` und liest daraus `+1` (Spurfahne),  */
/* `+0x14` (Tempo) und `+0x18` (ein Paar) -- genau die Felder, die       */
/* `projectile.h` als Deskriptorfelder fuehrt. Die Tabelle bei           */
/* 0x8c14b288 hat **drei** Eintraege (ab 3 wird es Rauschen):            */
/*                                                                      */
/*     idx  Spur  Tempo(+0x14)  Paar(+0x18)   +0x08  +0x0c              */
/*      0     1      210.0      13000, 0      10.0    1.0               */
/*      1     0      100.0      13000, 0       5.0    4.0               */
/*      2     1      400.0      13000, 0       5.0    2.0               */
/*                                                                      */
/* `API[586]` uebergibt Index **2** -- die schnellste der drei.          */
/*                                                                      */
/* DER FEUERZWEIG, gelesen aber NICHT nachgebaut (0x8c070970):          */
/*                                                                      */
/*     if (+0x50 != 0) weiter;          schon gefeuert                  */
/*     +0x54 += 1;                      Schusszaehler                   */
/*     +0x50 = +0x44;                                                   */
/*     FUN_8c0d80c8(satz, &lokal, 0, +0x5c, 0);   Klangemitter          */
/*                                                                      */
/* Nicht nachgebaut, und der Grund hat sich mit (516) verschoben: die   */
/* Tore `+0x44`/`+0x5c` sind jetzt gefuellt, es fehlt die              */
/* Spawn-ARITHMETIK. `projectile.h` haelt ausdruecklich fest, dass sie  */
/* nie uebertragen wurde -- `FUN_8c0d80c8`s Dekompilat ist von          */
/* SH-4-Paired-Single-Artefakten beherrscht, und die vorhandene         */
/* `projectile_spawn()`-Schnittstelle nimmt entfaltete Physikwerte      */
/* (motion, speed, damage, gravity, life, spread) statt eines           */
/* Deskriptorzeigers. Diese Zuordnung ist der naechste Schritt, und sie */
/* gehoert in `projectile.c`, nicht hierher.                            */
/*                                                                      */
/* Ebenfalls offen: der Treffertest gegen den Helden wird               */
/* HEREINGEREICHT statt hier nachgebaut: der DC benutzt `FUN_8c0470da`,  */
/* einen Form-gegen-Form-Test gegen den `_dec`-Baum, und ihn hier        */
/* nachzuerfinden waere geraten. Ohne Rueckruf sucht der Schuetze        */
/* ewig -- das ist genau der Zweig, den der DC bei einem Fehlschuss      */
/* nimmt. */
#define FAKE_SOLDIER_RANGE      5000.0f  /* 0x8c1385e0 = (0, 0, 5000) */
#define FAKE_SOLDIER_AIM_TICKS  15       /* +0x94 wird auf 15 geladen  */
#define FAKE_SOLDIER_WANDER     0.001f   /* 0x8c0707b4 */
#define FAKE_SOLDIER_WANDER_MAX 0.01f    /* 0x8c0707b8 / 0x8c0707bc */
#define FAKE_SOLDIER_BOUNCE     0.005f   /* 0x8c0708b0 / 0x8c0708b4 */

/* Rueckgabe 1 = die Strecke `from`..`to` trifft den Helden. Ohne
 * gesetzten Rueckruf gilt: trifft nicht. */
typedef int (*FakeSoldierHitFn)(const float from[3], const float to[3]);
void fake_soldier_set_hit_fn(FakeSoldierHitFn fn);

/* Der Feuerzweig (0x8c070970). `desc_idx` ist der Deskriptorindex aus
 * `API[586]` -- `FUN_8c0d80c8` bekommt ihn als Zeiger, dieser Port als
 * Zahl. Schaden und Lebensdauer stehen NICHT im Deskriptor (siehe
 * projectile.h), also entscheidet sie der Aufrufer, nicht dieses Modul:
 * eine Portwahl gehoert in die Verdrahtungsschicht, nicht in den
 * ROM-Nachbau. Ohne Rueckruf wird der Schuss nur gezaehlt. */
typedef void (*FakeSoldierFireFn)(const float origin[3], const float dir[3],
                                  int desc_idx);
void fake_soldier_set_fire_fn(FakeSoldierFireFn fn);

/* +0x54 -- wie oft dieser Platz gefeuert hat. */
int fake_soldier_shots(int slot);

/* Der Alarm im Sichtungszweig, `FUN_8c05da66()` -- gelesen bei
 * 0x8c05da66..0x8c05daf8:
 *
 *     tmp = *(vec3 *)0x8c2e1a64;      die HELDENposition
 *     tmp.y += 80.0;                  0x8c05daac -- Brusthoehe, dieselbe
 *                                     Erhoehung wie die Sichtpruefung
 *     *(vec3 *)0x8c14b0d0 = tmp;  *(vec3 *)0x8c235588 = tmp;
 *     fuer JEDEN Gegner (Schrittweite 0x4d3c ab *0x8c14b0bc):
 *         FUN_8c05ddcc(gegner, 4);        Alarmflagge 4
 *         memcpy(gegner + 0x4bb0, &tmp, 12);
 *
 * Also **kein Umkreisalarm**, sondern ein globaler: jeder Gegner bekommt
 * Flagge 4 und die Heldenposition. Die Funktion nimmt keine Argumente --
 * sie liest den Helden selbst.
 *
 * Hereingereicht statt hier nachgebaut, weil die Gegnerliste nicht zu
 * diesem Modul gehoert. `at` ist die schon um 80 erhoehte Position. */
typedef void (*FakeSoldierAlertFn)(const float at[3]);
void fake_soldier_set_alert_fn(FakeSoldierAlertFn fn);

/* Die Erhoehung aus 0x8c05daac. */
#define FAKE_SOLDIER_ALERT_EYE 80.0f

/* Die zwei Schussklaenge (todo.md 521). Der Feuerzweig ruft
 *
 *     FUN_8c0d6462(*0x8c240090, 0, satz, 1.0, 200.0, 5000.0)
 *     FUN_8c0d6462(*0x8c240090, 1, satz, 1.0, 200.0, 3500.0)
 *
 * und `0x8c240090` ist **Gruppe 3 des benannten Klanggruppen-Caches**,
 * den `docs/formats.md` seit 2026-08-11 vollstaendig indiziert:
 * `Weapons\Mp5_Shot`, `Weapons\Mp5_Shot_Mec`, `Weapons\Mp5_Reload`.
 * Die Unterindizes 0 und 1 sind also der Schuss und sein Mechanik-
 * geraeusch -- die Schuetzen feuern eine **MP5**.
 *
 * Zum zweiten Mal in dieser Kette hat die eigene Dokumentation die
 * Antwort schon gehabt (siehe (518) und `FUN_8c0d80c8`).
 *
 * Hereingereicht, weil die Namensaufloesung am Klangwerk haengt. */
#define FAKE_SOLDIER_SND_REF   200.0f    /* 0x8c0709ec */
#define FAKE_SOLDIER_SND_MAX_A 5000.0f   /* 0x8c0709e8 */
#define FAKE_SOLDIER_SND_MAX_B 3500.0f   /* 0x8c0709f8 */

typedef void (*FakeSoldierSoundFn)(const float at[3], int sub_index,
                                   float ref_dist, float max_dist);
void fake_soldier_set_sound_fn(FakeSoldierSoundFn fn);

/* Die Heldenposition wird hereingereicht, weil `FUN_8c05da66` sie aus
 * 0x8c2e1a64 liest -- einem Global, das dieses Modul nicht kennt. */
void fake_soldier_set_hero_pos(const float pos[3]);

/* Die aktuelle Zielrichtung eines Platzes, Laenge FAKE_SOLDIER_RANGE. */
int  fake_soldier_aim_dir(int slot, float out[3]);

/* Ein Bild von FUN_8c0705a0s Ziel-/Suchhaelfte. */
void fake_soldier_tick(void);

/* +0x48 -- "hat den Helden gesehen". BLEIBT stehen (siehe oben); der
 * Zielblock steigt bei gesetztem Bit sofort in den Feuerzweig aus. */
int  fake_soldier_locked(int slot);
/* +0x94 -- der Zielzaehler. */
int  fake_soldier_aim_timer(int slot);
/* +0x30 -- der laufende Zielversatz. */
const float *fake_soldier_aim_offset(int slot);

/* ------------------------------------------------------------------ */
/* DAS LASERVISIER -- API[586] / FUN_8c07053c (todo.md 516)             */
/*                                                                      */
/* Der alte Kommentar in `api_586` nannte es "a fixed 72-byte-stride    */
/* pool (hard-errors 'Too many laser sights' when full)". Das sind ZWEI */
/* verschiedene Felder, die zusammengezogen wurden:                     */
/*                                                                      */
/*   0x8c2475f8   10 Eintraege zu **8** Byte -- HIER haengt der         */
/*                Fehlertext, und ein Eintrag ist ein ZEIGERPAAR:       */
/*                    {&schuetze->pos(+0x64), &schuetze->aktiv(+0x4c)}  */
/*   0x8c14b288   Schrittweite **0x48** (72) -- ein anderes Feld, in    */
/*                das `+0x5c` per Index zeigt.                          */
/*                                                                      */
/* Das Zeigerpaar erklaert `+0x4c` endgueltig: der Visierstrahl wird an */
/* der Schuetzenposition gezeichnet, SOLANGE der Aktivschalter steht.   */
/* Dasselbe Feld, das (513) als Aktivschalter des Beschusses gefunden   */
/* hat, ist auch der Sichtbarkeitsschalter des Visiers -- ein Feld,     */
/* zwei Verbraucher, kein Widerspruch.                                  */
/*                                                                      */
/* Die Argumente, aus `FUN_8c02a4c8` zurueckverfolgt. Das Skript ruft   */
/* `API[586](arr[i], 1, 2, 10, 4, 50.0)`, und daraus wird               */
/* `FUN_8c07053c(satz, 1, 2, 10, 50.0, 4)`:                             */
/*                                                                      */
/*     +0x60 = 1     +0x5c = &feld_0x8c14b288[2 * 0x48]                 */
/*     +0x40 = 10    +0x58 = 50.0     +0x44 = 4                         */
/*                                                                      */
/* `+0x44` ist der Wert, den der Feuerzweig nach `+0x50` schreibt --    */
/* damit schliesst sich das "schon gefeuert"-Tor nach EINEM Schuss.     */
/* Der Schuetze feuert also einmal je Scharfschaltung.                  */
/*                                                                      */
/* Der Port legt `+0x5c` als INDEX ab, nicht als Zeiger: das Feld bei   */
/* 0x8c14b288 ist hier nicht nachgebaut, und ein erfundener Zeiger      */
/* waere schlechter als eine ehrliche Zahl. */
#define FAKE_SOLDIER_LASER_MAX 10        /* `cmp/eq #10` in FUN_8c092ce8 */

/* API[586] / FUN_8c07053c. Rueckgabe: der Visierplatz, oder -1 wenn die
 * zehn voll sind (der DC bricht dort mit "Too many laser sights" ab). */
int fake_soldier_attach_laser(int slot, int a, int idx, int b, float f, int c);

int fake_soldier_laser_count(void);
int fake_soldier_laser_owner(int laser);   /* welcher Schuetzenplatz */
/* Der Visierstrahl wird gezeichnet, solange der Aktivschalter steht --
 * das ist genau der zweite Zeiger des Paares. */
int fake_soldier_laser_visible(int laser);

/* HH_FAKE_SOLDIER_TEST=1 -- aus API[584] gerufen. */
void fake_soldier_selftest(void);

#endif /* HH_FAKE_SOLDIER_H */
