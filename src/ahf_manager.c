#include "ahf_archive.h"
#include "game_state.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

// Game globals (defined in game_state.h or game_state.c)
extern int          _DAT_8c147b6c;   // AHF loaded flag
extern int         *_DAT_8c189b24;   // entry pointer table
extern int          _DAT_8c189ae8;   // entry count
extern int          _DAT_8c189b20;   // current entry index
extern int          _DAT_8c189ae0;   // handle ID

// Our AHF archive cache
static ahf_archive_t *g_ahf = NULL;
static char           g_ahf_name[256] = {0};  /* filename passed to last successful load */

// Supplemental archive: kept open *simultaneously* alongside the primary,
// searched as a fallback when an entry isn't in the primary. On real
// hardware, level object streaming (ASW parsing) reaches into an area's
// separate asset-supplement archive (e.g. FactoryArea's "S14_FA.AHF" for
// props/vehicles not bundled in the primary level archive) via a
// temporary swap-and-restore (see game_ahf_swap_to/restore below,
// FUN_8c0229c4's real behaviour) -- but that happens per-object, driven
// by engine code we haven't ground-truthed the trigger for yet. Keeping
// one supplement genuinely open for the whole level's lifetime is a
// pragmatic stand-in: same end result (missing props resolve), simpler
// than replaying hundreds of individual swap-load-restore cycles.
static ahf_archive_t *g_ahf_supp = NULL;
static char           g_ahf_supp_name[256] = {0};
static int            g_ahf_supp_entry_idx = 0;
static int            g_ahf_last_hit_supp = 0;  /* set by find_entry: 0=primary, 1=supplement */

// Known primary-archive -> supplement-archive pairings (see todo.md for
// the investigation trail). FactoryArea's own AHF only bundles in-game-
// menu widgets; its actual outdoor props/vehicles live in one of several
// per-mission "_FA" packs (S14_FA/S21_FA/S26_FA), which all carry the
// same 31 AOB / 34 PVR entries -- interchangeable for static decoration.
static const struct { const char *primary; const char *supplement; } g_ahf_supplements[] = {
    { "FACTORYAREA", "S14_FA.AHF" },
};

static ahf_archive_t *ahf_open_from_search_paths(const char *filename, char *filepath_out, size_t filepath_out_sz);

const char *game_ahf_get_name(void) { return g_ahf_name; }

// Load a supplemental archive alongside the current primary one (does not
// close/replace the primary). Returns 1 on success, 0 on failure.
int game_ahf_load_supplement(const char *filename)
{
    if (g_ahf_supp) {
        ahf_close(g_ahf_supp);
        g_ahf_supp = NULL;
    }
    char filepath[512];
    g_ahf_supp = ahf_open_from_search_paths(filename, filepath, sizeof(filepath));
    if (!g_ahf_supp) {
        fprintf(stderr, "[ahf] supplement not found/failed to parse: %s\n", filename);
        g_ahf_supp_name[0] = '\0';
        return 0;
    }
    strncpy(g_ahf_supp_name, filename, sizeof(g_ahf_supp_name) - 1);
    g_ahf_supp_name[sizeof(g_ahf_supp_name) - 1] = '\0';
    g_ahf_supp_entry_idx = 0;
    fprintf(stderr, "[ahf] Loaded %d supplemental entries from %s\n",
            ahf_entry_count(g_ahf_supp), filepath);
    return 1;
}

static void game_ahf_close_supplement(void)
{
    if (g_ahf_supp) {
        ahf_close(g_ahf_supp);
        g_ahf_supp = NULL;
    }
    g_ahf_supp_name[0] = '\0';
    g_ahf_supp_entry_idx = 0;
}

// Locate and open an AHF file on disk by base name (tries original case,
// uppercase, lowercase, across the standard search paths). Shared by the
// primary loader and the supplemental-archive loader below.
static ahf_archive_t *ahf_open_from_search_paths(const char *filename, char *filepath_out, size_t filepath_out_sz)
{
    const char *search_paths[] = {
        "./dump/cd1/data/AHFDATA/",
        "../dump/cd1/data/AHFDATA/",
        "./AHFDATA/",
        "",
    };

    // Extract basename ("AHFDATA_HeadHunter.AHF" → "HEADHUNTER.AHF")
    const char *base = filename;
    if (strncasecmp(filename, "AHFDATA_", 8) == 0)
        base = filename + 8;
    else if (strncasecmp(filename, "AHFData_", 8) == 0)
        base = filename + 8;

    // Uppercase version for filesystem match
    char basename_upper[256];
    int bi = 0;
    for (const char *p = base; *p && bi < 255; p++, bi++)
        basename_upper[bi] = (*p >= 'a' && *p <= 'z') ? *p - 32 : *p;
    basename_upper[bi] = '\0';

    // Try original case, uppercase, lowercase
    FILE *test = NULL;
    for (int s = 0; s < 4 && !test; s++) {
        snprintf(filepath_out, filepath_out_sz, "%s%s", search_paths[s], base);
        test = fopen(filepath_out, "rb");
        if (!test) {
            snprintf(filepath_out, filepath_out_sz, "%s%s", search_paths[s], basename_upper);
            test = fopen(filepath_out, "rb");
        }
        if (!test) {
            char lower[256];
            for (int i = 0; basename_upper[i]; i++)
                lower[i] = (basename_upper[i] >= 'A' && basename_upper[i] <= 'Z') ? basename_upper[i] + 32 : basename_upper[i];
            lower[bi] = '\0';
            snprintf(filepath_out, filepath_out_sz, "%s%s", search_paths[s], lower);
            test = fopen(filepath_out, "rb");
        }
    }
    if (!test) return NULL;
    fclose(test);
    return ahf_open(filepath_out);
}

