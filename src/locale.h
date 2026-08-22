/* locale.h — localized string lookup for the game's own `.CSV` tables.
 *
 * The DC keeps a per-level key->text hash table (`&DAT_8c14b658`, built by
 * `FUN_8c07b0a0`/`FUN_8c07ae5a` from `Locale\<level>.csv`) that
 * `API[237]`/`show_localized_dialogue_line` and `API[351]`/
 * `show_modal_message_box` both look their keys up in, falling back to the
 * raw key string when a key is missing. This is that table.
 *
 * On-disc format, read straight off the real files (74 of them under
 * `assets/`): one quoted record per line, CRLF-terminated, fields separated
 * by `;`, Latin-1 encoded:
 *
 *     "COUNTDOWN;COUNTDOWN;COMPTE A REBOURS;CUENTA ATRAS"
 *     "Ammo;Muni;Munitions;Municion"
 *
 * The FIRST field doubles as the lookup key AND as the English text, which
 * is why a missing key falling back to the raw key string looks correct in
 * English — a detail worth knowing before "fixing" an apparent no-op.
 * Field order is English, German, French, Spanish.
 */

#ifndef LOCALE_H
#define LOCALE_H

/* Field indices, matching `config.h`'s `language` values. Note config
 * documents a 5th language (Italian) that these 4-field CSVs do not carry;
 * an out-of-range index falls back to English rather than reading garbage. */
enum {
    LOCALE_EN = 0,
    LOCALE_DE = 1,
    LOCALE_FR = 2,
    LOCALE_ES = 3,
    LOCALE_FIELDS = 4
};

/* Load a CSV into the active table, replacing whatever was there.
 * `data`/`len` are the raw file bytes. Returns the number of records. */
int locale_load_from_memory(const char *data, int len, const char *name);

/* Resolve `<name>.csv` out of the currently open AHF archive (suffix match,
 * same approach the other by-name asset lookups in this port use) and load
 * it. Returns the number of records, or -1 if not found. */
int locale_load_from_ahf(const char *name);

void locale_clear(void);

/* Look `key` up and return the text for the configured language. Never
 * returns NULL: an unknown key yields `key` itself, mirroring the DC's own
 * fallback. */
const char *locale_get(const char *key);

int locale_record_count(void);

/* INVENTORY.CSV addressed BY ROW, which is how the DC uses it: the same index
 * selects the item's localized name here, its icon in INDICATORITEM.AOB's
 * TEXA sequence, and its indicator/prompt id. Returns NULL if that table is
 * not loaded or `n` is out of range -- see the derivation in locale.c. */
const char *locale_inventory_row(int n);
int         locale_inventory_row_count(void);

/* The general form: any loaded table addressed by ROW. The DC reads at least
 * three that way -- INVENTORY (item names/icons), STRING_COLLECTION (the
 * indicator text ids, `0x8c2e2f0c`) and DATABASE_CAPTIONS (`0x8c2e2e1c`) --
 * all through the same CSV reader, differing only in where the rows are
 * stored. `table` is the name the table was loaded under. */
const char *locale_table_row(const char *table, int n);
int         locale_table_row_count(const char *table);

#endif /* LOCALE_H */
