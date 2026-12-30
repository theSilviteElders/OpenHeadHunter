#ifndef HH_CAMERA_H
#define HH_CAMERA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    CAMERA_FREE = 0,
    CAMERA_FIXED,
    CAMERA_FOLLOW,
    CAMERA_FIRST_PERSON,
    CAMERA_CINEMATIC,
    CAMERA_HELICOPTER,
    CAMERA_TYPE_COUNT
};

enum {
    CAMERA_FLAG_ACTIVE  = 1 << 0,
    CAMERA_FLAG_DIRTY   = 1 << 1,
    CAMERA_FLAG_LOCKED  = 1 << 2,
};

#define CAMERA_STRUCT_SIZE 0x178

typedef struct {
    float   pos[3];
    int32_t _pad0;

    float   target[3];
    int32_t _pad1;

    float   up[3];
    int32_t _pad2;

    float   right[3];
    int32_t _pad3;

    float   fov_y;
    float   aspect;
    float   near_clip;
    float   far_clip;

    float   view[16];
    float   proj[16];

    int32_t type;
    int32_t flags;

    int32_t vp_x, vp_y, vp_w, vp_h;

    float   yaw;
    float   pitch;
    float   roll;
    float   distance;

    float   shake_intensity;
    float   shake_speed;
    float   target_fov;
    float   lerp_speed;

    /* PC-port-only camera-shake envelope state, driving shake_intensity/
     * shake_speed above once per frame (see api_506/start_camera_shake in
     * asb_api.c). Not part of the real DC Camera struct -- appended after
     * the DC-mirrored fields, doesn't affect CAMERA_STRUCT_SIZE/_pad. */
    int32_t shake_active;
    int32_t shake_elapsed_frames;
    float   shake_magnitude;
    int32_t shake_ramp_up_frames;
    int32_t shake_sustain_frames;
    int32_t shake_ramp_down_frames;

    float   target_pos[3];
    int32_t _pad4;
    float   target_lookat[3];
    int32_t _pad5;
    float   target_up[3];
    int32_t _pad6;

    uint8_t _pad[0x178 - 0x138];
} Camera;

void  camera_init(Camera *cam);
void  camera_set_active(Camera *cam);
Camera *camera_get_active(void);
int   camera_set_type(Camera *cam, int type);
/* (2001) cam->up from the ROM's angles cam+0x90 / +0x94 / +0x98;
 * roll 0 = (0, 1, 0).  HH_CAM_ROLL=0 = always upright (alt). */
void camera_set_roll(Camera *cam, float pitch, float yaw, float roll);
void  camera_look_at(Camera *cam, const float pos[3], const float target[3], const float up[3]);
void  camera_set_perspective(Camera *cam, float fov_y, float aspect, float near_clip, float far_clip);
void  camera_update(Camera *cam, float dt);
void  camera_apply(Camera *cam);

/* Die Projektions- und Sichtmatrix, die das letzte `camera_apply()` gesetzt
 * hat -- je 16 Floats, GL-Spaltenreihenfolge. Gibt 0 zurueck, solange in
 * diesem Lauf noch keine Weltkamera gesetzt wurde.
 *
 * Warum das hier steht: die Ueberlagerungshaken (`kmyAddOverlayHook`) laufen
 * nach dem 3D-Flush, und jeder von ihnen richtet sich seine eigene 2D-Ortho
 * ein. Ein Modul, das danach noch etwas in die WELT zeichnen will -- der
 * Bodenschatten aus `object_type.h` etwa -- kann die Weltmatrizen im
 * GL-Zustand nicht mehr voraussetzen. Sie hier abzuholen ist der Unterschied
 * zwischen einer Zusicherung und einer Hoffnung; `g_cam` selbst ist eine
 * dateilokale Groesse von `game_main.c` und steht nicht zur Verfuegung. */
int   camera_get_world_matrices(float proj[16], float view[16]);
void  camera_invalidate_world_matrices(void);

/* Sichtkegel aus `proj * view`. `camera_frustum_update()` einmal je Bild
 * nach `camera_apply()`; `camera_sphere_visible()` beantwortet dann fuer
 * eine Weltkugel, ob sie gezeichnet werden muss. Ohne gueltige Ebenen
 * liefert der Test immer 1 -- lieber zu viel zeichnen als zu wenig.
 * todo.md (558). */
