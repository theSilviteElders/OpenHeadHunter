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
 * Nichts mehr aus dieser Liste (Stand (923)): der Nickwinkel kommt seit
 * (913) aus den Radauflagen, der Untergrund seit (916) aus der Bodenart
 * unter dem Hinterrad. "Wheelie/Stoppie" (satz+0x9c) ist der tote
 * Driftzweig, siehe unten. Rueckrollen am Hang gibt es auch auf der DC
 * nicht: 0x8c0f7aaa klemmt v < 0 auf 0, ausser beim Kriechen (+0x158) --
 * genau wie bike_drive.c.
 *
 * ================= Querdynamik (909) =================
 * Lenkung 0x8c0f39de..0x8c0f3e5c:
 *   s140 = 1 - v/274;  Anschlag = 2 Grad + 33 Grad * s140^4 (1560/1558)
 *   Achse 0x8c23eca0 -> 0x8c151ff4: +0,05*(a - s), solange sie in dieselbe
 *     Richtung ueber 0,1 zeigt, sonst +0,25*(a - s)
 *   satz+0x20 = s * 0,25 * max(0,1, (1 + Tab(v)) * s140), Tab = 0x8c15203c
 *     in 10-km/h-Schritten linear (0x8c151ff8 = 1, ohne Schreiber)
 *   satz+0x28 laeuft mit 0,75*Anschlag je Takt auf +0x20,
 *   satz+0x24 += 0,3*(+0x28 - +0x24), auf +-Anschlag geklemmt.
 * Kurs: FUN_8c0f8d9c baut die Fahrzeugmatrix aus den zwei Radpunkten
 *   (FUN_8c098b88). Das Vorderrad faehrt v/1,08 entlang Kurs + satz+0x24
 *   (FUN_8c09ad5c, 0x8c0f5cc0..), das Hinterrad dieselbe Strecke auf das
 *   neue Vorderrad zu (Winkel aus FUN_8c098d44, 0x8c0f5f94..); der neue
 *   Kurs ist die Linie Hinterrad -> Vorderrad, beim Schlupf um
 *   1,5*satz+0x148*Kursaenderung weitergedreht (0x8c0f8fb4, im Port ohne
 *   den Zusatz S24*S30).
 *
 * ================= Rolle und Neigung (910) =================
 * FUN_8c09aa16(matrix, satz+0x110) baut die Fahrzeugmatrix aus Nick
 * +0x110, Kurs +0x114 und ROLLE +0x118 (am Taktanfang mit Rolle 0 fuer die
 * Physik, 0x8c0f3218/322a, am Ende mit Rolle). Die Rolle (0x8c0f7e8a):
 *   +0x118 = alt + 0,2 * (+0x24 * Stapel 0x124 - alt),
 *   Stapel 0x124 = 30 Grad * (1 - s140^3) / Anschlag   (0x8c0f3928/39de)
 * -- also Lenkanteil mal einer Hoechstrolle, die von 0 im Stand auf 30
 * Grad waechst. Die Neigung +0x2c (0x8c0f72ac) folgt dem Lenkwinkel mit
 * 0,25 je Takt; +0x2c/35 Grad (Stapel 0x150) und Tempo*Lenkanteil (Stapel
 * 0x14c) sind die Gewichte der Posenmischung 0x8c0f8394..0x8c0f8930.
 * Der Driftzweig (satz+0x9c: Neigung aus dem Winkel zwischen Kurs und
 * Bewegungsvektor +0xa0, 0x8c0f684e..) fehlt -- und das ist TREU (923):
 * satz+0x9c = 1 setzt nur 0x8c0f408c, und nur wenn G_8c151fd8 == 1,0.
 * G_8c151fd8 hat genau zwei Schreiber (0x8c0f3f88 "-= 0,2", 0x8c0f3f94
 * "auf 0 klemmen"), steht im Abbild auf 0, und alle sieben Literalstellen
 * liegen in diesem Takt. Es wird nie 1,0; der Zweig samt Federsatz
 * +0xac..+0xd4 ist im Verkaufs-ROM tot.
 */

