/* race_track.h -- the race course of the bike licences: checkpoints,
 * start and finish (694).
 *
 * Ground truth, five ROM functions around the tracker DAT_8c151b34:
 *
 *   FUN_8c0afc80  builds the five race definitions IN CODE (0xec bytes
 *                 each, DAT_8c25b0c4[race]): +8 checkpoint count, +0xc
 *                 up to 16 points of 12 bytes, +0xcc start point, +0xd8
 *                 start heading, +0xdc finish point, +0xe8 finish
 *                 heading.  Every point is (int16 x, 400.0, int16 z) --
 *                 FUN_8c0afc4c casts the two 16-bit immediates.
 *   FUN_8c0b0bac  API[487](Checkpoint, StartBanner, FinishBanner, ...):
 *                 sixteen marker objects of the checkpoint type
 *                 (0x8c25b0dc[16]) plus one start and one finish banner
 *                 (DAT_8c25b11c/20), all hidden.
 *   FUN_8c0b07b8  API[491](race): DAT_8c151b44 = race; the first `count`
 *                 markers moved to their points at ground height + 50
 *                 (FUN_8c077d9c) and shown, one HUD icon each
 *                 (FUN_8c0b12e8); the banners to start and finish.
 *   FUN_8c0af4c0  the crossing test on the racer's position (+0x74 of
 *                 the JACK_WADE slot, copied from the vehicle 0x8c2e1570
 *                 every tick by FUN_8c0afa84): inside the finish box
 *                 (+/-500 in x and z) -> 0xf; else the NEAREST unhit
 *                 checkpoint, if inside its +/-250 box -> its index;
 *                 else -1.
 *   FUN_8c0af6dc  on a hit that is new: 0xf with a checkpoint still
 *                 unhit -> event 5 (-1) "MISSED CHECKPOINTS!" and nothing
 *                 recorded; 0xf otherwise -> event 5 (0xf); a checkpoint
 *                 -> event 5 (index, marker), the marker hidden, its HUD
 *                 icon off; the hit stamped with the race clock
 *                 (FUN_8c0b1014) and the hit count +1.
 *
 * Port: the racer is the hero object (there is no bike, see (691)); the
 * markers are objects of the script's types loaded from the type's own
 * archive.  (697): every point is a radar blip (FUN_8c0b12e8, hidden when
 * passed) and the "CHECKPOINTS" icon strip (FUN_8c0b05cc) is drawn. */
#ifndef RACE_TRACK_H
#define RACE_TRACK_H

#define RACE_TRACK_RACES  5
#define RACE_TRACK_MAX_CP 16

typedef struct {
    int   count;
    float cp[RACE_TRACK_MAX_CP][3];
    float start[3], finish[3];
    float start_heading, finish_heading;    /* radians */
} RaceTrackDef;

const RaceTrackDef *race_track_def(int race);

/* API[487]: the marker objects, hidden.  Type handles are named_res ids. */
void race_track_spawn_markers(int cp_type, int start_type, int finish_type);
/* API[491]: markers placed and shown for `race`.  Returns 0 on a bad id. */
int  race_track_setup(int race);
/* API[486]: the tracking record -- every hit cleared. */
void race_track_clear_hits(void);
/* Per logic tick while the race clock runs (race_gate.c calls this). */
void race_track_tick(int clock_ms);
/* API[492] / level teardown. */
void race_track_reset(void);

/* API[488] (FUN_8c0b09e0): the two icon types of the CHECKPOINTS strip --
 * DAT_8c151b78 = checkpoint_on (passed), DAT_8c151b7c = checkpoint_off. */
void race_track_set_icons(int on_type, int off_type);
/* FUN_8c0b05cc, from the licence HUD while the test runs: "CHECKPOINTS"
 * in font_estilesmall at (40, 120), one 20-px icon per checkpoint at
 * (48 + 20*(i&7), 142 + 20*(i>>3)), the sprite by its hit state. */
void race_track_draw_strip(void);
/* (1318) API[488]'s arrow type, and the arrow placed every frame from the
 * rendered camera (eye, unit forward, unit up) while the race runs. */
void race_track_set_arrow(int type);
void race_track_place_racer(int n);   /* (1363) FUN_8c0b0d28 */
void race_track_arrow_tick(const float eye[3], const float fwd[3], const float up[3], int running);

int  race_track_race(void);            /* DAT_8c151b44, -1 = none */
int  race_track_hits(void);            /* checkpoints hit so far */
int  race_track_finished(void);        /* 0xf recorded */
/* (914) Testgeschirr: das naechste offene Ziel (Checkpoint in Reihenfolge,
 * sonst das Ziel); 0 = kein Rennen oder schon im Ziel. */
int  race_track_next_target(float out[3]);

#endif /* RACE_TRACK_H */
