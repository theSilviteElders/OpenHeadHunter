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

/* Loads the fonts it needs out of the currently open AHF archive and installs
 * the per-frame overlay hook. Safe to call repeatedly (e.g. on level change);
 * fonts already loaded are kept. Requires a current GL context. */
void ui_text_init(void);

void ui_text_shutdown(void);

/* API[237]/show_localized_dialogue_line: stage a subtitle. `key` is looked up
 * via locale_get(), so an unknown key renders as itself. Passing NULL or ""
 * clears the current line. */
void ui_text_set_subtitle(const char *key);

/* API[559]/set_subtitle_display_enabled: master gate for subtitle drawing. */
void ui_text_set_subtitles_enabled(int enabled);
int  ui_text_subtitles_enabled(void);

/* API[351]/show_modal_message_box: stage a message box. `body_key` is
 * localized; `title_key` may be NULL.
 *
 * NOT MODAL on this port -- see ui_text.c for why. */
void ui_text_show_message_box(const char *title_key, const char *body_key);
void ui_text_dismiss_message_box(void);
int  ui_text_message_box_active(void);

#endif /* UI_TEXT_H */
