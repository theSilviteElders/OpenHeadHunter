/* ui_text.h — on-screen text: subtitles and message boxes.
 *
 * Ties `src/font2d.c` (the renderer) to `src/locale.c` (the strings) and to
 * the ASB APIs that stage them, and gets itself drawn every frame via
 * `kmySetOverlayHook()`.
 *
 * Why a second hook rather than `kmySetPostRenderHook`: that slot is already
 * claimed by `src/game_main.c`, which carries long-running uncommitted user
 * changes and must not be modified. The overlay hook is an independent slot
 * that runs right after it, so this module can draw without touching that
 * file. Same reasoning as `camera_set_path_hook()` in `sdk/impl/camera.c`.
 *
 * DC behaviour being mirrored: `API[237]` stages a localized line into a
 * fixed global buffer and a separate per-frame renderer (`FUN_8c08e9b2`,
 * gated on the flag `API[559]` sets) draws it with `Font_EstileSmall` at a
 * fixed screen position.
 */

#ifndef UI_TEXT_H
#define UI_TEXT_H

#include "font2d.h"

/* Loads the fonts it needs out of the currently open AHF archive and installs
 * the per-frame overlay hook. Safe to call repeatedly (e.g. on level change);
 * fonts already loaded are kept. Requires a current GL context. */
/* (756) Der Schriftcache dieser Datei, fuer Zeichner mit eigenem Haken.
 * `Font2DFont` ist ein typedef auf eine anonyme Struktur -- vorwaerts
 * deklarieren geht nicht, der Kopf muss mit (wie AgdPath in (751)). */
const Font2DFont *ui_text_font(const char *name);

void ui_text_init(void);

void ui_text_shutdown(void);

/* API[237]/show_localized_dialogue_line: stage a subtitle. `key` is looked up
 * via locale_get(), so an unknown key renders as itself. Passing NULL or ""
 * clears the current line. */
void ui_text_set_subtitle(const char *key);
/* (678) the staged line as shown -- the DC's 0x8c24766c, the save's caption */
const char *ui_text_subtitle(void);

/* API[559]/set_subtitle_display_enabled: master gate for subtitle drawing. */
void ui_text_set_subtitles_enabled(int enabled);
int  ui_text_subtitles_enabled(void);

/* ------------------------------------------------------------------ */
/* Timed subtitle track -- API[597]/API[598]                            */
/* ------------------------------------------------------------------ */
/* The cutscene/radio-link subtitle track parsed by `src/txt_loader.c` out of
 * `LOCALE\<LANG>\SubTitle\<name>.txt`. Distinct from the single staged line
 * above (`ui_text_set_subtitle`), which is API[237]'s key-based path: this
 * one is a whole timed track that plays itself out against a wall clock.
 *
 * DC equivalents: `DAT_8c151e10` (the active track) is set by
 * FUN_8c0e3dc8/API[598]; `DAT_8c151e14` plus the start timestamp
 * `_DAT_8c2d345c` are set by FUN_8c0e3dd8 at the moment playback begins; the
 * per-frame walk is FUN_8c0e4006 and the draw is FUN_8c0e3e74.
 *
 * The caller keeps ownership of the track and must not free it while it is
 * playing. Passing NULL stops playback, mirroring FUN_8c0e3fb8. */
struct TxtSubtitleTrack;
void ui_text_play_subtitle_track(const struct TxtSubtitleTrack *track);
void ui_text_stop_subtitle_track(void);

/* (864) Drawn at the very start of the text overlay, i.e. BEFORE the
 * subtitles -- the DC's radio frame draws the videophone face first and
 * FUN_8c0e4006 (the subtitles) after it. One slot; NULL clears it. */
void ui_text_set_underlay(void (*fn)(void));
/* (1001) Zusaetzliche Unterlage unter allem Text, in Anmeldereihenfolge. */
void ui_text_add_underlay(void (*fn)(void));
int  ui_text_installed(void);
int  ui_text_subtitle_track_playing(void);

/* API[254]/set_subtitle_box_position and API[255]/ease_subtitle_box_position.
 *
 * The DC keeps the subtitle box's origin on the same player-context struct the
 * whole subtitle cluster hangs off (0x8c2e1a14); both APIs write the popped
 * (x, y) into three buffered field pairs on it, and differ only in that
 * API[255]'s callee first eases the current value toward the target through
 * FUN_8c0a78f0 while API[254]'s snaps. Coordinates are in the DC's own 640x480
 * screen space; the default is the centred lower-third position the renderer
 * used to hardcode (320, 410).
 *
 * `ease` selects between the two variants. The easing rate is not the DC's --
 * FUN_8c0a78f0's constant sits in paired-single FPU code -- so it is a fixed
 * fraction per frame here, which is a visible-timing approximation and nothing
 * more; the destination is exact. */
