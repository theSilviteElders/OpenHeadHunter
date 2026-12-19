/* locale.c — localized string lookup. See locale.h for the format writeup. */

#include "locale.h"
#include "vfs.h"
#include "config.h"
#include "paths.h"
#include "ahf_manager.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define LOCALE_MAX_RECORDS 2048

typedef struct {
    char *fields[LOCALE_FIELDS];   /* into the record's own storage */
    char *storage;                 /* one allocation per record */
    const char *key;               /* (1682) lookup key: fields[0] for the quoted
                                      tables, the separate column 0 for the
                                      unquoted level/dialogue files */
} LocaleRecord;

static LocaleRecord g_recs[LOCALE_MAX_RECORDS];
static int          g_rec_count = 0;
static char         g_table_name[64];

/* Where INVENTORY.CSV's own rows landed inside the merged array.
 *
 * This exists because the DC addresses that one table BY ROW NUMBER, not by
 * key. `FUN_8c07b210` parses `Locale\Inventory.csv` character by character
 * and copies the language column of row n into a fixed 128-byte slot,
 * `0x8c14db14 + n*128`; the on-screen prompt then does
 * `FUN_8c0e8460(font, x, y, colour, &table[n])`. The same n also selects the
 * icon, as INDICATORITEM.AOB's TEXA sequence -- so one index names an
 * inventory item across the CSV, the icon sheet and the indicator id.
 * Verified row for row against the icon names recovered earlier:
 *   0 "Item None"/noitem_Inactive, 1 "Decoy Shells"/decoy_icon,
 *   2 "Stimulator Automatic"/blackguardian_icon,
 *   3 "Stimulator Automatic +"/blackguardian_upgrade_icon,
 *   4 "Scorpion Neurostunner"/neurostunner_icon,
 *   5 "Missile Launcher"/missile_launcher_icon.
 * Two unrelated assets agreeing on six consecutive rows is what makes this a
 * mapping rather than a coincidence.
 *
 * Since this port merges several tables into one array, the row index has to
 * be anchored to where INVENTORY's own block starts. */
/* Generalised 2026-08-22: INVENTORY is not the only table the game addresses
 * by row. `FUN_8c07b3b8` is a second copy of the same CSV reader that mallocs
 * each row and stores the pointer in a flat array, and its two call sites at
 * 0x8c07b8d4/0x8c07b8f8 are:
 *
 *     FUN_8c07b3b8(0x8c2e2e1c, "Locale\Database_Captions.csv",  59)
 *     FUN_8c07b3b8(0x8c2e2f0c, "Locale\String_Collection.csv", 174)
 *
 * `0x8c2e2f0c` is exactly the table the indicator system's text id indexes
 * (`FUN_8c0822cc` copies `*(char**)(0x8c2e2f0c + id*4)` into the slot's
 * 20-byte buffer), which is what makes API[346]/[349]'s 4th/5th argument
 * readable at all. The row cap 174 matches STRING_COLLECTION.CSV's 173 lines.
 *
 * So the port tracks where each named table's own rows landed inside the
 * merged record array. */
#define LOCALE_MAX_BLOCKS 8
typedef struct { char name[32]; int base, count; } LocaleBlock;
static LocaleBlock g_blocks[LOCALE_MAX_BLOCKS];
static int         g_block_count = 0;

void locale_clear(void)
{
    for (int i = 0; i < g_rec_count; i++) {
        free(g_recs[i].storage);
        g_recs[i].storage = NULL;
    }
    g_rec_count = 0;
    g_table_name[0] = '\0';
    g_block_count = 0;
}

/* Split one already-unquoted record into up to LOCALE_FIELDS `;`-separated
 * fields, in place. Missing trailing fields stay NULL and fall back to
 * English at lookup time — several real records genuinely carry fewer than
 * four (and one, "Unequip", has a trailing `;` producing an empty fifth). */
static void split_record(LocaleRecord *r)
{
    char *p = r->storage;
    int   f = 0;
    r->fields[f++] = p;
    while (*p && f < LOCALE_FIELDS) {
        if (*p == ';') { *p = '\0'; r->fields[f++] = p + 1; }
        p++;
    }
    /* Any remaining `;` belongs to the last field; leave it intact rather
     * than truncating text that legitimately contains one. */
    for (; f < LOCALE_FIELDS; f++) r->fields[f] = NULL;
}