/* (1967) ticks a second, step factor 30/hz, km/h per unit a tick */
float bike_tick_hz(void);
float bike_dt(void);
int   bike_step_old(void);   /* bike.c */
float bike_kph(void);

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
    float stick;      /* 0x8c151ff4, geglaettete Lenkachse */
    float steer_want; /* satz+0x20 */
    float steer_cmd;  /* satz+0x28 */
    float steer;      /* satz+0x24, Lenkwinkel des Vorderrads (rad) */
    int   kick;       /* satz+0x30 = 0x8c2e159c, (1300) Lenkerschlag nach Wandtreffer: +1/-1 */
    float lock;       /* Stapel 0x12c, Lenkanschlag 2..35 Grad */
    float roll;       /* satz+0x118, Rolle des Fahrzeugs (rad) */
    float lean;       /* satz+0x2c, Neigung fuer die Fahrerposen (rad) */
    float pose_fwd;   /* satz+0x6c, Vorbeugen (Gerade -> Vorgebeugt) */
    float foot_r;     /* satz+0x70, rechter Fuss am Boden (Knoten 19..22) */
    float foot_l;     /* satz+0x74, linker Fuss am Boden (Knoten 15..18) */
    float ground;     /* satz+0x144, 1 = am Boden, faellt in der Luft (Jump) */
    float v_prev;     /* satz+0x134, Tempo des letzten Takts */
    int   airborne;   /* satz+0x170, vom Aufrufer gesetzt */
    float pitch;      /* satz+0x110, Nickwinkel (rad, + = Bug hoch), vom Aufrufer (913) */
    float grip;       /* satz+0x128, Haftung je Bodenart (916), Vorgabe 1 */
    float soft;       /* satz+0x12c, Rollwiderstand je Bodenart (916), Vorgabe 0 */
    float yaw_tick;   /* (1969) Kursaenderung des letzten Takts */
    float yaw_acc;    /* Kursaenderung seit dem letzten Bild (rad, + = zur Lenkseite) */
    float acc;        /* Takt-Akkumulator des Ports */
    float load_f;     /* (1379) satz+0x13c, Lastverlagerung vorn (Federung S[0xec]) */
    float load_r;     /* (1379) satz+0x140, hinten (S[0xe8]) */
    int   rear_air;   /* (1377) satz+0x170 des letzten Takts (Hinterrad in der Luft), vom Aufrufer */
    int   front_air;  /* (1427) satz+0x16c des letzten Takts (Vorderrad in der Luft), vom Aufrufer */
    float drive;      /* (1376) Stapel 0x17c des letzten Takts, landet in satz+0x138 (0x8c0f7a9c) */
} BikeDrive;

void  bike_drive_reset(BikeDrive *d);
float bike_drive_t_drive1(void);   /* G_8c2e1518 */
/* Ein Bild: gas/bremse/rueck 0..1, lenk -1..1 (+ = rechts), dt in s.
 * Laeuft in ganzen 30-Hz-Takten; liefert die Kursaenderung des Bilds
 * (rad, + = zur Lenkseite) aus dem Zweipunktmodell (909). */
float bike_drive_frame(BikeDrive *d, float gas, float bremse, float rueck, float lenk, float dt);
#define BIKE_WHEELBASE 149.5f   /* BikeJack.AOB: Knochenplatz 3 (wheel_front) z -75,5, Platz 5 (wheel_rear) z +74,0 */
float bike_drive_rpm_display(const BikeDrive *d);   /* min(+0x14c + +0x40, 13000) */
float bike_drive_torque(float rpm);                  /* FUN_8c0f2cb0 */
int   bike_drive_selftest(void);
/* (916) Bodenart unter dem Hinterrad (0x8c240300, FUN_8c078758) ->
 * satz+0x128/+0x12c (Weiche 0x8c0f5516..0x8c0f5bfc); liefert die
 * Klangflagge (Stapel 0x2c) fuer den Rutschklang. */
int   bike_drive_set_surface(BikeDrive *d, int surface);
/* (912) Die Gewichte der Fahrer-Posenmischung (0x8c0f8394..0x8c0f8930):
 * L = +0x2c/35 Grad, K = Tempoanteil * Lenkanteil (beide mit Vorzeichen). */
float bike_drive_pose_L(const BikeDrive *d);
float bike_drive_pose_K(const BikeDrive *d);                     /* HH_BIKE_DRIVE_TEST */

#endif
