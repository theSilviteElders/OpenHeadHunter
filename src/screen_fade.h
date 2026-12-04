#ifndef HH_SCREEN_FADE_H
#define HH_SCREEN_FADE_H

#include <stdint.h>

/* Full-screen colour fade -- ASB API[4] and API[5].
 *
 * Ground truth: both pop (duration, packed_argb) and call the same
 * FUN_8c070114(colour, style, duration); the only difference is a hardcoded
 * style literal, 1 for API[5] and 0 for API[4], which picks between two
 * constant sets inside that function (`_DAT_8c23592c`-family vs.
 * `DAT_8c0701dc`-family). That function takes the alpha from the colour's top
 * byte (`colour >> 0x18`, defaulting to 0xff when zero) and derives a frame
 * ramp from `duration - 3`.
 *
 * WHAT IS NOT ESTABLISHED: which style is fade-in and which is fade-out. The
 * DC branches on it, but no per-frame consumer of the transition-state record
 * was traced, so the mapping is unconfirmed. This module therefore treats
 * style as "ramp alpha up" (0) vs. "ramp alpha down" (1) -- a choice that
 * matches the names API[4]/API[5] were given, and one that a later trace can
 * flip in one place if it turns out to be backwards. It is recorded here
 * rather than buried so the assumption stays visible.
 *
 * `duration` is in frames, as the DC counts them; the caller supplies the
 * frame delta.
 */

/* Start a fade. `argb` is the packed colour the DC pops; alpha 0 means 0xff,
 * matching FUN_8c070114. `duration_frames <= 3` snaps instantly, mirroring
 * the DC's `duration - 3` ramp. `style` is the hardcoded selector: 0 from
 * API[4], 1 from API[5]. */
void screen_fade_start(uint32_t argb, int duration_frames, int style);

/* FUN_8c070294 -- the hardcoded reveal the level-start routine FUN_8c095274
 * (API[230]) runs: the screen is set to opaque black at once and uncovered
 * over 20 frames. Not a script fade; scripts then usually add their own
 * API[4] on top, which starts from wherever this left the alpha. (624) */
void screen_fade_reveal(void);

/* Advance by one frame's worth of time. Safe to call when idle. */
void screen_fade_update(float dt);

/* Draw the overlay. Registered with kmyAddOverlayHook() by screen_fade_init()
 * so it runs after the text overlay -- a screen fade covers what is under it,
 * subtitles included. */
void screen_fade_init(void);

/* Current alpha in 0..255, 0 when nothing is showing. Lets a caller tell an
 * active fade from an idle one without reaching into module state. */
int  screen_fade_alpha(void);

/* (924) API[494] = FUN_8c071150: eine Vollbild-Farbflaeche fuer `frames`
 * Bilder, Deckkraft je Bild t = 0..frames-1 (FUN_8c0711b4, je Bild aus
 * FUN_8c04dc12):  alpha = a*t*t + b*t + c, auf 0..255 geklemmt, gezeichnet
 * von FUN_8c090d50 (Setzer 0x8c189a14) als (alpha<<24 | rgb). Ein Satz
 * (0x8c2371d8), ein neuer Aufruf ersetzt den alten. Der Korpus: die
 * Blitze auf dem HQ-Dach (S28_30_HQ_4_AS, 0xf0f0f0, c = 240). */
void screen_flash_start(uint32_t rgb, int frames, float a, float b, float c);

#endif /* HH_SCREEN_FADE_H */
