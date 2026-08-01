#include "ahf_fileio.h"
#include "game_state.h"
#include "ahf_manager.h"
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
    int seeded = g_cat_n;

    // Same order as ahf_manager.c's ahf_open_from_search_paths(); keep in sync
    // with it, or the browser would offer archives the loader cannot open.
    static const char *search_paths[] = {
        "./dump_v2/cd1/AHFDATA/",
        "../dump_v2/cd1/AHFDATA/",
        "./dump/cd1/data/AHFDATA/",
        "../dump/cd1/data/AHFDATA/",
        "./AHFDATA/",
        "./",
    };

    for (size_t p = 0; p < sizeof(search_paths) / sizeof(search_paths[0]); p++) {
        DIR *d = opendir(search_paths[p]);
        if (!d)
            continue;

        int found = 0;
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            size_t n = strlen(e->d_name);
            if (n < 5 || strcasecmp(e->d_name + n - 4, ".AHF") != 0)
                continue;
            found = 1;

            // The loader tries original case, then upper, then lower; store
            // upper so the list reads consistently regardless of the dump.
            char upper[256];
            size_t k = 0;
            for (; k < n && k < sizeof(upper) - 1; k++)
                upper[k] = (e->d_name[k] >= 'a' && e->d_name[k] <= 'z')
                         ? (char)(e->d_name[k] - 32) : e->d_name[k];
            upper[k] = '\0';
            cat_add(upper);
        }
        closedir(d);

        // First directory that actually holds archives wins -- the loader does
        // not fall through to a later path once one hits either.
        if (found)
            break;
    }

    if (g_cat_n > seeded)
        qsort(&g_cat[seeded], (size_t)(g_cat_n - seeded), sizeof(g_cat[0]), cat_cmp);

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