void camera_frustum_update(void);
int  camera_frustum_ready(void);
int  camera_frustum_planes(float out[6][4]);
int  camera_sphere_visible(const float centre[3], float radius);
/* HH_FRUSTUM_TEST=1 */
void camera_frustum_selftest(void);
/* Per-frame driver hook for CAMERA_CINEMATIC.
 *
 * `camera_update` calls this (when installed) at the start of its
 * CAMERA_CINEMATIC case; if the hook returns non-zero it has fully placed
 * the camera and the built-in placeholder orbit is skipped for that frame.
 *
 * This exists so a scripted camera-path player can live in src/ (where the
 * file formats are parsed) and still be driven every frame, without
 * sdk/impl having to include a src/ header — the dependency would point the
 * wrong way — and without needing a new call site in the main loop.
 * `src/cani_loader.c` installs it when a `.AOA`/CANI path starts playing. */
typedef int (*CameraPathHook)(Camera *cam, float dt);
void  camera_set_path_hook(CameraPathHook hook);

void  camera_orbit(Camera *cam, float dyaw, float dpitch);
void  camera_dolly(Camera *cam, float delta);
void  camera_pan(Camera *cam, float dx, float dz);

/* ---------------------------------------------------------------------------
 * Camera slots — the DC's script-facing camera-instance table
 *
 * On hardware the ASB camera APIs do not talk to "the" camera; they index a
 * table of camera-instance pointers at `0x8c2051d0` and write into the
 * selected instance. Ground-truthed 2026-07-29 by disassembling the four
 * script entry points (see asb_api.c's api_125/126/131/137 for the full
 * writeups), which together pin down three fields of that instance:
 *
 *     instance + 0x90 .. 0x98   rotation, radians   (API[131] writes; its
 *                                                    caller scales by pi/180,
 *                                                    so scripts pass degrees)
 *     instance + 0x9c .. 0xa4   look-at target      (API[125] writes,
 *                                                    API[126] reads back;
 *                                                    identified as the target
 *                                                    rather than the eye by
 *                                                    API[132]'s earlier pass)
 *     instance + 0x124          focal length        (API[137] writes, as
 *                                                    0.5*screen / tan(fov*pi/360)
 *                                                    -- so scripts pass the
 *                                                    full vertical FOV in deg)
 *
 * `0x8c148848` holds a pointer to whichever instance is currently active;
 * API[137] mirrors its focal length into the renderer's own global only when
 * the instance it just wrote *is* that active one.
 *
 * This port has a single `Camera`, so the table is mirrored here as plain
 * storage and one slot at a time drives it. That used to be **slot 0,
 * hardcoded** — justified by the corpus at the time: all 56 API[137] call
 * sites pass index 0, while API[125]'s 20 sites spread over indices 1..37 and
 * never once use 0.
 *
 * CORRECTED 2026-07-29: the DC does have an explicit active-slot selector, it
 * was simply hiding behind three mislabeled APIs. `_DAT_8c2055d0` is written
 * by API[143] (and API[144], with blend parameters) and read by API[142], all
 * three previously filed as "scene flag" accessors; FUN_8c032a72 is the
 * consumer, and it is unambiguous — it indexes this very table and prints
 * "%d No such camera!" when the entry is null. 518 corpus call sites select a
 * camera through it. See `camera_slot_set_active` below.
 *
 * The DC applies no bounds check at all on this table (only API[137] gates,
 * at idx <= 10); CAMERA_SLOT_COUNT is this port's own guard, sized past the
 * highest index the corpus actually uses.
 *
 * That highest index is 218, not the ~37 the setter APIs suggested: resolving
 * the literal argument at all 437 API[143] call sites with a literal operand
 * gives a range of 0..218 (most common 8 x85 and 0 x83). 64 was too small and
 * silently rejected two thirds of the selections. Sized to 256 on the same
 * measurement.
 *
 * Worth knowing before reading a refusal as a bug: API[125] only ever writes
 * slots 1..37, so most of the slots scripts *select* are never configured
 * through the script API at all — the rest come from each room's AGD `CAMS`
 * block.
 *
 * KORREKTUR, todo.md (542): der Satz "which this port does not load yet"
 * stand hier, waehrend `agd_loader.c`s `parse_cams`/`agd_publish_cameras`
 * bereits genau das taten -- beide Stellen tragen dasselbe Datum. Gemessen:
 * drei Archive laden 15, 30 und 3 Kameras in die Slots. Was fehlt, ist nicht
 * der Lader, sondern die Deckung: der Korpus waehlt an 649 `API[143]`-Stellen
 * Slots bis 218, ein Raum veroeffentlicht davon eine Handvoll.
 * ------------------------------------------------------------------------- */
