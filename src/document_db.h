#ifndef DOCUMENT_DB_H
#define DOCUMENT_DB_H

/* The in-game document database -- Jack's "Files"/"Database" screen.
 *
 * Ground truth: the 60-record table at 0x8c154720, stride 20, dumped
 * byte-for-byte out of 1ST_READ.BIN:
 *
 *     { const char *filename; u32 0; u16 handle; u16 flags; s32 index; u32 0; }
 *
 * `handle` is 0xffff ("not loaded") in every record but two -- DBF_Greywolf
 * carries 7 and DBF_Ramirez 8, the game's two named bosses. `index` counts
 * 0..58 and record 59 carries -1 as the terminator. Records 1, 24, 32, 37, 44
 * and 57 have a NULL filename and flags bit 0 set: they are the section
 * separators, and they fall exactly on the content-group boundaries (case
 * files / Leila's help topics / character dossiers / faction dossiers /
 * weapon+equipment entries / suit entries).
 *
 * The +0x1e that every consumer reaches the table by (docs/formats.md) is
 * `0x8c154720 + 0x14 + 0x0a` -- record 1's FLAGS word. That is why an
 * argument `n` addresses record `n + 1` throughout: see document_set().
 *
 * Flag bits, from FUN_8c11b82c:
 *   bit 0 (0x1) section separator (static, set in the ROM image)
 *   bit 1 (0x2) unlocked -- mirrored to persistent condition-flag bank 0x87
 *   bit 2 (0x4) visible in the rendered list
 *   bit 3 (0x8) selection cursor
 */

#define DOCDB_RECORDS   60
#define DOCDB_MAX_ARG   59   /* FUN_8c11b82c's own `< 0x3b` bound */

#define DOCDB_SEPARATOR 0x1
#define DOCDB_UNLOCKED  0x2
#define DOCDB_VISIBLE   0x4
#define DOCDB_CURSOR    0x8
/* (1812) bit 8 is the NEW mark: set on unlock (FUN_8c11b82c), cleared once
 * the document is read (FUN_8c11c090), drawn orange by FUN_8c11bba8. */
#define DOCDB_NEW       DOCDB_CURSOR

/* Back to the ROM image's static flags, every unlock cleared. */
void document_db_reset(void);
/* (1809) FUN_8c11b972, from FUN_8c0dcb04 after a save is loaded: every
 * record whose bank-0x87 bit is set gets the UNLOCKED bit (| 2) -- only that,
 * nothing cleared, no section opened.  HH_DOC_RESTORE_OLD=1 = not. */
int  document_db_restore_from_flags(void);

/* FUN_8c11b82c(id, on) -- `id` is the ARGUMENT, i.e. record `id + 1`.
 * Returns 1 if the id was in range. */
int  document_set(int id, int on);

/* FUN_8c0265dc's half of API[301]: unlock and raise the "new document"
 * notification path. Same table write as document_set(id, 1). */
int  document_unlock(int id);

int  document_flags(int id);            /* -1 when out of range */
int  document_is_unlocked(int id);
int  document_is_visible(int id);
const char *document_name(int id);      /* NULL for separators / out of range */

/* Der Listentext aus LOCALE\\DATABASE_CAPTIONS.CSV. Auch Trenner haben
 * einen -- das ist ihre Abschnittsueberschrift. NULL fuer Satz 0 und
 * solange die CSV nicht geladen ist. */
const char *document_caption(int id);

/* Bildindex (Feld +0x08); -1 = keins. Nur DBF_Greywolf (7) und
 * DBF_Ramirez (8) haben einen. */
int document_asset_index(int id);

/* DAT_8c152634 -- the newly unlocked document's ROW in the rendered list,
 * and DAT_8c152658, the screen's dirty flag. */
int  document_cursor_row(void);
int  document_screen_dirty(void);
void document_screen_clear_dirty(void);
/* (1811) the pause menu's Database page, FUN_8c11a362 and friends.  A ROW
 * is a line with `flags & 5` (separator or visible), separators included. */
void document_set_cursor_row(int row);           /* DAT_8c152634 */
void document_set_open(int on);                  /* DAT_8c152658 */
int  document_row_count(void);                   /* FUN_8c11bb46 */
int  document_row_id(int row);                   /* FUN_8c11c678: argument id, or -1 */
void document_toggle_section(int row);           /* FUN_8c11c4e8 */
void document_clear_new(int id);                 /* FUN_8c11c090's head: bit 8 off, the heading's bit 8 recomputed */

int  document_unlocked_count(void);

/* FUN_8c11b1bc -- the chapter loadout. Reads numbered flag 12 (the
 * progression tier), and if it is still at one of the four values the
 * function recognises, advances it and grants that chapter's items,
 * ammunition and documents. Returns the tier it advanced TO, or -1 if the
 * tier was outside -1..2 and nothing happened.
 *
 * Its ONE caller in the ROM is 0x8c051ebe, an arm of the developer debug
 * menu's command dispatcher -- the same switch whose neighbouring arm at
 * 0x8c051eb2 increments the New Game Plus counter at 0x8c238738. So this is
 * a "give me chapter N's kit" cheat, not a function the normal chapter flow
 * runs; the normal route is FUN_8c11aeda, which advances the same tier and
 * unlocks documents off the LICENCE challenge state but grants no items.
 * This port has no debug menu, so nothing calls it yet -- it is exercised
 * by the HH_DOC_TEST selftest. */
int  document_grant_chapter_loadout(void);

void document_db_dump(const char *why);

/* (592) Umbruchprobe ueber alle 53 Dokumente in fuenf Sprachen. */
void document_layout_selftest(void);

#endif /* DOCUMENT_DB_H */