/* Appends to whatever is already loaded. The DC keeps one per-level table,
 * but this port needs the shared HEADHUNTER tables at the same time (they
 * live in a different archive and hold most general UI strings), so tables
 * merge instead of replacing. Earlier records win on a duplicate key, which
 * makes the per-level table authoritative as long as it is loaded first. */
int locale_load_from_memory(const char *data, int len, const char *name)
{
    if (!data || len <= 0) return g_rec_count;
    if (!g_table_name[0]) snprintf(g_table_name, sizeof(g_table_name), "%s", name ? name : "?");
    int before = g_rec_count;

    int pos = 0;
    while (pos < len && g_rec_count < LOCALE_MAX_RECORDS) {
        /* Take one line, tolerating both CRLF and bare LF. */
        int start = pos;
        while (pos < len && data[pos] != '\n' && data[pos] != '\r') pos++;
        int end = pos;
        while (pos < len && (data[pos] == '\n' || data[pos] == '\r')) pos++;

        /* Records are wrapped in double quotes; strip them plus any stray
         * surrounding whitespace. A line that isn't quoted is skipped rather
         * than guessed at. */
        while (start < end && (data[start] == ' ' || data[start] == '\t')) start++;
        while (end > start && (data[end - 1] == ' ' || data[end - 1] == '\t')) end--;
        /* (1682) Two formats.  Quoted ("EN;DE;FR;ES", the row tables
         * STRING_COLLECTION/INVENTORY/DATABASE_CAPTIONS) as before.  The 95
         * level/dialogue files (S22_GS.CSV, ANGELA_F1.CSV, ...) are NOT
         * quoted: `key;EN;DE;FR;ES;[IT;]` -- and FUN_8c07b0a0 hashes column
         * 0 as the key and column language+1 as the text.  Those lines used
         * to be skipped entirely, so every level text fell back to its key
         * ("Gas Station" instead of "Wolfpack Gas Station", and never
         * German).  HH_LOCALE_UNQUOTED=0 = alt (skip). */
        static int unq = -1;
        if (unq < 0) { const char *e = getenv("HH_LOCALE_UNQUOTED"); unq = !(e && e[0] == '0'); }
        int quoted = (end - start >= 2 && data[start] == '"' && data[end - 1] == '"');
        if (!quoted && !unq) continue;
        if (quoted) { start++; end--; }
        if (end <= start) continue;

        LocaleRecord *r = &g_recs[g_rec_count];
        r->storage = (char *)malloc((size_t)(end - start) + 1);
        if (!r->storage) break;
        memcpy(r->storage, data + start, (size_t)(end - start));
        r->storage[end - start] = '\0';
        if (quoted) {
            /* (1745) FUN_8c07b3b8, the row-table reader: backslash + n is one
             * newline character */
            char *w = r->storage;
            for (char *q = r->storage; *q; q++) {
                if (q[0] == '\\' && q[1] == 'n') { *w++ = '\n'; q++; }
                else *w++ = *q;
            }
            *w = '\0';
            split_record(r);
            r->key = r->fields[0];
        } else {
            char *q = strchr(r->storage, ';');
            if (!q) { free(r->storage); r->storage = NULL; continue; }   /* no text column */
            *q = '\0';
            r->key = r->storage;
            char *rest = q + 1;
            /* split_record works on storage; shift the view temporarily */
            char *own = r->storage;
            r->storage = rest;
            split_record(r);
            r->storage = own;
            /* drop the trailing empty field produced by the final ';' */
            for (int f = 0; f < LOCALE_FIELDS; f++) {
                char *t = r->fields[f];
                if (!t) continue;
                size_t L = strlen(t);
                if (L && t[L - 1] == ';') t[L - 1] = '\0';   /* last field kept the rest */
                char *semi = strchr(t, ';');
                if (semi && f == LOCALE_FIELDS - 1) *semi = '\0';   /* Italian/empty tail */
            }
        }
        g_rec_count++;
    }

    if (name && name[0] && g_rec_count > before && g_block_count < LOCALE_MAX_BLOCKS) {
        LocaleBlock *b = &g_blocks[g_block_count++];
        snprintf(b->name, sizeof(b->name), "%s", name);
        b->base  = before;
        b->count = g_rec_count - before;
    }

    fprintf(stderr, "[locale] '%s': +%d records (%d total)\n",
            name ? name : "?", g_rec_count - before, g_rec_count);
    return g_rec_count;
}

