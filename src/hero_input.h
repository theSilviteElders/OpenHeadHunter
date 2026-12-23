/* hero_input.h -- (716) the DC's stick shaping and its run trigger.
 *
 * Two pieces of 1ST_READ.BIN that sit BEFORE the hero controller
 * (0x8c103172) and decide how hard Jack moves:
 *
 *   FUN_8c04ceac (the input frame): per pad, y = axis 8 - axis 7,
 *   x = axis 9 - axis 10 (the foot set's stick half-axes, keys 7..10);
 *   in game modes 5 and 7 (on foot) the y axis gets a dead zone of 1/6
 *   with a gain of 1.2 (y < 0: y = 0.2 + 1.2 y, clamped to <= 0;
 *   y >= 0: y = -0.2 + 1.2 y, clamped to >= 0); then FUN_8c08da70
 *   (below); then |y| > 0.99 -> +-1 and |x| > 0.99 -> +-1, so a nearly
 *   full stick reads as full.  0x8c23eca0 = y, 0x8c23eca4 = x,
 *   0x8c23eca8/ac = the pair before the octagon correction,
 *   0x8c23ec9c = magnitude, 0x8c23ec98 = angle, 0x8c23ecb0 = axis 0 =
 *   the RIGHT trigger (modes 5, 6, 14).
 *
 *   FUN_8c08da70(&y, &x, &raw_y, &raw_x, &mag, &angle): normalises the
 *   pair to a magnitude of at most 1, keeps that magnitude, takes
 *   angle = atan2(y, x), folds the angle onto [0, pi/4] (its distance
 *   from the nearest axis), scales it to [0, 1] with 4/pi and inflates
 *   the pair by 1 + 0.41421 * that -- sqrt(2) on a diagonal -- clamped
 *   to +-1.  That is the classic square-gate correction: a Dreamcast
 *   stick reaches only ~0.707 per axis on a diagonal.
 *
 *   In the controller (0x8c10367e): a magnitude under 0.1 is 0, and the
 *   walk blend weight is min(1, magnitude / 0.95) (0x8c1039a8,
 *   1.0526316 = 1/0.95) -- the stick sets the WALK tempo.
 *
 *   Running is the RIGHT TRIGGER, not the stick: 0x8c1065a0 ff. --
 *   with 0x8c23ecb0 >= 0.1 the run factor ctx+0xfc ramps towards 1
 *   through FUN_8c0fef54 (a linear ramp of 0.4 per 30-Hz frame in an
 *   auxiliary ctx+0xf8, followed exponentially with 0.4 -- or the factor
 *   itself once it exceeds 0.4 -- per frame), and without the trigger
 *   towards 0 with 0.2 and 0.2; > 0.99 snaps to 1, < 0.001 with the
 *   auxiliary at 0 snaps to 0.  The clip banks switch at 0.2
 *   (0x8c103f48: walk -> run when the previous factor ctx+0x100 <= 0.2
 *   and the new one is above; 0x8c104034 the other way round).
 *
 * The direction itself is camera-relative -- FUN_8c102d6a =
 * normalise(stick angle + active camera yaw (0x8c148848 + 0x94) + pi)
 * -- which is what the port's forward/right vectors already do. */
/* (792) CORRECTION to the paragraph above: the factor is not RUNNING but
 * the GUN BEING RAISED -- the right trigger is the aim button.  Three
 * readers say so: crossing 0.2 upward plays WalkSounds\Jack\ArmWoosh and,
 * with a firearm (ctx+0x1ac not 0/7/8/9), Weapons\CockHammer (0x8c103f7e,
 * groups 0x1f/0x00 of the sound cache, slots 0/1); the pose mixer slows
 * the walk clip to (1.5 - 0.5 * factor) (0x8c10c88c); and the player
 * camera (788) and the target chain (789) only engage with it up.  The
 * names hero_run_factor*() stay to keep the callers; read "aim factor". */
#ifndef HERO_INPUT_H
#define HERO_INPUT_H

typedef struct {
    float x, y;        /* the shaped pair, each in [-1, 1] */
    float raw_x, raw_y;/* after the dead zone, before the octagon correction */
    float mag;         /* magnitude of the pair (<= 1), 0 under 0.1 */
    float angle;       /* atan2(y, x) of the pair */
    float tempo;       /* min(1, mag / 0.95): the walk blend weight */
} HeroStick;

/* Shape a raw stick pair (x right, y forward, each in [-1, 1]) the way
 * FUN_8c04ceac + FUN_8c08da70 do for the foot modes. */
void hero_stick_shape(float x, float y, HeroStick *out);

/* The run factor: one 30-Hz step with the trigger held or not;
 * dt_frames = elapsed time in 30-Hz frames (the DC's 0x8c147b44).
 * Returns the new factor in [0, 1]. */
float hero_run_factor_tick(int trigger_held, float dt_frames);
float hero_run_factor(void);
void  hero_aim_trigger_note(int held);   /* (1872) the trigger itself, G_8c23ecb0 > 0.1 */
int   hero_aim_trigger(void);
/* The clip bank the factor selects: 1 = run (factor > 0.2). */
int hero_run_factor_running(void);
void hero_run_factor_reset(void);

/* (1838) A CAMERA CUT keeps his heading.  FUN_8c032a72 (the hard switch of the
 * active camera) calls FUN_8c102d50: ctx+0x31c = 0, ctx+0x320 = 1.  While
 * +0x320 stands the controller (0x8c106d74..0x8c106ee6, 0x8c107070..0x8c1070b4)
 * turns the stick's direction only by the weight +0x31c from the last heading
 * before the cut (+0xb4) to the one the new camera gives.  The weight grows by
 * 0.05 + 0.2 * (1 - min(A, M) * D) a tick: D = the jump / 90 degrees, A = 1 -
 * the stick's turn since / 90 degrees, M = 1 - the growth of its deflection.
 * So a stick held still runs on (0.67 s), a moved one takes over at once.
 * HH_CUT_HEADING_OLD=1 = alt (the direction jumps with the camera). */
void  hero_cut_begin(void);
void  hero_cut_reset(void);          /* level teardown: no heading from the old level */
/* want = port yaw the stick means under this camera, stick = its angle to the
 * camera, mag = 0..1.  Returns the heading to use.  Every frame. */
float hero_cut_heading(float want, float stick, float mag, float g);

#endif
