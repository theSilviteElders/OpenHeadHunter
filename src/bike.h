/* bike.h -- the motorbike of game mode 6, as a STAND-IN (699).
 *
 * What the DC has: a vehicle record at 0x8c2e156c (+4 the bike object
 * 0x8c2e1570, +8 its position, +0x18 speed 0x8c2e1584, +0x1c the km/h
 * value 0x8c2e1588 the speedo prints, +0x34 gear 0x8c2e15a0, heading
 * 0x8c2e1680), filled by API[215] (FUN_8c024d00 -> FUN_8c0f9654: ten
 * named sub-object bones, eight surface particle emitters, the tuning
 * block) and stepped every frame from the main loop (0x8c04d860:
 * FUN_8c0406c8 = the sub-stepped mover with collision, then FUN_8c044df4
 * against the world tree) -- some 8000 lines between 0x8c038000 and
 * 0x8c045000 that this port has mostly NOT read.
 * (731) KORREKTUR: `FUN_8c040820` ist NICHT der Physikschritt, sondern der
 * Nachbarsammler (alle Objekte vom Typ 3 in Kugelreichweite, ohne sich
 * selbst, das Motorrad und den Helden, nach `_DAT_8c2079dc`).  Die
 * Fahrzeugaktualisierung ist **`FUN_8c041a5c`** (1349 Zeilen,
 * 0x8c041a5c..0x8c042294, aus `FUN_8c041860`); daraus stammt der
 * winkelabhaengige Aufprall -- siehe `bike_impact_damping()`.  The rider is the possessed JackOnBike
 * object, its poses the 19 clips API[242] preloads (Straight, Forward,
 * *TurnLeft/Right, *LeanLeft/Right, BothFeetOnGround).
 *
 * (908)/(909): Tempo, Gang, Drehzahl und Kurs kommen jetzt aus dem
 * Fahrertakt des DC (src/bike_drive.c); HH_BIKE_ROM=0 holt das alte
 * Modell zurueck. Stand-in bleiben Schraeglage, Fahrerpose, Nickwinkel.
 * The old model, kept as the control arm: an arcade model.  Throttle
 * accelerates along the heading, brake decelerates, the stick steers with
 * a yaw rate that needs speed, drag bleeds speed off; the bike object is
 * kept under the rider, the rider's pose follows throttle and steer.
 * The scale is the level's: 1 unit = 1 cm (Jack is ~200 units tall, RUN
 * is 538 u/s = 19 km/h), so km/h = u/s * 0.036 -- the DC's speedo prints
 * 0x8c2e1588 as an integer and the licence targets (32 s for the 95 000
 * unit C-1 course) ask for ~110 km/h on average.  None of the numbers
 * below is a DC constant. */
#ifndef BIKE_H
#define BIKE_H

#include "object.h"

void bike_set_vehicle(int handle);          /* API[215] */
void bike_hud_show(int on);                 /* API[213] */
int  bike_active(void);
int  bike_col_rom(void);                   /* (1297) the ROM's vehicle body owns the walls */
int  bike_air_rom(void);                   /* (1307) HH_BIKE_AIR_ROM=0: no jumps, the ground snap carries the bike */
int  bike_score_rom(void);                 /* (1299) HH_BIKE_SCORE=0: no skill-point award/penalty */
int  bike_vehicle_handle(void);             /* (869) API[215]s Griff, -1 = keins */

/* Per frame from the movement block: throttle/brake in [0,1], steer in
 * [-1,1] (+ = right).  Returns 1 when the bike moved the player (WASD and
 * the STAND/RUN switch are skipped). */
int  bike_tick(GameObject *player, float dt, float throttle, float brake, float steer);

float bike_speed(void);                     /* units per second */
void  bike_set_speed(float ups);            /* API[211], FUN_8c0c9930's reset */
int   bike_kmh(void);
/* (2020) the follow camera's three distances, bike.c */
int   bike_cam_zoom_old(void);
void  bike_cam_button(int down);             /* pad X, every frame */
void  bike_cam_race_start(void);             /* FUN_8c0b0d28 -> FUN_8c037e54 */
void  bike_cam_level_ready(void);            /* (2061) FUN_8c095274 -> FUN_8c037e54 */
void  bike_cam_params(float *radius, float *elev, float *height);
int   bike_gear(void);
/* (886) FUN_8c030038: rev-bar segment i (1..16) lit at this rpm */
int   bike_rev_segment_lit(float rpm, int i);

void bike_reset(void);                      /* level teardown */

/* (917) Das geskriptete Fahrstueck: FUN_8c0ca208 (API[519] ueber
 * race_gate_launch) -- Tempo 100, Blende, Kurs aufs Ziel, Eingabesperre
 * 0x8c151d18 = 1 (FUN_8c0ca04c); solange gesperrt, faehrt FUN_8c0ca0d4 das
 * Rad statt des Pads. API[513] loest die Sperre. */
void bike_vehicle_target(const float pos[3]);
void bike_input_unlock(void);
int  bike_input_locked(void);

/* (918) API[511] = FUN_8c0c96e4: Tafel-Sprites und Pruefklaenge des
 * Starttors laden (sonst beim ersten Gebrauch). */
void bike_gate_assets_init(void);

/* (922) API[210]: Nick/Kurs/Rolle des Fahrzeugsatzes (rad). */
void bike_set_orientation(float pitch, float yaw, float roll);

/* (912) object.c, je Knochenplatz eines animierten Objekts: ersetzt beim
 * Fahrer das Quaternion durch die Posenmischung des DC.  q = x, y, z, w. */
/* (1312) obj is the ridden bike: the wheel angles (front satz+0x5c, rear
 * satz+0x60) and the handlebar's satz+0x2c for object.c's node pose.
 * 0 = not the bike, or HH_BIKE_SPIN=0. */
int  bike_model_angles(const GameObject *obj, float *front, float *rear, float *bar);
/* (1387) springs front/rear (satz+0x64/+0x68); 0 = not this bike or off */
int  bike_model_susp(const GameObject *obj, float *kf, float *kr);
void bike_rider_bone(const GameObject *obj, int slot, float *qx, float *qy, float *qz, float *qw);

int bike_rider_seat_offset(const GameObject *obj, float out[3]);   /* (1421) */
const GameObject *bike_ridden_by(const GameObject *rider);         /* (1622) */
const GameObject *bike_vehicle_of_rider(const GameObject *rider);  /* (1640) ohne Moduspruefung */
int bike_is_vehicle(const GameObject *obj);                         /* (1623) */
#endif /* BIKE_H */
