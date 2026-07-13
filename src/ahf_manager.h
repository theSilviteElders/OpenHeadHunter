#ifndef HH_AHF_MANAGER_H
#define HH_AHF_MANAGER_H

#include <stdint.h>

// Load AHF archive from disk — replaces FUN_8c019148
// Returns 1 on success, 0 on failure
int game_ahf_load(const char *filename);

// Find entry by path in loaded AHF — replaces FUN_8c0193c4
// Returns 1 if found (sets current entry index), 0 if not found
int game_ahf_find_entry(const char *path);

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

#endif
