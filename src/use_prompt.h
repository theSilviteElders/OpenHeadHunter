/* use_prompt.h -- the on-screen interaction prompt ("press this to use that").
 *
 * The second half of the widget group `FUN_8c08188c` builds. Its FIRST loop
 * fills the eight indicator records at 0x8C243ED8 (stride 0x3c, see
 * indicator.h); its SECOND loop fills a different table at **0x8C2440B8,
 * stride 44 (0x2c)**, eight entries, each holding THREE widgets:
 * `IngameMenu\IndicatorItem`, `IngameMenu\IndicatorBG` and `Hud\Use_bg`.
 * That second table is this file.
 *
 * Record layout, read off the four functions that write it:
 *
 *     +0x00  widget  IndicatorItem   (the item icon)
 *     +0x04  widget  IndicatorBG     (the plate behind it)
 *     +0x08  widget  Use_bg
 *     +0x0c  float   x   centred screen coords, animated
 *     +0x10  float   y
 *     +0x14  float   w   passed to the draw call as the third component
 *     +0x18  int     icon id     -1 = slot free
 *     +0x1c  int     fade        >0 in, 0 shown, <0 out
 *     +0x20  int     life        -1 = until hidden
 *     +0x24  int     caption string id, 0 = no caption
 *     +0x28  int     mode        0 = plate + icon + caption, 1 = bare icon
 *
 * Four entry points, and they mirror the indicator system one for one:
 *
 *   FUN_8c08281a(caption, icon)              life = -1, mode = 0
 *   FUN_8c082966(caption, icon, life)        life = caller's, mode = 0
 *   FUN_8c082b48(icon)                       life = 20, mode = 1, caption = 0
 *   FUN_8c082ab6(icon, mode)                 hide
 *
 * `FUN_8c0817e8` is the allocator (first slot whose id is -1, of 8);
 * `FUN_8c08182c` the by-id lookup.
 *
 * THE SLIDE. A fresh prompt starts at (-380, 160, 1.2) -- x is off-screen
 * left -- and walks in while the fade counter runs down, hand-decoded from
 * `FUN_8c081af6`:
 *
 *     fading in  (fade > 0):  x += 10.0 * sin(pi/2 * fade/20);  fade--
 *     fading out (fade < 0):  x -= 10.0 * cos(pi/2 * |fade+1|/20);  fade++
 *
 * i.e. it decelerates as it arrives and accelerates as it leaves. Over 20
 * frames that is about 127 units, so it settles near centred x = -253, which
 * in DC screen terms is x = 67, y = 400 -- the lower-left corner.
 *
 * THE CAPTION. `+0x24` is not a flag, it is a string id: line 231 of the
 * decompiled ticker is
 *   `FUN_8c0e8460("font_estilesmall", x + 0x122, y + 0xdd, 0xffffffff, id)`.
 * The DC resolves the id through the same table at 0x8c2e2f0c the indicator's
 * text field uses; this port takes the string directly.
 *
 * (744) ZURUECKGENOMMEN, was hier stand ("since that table's contents were
 * not recovered"): die Tabelle ist laengst da. `FUN_8c07b7f8` fuellt sie mit
 * `FUN_8c07b3b8(&DAT_8c2e2f0c, "...Locale\String_Collection.csv", 0xae)` --
 * das ist **STRING_COLLECTION.CSV**, 174 Zeilen, 0-basiert, und dieser Port
 * liest sie seit langem als `locale_table_row("STRING_COLLECTION", n)`. Ein
 * Aufrufer, der eine DC-Nummer in der Hand hat, loest sie also damit auf; der
 * Verbblock steht in obj_use.h (50 Dismount ... 57 Stealth).
 *
 * THE DRAW, fully decoded (0x8c0820f6..0x8c08227e). Both modes draw a plate
 * and then the icon, and `+0x14` turns out not to be state: the ticker
 * overwrites it around every draw call.
 *
 *   mode 0:  w = 1.2, IndicatorBG at pos;  w = 1.1, IndicatorItem at pos+(40,20)
 *   mode 1:  w = 1.2, Use_bg      at pos;  w = 1.1, IndicatorItem at pos
 *
 * An earlier version of this comment said `Hud\Use_bg` is built but never
 * drawn. That was reading too little of the block -- it is mode 1's plate.
 * Retracted.
 *
 * Mode 1 uses `FUN_8c0c5d1c` for its plate where mode 0 uses `FUN_8c0c5ce4`;
 * the difference between those two draw entries was not chased.
 */

#ifndef HH_USE_PROMPT_H
#define HH_USE_PROMPT_H

#define USE_PROMPT_MAX_SLOTS 8    /* FUN_8c0817e8's own bound */

void use_prompt_init(void);
void use_prompt_shutdown(void);
void use_prompt_reset(void);

/* FUN_8c08281a: show until hidden. `caption` may be NULL. */
void use_prompt_show(int icon_id, const char *caption);

/* FUN_8c082966: the same, with a lifetime in frames. */
void use_prompt_show_timed(int icon_id, const char *caption, int life_frames);

/* FUN_8c082b48: the bare-icon variant -- no plate, no caption, life 20. */
void use_prompt_show_icon(int icon_id);

/* FUN_8c082ab6. `mode` 0 is the immediate teardown. */
void use_prompt_hide(int icon_id, int mode);

int  use_prompt_visible_count(void);

/* Whether a slot for `icon_id` is still alive (any fade state). API[259]'s
 * mode-15 wait reduces to this: the DC's blocking loop runs until the
 * sequence's step is done, and with the one-step sequences the corpus
 * actually starts, that is exactly "until this prompt is gone". */
int  use_prompt_is_showing(int icon_id);

#endif /* HH_USE_PROMPT_H */