#define CAMERA_SLOT_COUNT 256

void camera_slot_set_target(int idx, float x, float y, float z);
void camera_slot_set_rotation_deg(int idx, float rx_deg, float ry_deg, float rz_deg);
void camera_slot_set_fov_deg(int idx, float fov_deg);
void camera_set_base_fov(Camera *cam, float fov_y);   /* (2019) */
/* Fills out[3] and returns 1 if slot `idx` has a known look-at target, else 0.
   Slot 0 falls back to the live active camera's target. */
int  camera_slot_get_target(int idx, float out[3]);

/* Das Anhaengsel des Slots -- `inst+0xac` plus das Versatztripel bei
 * `inst+0x118/11c/120` im DC-Datensatz (Zeigertabelle 0x8c2051d0).
 *
 * `API[128]` / FUN_8c033660 setzt beides. Wichtig, weil der Wrapper es
 * verraet und die alte Beschriftung es verfehlte: er poppt **einen Float und
 * zwei Ints** und ruft dann
 *     FUN_8c033660(slot, objekt, fr4=0.0, fr5=f, fr6=0.0)
 * -- X und Z sind fest 0, nur die **Hoehe** ist einstellbar. Es ist also
 * "haenge die Kamera an dieses Objekt, `f` Einheiten darueber", keine
 * beliebige Versatzangabe.
 *
 * `API[127]` / FUN_8c0331f6 liest die Weltposition des Angehaengten zurueck:
 * es holt `*(inst+0xac)`, geht 8 Byte hinein und laesst FUN_8c09aeb2 die
 * Elemente 12/28/44 der Matrix herausziehen -- die Translationsspalte einer
 * 4x4. Dieser Port haelt Objektmatrizen als 3x4 mit der Translation auf
 * m[3]/m[7]/m[11], dieselben drei Werte.
 *
 * `API[129]` / FUN_8c0336c4 loest das Anhaengsel wieder (`inst+0xac = 0`) und
 * setzt `inst+0x170` und `inst+0x174` auf 1.0. */
void camera_slot_attach(int idx, int obj_handle,
                        float ox, float oy, float oz);
void camera_slot_detach(int idx);
/* Fuellt `out[3]` mit der Weltposition des angehaengten Objekts plus Versatz
 * und liefert 1; ohne Anhaengsel bleibt `out` unberuehrt und es kommt 0. */
int  camera_slot_attached_position(int idx, float out[3]);
int  camera_slot_attached_object(int idx);
/* Fuellt `out[3]` mit der Drehung des Slots in RADIANT -- was `API[130]` /
 * FUN_8c033460 aus den Spiegeln 0x8c205950/54/58 herausgibt. 0, wenn der
 * Slot keine Drehung traegt. */
int  camera_slot_get_rotation(int idx, float out[3]);

/* Which slot drives the live camera — the DC's _DAT_8c2055d0, written by
 * API[143]/[144] and read by API[142]. Setting it refuses slots no script has
 * ever configured, mirroring FUN_8c032a72's own "%d No such camera!" guard;
 * returns 1 only if the active slot actually changed. */
int  camera_slot_set_active(int idx);

/* (1961) who places the live camera: BEGIN at the top of a level tick, DONE when
 * camera_script.c has placed it, DRAW right before drawing. */
enum { CAMERA_DRIVE_BEGIN, CAMERA_DRIVE_DONE, CAMERA_DRIVE_DRAW };
void camera_slot_driven(int phase);
int  camera_slot_get_active(void);