// Find a known supplement for this primary archive's base name (see
// g_ahf_supplements above), or NULL if none is registered.
static const char *ahf_find_supplement_for(const char *primary_filename)
{
    const char *base = primary_filename;
    if (strncasecmp(base, "AHFDATA_", 8) == 0) base += 8;
    else if (strncasecmp(base, "AHFData_", 8) == 0) base += 8;
    // Strip a trailing ".AHF" for comparison, if present.
    char name[256];
    strncpy(name, base, sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    size_t len = strlen(name);
    if (len > 4 && strcasecmp(name + len - 4, ".AHF") == 0)
        name[len - 4] = '\0';

    for (size_t i = 0; i < sizeof(g_ahf_supplements) / sizeof(g_ahf_supplements[0]); i++) {
        if (strcasecmp(name, g_ahf_supplements[i].primary) == 0)
            return g_ahf_supplements[i].supplement;
    }
    return NULL;
}

// Reimplementation of FUN_8c019148 — load AHF archive
int game_ahf_load(const char *filename)
{
    // Close previous archive (and any supplement it had loaded — a new
    // primary archive gets a fresh chance to register its own supplement).
    if (g_ahf) {
        ahf_close(g_ahf);
        g_ahf = NULL;
    }
    game_ahf_close_supplement();
    _DAT_8c147b6c = 0;

    char filepath[512];
    g_ahf = ahf_open_from_search_paths(filename, filepath, sizeof(filepath));
    if (!g_ahf) {
        fprintf(stderr, "[ahf] ERROR: Cannot find AHF file for '%s'\n", filename);
        return 0;
    }

    strncpy(g_ahf_name, filename, sizeof(g_ahf_name) - 1);
    g_ahf_name[sizeof(g_ahf_name) - 1] = '\0';

    int count = ahf_entry_count(g_ahf);
    fprintf(stderr, "[ahf] Loading %s...\n", filepath);
    fprintf(stderr, "[ahf] Loaded %d entries from %s\n", count, filepath);

    _DAT_8c189ae8 = count;
    _DAT_8c189b20 = 0;
    _DAT_8c189ae0 = 1;     // handle ready
    _DAT_8c147b6c = 1;     // AHF mode active

    const char *supp = ahf_find_supplement_for(filename);
    if (supp) game_ahf_load_supplement(supp);

    return 1;
}

// Search helper shared by the primary and supplemental lookup passes below.
static int ahf_find_in(ahf_archive_t *ahf, const char *search, int start_hint, int *out_idx)
{
    if (!ahf) return 0;
    // Search from the hint position first, then wrap around.
    for (int pass = 0; pass < 2; pass++) {
        int start = (pass == 0) ? start_hint : 0;
        int end   = (pass == 0) ? ahf->entry_count : start_hint;
        for (int i = start; i < end; i++) {
            if (i < 0 || i >= ahf->entry_count) continue;
            const char *epath = ahf->entries[i].path;
            if (epath && strncasecmp(epath, "HEADHUNTER\\", 11) == 0)
                epath += 11;
            if (epath && strcasecmp(epath, search) == 0) {
                *out_idx = i;
                return 1;
            }
        }
    }
    // Fallback: match just the filename portion (ignore directory)
    const char *fname = strrchr(search, '\\');
    if (fname) fname++; else fname = search;
    for (int i = 0; i < ahf->entry_count; i++) {
        const char *epath = ahf->entries[i].path;
        if (epath && strncasecmp(epath, "HEADHUNTER\\", 11) == 0)
            epath += 11;
        if (!epath) continue;
        const char *efname = strrchr(epath, '\\');
        if (efname) efname++; else efname = epath;
        if (strcasecmp(efname, fname) == 0) {
            *out_idx = i;
            return 1;
        }
    }
    return 0;
}

// Find AHF entry by path — reimplementation of FUN_8c0193c4
// Uses g_ahf directly to avoid 32/64-bit pointer issues with _DAT_8c189b24.
// Checks the primary archive first, then falls back to the supplemental
// one (if any) -- see g_ahf_supplements above.
int game_ahf_find_entry(const char *path)
{
    if (!_DAT_8c147b6c || !g_ahf) return 0;

    // Normalize path: remove HEADHUNTER\ prefix
    const char *search = path;
    if (strncasecmp(path, "HEADHUNTER\\", 11) == 0)
        search = path + 11;

    // Normalize forward slashes to backslashes (AHF uses backslashes)
    char search_buf[256];
    strncpy(search_buf, search, sizeof(search_buf) - 1);
    search_buf[sizeof(search_buf) - 1] = '\0';
    for (char *p = search_buf; *p; p++) {
        if (*p == '/') *p = '\\';
    }
    search = search_buf;

    int idx;
    if (ahf_find_in(g_ahf, search, _DAT_8c189b20, &idx)) {
        _DAT_8c189b20 = idx;
        g_ahf_last_hit_supp = 0;
        return 1;
    }
    if (g_ahf_supp && ahf_find_in(g_ahf_supp, search, g_ahf_supp_entry_idx, &idx)) {
        g_ahf_supp_entry_idx = idx;
        g_ahf_last_hit_supp = 1;
        return 1;
    }
    return 0;
}

// Get current entry's file size — reimplementation of FUN_8c0194c4
int game_ahf_entry_size(void)
{
    if (g_ahf_last_hit_supp) {
        if (!g_ahf_supp || g_ahf_supp_entry_idx < 0 || g_ahf_supp_entry_idx >= g_ahf_supp->entry_count) return 0;
        return g_ahf_supp->entries[g_ahf_supp_entry_idx].stored_size;
    }
    if (!_DAT_8c147b6c || !g_ahf) return 0;
    if (_DAT_8c189b20 < 0 || _DAT_8c189b20 >= g_ahf->entry_count) return 0;
    return g_ahf->entries[_DAT_8c189b20].stored_size;
}

// Get pointer to current entry's pre-loaded data
void *game_ahf_entry_data(void)
{
    if (g_ahf_last_hit_supp) {
        if (!g_ahf_supp || g_ahf_supp_entry_idx < 0 || g_ahf_supp_entry_idx >= g_ahf_supp->entry_count) return NULL;
        return g_ahf_supp->entries[g_ahf_supp_entry_idx].data;
    }
    if (!_DAT_8c147b6c || !g_ahf) return NULL;
    if (_DAT_8c189b20 < 0 || _DAT_8c189b20 >= g_ahf->entry_count) return NULL;
    return g_ahf->entries[_DAT_8c189b20].data;
}

// Get total entry count in the currently loaded AHF archive
int game_ahf_entry_count(void)
{
    if (!g_ahf) return 0;
    return g_ahf->entry_count;
}

// Get entry path by index (index 0..count-1, or -1 for current)
const char *game_ahf_entry_path(int index)
{
    if (!g_ahf) return NULL;
    if (index < 0) index = _DAT_8c189b20;
    if (index < 0 || index >= g_ahf->entry_count) return NULL;
    return g_ahf->entries[index].path;
}

// Close AHF archive — reimplementation of FUN_8c019370
void game_ahf_close(void)
{
    _DAT_8c189ae0 = 0;
    if (g_ahf) {
        ahf_close(g_ahf);
        g_ahf = NULL;
    }
    game_ahf_close_supplement();
    _DAT_8c147b6c = 0;
    _DAT_8c189ae8 = 0;
    _DAT_8c189b20 = 0;
}

// Reimplementation of FUN_8c0229c4's mode!=0/mode==0 paths (ASB API[95]).
// DC format string is literally "AHFDATA\%s%s" + ".AHF" — the script
// passes the full base name (e.g. "S14_FA"), not a computed suffix.
static char g_ahf_swap_saved_name[256] = {0};
static int  g_ahf_swap_pending = 0;

int game_ahf_swap_to(const char *name)
{
    if (g_ahf_swap_pending) {
        fprintf(stderr, "[ahf] ERROR: Previous AHFSecondFile call has not been closed\n");
        return 0;
    }
    if (!name || !name[0]) return 0;

    strncpy(g_ahf_swap_saved_name, g_ahf_name, sizeof(g_ahf_swap_saved_name) - 1);
    g_ahf_swap_saved_name[sizeof(g_ahf_swap_saved_name) - 1] = '\0';

    char req[256];
    snprintf(req, sizeof(req), "AHFDATA_%s.AHF", name);
    if (!game_ahf_load(req)) {
        fprintf(stderr, "[ahf] ERROR: Failed to open AHF file (swap to '%s')\n", name);
        return 0;
    }
    g_ahf_swap_pending = 1;
    return 1;
}

void game_ahf_swap_restore(void)
{
    if (!g_ahf_swap_pending) return;
    g_ahf_swap_pending = 0;
    if (g_ahf_swap_saved_name[0])
        game_ahf_load(g_ahf_swap_saved_name);
    else
        game_ahf_close();
    g_ahf_swap_saved_name[0] = '\0';
}
