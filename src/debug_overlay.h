#ifndef HH_DEBUG_OVERLAY_H
#define HH_DEBUG_OVERLAY_H

/* Phase 9 "Debug overlay" (todo.md): entity inspector, ASB script trace,
 * draw-call stats. Toggled with F1 in both scenes (browser + level). */

void debug_overlay_toggle(void);
int  debug_overlay_enabled(void);

/* Draws the HUD over whatever was just rendered: a one-line FPS/draw-call/
 * triangle strip always, plus (when enabled) an active-object list and the
 * ASB CALL_API trace. Call from a scene's post-render hook, after any 3D
 * drawing — it sets up and restores its own 2D ortho GL state. */
void debug_overlay_draw(void);

#endif