/* ---------------------------------------------------------------------------
 * Der Kamerakonstruktor -- `FUN_8c0326fc`, und der feste Zehnersatz aus
 * `FUN_8c032584`. todo.md (543).
 *
 * WARUM DAS DIE ABSAGEN ERKLAERT. `FUN_8c032a72` prueft nicht, ob ein Slot
 * BESTUECKT ist, sondern ob er EXISTIERT (`DAT_8c2051d0[slot] != 0`). Und
 * zehn Slots existieren beim Start, weil `FUN_8c032584` sie anlegt -- erst die
 * ganze 256er-Tabelle nullt (`0x100` Eintraege; genau die Groesse, auf die
 * CAMERA_SLOT_COUNT unabhaengig davon gemessen wurde), dann:
 *
 *     Slot 0 -> Modus 0     Slot 5 -> Modus 1
 *     Slot 1 -> Modus 2     Slot 6 -> Modus 11
 *     Slot 2 -> Modus 2     Slot 7 -> Modus 12
 *     Slot 4 -> Modus 10    Slot 8 -> Modus 13
 *     Slot 9 -> Modus 13    Slot 3 -> Modus 14   (als LETZTER angelegt)
 *
 * Das ist der Grund, warum der Korpus Slot 0 (94x) und Slot 8 (82x) am
 * haeufigsten waehlt: es sind die zwei, die es immer gibt. Ohne diesen Satz
 * sagt dieser Port beide ab.
 *
 * DIE MODUSFLAGGEN, woertlich aus `FUN_8c0326fc` (`inst+0xa8`):
 *
 *     Modus  0 -> 0x004      Modus  8 -> 0x041
 *     Modus  1 -> 0x002      Modus  9 -> 0x001
 *     Modus  2 -> 0x003      Modus 10 -> 0x080
 *     Modus  3 -> 0x000      Modus 11 -> 0x100
 *     Modus  4 -> 0x001      Modus 12 -> 0x200
 *     Modus  5 -> 0x008      Modus 13 -> 0x401
 *     Modus  6 -> 0x011      Modus 14 -> 0x801
 *     Modus  7 -> 0x021
 *
 * **Modus 3 setzt kein einziges Bit.** Er ist kein Tippfehler dieser Tabelle,
 * sondern faellt in `FUN_8c0326fc` durch alle vierzehn `if`s -- und wird
 * trotzdem benutzt, naemlich nirgends im Zehnersatz. Der Befund steht hier,
 * seine Deutung nicht.
 *
 * Der Konstruktor legt `0x178` Byte an, setzt `+0x16c`/`+0x170`/`+0x174` auf
 * 1.0, `+0xa4` auf -300.0 und `+0xac` (das Anhaengsel) auf 0. Ohne
 * ausdruecklichen Slot (`param_2 < 0`) sucht `FUN_8c0326b4` den naechsten
 * freien; ist der gewuenschte belegt, meldet der DC
 * "There are two cameras with the same [slot]!", ist keiner mehr frei
 * "Can't create any more cameras!".
 *
 * WAS HIER NICHT GEBAUT IST: die `0x178` Byte selbst. Dieser Port haelt je
 * Slot nur, was er braucht; Modus und Flaggen kommen dazu, damit spaetere
 * Arbeit an den Modushandlern nicht wieder raten muss.
 * ------------------------------------------------------------------------- */
#define CAMERA_MODE_COUNT 15

/* Die Flaggen, die `FUN_8c0326fc` fuer einen Modus in `inst+0xa8` setzt. */
unsigned camera_mode_flags(int mode);

/* `FUN_8c0326fc(mode, slot)`. `slot < 0` sucht den naechsten freien Platz.
 * Rueckgabe: der belegte Slot, oder -1 (Tabelle voll bzw. Platz schon
 * belegt -- der DC meldet beide Faelle als Text und macht weiter). */
int  camera_slot_create(int mode, int slot);
int  camera_slot_created(int idx);
int  camera_slot_mode(int idx);        /* -1, wenn der Slot nicht existiert */
unsigned camera_slot_flags(int idx);

/* `FUN_8c032584`: Tabelle nullen, dann die zehn festen Kameras anlegen.
 * Gibt zurueck, wie viele entstanden sind. */
int  camera_slots_boot(void);

