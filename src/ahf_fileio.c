#include "ahf_fileio.h"
#include "game_state.h"
#include "ahf_manager.h"
#include "paths.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <stdlib.h>
#include <dirent.h>

// Handle structure layout (matching Dreamcast offsets):
// +0x00000: buffer (0x19000 bytes) — AHF mode: first ptr-size bytes hold entry data ptr
// +0x19000: GD-ROM fd (4 bytes, set to 0 in AHF mode)
// +0x19004: buffer position (4 bytes, unused in AHF)
// +0x19008: sector tracking (4 bytes, unused in AHF)
// +0x1900c: flag (4 bytes, unused in AHF)
// +0x19014: file size (4 bytes)
// +0x1901c: read position (4 bytes)

#define HH_ENTRY_PTR   0
#define HH_GDROM_FD    0x19000
#define HH_BUF_POS     0x19004
#define HH_FILE_SIZE   0x19014
#define HH_FILE_POS    0x1901c
#define HH_HANDLE_SZ   0x19020

#define MAX_HANDLES 4

// Handle table: maps small int IDs to real pointers
static uint8_t *g_handles[MAX_HANDLES] = {NULL};

static int handle_register(uint8_t *ptr)
{
    for (int i = 0; i < MAX_HANDLES; i++) {
        if (!g_handles[i]) {
            g_handles[i] = ptr;
            return i + 1;
        }
    }
    return 0;
}

static uint8_t *handle_ptr(int id)
{
    if (id < 1 || id > MAX_HANDLES) return NULL;
    return g_handles[id - 1];
}

static void handle_unregister(int id)
{
    if (id >= 1 && id <= MAX_HANDLES)
        g_handles[id - 1] = NULL;
}

static void path_toupper(char *p)
{
    for (; *p; p++)
        if (*p >= 'a' && *p <= 'z')
            *p -= 32;
}

// AHF-backed fopen — replaces FUN_8c0a1ff8
// Returns int handle ID (1..MAX_HANDLES) or 0 on failure
int FUN_8c0a1ff8(const char *path, int mode)
{
    (void)mode;
    if (!_DAT_8c147b6c) return 0;

    char buf[256];
    buf[0] = '\0';
    strncat(buf, path, sizeof(buf) - 1);
    path_toupper(buf);

    if (!game_ahf_find_entry(buf))
        return 0;

    uint8_t *h = (uint8_t *)calloc(1, HH_HANDLE_SZ);
    if (!h) return 0;

    *(const void **)(h + HH_ENTRY_PTR) = game_ahf_entry_data();
    *(uint32_t *)(h + HH_FILE_SIZE) = game_ahf_entry_size();
    *(uint32_t *)(h + HH_FILE_POS) = 0;
    *(uint32_t *)(h + HH_GDROM_FD) = 0;

    int id = handle_register(h);
    if (!id) { free(h); return 0; }
    return id;
}

// AHF-backed fread — replaces FUN_8c0a2388
// Returns number of elements read
int FUN_8c0a2388(void *dst, int elem_size, int elem_count, int handle)
{
    uint8_t *h = handle_ptr(handle);
    if (!h || !dst) return 0;

    const void *entry_data = *(const void **)(h + HH_ENTRY_PTR);
    if (!entry_data) return 0;

    uint32_t file_size = *(uint32_t *)(h + HH_FILE_SIZE);
    uint32_t position  = *(uint32_t *)(h + HH_FILE_POS);

    int total = elem_size * elem_count;
    if (position + total > file_size) {
        if (position >= file_size) return 0;
        total = file_size - position;
    }

    memcpy(dst, (const uint8_t *)entry_data + position, (size_t)total);
    *(uint32_t *)(h + HH_FILE_POS) = position + total;

    return total / elem_size;
}

// AHF-backed fclose — replaces FUN_8c0a22ec
void FUN_8c0a22ec(int handle)
{
    uint8_t *h = handle_ptr(handle);
    if (!h) return;
    handle_unregister(handle);
    free(h);
}

