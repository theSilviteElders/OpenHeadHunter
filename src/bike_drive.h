#ifndef HH_BIKE_DRIVE_H
#define HH_BIKE_DRIVE_H

/* bike_drive -- die Laengsdynamik des Motorrads nach dem ROM. (908)
 *
 * ================= Grundlage im ROM =================
 *
 * Fahrertakt `FUN_8c0f2ff4` (ein Aufrufer, 0x8c0f1de2), Satz 0x8c2e156c
 * ("satz"), je 30-Hz-Takt (dt = *0x8c147b44 = 1). Mit `tools/sh4_lift.py`
 * gehoben und Zeile fuer Zeile gelesen; die Adressen stehen an den
 * Stellen in bike_drive.c.
 *
 * Einheiten: das Tempo satz+0x18 ist km/h. Je Takt faehrt das Rad
 * satz+0x18 * 0x8c2e1544 (= 1/1,08) Welteinheiten, und der Tacho
 * satz+0x1c misst Strecke je Takt * 1,08 -- also 1 Einheit = 1 cm.
 *
 * Abstimmwerte schreibt `FUN_8c0f9654` (API[215]) zur LAUFZEIT; die
 * Tabelle in todo.md (907) war falsch abgelesen, siehe (908):
 *   1500 Hoechsttempo 274    1508 Masse 200    1518 Antrieb Gang 1 =
 *   81/0,3065 * Uebersetzung[0] * 0,25    151c Bremse = (50^2-20^2)*pi/4/3/0,2726
 *   1524 Luft = 1518*0,4/274^2    1528 Hang 0,1    1548 Tempo->Drehzahl =
 *   (Hz/2) * (1/1,08)/192,5796 * 60
 *
 * Kraefte je Takt (0x8c0f48f0..0x8c0f4d82, 0x8c0f7a74):
 *   antrieb = M(drehzahl) * uebersetzung * (1 - kupplung) * 0,8156607
 *   bremse  = bremsachse * (1 - v/274) * 0,8*151c * (0,75 + 0,5*min(1, antrieb/(1518-300)))
 *   antrieb = antrieb*gas - (1 - gasachse)*antrieb*0,1        (Motorbremse)
 *   luft = 1524 * v^2,  hang = 1518*0,1*n*12/pi,  traeger = 1 - n*2/pi
 *          (n = Nickwinkel, auf +-0,25 geklemmt)
 *   schlupf: Haftgrenze 0,6*1518 (unter 10 km/h von 100 aus hochgeblendet)
 *   antrieb *= 1 - 0,25*schlupf;  antrieb -= bremse*(1 - 1,3*satz+0x148)
 *   v += dt * (antrieb*traeger - luft - hang) / 200,  v <= 274
 *
 * Drehmomentkurve `FUN_8c0f2cb0`: Paare (Drehzahl, Moment) ab 0x8c151ef4,
 * 5 Stueck: (100,20) (3500,56) (4500,72) (8500,81) (13000,55), linear.
 * Drehzahl satz+0x40 mit zwei Federn `FUN_8c0f2860`, Grenze 800..13000,
 * Begrenzer bei 13000 bis unter 12000. Gang, Schaltschwelle und Kupplung
 * wie in todo.md (907) beschrieben (0x8c0f44d4..0x8c0f48de).
 *
 * ================= Was davon fehlt =================
 * Der Nickwinkel (satz+0x110 aus der Fahrzeugmatrix) ist im Port 0 --
 * das Rad folgt dem Boden nicht in der Neigung. Die Schraeglage (Stapel
 * 0x154 = |satz+0x24 / Grenze|) ersetzt der Lenkausschlag. Untergrund
 * (satz+0x128/0x12c je Bodenart, 0x8c240300) bleibt auf der Vorgabe 1/0.
 * Wheelie/Stoppie (satz+0x9c) und das Rueckrollen am Hang fehlen.
 */

typedef struct {
    float v;          /* satz+0x18, km/h */
    float rpm;        /* satz+0x40 */
    float rpm_vel;    /* satz+0x44 */
    int   limiter;    /* satz+0x48 */
    float clutch;     /* satz+0x4c, 0 = eingekuppelt */
    float clutch_ramp;/* satz+0x50 */
    int   clutch_wait;/* satz+0x54 */
    float shift;      /* satz+0x58, Schaltschwelle 0..1 */
    int   gear;       /* satz+0x34, 0 = erster Gang */
    int   gear_target;/* satz+0x38 */
    float ratio;      /* satz+0x3c */
    float slip;       /* satz+0x148 */
    float slip_rpm;   /* satz+0x14c */
    float creep;      /* satz+0x158, Rueckwaertskriechen */
    float acc;        /* Takt-Akkumulator des Ports */
} BikeDrive;

void  bike_drive_reset(BikeDrive *d);
/* Ein Bild: gas/bremse/rueck 0..1, lean 0..1 (Schraeglage), dt in s.
 * Laeuft in ganzen 30-Hz-Takten. */
void  bike_drive_frame(BikeDrive *d, float gas, float bremse, float rueck, float lean, float dt);
float bike_drive_rpm_display(const BikeDrive *d);   /* min(+0x14c + +0x40, 13000) */
float bike_drive_torque(float rpm);                  /* FUN_8c0f2cb0 */
int   bike_drive_selftest(void);                     /* HH_BIKE_DRIVE_TEST */

#endif