/* ---------------------------------------------------------------------------
 * Der Umschaltvorgang selbst -- `FUN_8c037520`, todo.md (541).
 *
 * KORREKTUR zu dem Absatz oben. `_DAT_8c2055d0` ist NICHT dasselbe wie "welcher
 * Slot die lebende Kamera treibt". Es sind ZWEI Register, und nur eines von
 * beiden wird von `FUN_8c032a72` gesetzt:
 *
 *     _DAT_8c2055d0   der ANGEFORDERTE Slot -- `FUN_8c037520` schreibt ihn,
 *                     bevor es entscheidet, ob es ueberhaupt umschaltet.
 *     DAT_8c14884c    der ANGEWENDETE Slot -- nur `FUN_8c032a72` schreibt ihn,
 *                     also nur wenn die Umschaltung wirklich stattfand.
 *
 * `FUN_8c037520(slot)` woertlich:
 *
 *     m = spielmodus();
 *     if (_DAT_8c2055d0 == slot) return;              ; schon angefordert
 *     if (spielmodus() == 0xe && slot != 5) return;   ; Modus 14 laesst nur 5
 *     _DAT_8c2055d0 = slot;                           ; ANGEFORDERT
 *     if (m != 2 && m != 3 && _DAT_8c2051c8 != 0) return;
 *     _DAT_8c205968 = 0;
 *     if (slot == 8) { FUN_8c0339e4(0, ...); FUN_8c033d9c(...); }
 *     FUN_8c032a72(slot);                             ; ANGEWENDET
 *
 * Der Modus wird ZWEIMAL gelesen: einmal vor dem Gleichheitstest (in `m`) und
 * einmal danach. Die zweite Lesung entscheidet die Modus-14-Sperre, die erste
 * das Tor darunter. Im Disassemblat sind das zwei getrennte `jsr`; hier steht
 * ein Argument, also faellt der Unterschied weg -- benannte Abweichung.
 *
 * `_DAT_8c2051c8` liegt oberhalb des ROM-Abbilds (BSS, also 0 beim Start), und
 * mit 0 ist die Bedingung immer falsch: der tiefe Zweig laeuft. Was das Tor
 * bedeutet, wenn es gesetzt ist, sagt keiner seiner fuenf Leser eindeutig --
 * deshalb steht hier ein Setzer und kein Name.
 *
 * SLOTS 7 UND 8 haben Sonderarbeit, hier NICHT gebaut: Slot 8 laeuft durch
 * `FUN_8c0339e4` + `FUN_8c033d9c` (Modus 13, 757 Zeilen), Slot 7 -- von
 * `API[143]` selbst, nicht von `FUN_8c037520` -- durch `FUN_8c035974` (Modus
 * 12, 359 Zeilen). Beide sind die grossen Modushandler aus todo.md (306).
 *
 * DRITTER AUSGANG, DEN DIESER PORT VORHER NICHT HATTE. `FUN_8c032a72` steigt
 * bei `DAT_8c14884c == slot` frueh aus (es stellt dabei zwei Globale wieder
 * her) -- das ist NICHT dasselbe wie eine Absage. `camera_slot_set_active()`
 * gibt fuer beide Faelle 0 zurueck, "schon dort" und "unbestueckt". Der
 * Selbsttest ist genau darueber gestolpert: zwei Arme meldeten "Slot
 * unbestueckt" fuer einen Slot, den der Arm davor gerade bestueckt und
 * aktiviert hatte. `camera_slot_request()` trennt die beiden.
 *
 * EINE BENANNTE ABWEICHUNG. Der DC schreibt `_DAT_8c2055d0 = slot` VOR allem
 * anderen, also auch dann, wenn `FUN_8c032a72` gleich darauf "%d No such
 * camera!" meldet. Im DC ist das folgenlos: dort ist die Kameratabelle vom
 * AGD des Raums gefuellt, bevor ein Skript waehlt, und der Fall tritt nicht
 * ein. Hier ist er der Normalfall (dieser Port laedt `CAMS` noch nicht), und
 * eine woertliche Kopie waere ein Selbstschuss: die erste Absage fuer Slot N
 * wuerde jede spaetere Anforderung desselben Slots als "schon angefordert"
 * abweisen -- auch nachdem der Slot bestueckt wurde. Deshalb schreibt
 * `camera_slot_request()` das Anforderungsregister bei einer Absage NICHT.
 * Arm 6 des Selbsttests misst genau diesen Schadensfall.
 *
 * PRAEZISIERT, todo.md (542): "hier ist er der Normalfall" war nicht gemessen.
 * Gemessen sind null Absagen in drei Laeufen -- weil in diesen Laeufen
 * ueberhaupt keine Kamera gewaehlt wird. Der Grund fuer die Abweichung ist
 * also nicht eine gezaehlte Haeufigkeit, sondern die DECKUNGSLUECKE: Slots
 * bis 218 im Korpus gegen eine Handvoll je Raum. Ein Slot, der ausserhalb der
 * `CAMS` des gerade geladenen Raums liegt, wird abgesagt -- und duerfte davon
 * nicht dauerhaft gesperrt werden, wenn der naechste Raum ihn mitbringt.
 *
 * EINE ROM-EIGENHEIT, DIE DIESER PORT ABSICHTLICH NICHT NACHBAUT.
 * `FUN_8c0238a8` (`API[143]`) endet mit `DAT_8c14884c = slot` AUSSERHALB
 * seines Gates. In Spielmodus 14 wird der ganze Block uebersprungen -- und der
 * ANGEWENDETE Slot trotzdem auf den angeforderten gesetzt, ohne dass eine
 * Kamera umgeschaltet wurde. Hier wuerde das Register damit gegen die lebende
 * Kamera luegen. Gemessen ist es, gebaut ist es nicht.
 * ------------------------------------------------------------------------- */
