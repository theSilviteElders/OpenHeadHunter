/* indicator.h -- the on-screen "Indicator" HUD slots.
 *
 * Ground truth: `FUN_8c0822cc` (show), `FUN_8c0824d0` (hide), `FUN_8c08188c`
 * (build the widgets), `FUN_8c081874` (reset) and `FUN_8c081af6` (the
 * per-frame tick + draw). The system names itself through its own two error
 * strings, `"Indicator was out of range, contact the coding department."`
 * (id outside 0..117) and the pool-full one at 0x8c13ad5c.
 *
 * Shape, all read off the ROM:
 *
 *   - `0x8C244218`: `int id_to_slot[118]`, -1 = this id is not showing.
 *   - `0x8C243ED8`: 8 records, stride 60 (`FUN_8c081874` clears exactly
 *     `0x1e0` = 8*60 bytes), laid out as
 *
 *         +0x00  the 2D widget built by FUN_8c09934a
 *         +0x04  float x   (the caller's x, minus screen_w/2)
 *         +0x08  float y   (the caller's y, minus screen_h/2)
 *         +0x10  int   id          -1 = slot free
 *         +0x14  int   fade        >0 fading in, 0 shown, <0 fading out
 *         +0x18  int   life        -1 = stays until hidden
 *         +0x1c  int   blink_period
 *         +0x20  int   blink_counter
 *         +0x24  int   blink_phase
 *         +0x28  char  text[20]
 *
 *   - each record's widget is `IngameMenu\IndicatorItem`, a real asset
 *     (`HEADHUNTER/OBJECT/INGAMEMENU/INDICATORITEM.AOB`).  `IndicatorBG` is
 *     NOT part of this table: FUN_8c08188c's second loop puts it, alongside a
 *     second IndicatorItem and `Hud\Use_bg`, into a different table at
 *     0x8C2440B8 with stride 0x2c -- a separate widget group (the interaction
 *     prompt), not modelled here.
 *   - the alpha ramp is `255 - fade*255/20` fading in and `-fade*255/20`
 *     fading out (`0x8c081cb0`/`0x8c081dd8`; the divisor is a float 20.0
 *     scaled by the frame-rate global at 0x8c147b38, i.e. 20 frames at the
 *     DC's own 30 fps).
 *   - `fade` reaching 0 from below frees the slot AND clears `id_to_slot[id]`.
 *   - while `fade == 0`, `life` counts down; hitting exactly 0 calls
 *     `hide(id, 15, 1)`, i.e. a 15-frame fade-out. `show` sets `life = -1`,
 *     so nothing auto-hides unless something else writes that field.
 *
 * NOT reproduced: the blink fields. `FUN_8c081af6` reads them but nothing
 * found so far writes a non-zero blink period, so the branch is carried as
 * dead state rather than guessed at. The DC's screen-space plumbing
 * (`_DAT_8c23fca8`/`_DAT_8c23fcac` offsets against a centred origin) is also
 * collapsed here into plain DC 640x480 coordinates scaled to the viewport,
 * the same convention src/loat_marker.c and src/hud_radar.c use.
 */

#ifndef HH_INDICATOR_H
#define HH_INDICATOR_H

#define INDICATOR_MAX_IDS   118   /* FUN_8c0822cc's own bound */
#define INDICATOR_MAX_SLOTS 8     /* 0x1e0 / 60 */

/* Installs the per-frame hook. Idempotent. */
void indicator_init(void);
void indicator_draw_item_icon(int id, float x, float y, int alpha);   /* (1477) */
void indicator_shutdown(void);

/* FUN_8c081874: every slot free, every id unmapped. */
void indicator_reset(void);

/* FUN_8c0822cc(id, x, y, fade_frames, text_id). `text` may be NULL (the DC
 * passes a string-table index and zeroes the buffer when it is 0). Coordinates
 * are in the DC's 640x480 space. */
void indicator_show(int id, int x, int y, int fade_frames, const char *text);

/* FUN_8c082588(id, x, y, life_frames, text_id) -- the same function as
 * indicator_show() with exactly two instructions changed: the fade length is
 * the fixed literal 20.0 at 0x8c082704 instead of the caller's argument, and
 * `+0x18` takes the caller's 4th argument instead of -1. So this is the timed
 * variant: it shows for `life_frames`, then the tick's `life == 0` branch
 * hides it with a 15-frame fade. */
void indicator_show_timed(int id, int x, int y, int life_frames, const char *text);

/* FUN_8c0824d0(id, frames, mode). mode != 0 fades out over `frames`; mode 0
 * is the DC's immediate teardown (it sets fade to -1, so the slot is gone on
 * the next tick). */
void indicator_hide(int id, int frames, int mode);

/* How many slots drew last frame -- for the self-test. */
int  indicator_visible_count(void);

#endif /* HH_INDICATOR_H */