// AHF-backed fseek — replaces FUN_8c0a25e4
// whence: 0=SEEK_SET, 1=SEEK_CUR
int FUN_8c0a25e4(int handle, int offset, int whence)
{
    uint8_t *h = handle_ptr(handle);
    if (!h) return -1;

    uint32_t file_size = *(uint32_t *)(h + HH_FILE_SIZE);
    uint32_t position  = *(uint32_t *)(h + HH_FILE_POS);

    switch (whence) {
    case 0:
        position = (offset < 0) ? 0 : (uint32_t)offset;
        break;
    case 1:
        if (offset < 0 && (uint32_t)(-offset) > position)
            position = 0;
        else
            position += offset;
        break;
    default:
        return -1;
    }

    if (position > file_size)
        position = file_size;
    *(uint32_t *)(h + HH_FILE_POS) = position;
    return 0;
}

// ---------------------------------------------------------------------------
// Archive search paths — the single definition
//
// This list used to exist twice: once here for the catalog scan, once in
// ahf_manager.c's ahf_open_from_search_paths() for actually opening a file.
// The copy here carried a comment asking the reader to keep the two in sync by
// hand, which is the part that did not survive contact:
//
//   * ahf_open_from_search_paths() walks its array with a literal
//     `for (s = 0; s < 4; s++)`. That matches the committed array exactly, so
//     it is not a defect in a clean checkout -- but any edit that appends a
//     path silently leaves it unreachable, and one such edit was already
//     sitting in the working tree, disabling the "./AHFDATA/" and
//     working-directory fallbacks in the binary actually being run.
//   * Neither list mentioned cd2. The game ships 113 distinct archives across
//     the two discs (28 appear on both, byte-identical); every path here
//     pointed at cd1, so the 32 cd2-only ones could not be opened or even
//     listed. That is the entire back half of the game: SXX_LAB_* (12),
//     SXX_SHIP_* (9), FACTORYAREA_NIGHT, GAMEEND, S8x/S9x movie scenes.
//
// Order matters: earlier entries win, so a shared archive is taken from cd1
// and cd2 only supplies what cd1 does not have.
// ---------------------------------------------------------------------------

// The list itself now lives in paths.c, where it is one of several defaults
// that headhunter.cfg's `ahf_roots` (or --ahf-root) can replace, and where the
// cd1/cd2 disc filter is applied before anything sees it. These two functions
// stay as the interface because ahf_manager.c walks them; they just forward.
//
// The ordering guarantee documented above is preserved by paths.c: it filters
// and normalises the list but never reorders it.

int ahf_search_path_count(void)
{
    return paths_ahf_root_count();
}

const char *ahf_search_path(int i)
{
    return paths_ahf_root(i);
}

// ---------------------------------------------------------------------------
// Archive catalog
//
// The browser's archive list used to be a hand-maintained array in
// game_main.c. It listed 31 names; the extraction actually ships 81, so 50
// archives were unreachable at runtime -- including every LICENCE_* one, which
// is where the only ASB call sites of API[287] (create_screen_text) and the
// only level-local API[282] font registration live. Both handlers were
// implemented and screenshot-verified against the DC, yet could never fire.
//
// So the list is now discovered from disk. The hardcoded names are kept as a
// *seed* and stay at their original indices: game_main.c hardcodes index 5 for
// HERO.AHF in two places, and headhunter.cfg persists an ahf_index across
// runs. Anything found beyond the seed is appended, alphabetically.
// ---------------------------------------------------------------------------

#define AHF_CATALOG_MAX 256

static char *g_cat[AHF_CATALOG_MAX];
static int   g_cat_n = 0;

static int cat_add(const char *name)
{
    if (g_cat_n >= AHF_CATALOG_MAX)
        return 0;
    for (int i = 0; i < g_cat_n; i++)
        if (strcasecmp(g_cat[i], name) == 0)
            return 0;                       // seed already covers it

    size_t n = strlen(name);
    char *dup = (char *)malloc(n + 1);
    if (!dup)
        return 0;
    memcpy(dup, name, n + 1);
    g_cat[g_cat_n++] = dup;
    return 1;
}