/* Load a CSV straight off disk. */
static int locale_load_file(const char *path, const char *name)
{
    FILE *f = hh_fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    long size = ftell(f);
    if (size <= 0) { fclose(f); return -1; }
    rewind(f);
    char *buf = (char *)malloc((size_t)size);
    if (!buf) { fclose(f); return -1; }
    size_t got = fread(buf, 1, (size_t)size, f);
    fclose(f);
    if (got != (size_t)size) { free(buf); return -1; }
    int n = locale_load_from_memory(buf, (int)size, name);
    free(buf);
    return n;
}

int locale_load_from_ahf(const char *name)
{
    if (!name || !*name) return -1;

    char want[128];
    snprintf(want, sizeof(want), "%s.csv", name);
    int wlen = (int)strlen(want);

    const char *found = NULL;
    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int plen = (int)strlen(p);
        if (plen >= wlen && strcasecmp(p + plen - wlen, want) == 0) { found = p; break; }
    }
    if (found && game_ahf_find_entry(found)) {
        const char *data = (const char *)game_ahf_entry_data();
        int          len = game_ahf_entry_size();
        if (data && len > 0) return locale_load_from_memory(data, len, found);
    }

    /* Fall back to the extracted assets tree. Locale tables live under
     * `assets/<ARCHIVE>/LOCALE/<name>.CSV`, and the 3 shared tables under
     * `assets/HEADHUNTER/LOCALE/` -- neither of which is inside the level
     * archive that is open during play, so an AHF-only lookup finds nothing
     * once a level has loaded. Same reason ui_text.c needs a disk fallback
     * for the font atlases. */
    const char *sub    = paths_locale_subdir();
    const char *shared = paths_locale_shared_archive();
    for (int d = 0; d < paths_asset_root_count(); d++) {
        const char *root = paths_asset_root(d);
        char path[512];
        snprintf(path, sizeof(path), "%s/%s/%s/%s.CSV", root, name, sub, name);
        int n = locale_load_file(path, name);
        if (n > 0) return n;
        snprintf(path, sizeof(path), "%s/%s/%s/%s.CSV", root, shared, sub, name);
        n = locale_load_file(path, name);
        if (n > 0) return n;
    }
    return -1;
}

const char *locale_get(const char *key)
{
    if (!key) return "";

    int lang = g_config.language;
    if (lang < 0 || lang >= LOCALE_FIELDS) lang = LOCALE_EN;

    for (int i = 0; i < g_rec_count; i++) {
        /* Field 0 is both the key and the English text — see locale.h. */
        if (g_recs[i].key && strcasecmp(g_recs[i].key, key) == 0) {
            const char *t = g_recs[i].fields[lang];
            if (t && *t) return t;
            if (g_recs[i].fields[0] && *g_recs[i].fields[0]) return g_recs[i].fields[0];
            return g_recs[i].key;
        }
    }
    /* Mirrors the DC: an unresolved key renders as the key itself. */
    return key;
}

int locale_record_count(void) { return g_rec_count; }

static const LocaleBlock *find_block(const char *table)
{
    if (!table) return NULL;
    for (int i = 0; i < g_block_count; i++)
        if (strcasecmp(g_blocks[i].name, table) == 0) return &g_blocks[i];
    return NULL;
}

const char *locale_table_row(const char *table, int n)
{
    const LocaleBlock *b = find_block(table);
    if (!b || n < 0 || n >= b->count) return NULL;
    int lang = g_config.language;
    if (lang < 0 || lang >= LOCALE_FIELDS) lang = LOCALE_EN;
    const LocaleRecord *r = &g_recs[b->base + n];
    const char *t = r->fields[lang];
    if (t && *t) return t;
    return r->fields[0];
}

int locale_table_row_count(const char *table)
{
    const LocaleBlock *b = find_block(table);
    return b ? b->count : 0;
}

const char *locale_inventory_row(int n) { return locale_table_row("INVENTORY", n); }
int locale_inventory_row_count(void)    { return locale_table_row_count("INVENTORY"); }
