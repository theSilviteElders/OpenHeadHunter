#ifndef HH_AHF_MANAGER_H
#define HH_AHF_MANAGER_H

#include <stdint.h>
#include "ahf_archive.h"

// Load AHF archive from disk — replaces FUN_8c019148
// Returns 1 on success, 0 on failure
int game_ahf_load(const char *filename);

// Find entry by path in loaded AHF — replaces FUN_8c0193c4
// Returns 1 if found (sets current entry index), 0 if not found
int game_ahf_find_entry(const char *path);
// (937) Bytes des Eintrags `path` resident halten (Rueckfall fuer find_entry, wenn das Archiv zu ist).
int game_ahf_make_resident(const char *path);

// Get current entry's file size — replaces FUN_8c0194c4
int game_ahf_entry_size(void);

// Get pointer to current entry's decompressed data
void *game_ahf_entry_data(void);

// Close AHF archive and free memory — replaces FUN_8c019370
void game_ahf_close(void);

// Enumerate entries in the currently loaded AHF archive
int          game_ahf_entry_count(void);
const char  *game_ahf_entry_path(int index);

// Return the filename passed to the last successful game_ahf_load()
const char  *game_ahf_get_name(void);

// Load a supplemental archive alongside the current primary one (does not
// close/replace it). game_ahf_find_entry() checks the primary first, then
// falls back to this one. Some primary archives (e.g. FactoryArea's own
// AHF, which only bundles in-game-menu widgets) auto-load a known
// supplement from game_ahf_load() itself; call this directly to load a
// different/additional one. Returns 1 on success, 0 on failure.
int game_ahf_load_supplement(const char *filename);
/* Archiv unabhaengig vom aktiven oeffnen (ahf_close durch den Aufrufer);
 * findet auch das Installationsverzeichnis (1665). */
ahf_archive_t *game_ahf_open_file(const char *filename);


// Temporarily swap to a named supplemental AHF archive (e.g. "S14_FA"),
// remembering the currently-open archive so game_ahf_swap_restore() can
// reopen it later — replaces FUN_8c0229c4's mode!=0 path (ASB API[95]).
// Real DC scripts use this to briefly open an area's asset-supplement
// archive (props/vehicles not bundled in the main level archive), spawn
// from it, then swap back. Returns 1 on success, 0 on failure. Errors
// (matching the DC hard-error) if a swap is already pending.
int  game_ahf_swap_to(const char *name);

// Close the swapped-in archive and reopen the one saved by
// game_ahf_swap_to() — replaces FUN_8c0229c4's mode==0 path.
// No-op if no swap is pending.
void game_ahf_swap_restore(void);

#endif