void ui_text_set_subtitle_origin(float x, float y, int ease);
void ui_text_reset_subtitle_origin(void);



/* API[351]/show_modal_message_box: stage a message box.
 *
 * `font_name` names the atlas the box is drawn in (the DC strcpy's it into
 * 0x8c25abb4); it may be NULL, in which case the built-in message font is
 * used. `body_key` is looked up in the per-level locale table. There is NO
 * title -- the earlier `title_key` reading was wrong, see ui_text.c.
 *
 * NOT MODAL on this port -- see ui_text.c for why. */
void ui_text_show_message_box(const char *font_name, const char *body_key);
void ui_text_dismiss_message_box(void);
int  ui_text_message_box_active(void);

/* One frame of the box's own state machine: the DC's two-characters-per-frame
 * typewriter reveal and its confirm-button handling (first press completes the
 * line, second dismisses).  Driven from the text overlay; see ui_text.c for
 * the FUN_8c0a8740 ground truth. */
void ui_text_msgbox_tick(void);

/* The DC's `_DAT_8c25ac54` and the length it counts toward, so a measurement
 * can print the reveal instead of asserting on it. */
int  ui_text_msgbox_revealed(void);
int  ui_text_msgbox_length(void);

/* ------------------------------------------------------------------ */
/* Screen-text stack -- API[287]/create_screen_text                     */
/* ------------------------------------------------------------------ */
/* The DC's general-purpose on-screen text mechanism, distinct from the
 * subtitle and message-box paths above. Scripts (and, on the DC, the engine
 * itself for debug and HUD messages) push a record naming a font, a position,
 * a colour, a lifetime in frames and a string; a per-frame pass draws every
 * live record and retires it when its frame counter reaches zero.
 *
 * Ground truth: FUN_8c0e9e74 (allocator) + FUN_8c0e9fe0 (drawer). The DC keeps
 * 4 banks of 64 slots and a push/pop stack discipline over them, and names the
 * system in its own overflow message, "Text stack overflow, increase st...".
 * This port keeps the 64 slots but not the 4 banks: nothing reachable here
 * pushes a bank level (the DC does it from ROM code, not through any API in
 * the 619-entry table), so a bank index would always read 0.
 *
 * `frames <= 0` means the record never expires -- matching the drawer, which
 * only counts down when the field is strictly positive.
 *
 * Coordinates are in the DC's 640x480 space and are scaled to the current
 * display region. `argb` is 0xAARRGGBB; the corpus and all ten in-ROM callers
 * pass 0xffffffff. */
void ui_text_push_screen_text(const char *font, int x, int y,
                              unsigned int argb, int frames, const char *text);

/* Retire every live record (e.g. on level change). */
void ui_text_clear_screen_text(void);

/* Draw one string immediately, in the same 640x480 DC coordinate space and
 * with the same named-atlas lookup as ui_text_push_screen_text -- but without
 * taking a screen-text slot. Only valid from inside the overlay hook (that
 * is the one place a GL draw is legal); anywhere else it silently draws into
 * whatever pass happens to be current. Added for the counter widget, which
 * can put out far more runs per frame than the DC's 64 slots hold. */
void ui_text_draw_now(const char *font, int x, int y,
                      unsigned int argb, const char *text);

/* Breite einer Zeile in ATLAS-EINHEITEN (Groesse 1.0), gleiche
 * Schriftauswahl. Die belegte Breite auf dem Schirm ist `wert * groesse`;
 * `ui_text_draw_now()` benutzt dafuer `vh/480`. */
float ui_text_measure(const char *font, const char *text);

/* Zeilenhoehe einer Schrift in Atlas-Einheiten (ROM: `FUN_8c0ea1f6`,
 * das Byte bei `+0x212a`). 0, wenn die Schrift fehlt. */
float ui_text_line_height(const char *font);

/* Eine Zeile in GERAETEPIXELN mit eigener Glyphengroesse zeichnen -- Ort
 * und Groesse im selben Raster, anders als bei `ui_text_draw_now()`.
 * Gleiche Einschraenkung: nur aus dem Overlay-Haken heraus gueltig. */
void ui_text_draw_scaled(const char *font, float px, float py, float scale,
                         unsigned int argb, const char *text);

#endif /* UI_TEXT_H */