static int cat_cmp(const void *a, const void *b)
{
    return strcasecmp(*(char *const *)a, *(char *const *)b);
}

int ahf_catalog_build(const char **seed, int seed_count)
{
    ahf_catalog_free();

    for (int i = 0; i < seed_count; i++)
        cat_add(seed[i]);

    // Every search path is scanned, in order, and each one's finds are sorted
    // among themselves before the next path is appended. That keeps a disc's
    // block of archives contiguous and, more importantly, keeps the indices of
    // everything found earlier stable when a later path starts contributing —
    // headhunter.cfg persists ahf_index across runs, and sweeps compare runs by
    // index, so a global re-sort would silently renumber both.
    for (int p = 0; p < ahf_search_path_count(); p++) {
        DIR *d = opendir(ahf_search_path(p));
        if (!d)
            continue;

        int before = g_cat_n;
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            size_t n = strlen(e->d_name);
            /* Installationsverzeichnis (1665): X.lst steht fuer X.AHF */
            char lstname[256];
            const char *dn = e->d_name;
            if (n >= 5 && n < sizeof(lstname) && strcasecmp(e->d_name + n - 4, ".lst") == 0) {
                snprintf(lstname, sizeof(lstname), "%.*s.AHF", (int)(n - 4), e->d_name);
                dn = lstname;
            }
            n = strlen(dn);
            if (n < 5 || strcasecmp(dn + n - 4, ".AHF") != 0)
                continue;

            // The loader tries original case, then upper, then lower; store
            // upper so the list reads consistently regardless of the dump.
            char upper[256];
            size_t k = 0;
            for (; k < n && k < sizeof(upper) - 1; k++)
                upper[k] = (dn[k] >= 'a' && dn[k] <= 'z')
                         ? (char)(dn[k] - 32) : dn[k];
            upper[k] = '\0';
            cat_add(upper);
        }
        closedir(d);

        // This used to `break` on the first directory that held any archive,
        // on the theory that the loader stops there too. It does not -- it
        // falls through path by path per *file* -- and the break is what made
        // a two-disc catalog impossible: cd1 always matched first, so cd2 was
        // never read. cat_add() already rejects a name an earlier path
        // supplied, so scanning on costs a readdir and adds nothing twice.
        if (g_cat_n > before)
            qsort(&g_cat[before], (size_t)(g_cat_n - before), sizeof(g_cat[0]), cat_cmp);
    }

    // Print the whole catalog, one indexed line each, so a log can be mapped
    // back to the archive it came from without knowing how the list was built.
    //
    // This exists because the tooling used to derive that mapping by grepping
    // game_main.c for "*.AHF" string literals -- which was correct only while
    // the list *was* those literals. Since it became a seed, that grep answers
    // 31 for a runtime catalog of 81, and tools/regression_sweep.sh silently
    // stopped running 50 of the game's archives while still reporting itself as
    // a whole-game sweep. Measured on a full 81-archive pass: 74 distinct
    // error signatures occur ONLY in the 50 it had stopped visiting.
    //
    // Emitting the mapping from the code that owns it removes the duplicate
    // definition rather than fixing the grep. stdout, matching the loader's
    // other progress lines, and matching none of the sweep's error keywords.
    for (int i = 0; i < g_cat_n; i++)
        printf("[ahf] catalog[%d] = %s\n", i, g_cat[i]);

    return g_cat_n;
}

const char **ahf_catalog_entries(void)
{
    return (const char **)g_cat;
}

int ahf_catalog_count(void)
{
    return g_cat_n;
}

void ahf_catalog_free(void)
{
    for (int i = 0; i < g_cat_n; i++) {
        free(g_cat[i]);
        g_cat[i] = NULL;
    }
    g_cat_n = 0;
}