#define CAMERA_MODE_BLOCKS_SWITCH 0x0e   /* Spielmodus 14 */
#define CAMERA_SLOT_MODE14_ONLY   5      /* der einzige, den er durchlaesst */
#define CAMERA_SLOT_SPECIAL_13    8      /* FUN_8c0339e4 + FUN_8c033d9c */
#define CAMERA_SLOT_SPECIAL_12    7      /* FUN_8c035974, aus API[143] */

typedef enum {
    CAMERA_SWITCH_APPLIED = 0,   /* FUN_8c032a72 lief, der Slot steht */
    CAMERA_SWITCH_SAME,          /* _DAT_8c2055d0 == slot, nichts zu tun */
    CAMERA_SWITCH_MODE_BLOCKED,  /* Modus 14 und slot != 5 */
    CAMERA_SWITCH_DEFERRED,      /* angefordert, tiefer Zweig uebersprungen */
    CAMERA_SWITCH_ALREADY_ACTIVE,/* DAT_8c14884c == slot: FUN_8c032a72s Fruehausstieg */
    CAMERA_SWITCH_DECLINED       /* Slot ist unbestueckt (siehe oben) */
} CameraSwitchResult;

/* `FUN_8c037520`. `game_mode` ist der Wert von `FUN_8c073980()`. */
CameraSwitchResult camera_slot_request(int slot, int game_mode);

int  camera_slot_selected(void);          /* _DAT_8c2055d0, angefordert */
/* `_DAT_8c2051c8`. Bedeutung offen; 0 ist der Startwert des DC. */
void camera_slot_set_switch_gate(int v);
int  camera_slot_switch_gate(void);
void camera_slot_switch_reset(void);
void camera_slot_arrive(int slot);          /* (1939) */

/* HH_CAMSWITCH_TEST=1 */
void camera_slot_switch_selftest(void);

/* Whether slot `idx` holds anything at all -- i.e. whether
 * camera_slot_set_active() would accept it. Exists because a measurement that
 * selects an unconfigured slot measures the refusal, not the switch: the
 * first attempt at proving API[259]'s camera half picked slot 8 (the corpus's
 * most common API[143] argument) and got "slot 8 selected but never
 * configured", because the slots a level publishes are its own AGD's, not the
 * corpus-wide favourites. */
int  camera_slot_is_configured(int idx);

/* Fills `out` with up to `max` configured slot indices, ascending; returns how
 * many were written. */
int  camera_slot_list_configured(int *out, int max);

#ifdef __cplusplus
}
#endif

#endif
